#include "runtime.h"

#include <string.h>

bool host_sound_port(i32 id, const void *samples, u32 count, u32 channels, bool real);
void host_sound_close(i32 id);

enum { PORTS = 32, RATE = 48000 };

typedef struct {
    bool open, main;
    u32 samples, format;
    u64 next;
} Port;

typedef struct {
    i32 handle;
    u32 pad;
    const void *samples;
} Output;

static Port ports[PORTS];
static u32 guard;

i32 IMPORT(sceAudioOutInit)(void) { return 0; }
i32 IMPORT(sceAudioOutOpen)(i32 user, i32 type, i32 index, u32 samples, u32 rate, u32 format) {
    lock_take(&guard);
    i32 id = 1;
    while (id < PORTS && ports[id].open) ++id;
    if (id == PORTS) stop("too many sound ports");
    ports[id] = (Port){true, type == 0, samples, format & 255, host_now()};
    lock_give(&guard);
    say("sound port %d: type %d, %u samples, %u Hz, format %#x", id, type, samples, rate, format);
    return id;
}
i32 IMPORT(sceAudioOutClose)(i32 id) {
    if (id > 0 && id < PORTS) {
        if (ports[id].main) host_sound_close(id);
        ports[id].open = false;
    }
    return 0;
}
i32 IMPORT(sceAudioOutSetVolume)(i32 id, u32 channels, const i32 *volumes) { return 0; }
i32 IMPORT(sceAudioOutGetPortState)(i32 id, u8 *out) {
    memset(out, 0, 32);
    *(u16 *)out = 1;
    out[2] = 2;
    *(i16 *)(out + 4) = 127;
    return 0;
}
i32 IMPORT(sceAudioOutOutputs)(const Output *outputs, u32 count) {
    static const u8 channels[8] = {1, 2, 8, 1, 2, 8, 8, 8};
    for (u32 k = 0; k < count; ++k) {
        i32 handle = outputs[k].handle;
        if (handle <= 0 || handle >= PORTS) continue;
        const Port *port = &ports[handle];
        if (port->main && outputs[k].samples && host_sound_port(handle, outputs[k].samples, port->samples, channels[port->format & 7], port->format >= 3 && port->format != 6)) return (i32)port->samples;
    }
    Port *port = &ports[outputs[0].handle];
    u64 now = host_now(), length = port->samples * 1000000000ull / RATE;
    if (port->next + 4 * length < now) port->next = now;
    if (port->next > now) host_sleep(port->next - now);
    port->next += length;
    return (i32)port->samples;
}
i32 IMPORT(sceAudioOutOutput)(i32 id, const void *samples) {
    Output out = {id, 0, samples};
    return IMPORT(sceAudioOutOutputs)(&out, 1);
}
