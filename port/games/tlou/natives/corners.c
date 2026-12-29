#include "scene.h"
#include "sizes.h"

enum { CORNER_SHADE = 0x7D, CORNER_BLUR = 0x9C };

GuestFn f_0abcc40_original;

static u64 corner_side(u64 side) {
    u64 level = option(SET_CORNER_SHADE);
    return (u32)side * 2 / (level < 2 ? 4 : level > 2 ? 2 : 3);
}

GUEST Ret f_0abcc40(u64 targets, u64 heap, u64 rdx, u64 target, u64 width, u64 height, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if ((u32)target == CORNER_SHADE || (u32)target == CORNER_BLUR) width = corner_side(width), height = corner_side(height);
    scene_target_size(target, &width, &height);
    Ret made = f_0abcc40_original(targets, heap, rdx, target, width, height, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    sizes_placed();
    scene_target_made(targets, heap, rdx, target, width, height, rsp, c);
    return made;
}
