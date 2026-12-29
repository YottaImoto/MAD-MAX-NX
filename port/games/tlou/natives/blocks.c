#include "runtime.h"

enum { BLOCKS = 8, SAMPLES = 0xC };
static const struct {
    u32 takes, keeps;
} glides[] = {{0x11C27F8, 0x11C27FC}, {0x11C2884, 0x11C2888}, {0x11C4378, 0x11C437C}};

GuestFn f_0d30d60_original;

static void echo_glides_as_before(u64 image) {
    const float keeps = 0.99f * 0.99f;
    for (u32 k = 0; k < sizeof glides / sizeof *glides; ++k) *(float *)(image + glides[k].keeps) = keeps, *(float *)(image + glides[k].takes) = 1 - keeps;
}

GUEST Ret f_0d30d60(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_0d30d60_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    if (option(SET_LONG_BLOCKS)) {
        *(u32p *)(rdi + BLOCKS) /= 2;
        *(u32p *)(rdi + SAMPLES) *= 2;
        echo_glides_as_before((u64)game_image());
    }
    return done;
}
