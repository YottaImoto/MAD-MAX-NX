#include "runtime.h"

enum { LOADING_SCREEN = 0x1519A70, SCREEN_SHOWN = 1, SCREEN_WAITS = 2, PACKAGE_STATUS = 0x20, STATUS_LOGIN = 10 };

GuestFn f_0a55800_original;

static bool behind_screen(void) {
    u32 state = *(const u32p *)(game_image() + LOADING_SCREEN);
    return state == SCREEN_SHOWN || state == SCREEN_WAITS;
}

GUEST Ret f_0a55800(u64 loader, u64 package, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 until = host_now() + option(SET_LOADING_MS) * 1000000;
    Ret last;
    do last = f_0a55800_original(loader, package, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    while (*(const u32p *)(package + PACKAGE_STATUS) == STATUS_LOGIN && behind_screen() && host_now() < until);
    return last;
}
