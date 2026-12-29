#include "passes.h"

enum { KIND = 0x04, SOUND = 0x10, SOUND_NUMBER = 0x18, FOOT = 0x6EA107C4, STEPS_HEARD = 20, CLOTHES_HEARD = 10, REPORT_SOUNDS = 5000 };

static const u32 GEAR = 0xF3AABAB3;

GuestFn f_0058750_original;

static float heard(u32 kind) { return kind == FOOT ? STEPS_HEARD : kind == GEAR ? CLOTHES_HEARD : 0; }

static bool too_far(u32 kind, u64 owner) {
    static u64 asked[2], left_out[2];
    float most = heard(kind), away = most && owner ? passer_by_away(owner) : 0;
    if (!away) return false;
    bool far = away > most;
    u32 which = kind != FOOT;
    u64 all = __atomic_add_fetch(&asked[which], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&left_out[which], far, __ATOMIC_RELAXED);
    if (!which && all % REPORT_SOUNDS == 0) say("quiet crowd: %llu of %llu steps and %llu of %llu sounds of clothes were too far to hear", left_out[0], asked[0], left_out[1], asked[1]);
    return far && option(SET_QUIET_CROWD);
}

GUEST Ret f_0058750(u64 rdi, u64 rsi, u64 effect, u64 owner, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!too_far(LS32(effect + KIND), owner)) return f_0058750_original(rdi, rsi, effect, owner, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    SS64(effect + SOUND, 0);
    SS32(effect + SOUND_NUMBER, 0);
    return (Ret){0};
}
