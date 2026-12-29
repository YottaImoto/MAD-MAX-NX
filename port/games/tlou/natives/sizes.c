#include "sizes.h"
#include "scene.h"

#include <stdlib.h>
#include <string.h>

#include "../../../base/runtime/measure.h"

enum { COLOURS = 182, COLOUR = 0x58, COLOUR_SIZE = 0x44, DEPTHS = 26, DEPTH = 0x60, DEPTH_SIZE = 0x4C, SIZE_BYTES = 12, DEPTHS_AT = COLOURS * COLOUR, FIELDS_AT = 0x7A44, FIELDS = 12, TABLE = 0x7A58 };
enum { TARGETS = 0x17A1290, ADDRESS_HIGH = 0x3F, PITCH_SHIFT = 13, PITCH_MASK = 0x3FFF };
enum { HEAPS = 0x1512C28, HEAP_COUNT = 0x44, HEAP_STATE = 0x50, SCREEN_DEPTH = 0x19, SETS = 4, STEPS = 256 };

typedef struct {
    u64 position, end, start, flags;
} Heap;

typedef struct {
    Heap heaps[HEAP_COUNT];
} Places;

typedef struct {
    u64 step;
    u8 table[TABLE];
} Set;

GuestFn f_0ad4210_original, f_0abcfa0_original;

static u64 table;
static Set *sets;
static Places *places;
static u32 step;
static bool first;

u32 game_layers(u64 address, u32 pitch) {
    const u8 *depths = game_image() + TARGETS + DEPTHS_AT;
    for (u32 k = 0; k < DEPTHS; ++k) {
        const u8 *target = depths + k * DEPTH;
        const u32 *words = *(const u32 *const *)target;
        if (!words || ((u64)(words[1] & ADDRESS_HIGH) << 32 | words[0]) << 8 != address || (words[4] >> PITCH_SHIFT & PITCH_MASK) + 1 != pitch) continue;
        return *(const u16 *)(target + DEPTH_SIZE);
    }
    return 1;
}

static Heap *heap_of(u32 tag) {
    u64 heap = *(u64p *)(*(u64p *)(game_image() + HEAPS) + tag * 8);
    return heap ? (Heap *)(heap + HEAP_STATE) : NULL;
}

static void places_keep(Places *out) {
    for (u32 tag = 0; tag < HEAP_COUNT; ++tag)
        if (heap_of(tag)) out->heaps[tag] = *heap_of(tag);
}

static void places_return(const Places *from) {
    for (u32 tag = 0; tag < HEAP_COUNT; ++tag)
        if (heap_of(tag)) *heap_of(tag) = from->heaps[tag];
}

void sizes_placed(void) {
    if (!places) return;
    if (++step == STEPS) stop("more than %d targets of the game", STEPS);
    if (first) places_keep(&places[step]);
    else places_return(&places[step]);
}

GUEST Ret f_0abcfa0(u64 targets, u64 heap, u64 out, u64 target, u64 width, u64 height, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if ((u32)target == SCREEN_DEPTH) scene_screen(&width, &height);
    Ret made = f_0abcfa0_original(targets, heap, out, target, width, height, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    sizes_placed();
    return made;
}

static void sizes_choose(u32 which) {
    static const char *const steps[SETS - 1] = {"3", "2", "1"};
    setting_try(SET_SHADOWS, which < SETS - 1 ? steps[which] : measure_own(SET_SHADOWS));
}

static void entries_take(const Set *from, u32 at, u32 count, u32 bytes, u32 size_at) {
    for (u32 k = 0; k < count; ++k, at += bytes) {
        bool resized = memcmp(from->table + at + size_at, sets->table + at + size_at, SIZE_BYTES);
        memcpy((void *)(table + at), (resized ? from : sets)->table + at, bytes);
    }
}

void sizes_changed(void) {
    if (!sets) return scene_again();
    u64 step = option(SET_SHADOWS);
    u32 which = 0;
    while (which < SETS && sets[which].step != step) ++which;
    if (which == SETS) stop("no targets were made for the shadows of step %llu", step);
    entries_take(&sets[which], 0, COLOURS, COLOUR, COLOUR_SIZE);
    entries_take(&sets[which], DEPTHS_AT, DEPTHS, DEPTH, DEPTH_SIZE);
    memcpy((void *)(table + FIELDS_AT), sets[which].table + FIELDS_AT, FIELDS);
}

static void sizes_start(u64 targets) {
    table = targets;
    sets = malloc(SETS * sizeof *sets);
    places = malloc(STEPS * sizeof *places);
    places_keep(places);
}

static void sizes_end(const Places *last) {
    memcpy((void *)table, sets->table, TABLE);
    places_return(last);
    sizes_choose(0);
    free(places);
    places = NULL;
}

GUEST Ret f_0ad4210(u64 targets, u64 heap, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    static u8 empty[TABLE];
    static Places last;
    if (!measure_pictures() || table) {
        free(sets);
        sets = NULL;
        shadows_shrink(targets);
        return f_0ad4210_original(targets, heap, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    }
    Ret made = {0};
    memcpy(empty, (void *)targets, TABLE);
    sizes_start(targets);
    for (u32 which = 0; which < SETS; ++which) {
        memcpy((void *)targets, empty, TABLE);
        places_return(places);
        first = !which;
        step = 0;
        sizes_choose(which);
        shadows_shrink(targets);
        made = f_0ad4210_original(targets, heap, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
        if (first) places_keep(&last);
        sets[which].step = option(SET_SHADOWS);
        memcpy(sets[which].table, (void *)targets, TABLE);
    }
    sizes_end(&last);
    return made;
}
