#include "runtime.h"

enum { ANSWERED = 0x15, FROM_RAYS = 0x200, FROM_PHYSICS = 0x300, OTHER_FOOT = 0x80 };

GuestFn f_07bc360_original, f_07bbc50_original;

GUEST Ret f_07bc360(u64 caster, u64 character, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (option(SET_FOOT_RAYS)) return f_07bc360_original(caster, character, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    u8 *at = (u8 *)caster;
    at[FROM_RAYS] = at[FROM_RAYS + OTHER_FOOT] = 0;
    return (Ret){0};
}

GUEST Ret f_07bbc50(u64 caster, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_07bbc50_original(caster, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    u8 *at = (u8 *)caster;
    if (!option(SET_FOOT_RAYS)) at[ANSWERED] = at[FROM_PHYSICS] || at[FROM_PHYSICS + OTHER_FOOT];
    return done;
}
