#include "passes.h"

#include <math.h>

enum { FAR = 20, AWAY_RESTS = 7, REPORT_POSES = 20000 };
enum { PASSER_BY = 0x14808C0, ANIMATIONS = 0x172AD80, THINGS = 0x2000, THING_BITS = 9, THINGS_MOST = 4096, EARS = 0x1622210, EYE = 0xFE0 };
enum { WORK_PHASE = 0x04, WORK_SECOND = 0x0A, WORK_THING = 0x18 };
enum { FLAGS = 0x01, FADES = 8, FIRST_READS = 0x03, SECOND_READS = 0x04, FIRST_MAKES = 0x05, SECOND_MAKES = 0x06, OWNER = 0xA0, NUMBER = 0xA8, BONES = 0x108, INSTEAD = 0x160 };
enum { LINK_OWNER = 0x08, OWNER_NUMBER = 0x8C, OWNER_PLACE = 0x110, OWNER_FLAGS = 0x3B8, SEEN = 1 };

GuestFn f_0a032d0_original, f_00f20e0;

static u8 rested[THINGS_MOST];
static u64 poses, left_far, left_unseen, left_away;

static u64 image(u64 at) { return (u64)game_image() + at; }

static bool passes_by(u64 owner) { return LS64(owner) == image(PASSER_BY); }

static u64 passer_by(u64 thing) {
    u64 link = LS64(thing + OWNER), owner = link ? LS64(link + LINK_OWNER) : 0;
    return owner && LS32(owner + OWNER_NUMBER) == LS32(thing + NUMBER) && passes_by(owner) ? owner : 0;
}

static bool one_step(u64 work, u64 thing) {
    bool only = LS8(thing + FIRST_READS) == 1 && LS8(thing + FIRST_MAKES) == 5 && !LS8(thing + SECOND_READS) && !LS8(thing + SECOND_MAKES);
    return only && !LS8(work + WORK_SECOND) && !(LS8(thing + FLAGS) & FADES) && LS64(thing + BONES) && !LS64(thing + INSTEAD);
}

static float away(u64 owner) {
    V way = LSV(owner + OWNER_PLACE) - LSV(image(EARS) + EYE);
    return way[0] * way[0] + way[1] * way[1] + way[2] * way[2];
}

float passer_by_away(u64 owner) { return passes_by(owner) ? sqrtf(away(owner)) : 0; }

static bool seen(u64 owner) { return LS16(owner + OWNER_FLAGS) & SEEN; }

static u64 *can_wait(u64 owner, u32 already) {
    if (already >= AWAY_RESTS) return NULL;
    if (already) return !seen(owner) && option(SET_LATE_UNSEEN) && option(SET_LATE_AWAY) && unseen_away(LSV(owner + OWNER_PLACE)) ? &left_away : NULL;
    if (!seen(owner)) return option(SET_LATE_UNSEEN) ? &left_unseen : NULL;
    return option(SET_LATE_PEOPLE) && away(owner) > FAR * FAR ? &left_far : NULL;
}

static void report(void) {
    if (__atomic_add_fetch(&poses, 1, __ATOMIC_RELAXED) % REPORT_POSES || !(left_far | left_unseen)) return;
    say("late people: %llu poses of passers-by, left for the next frame %llu far away, %llu out of the picture and %llu more far outside it", poses, left_far, left_unseen, left_away);
}

static bool rests(u64 work, u64 thing) {
    u64 owner = LS32(work + WORK_PHASE) ? 0 : passer_by(thing);
    if (!owner) return false;
    report();
    u8 *last = &rested[(thing - LS64(image(ANIMATIONS) + THINGS)) >> THING_BITS];
    u64 *left = one_step(work, thing) ? can_wait(owner, *last) : NULL;
    if (left) __atomic_fetch_add(left, 1, __ATOMIC_RELAXED);
    *last = left ? *last + 1 : 0;
    return left != NULL;
}

GUEST Ret f_0a032d0(u64 work, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 thing = LS64(work + WORK_THING);
    if (rests(work, thing)) return f_00f20e0(thing, work, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    return f_0a032d0_original(work, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
