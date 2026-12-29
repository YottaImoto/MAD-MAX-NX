#include "runtime.h"

#include <stdio.h>
#include <string.h>

enum { SLOTS = 64, PLANES = 2, BANDS = 8, BAND_LINES = 16, WORDS = 64, LISTED = 60, TOLD = 150, DETAILS = 60, USUAL_STEP = 8, NS_IN_MS = 1000000 };
enum { SUM_START = 2166136261u, SUM_PRIME = 16777619u };

typedef struct {
    const u8 *planes[PLANES];
    u32 pitch, width, heights[PLANES], sums[PLANES][BANDS], turn;
    u64 number, loaded;
} Slot;

static Slot slots[SLOTS];
static u64 before;
static struct {
    u32 pictures, broken, late, jumps;
    u64 closest;
} seen;

static u32 band_sum(const u8 *plane, const Slot *slot, u32 height, u32 band) {
    u32 sum = SUM_START;
    for (u32 line = 0; line < BAND_LINES; ++line) {
        const u8 *row = plane + (u64)((band * BAND_LINES + line) * height / (BANDS * BAND_LINES)) * slot->pitch;
        for (u32 word = 0; word < WORDS; ++word) sum = (sum ^ *(const u32p *)(row + word * slot->width / WORDS)) * SUM_PRIME;
    }
    return sum;
}

static Slot *slot_with(const u8 *plane, u32 *which) {
    for (u32 k = 0; k < SLOTS && slots[k].planes[0]; ++k)
        for (*which = 0; *which < PLANES; ++*which)
            if (slots[k].planes[*which] == plane) return &slots[k];
    return NULL;
}

static Slot *slot_for(const u8 *luma) {
    u32 k = 0;
    while (k < SLOTS && slots[k].planes[0] && slots[k].planes[0] != luma) ++k;
    if (k == SLOTS) memset(slots, 0, sizeof slots), k = 0;
    slots[k].planes[0] = luma;
    return &slots[k];
}

static void list_add(u64 number, u32 sum) {
    static char text[LISTED * 9 + 1];
    static u64 first;
    static u32 count;
    if (count && number != first + count) say("movie sums %llu:%s", first, text), count = 0;
    if (!count) first = number;
    snprintf(text + count * 9, sizeof text - count * 9, " %08x", sum);
    if (++count == LISTED) say("movie sums %llu:%s", first, text), count = 0;
}

void movie_pictures_forget(void) {
    memset(slots, 0, sizeof slots);
    before = 0;
}

void movie_picture_begins(const u8 *luma) {
    if (!option(SET_MOVIE_SUMS)) return;
    Slot *slot = slot_for(luma);
    __atomic_add_fetch(&slot->turn, 1, __ATOMIC_ACQ_REL);
    u64 loaded = __atomic_exchange_n(&slot->loaded, 0, __ATOMIC_RELAXED), gap = host_now() - loaded;
    if (loaded && (!seen.closest || gap < seen.closest)) seen.closest = gap;
}

void movie_picture_ends(const u8 *luma, const u8 *chroma, u32 pitch, u32 width, u32 height, u64 number) {
    if (!option(SET_MOVIE_SUMS)) return;
    Slot *slot = slot_for(luma);
    u32 whole = SUM_START;
    slot->planes[1] = chroma, slot->pitch = pitch, slot->width = width, slot->heights[0] = height, slot->heights[1] = height / 2, slot->number = number;
    for (u32 plane = 0; plane < PLANES; ++plane)
        for (u32 band = 0; band < BANDS; ++band) {
            slot->sums[plane][band] = band_sum(slot->planes[plane], slot, slot->heights[plane], band);
            whole = (whole ^ slot->sums[plane][band]) * SUM_PRIME;
        }
    __atomic_add_fetch(&slot->turn, 1, __ATOMIC_ACQ_REL);
    list_add(number, whole);
}

static void seen_print(void) {
    say("movie pictures: %u went to the screen, %u broken on the way, %u written while they were read, %u out of turn; the closest was written again %.1f ms after its reading", seen.pictures, seen.broken, seen.late, seen.jumps,
        (double)seen.closest / NS_IN_MS);
    memset(&seen, 0, sizeof seen);
}

void movie_picture_loaded(u64 address) {
    static u32 details;
    u32 plane, bands = 0;
    if (!option(SET_MOVIE_SUMS)) return;
    Slot *slot = slot_with((const u8 *)address, &plane);
    if (!slot) return;
    u32 turn = __atomic_load_n(&slot->turn, __ATOMIC_ACQUIRE);
    u64 number = slot->number;
    for (u32 band = 0; band < BANDS; ++band) bands |= (u32)(band_sum(slot->planes[plane], slot, slot->heights[plane], band) != slot->sums[plane][band]) << band;
    bool late = turn & 1 || turn != __atomic_load_n(&slot->turn, __ATOMIC_ACQUIRE), jump = !plane && before && (number < before || number > before + USUAL_STEP);
    if ((bands || late || jump) && details++ < DETAILS)
        say("movie picture %llu: %s, broken bands %#x of 0xff%s%s, the one before it was %llu", number, plane ? "colour" : "brightness", bands, late ? ", written while it was read" : "", jump ? ", out of turn" : "", before);
    __atomic_store_n(&slot->loaded, host_now(), __ATOMIC_RELAXED);
    seen.broken += bands != 0, seen.late += late, seen.jumps += jump;
    if (plane) return;
    before = number;
    if (++seen.pictures == TOLD) seen_print();
}
