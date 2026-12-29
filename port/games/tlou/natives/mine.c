#include "runtime.h"

enum { CHECKPOINT = 0x1642F88 };
enum : u32 { REBAR_AMBUSH = 0x40BC8EF0, REBAR_AIMING = 0xA466F0CF, HELP_OFF_REBAR = 0x9AB6066A, INJURED_ESCAPE = 0x11815D5C, INJURED_VAULT = 0x4AD35FC8 };

GuestFn f_06a2790_original;

static bool scene_waits_for_enemies(void) {
    u32 now = LS32((u64)game_image() + CHECKPOINT);
    return now == REBAR_AMBUSH || now == REBAR_AIMING || now == HELP_OFF_REBAR || now == INJURED_ESCAPE || now == INJURED_VAULT;
}

GUEST Ret f_06a2790(u64 mine, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (scene_waits_for_enemies()) return (Ret){0};
    return f_06a2790_original(mine, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
