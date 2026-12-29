#include "runtime.h"

#include <arm_neon.h>
#include <math.h>
#include <string.h>

enum { EFFECT = 0x20, LEFT_OUT = 0x30, CHANGES = 0x70 };
enum { BUS_SIZE = 0x80, CHANNELS = 8, RESTING = 16, QUIET_SAMPLES = 48000, LONGEST = 1024 };

typedef struct {
    u64 effect;
    u32 quiet;
} Rest;

GuestFn f_0d8df80_original, f_0d8e750_original;

static Rest rests[RESTING];

static u32 bus_channels(u64 bus, float *channels[CHANNELS]) {
    u32 count = *(const u32p *)(bus + 4);
    const i8 *order = (const i8 *)(*(const u64p *)(bus + 0x38) + 0x10);
    for (u32 k = 0; k < count; ++k) channels[k] = *(float *const *)(bus + 0x40 + 8 * (i64)order[k]);
    return count;
}

static float loudest(const float *a, const float *b, u32 count) {
    float32x4_t most = vdupq_n_f32(0);
    for (u32 k = 0; k < count; k += 4) most = vmaxq_f32(most, vabdq_f32(vld1q_f32(a + k), b ? vld1q_f32(b + k) : vdupq_n_f32(0)));
    return vmaxvq_f32(most);
}

static bool bus_is_silent(u64 bus) {
    float *channels[CHANNELS], most = 0;
    u32 count = bus_channels(bus, channels);
    for (u32 k = 0; k < count; ++k) most = fmaxf(most, loudest(channels[k], NULL, *(const u32p *)bus));
    return most == 0;
}

static Rest *rest_of(u64 effect) {
    for (u32 k = 0; k < RESTING; ++k) {
        u64 had = 0;
        if (__atomic_load_n(&rests[k].effect, __ATOMIC_RELAXED) == effect || __atomic_compare_exchange_n(&rests[k].effect, &had, effect, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return &rests[k];
    }
    return NULL;
}

static Ret run_listening(Rest *rest, GuestFn *original, u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c) {
    V none = {0};
    float *channels[CHANNELS], before[CHANNELS][LONGEST], most = 0;
    u32 count = *(const u32p *)rsi, outputs = bus_channels(rsi + BUS_SIZE, channels);
    for (u32 k = 0; k < outputs; ++k) memcpy(before[k], channels[k], count * sizeof **before);
    Ret done = original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, none, none, none, none, none, none, none, none);
    for (u32 k = 0; k < outputs; ++k) most = fmaxf(most, loudest(channels[k], before[k], count));
    rest->quiet = most < 1e-6f ? rest->quiet + count : 0;
    return done;
}

static bool may_rest(const Rest *rest, u64 state) { return rest->quiet >= QUIET_SAMPLES && !*(const u32p *)(state + CHANGES); }

static Ret run_or_rest(GuestFn *original, u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c) {
    V none = {0};
    Rest *rest = option(SET_QUIET_EFFECTS) && *(const u32p *)rsi <= LONGEST ? rest_of(*(const u64p *)(rdi + EFFECT)) : NULL;
    if (rest && !bus_is_silent(rsi)) rest->quiet = 0, rest = NULL;
    if (!rest) return original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, none, none, none, none, none, none, none, none);
    if (!may_rest(rest, rdx)) return run_listening(rest, original, rdi, rsi, rdx, rcx, r8, r9, rsp, c);
    u32 off = *(const u32p *)(rdx + LEFT_OUT);
    *(u32p *)(rdx + LEFT_OUT) = off | 1;
    Ret done = original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, none, none, none, none, none, none, none, none);
    *(u32p *)(rdx + LEFT_OUT) = off;
    return done;
}

GUEST Ret f_0d8df80(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return run_or_rest(f_0d8df80_original, rdi, rsi, rdx, rcx, r8, r9, rsp, c);
}

GUEST Ret f_0d8e750(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return run_or_rest(f_0d8e750_original, rdi, rsi, rdx, rcx, r8, r9, rsp, c);
}
