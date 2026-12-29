#include "ready.h"

#include "atrac9/libatrac9.h"
#include "atrac9_fast/atrac9_fast.h"
#include "minimp3/minimp3.h"

#include <stdlib.h>
#include <string.h>

enum { INSTANCES = 4096, CODECS = 2, PARTS = 16, BATCHES = 16, CHUNK = 8, BUFFER_CHUNK = 16 };
enum { CODEC_MP3, CODEC_AT9 };
enum { FRAME = 1152, CHANNELS = 8, READ_PAST = 16 };
enum { SAMPLE_S16, SAMPLE_S32, SAMPLE_FLOAT };
enum { PAST_FRESH, PAST_KNOWN, PAST_LOST };
enum {
    CHUNK_JOB = 0, CHUNK_INPUT = 1, CHUNK_CONTROL_IN = 2, CHUNK_CONTROL_FLAGS = 3, CHUNK_RUN_FLAGS = 4, CHUNK_RETURN = 6, CHUNK_INLINE = 7,
    CHUNK_OUTPUT = 17, CHUNK_CONTROL_OUT = 18,
};
enum { NOT_INITIALIZED = 1, BAD_PARAMETER = 4, PARTIAL_INPUT = 8, NO_ROOM = 16 };
enum { CODEC_FAILED = 0xC0000000 };
enum { ERROR_INSTANCE = 0x80930003, ERROR_PARAMETER = 0x80930005, ERROR_FULL = 0x80930007, ERROR_BUSY = 0x8093000F };

#define RUN_CODEC_INFO (1ull << 11)
#define RUN_MANY_FRAMES (1ull << 12)
#define CONTROL_RESET (1ull << 13)
#define CONTROL_INITIALIZE (1ull << 14)
#define CONTROL_RESAMPLE (1ull << 15)
#define SIDE_GAPLESS (1ull << 45)
#define SIDE_FORMAT (1ull << 46)
#define SIDE_STREAM (1ull << 47)
#define CONTROL_MASK 0x60000000E7FFull
#define RUN_MASK 0xE00000001FFFull

typedef struct {
    u32 word, size;
    u8 *data;
} Part;

typedef struct {
    u32 total;
    u16 skip, skipped;
} Gapless;

typedef struct {
    u64 frame_size;
    u32 channels, samples, bitrate, rate, delay, frames, total, kind;
} Mp3Frame;

typedef struct {
    bool used, ready;
    u32 codec, format, channels, rate, frame_samples, frames_in_block, block_size, block_left, frame, bitrate, header;
    bool loops, reads_riff;
    Gapless wanted, gapless;
    u64 decoded;
    void *atrac;
    Heard *heard, *hearing;
    Ready *ahead;
    u8 *before;
    u32 past;
    bool behind, whole;
    mp3dec_t *mp3;
    u8 config[4];
} Decoder;

typedef struct {
    u64 flags;
    Part inputs[PARTS], outputs[PARTS], control_in, control_out;
    u32 input_count, output_count;
} Job;

typedef struct {
    void *(*open)(void);
    void (*close)(void *);
    int (*start)(void *, u8 *);
    int (*about)(void *, Atrac9CodecInfo *);
    int (*decode)(void *, const u8 *, i16 *, int *);
    int (*noise)(void *);
} At9;

typedef struct {
    Part *parts;
    u32 count, at, offset;
} Output;

typedef struct {
    u8 *data;
    u32 size, room;
} Batch;

static Decoder decoders[INSTANCES];
static Batch batches[BATCHES];
static u32 guard, line, issued, finished;

static u32 big(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 field(u32 word, u32 at, u32 count) { return word >> at & ((1u << count) - 1); }
static u32 sample_size(const Decoder *d) { return d->format == SAMPLE_S16 ? 2 : 4; }

static void mp3_tags(const u8 *data, u32 size, u32 header, Mp3Frame *out) {
    const u8 *end = data + (size < out->frame_size ? size : out->frame_size);
    bool first = field(header, 19, 2) == 3, mono = out->channels == 1;
    u32 bit = 32 + (field(header, 16, 1) ? 0 : 16) + (first ? (mono ? 18 : 20) : (mono ? 9 : 10)), body = 0;
    for (u32 k = 0; k < (first ? 2u : 1u) * out->channels; ++k) {
        for (u32 n = 0, value = 0; n < 12; ++n, ++bit) {
            const u8 *p = data + bit / 8;
            value = value << 1 | (p < end ? *p >> (7 - bit % 8) & 1 : 0);
            if (n == 11) body += value;
        }
        bit += first ? 47 : 51;
    }
    const u8 *p = data + (bit + body + 7) / 8;
    if (p + 8 <= end && (!memcmp(p, "Xing", 4) || !memcmp(p, "Info", 4))) {
        u32 flags = p[7];
        const u8 *at = p + 8;
        if (flags & 1) out->frames = big(at), at += 4;
        at += (flags & 2 ? 4 : 0) + (flags & 4 ? 100 : 0) + (flags & 8 ? 4 : 0);
        if (at + 24 <= end && !memcmp(at, "LAME", 4)) {
            u32 delay = (u32)at[21] << 4 | at[22] >> 4, padding = (u32)(at[22] & 15) << 8 | at[23];
            if (out->frames) out->total = out->frames * out->samples - delay - padding;
            out->delay = out->samples + delay + 529;
            out->kind = 1;
        }
        return;
    }
    while (p + 9 < end && *p != 0xB4) ++p;
    if (p + 9 >= end) return;
    u8 check = 0xFF;
    for (u32 k = 0; k < 72; ++k) check = (u8)((check >> 7 & 1) != (p[k / 8] >> (7 - k % 8) & 1) ? check * 2 : check * 2 ^ 0x45);
    if (p[9] != check) return;
    out->delay = (u32)p[1] << 8 | p[2];
    out->total = big(p + 3);
    out->kind = 3;
}

static bool mp3_header(const u8 *data, u32 size, bool tags, Mp3Frame *out) {
    static const u16 rates[4][4] = {{11025, 12000, 8000}, {0}, {22050, 24000, 16000}, {44100, 48000, 32000}};
    static const u16 bitrates[2][16] = {{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}, {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}};
    u32 header = size < 4 ? 0 : big(data), version = field(header, 19, 2);
    bool first = version == 3;
    *out = (Mp3Frame){.rate = rates[version][field(header, 10, 2)], .bitrate = bitrates[first][field(header, 12, 4)] * 1000u};
    if (field(header, 21, 11) != 0x7FF || field(header, 17, 2) != 1 || !out->rate || !out->bitrate) return false;
    out->channels = field(header, 6, 2) == 3 ? 1 : 2;
    out->samples = first ? 1152 : 576;
    out->frame_size = (first ? 144 : 72) * out->bitrate / out->rate + field(header, 9, 1);
    if (tags) mp3_tags(data, size, header, out);
    return true;
}

static void gapless_restart(Decoder *d) { d->gapless = (Gapless){d->wanted.total, d->wanted.skip, 0}; }
static bool gapless_over(const Decoder *d) { return d->wanted.total && !d->gapless.total; }

static const At9 *at9(void) {
    static const At9 plain = {Atrac9GetHandle, Atrac9ReleaseHandle, Atrac9InitDecoder, Atrac9GetCodecInfo, Atrac9Decode, Atrac9AddsNoise};
    static const At9 fast = {Atrac9FastGetHandle, Atrac9FastReleaseHandle, Atrac9FastInitDecoder, Atrac9FastGetCodecInfo, Atrac9FastDecode, Atrac9FastAddsNoise};
    static const At9 *chosen;
    if (!chosen) chosen = option(SET_FAST_SOUND) ? &fast : &plain;
    return chosen;
}

static void heard_forget(Decoder *d) {
    if (d->heard) heard_leave(d->heard);
    if (d->hearing) heard_drop(d->hearing);
    d->heard = d->hearing = NULL;
}

static bool at9_start(Decoder *d, const u8 *config) {
    Atrac9CodecInfo about;
    heard_forget(d);
    ready_leave(&d->ahead);
    memcpy(d->config, config, sizeof d->config);
    at9()->close(d->atrac);
    d->atrac = at9()->open();
    if (at9()->start(d->atrac, d->config) || at9()->about(d->atrac, &about)) return d->ready = false;
    d->rate = (u32)about.samplingRate;
    d->channels = (u32)about.channels;
    d->frame_samples = (u32)about.frameSamples;
    d->frames_in_block = (u32)about.framesInSuperframe;
    d->block_size = d->block_left = (u32)about.superframeSize;
    d->bitrate = (u32)((u64)d->rate * d->block_size * 8 / (d->frames_in_block * d->frame_samples));
    d->frame = 0;
    d->before = realloc(d->before, d->block_size + READ_PAST);
    d->past = PAST_FRESH;
    d->behind = false;
    return d->ready = true;
}

static void riff_read(Decoder *d, const u8 **input, u64 *left) {
    const u8 *p = *input + 12, *end = *input + *left;
    while (p + 8 <= end) {
        u32 size = *(const u32 *)(p + 4);
        const u8 *body = p + 8;
        p = body;
        if (!memcmp(body - 8, "data", 4)) break;
        if (!memcmp(body - 8, "fmt ", 4) && size >= 52 && body + 52 <= end) at9_start(d, body + 44);
        if (!memcmp(body - 8, "fact", 4) && size >= 12 && body + 12 <= end) {
            d->wanted = (Gapless){.total = *(const u32 *)body, .skip = (u16) * (const u32 *)(body + 4)};
            gapless_restart(d);
        }
        p += size;
    }
    *left = p < end ? (u64)(end - p) : 0;
    *input = p;
}

static u64 room(const Output *out) {
    u64 size = 0;
    for (u32 k = out->at; k < out->count; ++k) size += out->parts[k].size - (k == out->at ? out->offset : 0);
    return size;
}
static void write_samples(Output *out, const void *samples, u64 size) {
    for (const u8 *from = samples; size;) {
        Part *part = &out->parts[out->at];
        u32 piece = part->size - out->offset < size ? part->size - out->offset : (u32)size;
        memcpy(part->data + out->offset, from, piece);
        from += piece;
        size -= piece;
        out->offset += piece;
        if (out->offset == part->size) ++out->at, out->offset = 0;
    }
}

static u32 frame_output(const Decoder *d) {
    u32 skip = d->gapless.skip < d->frame_samples ? d->gapless.skip : d->frame_samples, samples = d->frame_samples - skip;
    return d->wanted.total && d->gapless.total < samples ? d->gapless.total : samples;
}

static void decode_unheard(Decoder *d, const u8 *input, u32 frames) {
    static i16 unheard[FRAME * CHANNELS];
    for (u32 k = 0; k < frames; ++k) {
        int bytes;
        if (at9()->decode(d->atrac, input, unheard, &bytes)) stop("a sound heard before is not decoded again");
        input += bytes;
    }
}

static void block_part(Decoder *d) {
    if (d->heard) {
        if (!d->heard->fresh) decode_unheard(d, d->heard->data, d->frames_in_block);
        decode_unheard(d, d->heard->data + d->heard->size, d->frame);
    }
    heard_forget(d);
    d->whole = d->behind = false;
}

static void block_begin(Decoder *d, const u8 *input) {
    u32 config, sound = d->frames_in_block * d->frame_samples * d->channels * 2;
    memcpy(&config, d->config, sizeof config);
    HeardKey key = {d->past == PAST_KNOWN ? d->before : NULL, input, d->block_size, config};
    heard_forget(d);
    d->whole = true;
    if (d->past == PAST_LOST) ready_leave(&d->ahead);
    else if (!(d->heard = ready_find(&d->ahead, &key)) && !d->ahead) d->heard = heard_find(&key);
    if (!d->heard) {
        if (d->behind) decode_unheard(d, d->before, d->frames_in_block);
        if (d->past != PAST_LOST && !d->ahead) d->hearing = heard_new(&key, sound);
    }
    d->behind = d->heard;
    memcpy(d->before, input, d->block_size);
}

static void block_end(Decoder *d) {
    if (d->hearing && d->whole) heard_keep(d->hearing), d->hearing = NULL;
    d->past = d->whole ? PAST_KNOWN : PAST_LOST;
}

static const i16 *at9_frame(Decoder *d, const u8 *input, i16 *samples, int *bytes) {
    if (!d->frame) block_begin(d, input);
    else if (d->whole && memcmp(input, d->before + d->block_size - d->block_left, d->block_left)) block_part(d);
    u32 count = d->frame_samples * d->channels;
    if (d->heard) return *bytes = (int)d->heard->used[d->frame], heard_sound(d->heard) + d->frame * count;
    i16 *to = d->hearing ? heard_sound(d->hearing) + d->frame * count : samples;
    if (at9()->decode(d->atrac, input, to, bytes)) {
        heard_forget(d);
        d->whole = false;
        d->past = PAST_LOST;
        return NULL;
    }
    if (at9()->noise(d->atrac)) d->whole = false;
    if (d->hearing) d->hearing->used[d->frame] = (u32)*bytes;
    return to;
}

static const void *in_format(const Decoder *d, const i16 *from, u32 count, u32 *space) {
    if (d->format == SAMPLE_S16) return from;
    if (d->format == SAMPLE_S32) {
        for (u32 k = 0; k < count; ++k) space[k] = (u32)from[k] << 16;
    } else {
        for (u32 k = 0; k < count; ++k) ((float *)space)[k] = (float)from[k] / 32768.0f;
    }
    return space;
}

static u32 frame_run(Decoder *d, const u8 **input, u64 *left, Output *out) {
    static i16 samples_in[FRAME * CHANNELS];
    static u32 samples_out[FRAME * CHANNELS];
    int bytes = 0;
    const i16 *samples_at = samples_in;
    if (d->codec == CODEC_MP3) {
        mp3dec_frame_info_t about;
        if (!mp3dec_decode_frame(d->mp3, *input, (int)d->block_size, samples_in, &about)) memset(samples_in, 0, sizeof samples_in);
        bytes = (int)d->block_size;
    } else {
        samples_at = at9_frame(d, *input, samples_in, &bytes);
        if (!samples_at) return CODEC_FAILED;
    }
    u32 skip = d->gapless.skip < d->frame_samples ? d->gapless.skip : d->frame_samples, samples = frame_output(d), stride = d->channels * sample_size(d);
    if (samples > room(out) / stride) samples = (u32)(room(out) / stride);
    write_samples(out, in_format(d, samples_at + skip * d->channels, samples * d->channels, samples_out), (u64)samples * stride);
    d->gapless.skip -= (u16)skip;
    d->gapless.skipped += (u16)(d->frame_samples - samples);
    if (d->wanted.total) d->gapless.total -= samples;
    d->decoded += samples;
    u32 used = (u32)bytes;
    if (++d->frame == d->frames_in_block || gapless_over(d)) {
        used = d->block_left;
        if (d->codec == CODEC_AT9) d->frame == d->frames_in_block ? block_end(d) : (void)at9_start(d, d->config);
        d->frame = 0;
        d->block_left = d->block_size;
    } else {
        d->block_left -= used;
    }
    *input += used;
    *left -= used < *left ? used : *left;
    return 0;
}

static u32 mp3_next(Decoder *d, const u8 *input, u64 left) {
    Mp3Frame frame;
    if (left < 4) return PARTIAL_INPUT;
    if (!mp3_header(input, (u32)left, true, &frame)) return CODEC_FAILED;
    d->channels = frame.channels;
    d->rate = frame.rate;
    d->frame_samples = frame.samples;
    d->frames_in_block = 1;
    d->block_size = d->block_left = (u32)frame.frame_size;
    d->bitrate = frame.bitrate;
    d->header = big(input);
    if (frame.total || frame.delay) {
        d->wanted = (Gapless){.total = frame.total, .skip = (u16)frame.delay};
        gapless_restart(d);
    }
    return 0;
}

static u32 control(Decoder *d, u64 flags, const u8 *in, const u8 *end) {
    u32 result = 0;
    if (flags & CONTROL_RESET) {
        d->decoded = 0;
        if (d->ready) at9_start(d, d->config);
        if (d->mp3) mp3dec_init(d->mp3);
        gapless_restart(d);
    }
    if (flags & SIDE_FORMAT && in + 24 <= end) in += 24;
    if (flags & SIDE_GAPLESS && in + 8 <= end) {
        Gapless wanted = *(const Gapless *)in;
        in += 8;
        u32 done = d->wanted.total - d->gapless.total, skipped = (u32)d->wanted.skip - d->gapless.skip;
        if (wanted.total || !wanted.skip) {
            if (wanted.total >= done) d->gapless.total = wanted.total - done, d->wanted.total = wanted.total;
            else result |= BAD_PARAMETER;
        }
        if (wanted.skip || !wanted.total) {
            if (wanted.skip >= skipped) d->gapless.skip = (u16)(wanted.skip - skipped), d->wanted.skip = wanted.skip;
            else result |= BAD_PARAMETER;
        }
    }
    if (flags & CONTROL_RESAMPLE && in + 8 <= end) in += 8;
    if (flags & CONTROL_INITIALIZE && in + 8 <= end && d->codec == CODEC_AT9 && !at9_start(d, in)) result |= BAD_PARAMETER;
    return result;
}

static void answer(const Decoder *d, u64 flags, u8 *side, u8 *end, u32 used, u32 written, u32 frames) {
    if (flags & SIDE_STREAM && side + 16 <= end) {
        *(u32 *)side = used;
        *(u32 *)(side + 4) = written;
        *(u64 *)(side + 8) = d->decoded;
        side += 16;
    }
    if (flags & SIDE_FORMAT && side + 24 <= end) {
        static const u16 masks[9] = {[1] = 4, [2] = 3, [4] = 0x33, [6] = 0x60F, [8] = 0x63F};
        memcpy(side, (u32[6]){d->channels, masks[d->channels], d->rate, d->format, d->bitrate, 0}, 24);
        side += 24;
    }
    if (flags & SIDE_GAPLESS && side + 8 <= end) *(Gapless *)side = d->gapless, side += 8;
    if (flags & RUN_MANY_FRAMES && side + 8 <= end) *(u64 *)side = frames, side += 8;
    if (flags & RUN_CODEC_INFO && side + 16 <= end) {
        u32 h = d->header;
        if (d->codec == CODEC_AT9) memcpy(side, (u32[4]){d->block_size, d->frames_in_block, d->block_left, d->frame_samples}, 16);
        else memcpy(side, (u8[16]){(u8)h, (u8)(h >> 8), (u8)(h >> 16), (u8)(h >> 24), !field(h, 16, 1), (u8)field(h, 6, 2), (u8)field(h, 4, 2), (u8)field(h, 3, 1), (u8)field(h, 2, 1), (u8)field(h, 0, 2)}, 16);
    }
}

static void job_run(u32 id, Job *job) {
    Decoder *d = &decoders[id & 0x3FFF];
    u8 *side = job->control_out.data, *end = side + job->control_out.size;
    u32 *result = NULL;
    if (job->control_out.size >= 8) {
        result = (u32 *)side;
        result[0] = result[1] = 0;
        side += 8;
    }
    if ((id & 0x3FFF) >= INSTANCES || !d->used) {
        if (result) result[0] = 0x80000000u | BAD_PARAMETER;
        return;
    }
    u32 problem = control(d, job->flags, job->control_in.data, job->control_in.data + job->control_in.size), frames = 0;
    u64 left = 0;
    for (u32 k = 0; k < job->input_count; ++k) left += job->inputs[k].size;
    u8 *joined = NULL;
    const u8 *input = job->inputs[0].data;
    if (job->input_count > 1) {
        u8 *at = joined = malloc(left + READ_PAST);
        for (u32 k = 0; k < job->input_count; at += job->inputs[k++].size) memcpy(at, job->inputs[k].data, job->inputs[k].size);
        input = joined;
    }
    Output out = {job->outputs, job->output_count, 0, 0};
    u64 had = left, space = room(&out);
    while (left) {
        if (d->loops && gapless_over(d)) gapless_restart(d), d->decoded = 0;
        if (d->reads_riff && left >= 12 && !memcmp(input, "RIFF", 4)) riff_read(d, &input, &left), d->decoded = 0;
        if (d->codec == CODEC_MP3) problem |= mp3_next(d, input, left);
        else if (!d->ready) problem |= NOT_INITIALIZED;
        if (problem) break;
        if (!gapless_over(d) && room(&out) < (u64)frame_output(d) * d->channels * sample_size(d)) problem |= NO_ROOM;
        if (left < d->block_left) problem |= PARTIAL_INPUT;
        if (problem) break;
        if ((problem |= frame_run(d, &input, &left, &out))) break;
        ++frames;
        if (!(job->flags & RUN_MANY_FRAMES)) break;
    }
    free(joined);
    if (result) result[0] = problem;
    answer(d, job->flags, side, end, (u32)(had - left), (u32)(space - room(&out)), frames);
}

static bool job_read(const u8 *at, u32 size, Job *job) {
    bool complete = false;
    for (const u8 *end = at + size; at < end;) {
        const Part *part = (const Part *)at;
        switch (part->word & 63) {
        case CHUNK_CONTROL_FLAGS:
        case CHUNK_RUN_FLAGS:
            job->flags = (u64)(part->word >> 6 & 0xFFFFF) << 32 | part->size;
            complete = true;
            at += CHUNK;
            continue;
        case CHUNK_INPUT:
            if (job->input_count == PARTS) return false;
            job->inputs[job->input_count++] = *part;
            break;
        case CHUNK_OUTPUT:
            if (job->output_count == PARTS) return false;
            job->outputs[job->output_count++] = *part;
            break;
        case CHUNK_CONTROL_IN: job->control_in = *part; break;
        case CHUNK_CONTROL_OUT: job->control_out = *part; break;
        case CHUNK_RETURN: break;
        default: return false;
        }
        at += BUFFER_CHUNK;
    }
    return complete;
}

static void decode(void *unused) {
    for (;;) {
        u32 id = finished + 1;
        if ((i32)(__atomic_load_n(&issued, __ATOMIC_ACQUIRE) - id) < 0) {
            host_wait(&issued, finished, HOST_FOREVER);
            continue;
        }
        Batch batch = batches[id % BATCHES];
        lock_take(&guard);
        for (u8 *at = batch.data, *end = at + batch.size; at < end;) {
            u32 word = ((u32 *)at)[0], length = ((u32 *)at)[1];
            u8 *body = at + CHUNK;
            at = body + length;
            if ((word & 63) == CHUNK_INLINE) continue;
            Job job = {0};
            if ((word & 63) != CHUNK_JOB || at > end || !job_read(body, length, &job)) stop("sound batch %u is malformed: chunk %08x of %u bytes at %td of %u", id, word, length, body - CHUNK - batch.data, batch.size);
            job_run(word >> 6 & 0xFFFFF, &job);
        }
        lock_give(&guard);
        __atomic_store_n(&finished, id, __ATOMIC_RELEASE);
        host_wake(&finished, true);
    }
}

static u8 *put(u8 *at, u32 kind, u64 data, u64 size) { return *(Part *)at = (Part){kind, (u32)size, (u8 *)data}, at + BUFFER_CHUNK; }
static u8 *put_flags(u8 *at, u32 kind, u64 flags) {
    ((u32 *)at)[0] = kind | (u32)(flags >> 32 & 0xFFFFF) << 6;
    ((u32 *)at)[1] = (u32)flags;
    return at + CHUNK;
}
static u8 *job_finish(u8 *start, u8 *end, u32 id) {
    ((u32 *)start)[0] = CHUNK_JOB | (id & 0xFFFFF) << 6;
    ((u32 *)start)[1] = (u32)(end - start) - CHUNK;
    return end;
}

u8 *IMPORT(sceAjmBatchJobControlBufferRa)(u8 *buffer, u32 id, u64 flags, u64 in, u64 in_size, u64 out, u64 rsp) {
    const u64 *rest = (const u64 *)(rsp + 8);
    u8 *at = buffer + CHUNK;
    at = put(at, CHUNK_RETURN, rest[1], 0);
    at = put(at, CHUNK_CONTROL_IN, in, in_size);
    at = put_flags(at, CHUNK_CONTROL_FLAGS, flags & CONTROL_MASK);
    at = put(at, CHUNK_CONTROL_OUT, out, rest[0]);
    return job_finish(buffer, at, id);
}
u8 *IMPORT(sceAjmBatchJobRunSplitBufferRa)(u8 *buffer, u32 id, u64 flags, const u64 *inputs, u64 input_count, const u64 *outputs, u64 rsp) {
    const u64 *rest = (const u64 *)(rsp + 8);
    u8 *at = buffer + CHUNK;
    at = put(at, CHUNK_RETURN, rest[3], 0);
    for (u64 k = 0; k < input_count; ++k) at = put(at, CHUNK_INPUT, inputs[2 * k], inputs[2 * k + 1]);
    at = put_flags(at, CHUNK_RUN_FLAGS, flags & RUN_MASK);
    for (u64 k = 0; k < rest[0]; ++k) at = put(at, CHUNK_OUTPUT, outputs[2 * k], outputs[2 * k + 1]);
    at = put(at, CHUNK_CONTROL_OUT, rest[1], rest[2]);
    return job_finish(buffer, at, id);
}
u8 *IMPORT(sceAjmBatchJobRunBufferRa)(u8 *buffer, u32 id, u64 flags, u64 in_data, u64 in_size, u64 out_data, u64 rsp) {
    const u64 *rest = (const u64 *)(rsp + 8);
    u8 *at = buffer + CHUNK;
    at = put(at, CHUNK_RETURN, rest[3], 0);
    at = put(at, CHUNK_INPUT, in_data, in_size);
    at = put_flags(at, CHUNK_RUN_FLAGS, flags & RUN_MASK);
    at = put(at, CHUNK_OUTPUT, out_data, rest[0]);
    at = put(at, CHUNK_CONTROL_OUT, rest[1], rest[2]);
    return job_finish(buffer, at, id);
}
i32 IMPORT(sceAjmBatchCancel)(u32 context, u32 id) { (void)context; (void)id; return 0; }
i32 IMPORT(sceAjmBatchErrorDump)(u32 context, u32 id, void *out) { (void)context; (void)id; (void)out; return 0; }

i32 IMPORT(sceAjmInitialize)(i64 reserved, u32 *out) { return *out = 1, 0; }
i32 IMPORT(sceAjmFinalize)(u32 context) { return 0; }
i32 IMPORT(sceAjmModuleRegister)(u32 context, u32 codec, i64 reserved) { return codec < CODECS ? 0 : (i32)ERROR_PARAMETER; }
i32 IMPORT(sceAjmModuleUnregister)(u32 context, u32 codec) { return 0; }
i32 IMPORT(sceAjmInstanceCreate)(u32 context, u32 codec, u64 flags, u32 *out) {
    if (codec >= CODECS) return (i32)ERROR_PARAMETER;
    lock_take(&guard);
    u32 id = 1;
    while (id < INSTANCES && decoders[id].used) ++id;
    if (id < INSTANCES) {
        decoders[id] = (Decoder){.used = true, .codec = codec, .format = (u32)(flags >> 7 & 7), .loops = flags >> 10 & 1, .reads_riff = codec == CODEC_AT9 && flags >> 32 & 1};
        if (codec == CODEC_MP3) mp3dec_init(decoders[id].mp3 = malloc(sizeof(mp3dec_t)));
        *out = id | codec << 14;
    }
    lock_give(&guard);
    return id < INSTANCES ? 0 : (i32)ERROR_FULL;
}
i32 IMPORT(sceAjmInstanceDestroy)(u32 context, u32 id) {
    lock_take(&guard);
    Decoder *d = &decoders[(id & 0x3FFF) % INSTANCES];
    i32 answer = d->used ? 0 : (i32)ERROR_INSTANCE;
    if (d->used) heard_forget(d), ready_leave(&d->ahead), at9()->close(d->atrac), free(d->before), free(d->mp3);
    d->used = false;
    lock_give(&guard);
    return answer;
}
i32 IMPORT(sceAjmBatchStartBuffer)(u32 context, u8 *buffer, u32 size, i32 priority, u32 *error, u32 *out) {
    static u32 started;
    lock_take(&line);
    if (!started++ && !host_thread_start(decode, NULL, 256 << 10, "sound decoder", HOST_PRIORITY_GPU, HOST_ANY_CORE)) stop("cannot start the sound decoder");
    u32 id = issued + 1;
    if (id - __atomic_load_n(&finished, __ATOMIC_ACQUIRE) > BATCHES) {
        lock_give(&line);
        return (i32)ERROR_FULL;
    }
    Batch *batch = &batches[id % BATCHES];
    if (batch->room < size) {
        free(batch->data);
        batch->data = malloc(size);
        batch->room = size;
    }
    memcpy(batch->data, buffer, size);
    batch->size = size;
    *out = id;
    __atomic_store_n(&issued, id, __ATOMIC_RELEASE);
    lock_give(&line);
    host_wake(&issued, false);
    return 0;
}
i32 IMPORT(sceAjmBatchWait)(u32 context, u32 id, u32 milliseconds, void *error) {
    u64 end = milliseconds == ~0u ? HOST_FOREVER : host_now() + milliseconds * 1000000ull;
    for (;;) {
        u32 seen = __atomic_load_n(&finished, __ATOMIC_ACQUIRE);
        if ((i32)(seen - id) >= 0) return 0;
        u64 now = host_now();
        if (now >= end) return (i32)ERROR_BUSY;
        host_wait(&finished, seen, end == HOST_FOREVER ? HOST_FOREVER : end - now);
    }
}
i32 IMPORT(sceAjmDecMp3ParseFrame)(const u8 *data, u32 size, i32 tags, Mp3Frame *out) { return mp3_header(data, size, tags, out) ? 0 : (i32)ERROR_PARAMETER; }
