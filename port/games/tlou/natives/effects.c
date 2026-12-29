#include "runtime.h"

enum { FRAME_PARTS = 0x130, PARTICLES_SHOWN = 0x9 };
enum { PARTICLES = 0x16970F8, LISTS = 0x10, VIEWS = 0xA0, FIRST_VIEW = 0xD0, VIEW_SIZE = 0x128, COUNTS = 0x10, DISTORTION = 4 };

GuestFn f_09b1f00, f_0a87c70_original;

static bool distorted(u64 frame) {
    if (!*(const u8 *)(*(const u64p *)(frame + FRAME_PARTS) + PARTICLES_SHOWN)) return false;
    u64 particles = *(const u64p *)(game_image() + PARTICLES), lists = *(const u64p *)(particles + LISTS);
    for (u32 view = 0; view < *(const u32p *)(lists + VIEWS); ++view) {
        u64 counts = *(const u64p *)(*(const u64p *)(lists + FIRST_VIEW + view * VIEW_SIZE) + COUNTS);
        if (((const u32p *)counts)[DISTORTION]) return true;
    }
    return false;
}

GUEST Ret f_0a87c70(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (option(SET_SKIP_UNREAD) && !distorted(guest_call_at(rsp, c, f_09b1f00, 0, 0, 0, 0).rax)) return (Ret){.x0 = x0, .x1 = x1};
    return f_0a87c70_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
