#include "cloth.h"

#include "runtime.h"

enum { CLOTH = 0x16E18F0, LONGEST_STEP = 0x48, LENGTH_PASSES = 0xD0, PACES = 1024, SMOOTHED = 16, FORGET_NS = 500000000 };

typedef struct {
    float longest;
    u32 passes;
} Steps;

typedef struct {
    u64 cloth, seen;
    float usual;
    u32 steps;
} Pace;

GuestFn f_093aca0_original, f_08f15f0_original;

static Pace paces[PACES];

void cloth_changed(void) {
    static const Steps levels[] = {{0.034f, 2}, {0.0201f, 2}, {0.012f, 3}};
    u64 level = option(SET_CLOTH), cloth = (u64)game_image() + CLOTH;
    const Steps *steps = &levels[level < 1 ? 0 : level > 3 ? 2 : level - 1];
    *(float *)(cloth + LONGEST_STEP) = steps->longest;
    *(u32p *)(cloth + LENGTH_PASSES) = steps->passes;
}

GUEST Ret f_093aca0(u64 cloth, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret made = f_093aca0_original(cloth, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    cloth_changed();
    return made;
}

static float steady(u64 cloth, float took) {
    Pace *pace = &paces[(cloth >> 4 ^ cloth >> 14) % PACES];
    float longest = *(const float *)((u64)game_image() + CLOTH + LONGEST_STEP);
    u64 now = host_now();
    if (pace->cloth != cloth || now - pace->seen > FORGET_NS) *pace = (Pace){cloth, now, took, 0};
    pace->seen = now;
    pace->usual += (took - pace->usual) / SMOOTHED;
    float whole = pace->usual / longest, steps = (float)pace->steps;
    if (!pace->steps || whole > steps * 1.08f || whole < (steps - 1) * 0.985f) pace->steps = (u32)whole + 1;
    float least = (float)(pace->steps - 1) * longest * 1.001f, most = (float)pace->steps * longest * 0.999f;
    return pace->usual < least ? least : pace->usual > most ? most : pace->usual;
}

GUEST Ret f_08f15f0(u64 cloth, u64 time, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    float took = LV(time)[0];
    V same = LV(time);
    if (option(SET_STEADY_CLOTH) && took > 0.001f) {
        float now = steady(cloth, took);
        same = (V){now, now, now, now};
        time = (u64)&same;
    }
    return f_08f15f0_original(cloth, time, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
