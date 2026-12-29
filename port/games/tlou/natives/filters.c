#include "runtime.h"

#include <arm_neon.h>

enum { LANES = 4, PLAIN = 3, STAGES = 4, STAGE = 0x180, OTHER_VOICES = 0xC0 };

typedef struct {
    float feedback[2][LANES], gain[3][LANES], heard[2][LANES], said[2][LANES];
    u32 set[LANES];
} Filter;

typedef struct {
    float32x4_t b0, b1, b2, a1, a2, x1, x2, y1, y2;
} Running;

GuestFn f_0da0430_original;

_Static_assert(sizeof(Filter) == 0xA0, "filter layout");

static bool works(const Filter *f) { return f->set[0] + f->set[1] + f->set[2] + f->set[3]; }

static Running filter_load(const Filter *f) {
    return (Running){vld1q_f32(f->gain[0]), vld1q_f32(f->gain[1]), vld1q_f32(f->gain[2]), vld1q_f32(f->feedback[0]), vld1q_f32(f->feedback[1]),
                     vld1q_f32(f->heard[1]), vld1q_f32(f->heard[0]), vld1q_f32(f->said[1]), vld1q_f32(f->said[0])};
}

static void filter_store(Filter *f, const Running *r) {
    vst1q_f32(f->heard[1], r->x1);
    vst1q_f32(f->heard[0], r->x2);
    vst1q_f32(f->said[1], r->y1);
    vst1q_f32(f->said[0], r->y2);
}

static inline float32x4_t filtered(Running *r, float32x4_t x) {
    float32x4_t sum = vfmaq_f32(vfmaq_f32(vmulq_f32(r->b0, x), r->b1, r->x1), r->b2, r->x2);
    float32x4_t y = vfmsq_f32(vfmsq_f32(sum, r->a2, r->y2), r->a1, r->y1);
    r->x2 = r->x1;
    r->x1 = x;
    r->y2 = r->y1;
    r->y1 = y;
    return y;
}

static void filter_run(Filter *f, const float *in, float *out, u32 count, u32 step) {
    Running a = filter_load(f);
    for (u32 k = 0; k < count; k += 2) {
        vst1q_f32(out + k * step, filtered(&a, vld1q_f32(in + k * step)));
        vst1q_f32(out + (k + 1) * step, filtered(&a, vld1q_f32(in + (k + 1) * step)));
    }
    filter_store(f, &a);
}

static void filters_run(Filter *first, Filter *second, const float *in, float *out, u32 count, u32 step) {
    Running a = filter_load(first), b = filter_load(second);
    for (u32 k = 0; k < count; k += 2) {
        vst1q_f32(out + k * step, filtered(&b, filtered(&a, vld1q_f32(in + k * step))));
        vst1q_f32(out + (k + 1) * step, filtered(&b, filtered(&a, vld1q_f32(in + (k + 1) * step))));
    }
    filter_store(first, &a);
    filter_store(second, &b);
}

static void filter_pass(Filter *f, const float *out, u32 count, u32 step) {
    float32x4_t last = vld1q_f32(out + (count - 1) * step), before = vld1q_f32(out + (count - 2) * step);
    filter_store(f, &(Running){.x1 = last, .x2 = before, .y1 = last, .y2 = before});
}

static void voices_filter(u64 filters, const float *in, float *out, u32 count, u32 step) {
    Filter *stages[STAGES];
    for (u32 k = 0; k < STAGES; ++k) stages[k] = (Filter *)(filters + k * STAGE);
    for (u32 k = 0; k < STAGES;) {
        if (in == out && !works(stages[k])) {
            filter_pass(stages[k++], out, count, step);
        } else if (k + 1 < STAGES && works(stages[k + 1])) {
            filters_run(stages[k], stages[k + 1], in, out, count, step);
            k += 2;
        } else {
            filter_run(stages[k++], in, out, count, step);
        }
        in = out;
    }
}

GUEST Ret f_0da0430(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    const u32p *from = (const u32p *)rsi, *to = (const u32p *)rdx;
    if (!option(SET_JOINED_FILTERS) || from[2] <= PLAIN || to[2] <= PLAIN || !from[1] || !to[1]) return f_0da0430_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    const float *in = *(const float *const *)(rsi + 0x40);
    float *out = *(float *const *)(rdx + 0x40);
    u32 count = to[0], voices = from[8], step = voices > LANES ? 2 * LANES : LANES;
    voices_filter(rdi, in, out, count, step);
    if (voices > LANES) voices_filter(rdi + OTHER_VOICES, in + LANES, out + LANES, count, step);
    return (Ret){.x0 = x0, .x1 = x1};
}
