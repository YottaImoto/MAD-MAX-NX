#include "runtime.h"

#include <arm_neon.h>
#include <math.h>
#include <string.h>

enum { PHASES = 0x11C3000 };

GuestFn f_0dab780_original;

static void copy_plain(const float *in, float *out, u32 count) { memcpy(out, in - 2, ((count + 3) & ~3u) * sizeof *out); }

static float32x4_t weighed(const float *in, const float *phases, u32 at, u32 phase) { return vmulq_f32(vld1q_f32(in + (i32)at - 3), vld1q_f32(phases + 4 * phase)); }

static void resample(const float *in, float *out, u32 count, float step, float from) {
    static const float order[4] = {0, 1, 2, 3};
    const float *phases = (const float *)((u64)game_image() + PHASES);
    float32x4_t steps = vdupq_n_f32(step), twice = vaddq_f32(steps, steps), four = vaddq_f32(twice, twice);
    float32x4_t place = vaddq_f32(vdupq_n_f32(from), vmulq_f32(steps, vld1q_f32(order)));
    for (u32 k = 0; k < count; k += 4) {
        int32x4_t whole = vcvtq_s32_f32(place);
        int32x4_t phase = vcvtq_s32_f32(vmulq_n_f32(vsubq_f32(place, vcvtq_f32_s32(whole)), 256));
        u64 low = vgetq_lane_u64(vreinterpretq_u64_s32(whole), 0), high = vgetq_lane_u64(vreinterpretq_u64_s32(whole), 1);
        u64 first = vgetq_lane_u64(vreinterpretq_u64_s32(phase), 0), last = vgetq_lane_u64(vreinterpretq_u64_s32(phase), 1);
        float32x4_t left = vpaddq_f32(weighed(in, phases, (u32)low, (u32)first), weighed(in, phases, low >> 32, first >> 32));
        float32x4_t right = vpaddq_f32(weighed(in, phases, (u32)high, (u32)last), weighed(in, phases, high >> 32, last >> 32));
        vst1q_f32(out + k, vpaddq_f32(left, right));
        place = vaddq_f32(four, place);
    }
}

GUEST Ret f_0dab780(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!option(SET_FAST_PITCH)) return f_0dab780_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    float step = x0[0], from = x1[0], end = (float)(u32)rdx * step + from;
    if (step == 1 && from >= 0 && from < 1.0f / 512) copy_plain((const float *)rdi, (float *)rsi, (u32)rdx);
    else resample((const float *)rdi, (float *)rsi, (u32)rdx, step, from);
    Ret done = {.rax = (u32)rdx, .rdx = rdx, .x0 = {end - truncf(end)}, .x1 = {truncf(end), truncf(end), truncf(end), truncf(end)}};
    return done;
}
