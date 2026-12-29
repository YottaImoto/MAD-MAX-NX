#include "scene.h"

enum { MOTION_BLUR = 0x181A8DD };
enum { TARGETS = 0x17A1290, BENT = 0x1978, BLURRED = 0x3AD0 };

GuestFn f_0a8d990_original, f_0acc220_original, f_0b6d9f0_original;

static u64 blurred;
static bool before = true;

GUEST Ret f_0a8d990(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    static bool cut;
    bool wanted = option(SET_MOTION_BLUR);
    if (cut || !wanted) *((u8 *)game_image() + MOTION_BLUR) = wanted;
    cut = !wanted;
    return f_0a8d990_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static u64p *shown(void) { return (u64p *)(game_image() + TARGETS + BLURRED); }
static u64 bent(void) { return *(const u64p *)(game_image() + TARGETS + BENT); }

void blur_return(void) {
    if (blurred && *shown() == bent()) *shown() = blurred;
    blurred = 0;
    before = true;
}

static bool blur_shown(void) {
    bool now = game_image()[MOTION_BLUR], wanted = before || now;
    before = now;
    if (wanted && blurred && *shown() == bent()) *shown() = blurred;
    if (wanted || *shown() == bent()) return wanted;
    blurred = *shown();
    *shown() = bent();
    return false;
}

GUEST Ret f_0acc220(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!blur_shown()) return (Ret){.x0 = x0, .x1 = x1};
    return f_0acc220_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0b6d9f0(u64 bent_mesh, u64 rsi, u64 mesh, u64 weights, u64 moving, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return f_0b6d9f0_original(bent_mesh, rsi, mesh, weights, moving && option(SET_MOTION_BLUR), r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
