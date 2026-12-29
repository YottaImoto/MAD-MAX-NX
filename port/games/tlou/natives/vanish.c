#include "sizes.h"

#include <string.h>

enum { MESH_RANGES = 0xF8, PAIR_USED = 0x01, NUMBERS = 0x04, PAIRS = 2, WHOLE = 100, LEAST = 25, FARTHEST = 255 };
enum { ROOM_BITS = 14, ROOM = 1 << ROOM_BITS, FULL = ROOM / 4 * 3, SWEEP = 1800 };

typedef u32 Bits __attribute__((vector_size(16), aligned(4)));

typedef struct __attribute__((aligned(8))) {
    u32 percent, nearest;
} Rule;

typedef struct {
    u64 ranges;
    V own;
    Bits now;
} Kept;

GuestFn f_0b78e50_original, f_0b79a20_original;

static const Bits SIGN = {0xA5, 0x5A, 0, 0}, SIGN_PLACE = {0xFF, 0xFF, 0xFF, 0xFF};
static Kept kept[ROOM];
static u32 kept_count;
static Rule ruling = {WHOLE, 0};
static bool shortened, busy;
static u32 everywhere;

static Rule rule_now(void) {
    u64 percent = option(SET_FAR_DETAILS), nearest = option(SET_HIDE_BEYOND);
    return (Rule){(u32)(percent < LEAST ? LEAST : percent > WHOLE ? WHOLE : percent), (u32)(nearest > FARTHEST ? FARTHEST : nearest)};
}

static Bits sign_of(Rule rule) { return SIGN | (Bits){0, 0, rule.nearest, rule.percent}; }

static bool same(Bits a, Bits b) {
    Bits other = a ^ b;
    return !(other[0] | other[1] | other[2] | other[3]);
}

static Kept *place_of(u64 ranges) {
    if (kept_count >= FULL) memset(kept, 0, sizeof kept), kept_count = 0;
    u32 at = (u32)((ranges >> 2) * 0x9E3779B97F4A7C15ull >> (64 - ROOM_BITS));
    while (kept[at].ranges && kept[at].ranges != ranges) at = (at + 1) % ROOM;
    return &kept[at];
}

static float least(float first, float second) { return first < second ? first : second; }

static float share(float start, Rule rule) {
    float asked = (float)rule.percent / WHOLE;
    if (start * asked >= (float)rule.nearest) return asked;
    return start > (float)rule.nearest ? (float)rule.nearest / start : 1;
}

static V shorter(u64 ranges, V own, Rule rule) {
    for (u32 pair = 0; pair < PAIRS; ++pair) {
        if (!LS8(ranges + PAIR_USED + pair)) continue;
        float part = share(least(own[2 * pair], own[2 * pair + 1]), rule);
        own[2 * pair] *= part, own[2 * pair + 1] *= part;
    }
    return own;
}

static V longer(V now, Rule rule) {
    static const float SLACK = 0.01f;
    for (u32 pair = 0; pair < PAIRS; ++pair) {
        float part = least(now[2 * pair], now[2 * pair + 1]) > (float)rule.nearest + SLACK ? WHOLE / (float)rule.percent : 1;
        now[2 * pair] *= part, now[2 * pair + 1] *= part;
    }
    return now;
}

static V own_of(Bits numbers) {
    Rule before = {numbers[3] & 0xFF, numbers[2] & 0xFF};
    bool changed = same(numbers & SIGN_PLACE, sign_of(before)) && before.percent >= LEAST && before.percent <= WHOLE;
    return changed ? longer((V)numbers, before) : (V)numbers;
}

static void ranges_change(u64 ranges, Rule rule) {
    Bits *numbers = (Bits *)(ranges + NUMBERS);
    Kept *old = place_of(ranges);
    kept_count += !old->ranges;
    if (!old->ranges || !same(old->now, *numbers)) *old = (Kept){.ranges = ranges, .own = own_of(*numbers)};
    old->now = ((Bits)shorter(ranges, old->own, rule) & ~SIGN_PLACE) | sign_of(rule);
    *numbers = old->now;
    shortened = true;
}

static void ranges_check(u64 ranges) {
    Rule rule;
    __atomic_load(&ruling, &rule, __ATOMIC_RELAXED);
    if (!LS16(ranges + PAIR_USED) || (rule.percent == WHOLE && !shortened)) return;
    if (same(*(const Bits *)(ranges + NUMBERS) & SIGN_PLACE, sign_of(rule))) return;
    while (__atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) host_yield();
    ranges_change(ranges, rule);
    __atomic_clear(&busy, __ATOMIC_RELEASE);
}

void vanish_frame(void) {
    Rule now = rule_now();
    bool other = now.percent != ruling.percent || now.nearest != ruling.nearest;
    if (everywhere) --everywhere;
    if (other && shortened) everywhere = SWEEP;
    if (other) __atomic_store(&ruling, &now, __ATOMIC_RELAXED);
}

static void mesh_check(u64 mesh) {
    u64 ranges = LS64(mesh + MESH_RANGES);
    if (ranges) ranges_check(ranges);
}

GUEST Ret f_0b78e50(u64 mesh, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    mesh_check(mesh);
    __attribute__((musttail)) return f_0b78e50_original(mesh, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0b79a20(u64 mesh, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (everywhere) mesh_check(mesh);
    __attribute__((musttail)) return f_0b79a20_original(mesh, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
