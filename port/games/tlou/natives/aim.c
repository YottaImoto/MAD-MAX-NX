#include "runtime.h"

#include <math.h>

enum { AIM_WAY = 0x70, AIM_SPRINGS = 0x1b4, SPRINGS_TURN = 0x18c };

GuestFn f_056b6e0_original, f_0738850_original;

static u64 aimed;

static float level_share(u64 aim) {
    float height = LSV(aim + AIM_WAY)[1];
    return sqrtf(fmaxf(1 - height * height, 0));
}

GUEST Ret f_0738850(u64 springs, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_0738850_original(springs, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    float *turn = (float *)(springs + SPRINGS_TURN), left, up;
    if (springs == aimed + AIM_SPRINGS && input_turned(&left, &up)) turn[0] += left * level_share(aimed), turn[1] -= up;
    return done;
}

GUEST Ret f_056b6e0(u64 out, u64 aim, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    aimed = aim;
    Ret done = f_056b6e0_original(out, aim, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    aimed = 0;
    return done;
}
