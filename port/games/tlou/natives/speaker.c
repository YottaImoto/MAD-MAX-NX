#include "runtime.h"

enum { CONTROLLER_SPEAKER = 0xA0, SPEAKER_OFF = 2 };

GuestFn f_070b2f0_original;

GUEST Ret f_070b2f0(u64 manager, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u32p *choice = (u32p *)(manager + CONTROLLER_SPEAKER);
    u32 chosen = *choice;
    if (!option(SET_CONTROLLER_SPEAKER)) *choice = SPEAKER_OFF;
    Ret done = f_070b2f0_original(manager, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    *choice = chosen;
    return done;
}
