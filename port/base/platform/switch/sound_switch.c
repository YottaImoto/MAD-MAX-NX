#include "host.h"
#include "memory_switch.h"

#include <malloc.h>
#include <math.h>
#include <string.h>
#include <switch.h>

void say(const char *format, ...);

enum {
    BUFFERS = 10,
    MIX_FRAMES = 512,
    ROOM = 0x1000,
    MIX_PORTS = 8,
    RING_FRAMES = 16384,
    RING_MASK = RING_FRAMES - 1,
    PACE_FRAMES = 3072,
};

typedef struct {
    int32_t id;
    bool active;
    uint64_t rpos;
    uint64_t wpos;
    int16_t ring[RING_FRAMES * 2];
} MixPort;

static AudioOutBuffer buffers[BUFFERS];
static MixPort mix_ports[MIX_PORTS];
static uint32_t next_buf, queued_bufs, sound_lock;
static bool ready, mixer_started;

static void slock_take(void) {
    while (__atomic_exchange_n(&sound_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(10000);
}
static void slock_give(void) { __atomic_store_n(&sound_lock, 0, __ATOMIC_RELEASE); }

static int16_t level(float value) {
    return (int16_t)(value > 1.0f ? 32767 : value < -1.0f ? -32767 : value * 32767.0f);
}

static int16_t clamp16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static MixPort *port_find_locked(int32_t id, bool create) {
    MixPort *empty = NULL;
    for (uint32_t i = 0; i < MIX_PORTS; ++i) {
        if (mix_ports[i].active && mix_ports[i].id == id) return &mix_ports[i];
        if (!mix_ports[i].active && !empty) empty = &mix_ports[i];
    }
    if (create && empty) {
        empty->id = id;
        empty->active = true;
        empty->rpos = 0;
        empty->wpos = 0;
        return empty;
    }
    return NULL;
}

static void mixer_thread(void *unused) {
    (void)unused;
    int32_t acc[MIX_FRAMES * 2];
    for (;;) {
        switch_movies_wait();
        if (queued_bufs == BUFFERS) {
            AudioOutBuffer *released = NULL;
            u32 number = 0;
            Result rw = audoutWaitPlayFinish(&released, &number, 100000000);
            if (R_SUCCEEDED(rw) && number) {
                queued_bufs -= number;
            } else {
                svcSleepThread(2000000);
                continue;
            }
        }

        // Wait briefly for at least MIX_FRAMES from an active port if hardware has cushion
        if (queued_bufs >= 4) {
            for (int tries = 0; tries < 4; ++tries) {
                bool enough = false;
                slock_take();
                for (uint32_t i = 0; i < MIX_PORTS; ++i) {
                    if (mix_ports[i].active && (mix_ports[i].wpos - mix_ports[i].rpos) >= MIX_FRAMES) {
                        enough = true;
                        break;
                    }
                }
                slock_give();
                if (enough) break;
                svcSleepThread(1500000);
            }
        }

        memset(acc, 0, sizeof acc);
        bool any_data = false;
        slock_take();
        for (uint32_t i = 0; i < MIX_PORTS; ++i) {
            MixPort *p = &mix_ports[i];
            if (!p->active) continue;
            uint64_t avail = p->wpos - p->rpos;
            if (!avail) continue;
            uint32_t take = avail > MIX_FRAMES ? MIX_FRAMES : (uint32_t)avail;
            uint64_t rp = p->rpos;
            for (uint32_t k = 0; k < take; ++k) {
                uint32_t idx = (uint32_t)((rp + k) & RING_MASK) * 2;
                acc[2 * k] += p->ring[idx];
                acc[2 * k + 1] += p->ring[idx + 1];
            }
            p->rpos = rp + take;
            any_data = true;
        }
        slock_give();

        if (!any_data && queued_bufs >= 3) {
            svcSleepThread(3000000);
            continue;
        }

        AudioOutBuffer *buffer = &buffers[next_buf % BUFFERS];
        int16_t *out = (int16_t *)buffer->buffer;
        for (uint32_t k = 0; k < MIX_FRAMES * 2; ++k) out[k] = clamp16(acc[k]);
        buffer->data_size = MIX_FRAMES * 4;
        buffer->data_offset = 0;
        armDCacheFlush(out, MIX_FRAMES * 4);
        Result ra = audoutAppendAudioOutBuffer(buffer);
        if (R_SUCCEEDED(ra)) {
            ++next_buf;
            ++queued_bufs;
        } else {
            static u32 app_errs;
            if (app_errs++ < 5) say("sound: audoutAppend failed %#x", ra);
            svcSleepThread(5000000);
        }
    }
}

static bool begin_locked(void) {
    static bool tried;
    if (tried) return ready;
    tried = true;
    Result r1 = audoutInitialize();
    Result r2 = R_SUCCEEDED(r1) ? audoutStartAudioOut() : r1;
    if (R_FAILED(r2)) {
        say("sound: audout init/start failed: r1=%#x r2=%#x", r1, r2);
        return false;
    }
    for (uint32_t k = 0; k < BUFFERS; ++k) {
        buffers[k].buffer = memalign(0x1000, ROOM);
        if (!buffers[k].buffer) {
            while (k) free(buffers[--k].buffer);
            audoutStopAudioOut();
            audoutExit();
            say("sound: no memory for audio buffers");
            return false;
        }
        buffers[k].buffer_size = ROOM;
    }
    say("sound: audout mixer started (%u Hz, %u ch, %u x %u frames)", audoutGetSampleRate(), audoutGetChannelCount(), BUFFERS, MIX_FRAMES);
    ready = true;
    if (!mixer_started) {
        mixer_started = true;
        if (!host_thread_start(mixer_thread, NULL, 128 << 10, "audout mixer", HOST_PRIORITY_GPU, HOST_ANY_CORE)) {
            say("sound: failed to start audout mixer thread");
            ready = false;
        }
    }
    return ready;
}

void host_sound_close(int32_t id) {
    slock_take();
    MixPort *p = port_find_locked(id, false);
    if (p) p->active = false;
    slock_give();
}

bool host_sound_port(int32_t id, const void *samples, uint32_t count, uint32_t channels, bool real) {
    if (!count || count > RING_FRAMES / 2) return false;
    slock_take();
    if (!begin_locked()) {
        slock_give();
        return false;
    }
    MixPort *p = port_find_locked(id, true);
    if (!p) {
        slock_give();
        return false;
    }
    slock_give();

    // Pace caller smoothly when port already has enough buffered frames
    for (int wait_it = 0; wait_it < 100; ++wait_it) {
        slock_take();
        uint64_t buffered = p->wpos - p->rpos;
        if (buffered < PACE_FRAMES && (RING_FRAMES - buffered) >= count) {
            uint64_t wp = p->wpos;
            uint32_t right = channels > 1;
            for (uint32_t k = 0; k < count; ++k) {
                const uint32_t at = k * channels;
                int16_t l, r;
                if (real) {
                    const float *in = (const float *)samples;
                    float left = in[at], other = in[at + right];
                    if (channels == 8) {
                        float centre = in[at + 2] * 0.7f;
                        left += centre + (in[at + 4] + in[at + 6]) * 0.5f;
                        other += centre + (in[at + 5] + in[at + 7]) * 0.5f;
                    }
                    l = level(left);
                    r = level(other);
                } else {
                    const int16_t *in = (const int16_t *)samples;
                    l = in[at];
                    r = in[at + right];
                }
                uint32_t idx = (uint32_t)((wp + k) & RING_MASK) * 2;
                p->ring[idx] = l;
                p->ring[idx + 1] = r;
            }
            p->wpos = wp + count;
            slock_give();
            return true;
        }
        slock_give();
        svcSleepThread(2000000);
    }
    return true;
}

bool host_sound(const void *samples, uint32_t count, uint32_t channels, bool real) {
    return host_sound_port(1, samples, count, channels, real);
}
