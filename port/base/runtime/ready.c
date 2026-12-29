#include "ready.h"

#include "ready_sound.h"

#include <arm_neon.h>
#include <stdio.h>
#include <stdlib.h>

enum { PLACES = 16, HALVES = 2, STACK = 64 << 10, SOUNDS_MOST = 1 << 16, CHUNKS_MOST = 1 << 20, ANCHORS_MOST = 1 << 20, PACKED_MOST = 2048, SHELF_BITS = 12, SHELVES = 1 << SHELF_BITS };

typedef struct {
    u8 *data;
    u64 wanted, have;
} Half;

struct Ready {
    const ReadySound *sound;
    u32 piece;
    bool started, joined;
    Half halves[HALVES];
    Heard *heard;
};

static Ready places[PLACES];
static ReadySound *sounds;
static u64 *chunks;
static ReadyAnchor *anchors;
static u32 shelves[SHELVES + 1];
static ReadyHead head;
static u32 bell;
static bool broken;
static u64 taken, late, starting, damaged, bytes_read;

static void *part_read(u64 size, u64 *at, u64 *sum) {
    void *part = malloc(size);
    if (host_aside_read(part, size, (i64)*at) != (i64)size) return NULL;
    *at += size;
    *sum = ready_mix(*sum, part, (u32)size);
    return part;
}

static bool list_read(u64 size) {
    u64 at = head.list, sum = 0, sounds_size = head.sounds * sizeof *sounds, chunks_size = head.chunks * sizeof *chunks, anchors_size = head.anchors * sizeof *anchors;
    if (head.sounds > SOUNDS_MOST || head.chunks > CHUNKS_MOST || head.anchors > ANCHORS_MOST || at + sounds_size + chunks_size + anchors_size != size) return false;
    return (sounds = part_read(sounds_size, &at, &sum)) && (chunks = part_read(chunks_size, &at, &sum)) && (anchors = part_read(anchors_size, &at, &sum)) && sum == head.sum;
}

static bool list_fits(void) {
    for (u32 k = 0; k < head.sounds; ++k) {
        const ReadySound *sound = &sounds[k];
        bool known = sound->channels == 1 || sound->channels == 2 || sound->channels == 4;
        if (!known || sound->size > PACKED_MOST || sound->chunk + (sound->pieces + READY_PIECES - 1) / READY_PIECES >= head.chunks) return false;
    }
    for (u32 k = 1; k < head.chunks; ++k)
        if (chunks[k] <= chunks[k - 1] || chunks[k] - chunks[k - 1] > READY_CHUNK_MOST || chunks[k] > head.list) return false;
    for (u32 k = 0; k < head.anchors; ++k)
        if (anchors[k].sound >= head.sounds || anchors[k].piece >= sounds[anchors[k].sound].pieces) return false;
    return true;
}

static const char *file_problem(const char *path) {
    i64 size = host_aside_open(path);
    if (size < 0) return "there is no such file";
    if (host_aside_read(&head, sizeof head, 0) != sizeof head || memcmp(head.mark, READY_MARK, sizeof head.mark)) return "it is another file";
    if (head.version != READY_VERSION) return "it was made for another version of the port";
    return list_read((u64)size) && list_fits() ? NULL : "it is damaged or cut";
}

static void chunk_read(Half *half, u64 name) {
    u64 at = chunks[name - 1];
    i64 size = (i64)(chunks[name] - at);
    __atomic_store_n(&half->have, 0, __ATOMIC_SEQ_CST);
    if (host_aside_read(half->data, (u64)size, (i64)at) != size) {
        if (!__atomic_exchange_n(&broken, true, __ATOMIC_ACQ_REL)) say("ready sounds: the card did not give them, every sound is decoded as before");
        return;
    }
    __atomic_fetch_add(&bytes_read, (u64)size, __ATOMIC_RELAXED);
    __atomic_store_n(&half->have, name, __ATOMIC_RELEASE);
}

static bool chunks_look(void) {
    bool any = false;
    for (u32 k = 0; k < PLACES * HALVES && !__atomic_load_n(&broken, __ATOMIC_ACQUIRE); ++k) {
        Half *half = &places[k / HALVES].halves[k % HALVES];
        u64 name = __atomic_load_n(&half->wanted, __ATOMIC_ACQUIRE);
        if (!name || name == __atomic_load_n(&half->have, __ATOMIC_ACQUIRE)) continue;
        chunk_read(half, name);
        any = true;
    }
    return any;
}

static void read_ahead(void *unused) {
    host_aside_last();
    for (;;) {
        u32 seen = __atomic_load_n(&bell, __ATOMIC_ACQUIRE);
        if (!chunks_look()) host_wait(&bell, seen, HOST_FOREVER);
    }
}

static void shelves_fill(void) {
    for (u32 k = 0; k < head.anchors; ++k) ++shelves[(anchors[k].print >> (64 - SHELF_BITS)) + 1];
    for (u32 k = 0; k < SHELVES; ++k) shelves[k + 1] += shelves[k];
}

static void places_make(void) {
    u64 heard_size = sizeof(Heard) + 2 * PACKED_MOST + READY_SAMPLES * 4 * sizeof(i16);
    for (u32 k = 0; k < PLACES; ++k) {
        for (u32 half = 0; half < HALVES; ++half) places[k].halves[half].data = malloc(READY_CHUNK_MOST);
        places[k].heard = aligned_alloc(16, (heard_size + 15) & ~15ull);
    }
}

static bool opened(void) {
    static bool tried, there;
    if (tried) return there;
    tried = true;
    if (!option(SET_READY_SOUNDS)) return false;
    char path[1024];
    snprintf(path, sizeof path, "%s/" READY_NAME, host_data_folder());
    const char *problem = file_problem(path);
    if (problem) {
        say("ready sounds: %s is not used, every sound is decoded as before: %s", path, problem);
        return false;
    }
    shelves_fill();
    places_make();
    there = host_thread_start(read_ahead, NULL, STACK, "ready sounds", HOST_PRIORITY_WORKER, HOST_ANY_CORE);
    say("ready sounds: %u in the background come from the card, %llu MB", head.sounds, head.list >> 20);
    return there;
}

static const ReadyAnchor *anchor_of(u64 print) {
    u32 shelf = (u32)(print >> (64 - SHELF_BITS));
    for (u32 k = shelves[shelf]; k < shelves[shelf + 1]; ++k)
        if (anchors[k].print == print) return &anchors[k];
    return NULL;
}

static u64 chunk_name(const Ready *place, u32 chunk) { return (u64)place->sound->chunk + chunk + 1; }

static void chunk_want(Ready *place, u32 chunk) {
    if (chunk * READY_PIECES >= place->sound->pieces) return;
    Half *half = &place->halves[chunk % HALVES];
    u64 name = chunk_name(place, chunk);
    if (__atomic_load_n(&half->wanted, __ATOMIC_RELAXED) == name) return;
    __atomic_store_n(&half->wanted, name, __ATOMIC_RELEASE);
    __atomic_fetch_add(&bell, 1, __ATOMIC_RELEASE);
    host_wake(&bell, false);
}

static bool place_take(Ready **own, const ReadyAnchor *anchor) {
    for (u32 k = 0; k < PLACES && !*own; ++k)
        if (!places[k].sound) *own = &places[k];
    if (!*own) return false;
    (*own)->sound = &sounds[anchor->sound];
    (*own)->piece = anchor->piece;
    (*own)->started = (*own)->joined = false;
    return true;
}

void ready_leave(Ready **own) {
    Ready *place = *own;
    if (!place) return;
    for (u32 k = 0; k < HALVES; ++k) __atomic_store_n(&place->halves[k].wanted, 0, __ATOMIC_RELEASE);
    place->sound = NULL;
    *own = NULL;
}

static const ReadyPiece *piece_of(const Ready *place, u32 *size) {
    u32 chunk = place->piece / READY_PIECES, k = place->piece % READY_PIECES;
    const Half *half = &place->halves[chunk % HALVES];
    if (__atomic_load_n(&half->have, __ATOMIC_ACQUIRE) != chunk_name(place, chunk)) return NULL;
    const u32 *at = ((const ReadyChunk *)half->data)->at;
    *size = at[k + 1] - at[k];
    bool fits = at[k] >= sizeof(ReadyChunk) && at[k + 1] <= READY_CHUNK_MOST && *size >= sizeof(ReadyPiece) && *size <= READY_PIECE_MOST;
    if (!fits) *size = 0;
    return (const ReadyPiece *)(half->data + (fits ? at[k] : 0));
}

static bool follow(Ready **own, u64 print, u32 size, u32 config) {
    Ready *place = *own;
    if (place && ++place->piece < place->sound->pieces && size == place->sound->size) {
        u32 packed;
        const ReadyPiece *piece = piece_of(place, &packed);
        if (!piece || !packed || piece->print == print >> 32) return place->joined = true;
    }
    const ReadyAnchor *anchor = anchor_of(print);
    if (anchor && sounds[anchor->sound].size == size && sounds[anchor->sound].config == config && place_take(own, anchor)) return true;
    ready_leave(own);
    return false;
}

typedef struct {
    int16x8_t first, second, one, two;
} Lanes;

static inline int16x8_t lanes_guess(const Lanes *lanes) {
    int32x4_t low = vmlal_s16(vmull_s16(vget_low_s16(lanes->second), vget_low_s16(lanes->two)), vget_low_s16(lanes->first), vget_low_s16(lanes->one));
    int32x4_t high = vmlal_high_s16(vmull_high_s16(lanes->second, lanes->two), lanes->first, lanes->one);
    return vqrshrn_high_n_s32(vqrshrn_n_s32(low, READY_BITS), high, READY_BITS);
}

static inline int16x8_t lanes_rest(const u8 *at, u32 bit, u32 width) {
    const u8 *word = at + bit / 16 * sizeof(int16x8_t);
    int16x8_t spare = vdupq_n_s16((i16)(READY_WIDEST - width));
    uint16x8_t low = vshlq_u16(vreinterpretq_u16_u8(vld1q_u8(word)), vdupq_n_s16(-(i16)(bit % 16)));
    uint16x8_t high = vshlq_u16(vreinterpretq_u16_u8(vld1q_u8(word + sizeof(int16x8_t))), vdupq_n_s16((i16)(16 - bit % 16)));
    return vshlq_s16(vreinterpretq_s16_u16(vshlq_u16(vorrq_u16(low, high), spare)), vnegq_s16(spare));
}

static inline void lanes_write(i16 *to, u32 channels, u32 steps, int16x8_t value) {
    if (channels == 4) {
        vst1_s16(to, vget_low_s16(value));
        vst1_s16(to + 4 * steps, vget_high_s16(value));
    } else if (channels == 2) {
        int32x4_t pairs = vreinterpretq_s32_s16(value);
        vst1q_lane_s32((int32_t *)to, pairs, 0);
        vst1q_lane_s32((int32_t *)(to + 2 * steps), pairs, 1);
        vst1q_lane_s32((int32_t *)(to + 4 * steps), pairs, 2);
        vst1q_lane_s32((int32_t *)(to + 6 * steps), pairs, 3);
    } else {
        i16 one[READY_LANES];
        vst1q_s16(one, value);
        for (u32 lane = 0; lane < READY_LANES; ++lane) to[lane * steps] = one[lane];
    }
}

static void lanes_about(Lanes *lanes, const u8 *about) {
    i16 one[READY_LANES], two[READY_LANES];
    for (u32 lane = 0; lane < READY_LANES; ++lane) {
        u32 filter = about[lane / 2] >> lane % 2 * 4 & 15;
        one[lane] = ready_filters[0][filter], two[lane] = ready_filters[1][filter];
    }
    lanes->one = vld1q_s16(one);
    lanes->two = vld1q_s16(two);
}

static inline bool lanes_unpack(const ReadyPiece *piece, const u8 *end, u32 channels, i16 *out) {
    const u8 *at = (const u8 *)(piece + 1);
    u32 steps = READY_SAMPLES * channels / READY_LANES;
    Lanes lanes = {.first = vld1q_s16(piece->before[0]), .second = vld1q_s16(piece->before[1])};
    for (u32 from = 0; from < steps; from += READY_STEPS) {
        u32 width = at[READY_LANES / 2];
        if (at + READY_ABOUT > end || width > READY_WIDEST) return false;
        lanes_about(&lanes, at);
        at += READY_ABOUT;
        for (u32 k = 0; k < READY_STEPS; ++k) {
            int16x8_t value = vaddq_s16(lanes_guess(&lanes), lanes_rest(at, k * width, width));
            lanes.second = lanes.first;
            lanes.first = value;
            lanes_write(out + (from + k) * channels, channels, steps, value);
        }
        at += width * sizeof(int16x8_t);
    }
    return at == end;
}

static bool piece_unpack(const ReadyPiece *piece, u32 size, u32 channels, i16 *out) {
    const u8 *end = (const u8 *)piece + size;
    if (channels == 4) return lanes_unpack(piece, end, 4, out);
    if (channels == 2) return lanes_unpack(piece, end, 2, out);
    return lanes_unpack(piece, end, 1, out);
}

static bool piece_whole(const ReadyPiece *piece, u32 size, u64 print) {
    return size && size % 8 == 0 && piece->print == print >> 32 && piece->sum == ready_mix(0, piece->used, size - (u32)offsetof(ReadyPiece, used)) >> 32;
}

static Heard *piece_give(Ready *place, const HeardKey *key, const ReadyPiece *piece, u32 size) {
    Heard *heard = place->heard;
    u32 channels = place->sound->channels;
    *heard = (Heard){.size = key->size, .sound_size = READY_SAMPLES * channels * 2, .users = 1, .config = key->config, .fresh = !key->before};
    for (u32 k = 0; k < READY_FRAMES; ++k) heard->used[k] = piece->used[k];
    if (key->before) memcpy(heard->data, key->before, key->size);
    memcpy(heard->data + key->size, key->now, key->size);
    return piece_unpack(piece, size, channels, heard_sound(heard)) ? heard : NULL;
}

Heard *ready_find(Ready **own, const HeardKey *key) {
    if (!opened() || __atomic_load_n(&broken, __ATOMIC_ACQUIRE)) return ready_leave(own), NULL;
    u64 print = ready_mix(key->config, key->now, key->size);
    if (!follow(own, print, key->size, key->config)) return NULL;
    Ready *place = *own;
    u32 chunk = place->piece / READY_PIECES, size;
    chunk_want(place, chunk);
    chunk_want(place, chunk + 1);
    const ReadyPiece *piece = piece_of(place, &size);
    if (!piece) return ++*(place->started ? &late : &starting), NULL;
    place->started = true;
    if (place->piece ? !place->joined || !key->before : !!key->before) return ++starting, NULL;
    static _Alignas(16) u8 room[READY_PIECE_MOST + READY_PAST];
    memcpy(room, piece, size);
    Heard *heard = piece_whole((ReadyPiece *)room, size, print) ? piece_give(place, key, (ReadyPiece *)room, size) : NULL;
    if (heard) return ++taken, heard;
    if (!damaged++) say("ready sounds: a piece is damaged, it is decoded as before");
    return NULL;
}

void ready_print(void) {
    if (!taken && !late && !starting) return;
    say("ready sounds: %llu pieces from the card, %llu late, %llu decoded while a sound starts, %llu damaged; %.1f MB read", taken, late, starting, damaged, (double)__atomic_load_n(&bytes_read, __ATOMIC_RELAXED) / 1048576);
}
