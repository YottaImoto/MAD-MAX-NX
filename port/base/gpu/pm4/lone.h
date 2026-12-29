#pragma once

#include "render.h"

inline void lone_check(u64 hash, const u32 *groups, const u32 *size) {
    static bool told;
    if (told || !gpu_shader_lone(hash)) return;
    u32 count = groups ? 1 : 0;
    for (u32 k = 0; k < 3 && groups; ++k) count *= groups[3] >> 5 & 1 ? (groups[k] + size[k] - 1) / size[k] : groups[k];
    if (count == 1) return;
    told = true;
    say("shader %#llx may stop the GPU: it was checked for one group, the game asks for %u (0 is unknown)", hash, count);
}
