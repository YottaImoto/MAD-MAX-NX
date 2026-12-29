#pragma once

#include "settings.h"

struct Ways {
    bool far, fills, shadows, waits, cache, images, compute, pixels, skins, sooner, cloth, direct, ahead, swaps, lends;
    u32 narrow;
};

inline Ways ways;

inline void ways_read(void) {
    ways = {
        .far = option(SET_SKIP_FAR) != 0,
        .fills = option(SET_SKIP_FILLS) != 0,
        .shadows = option(SET_PLAIN_SHADOWS) != 0,
        .waits = option(SET_LIGHT_WAITS) != 0,
        .cache = option(SET_LIGHT_CACHE) != 0,
        .images = option(SET_KEEP_IMAGES) != 0,
        .compute = option(SET_FAST_COMPUTE) != 0,
        .pixels = option(SET_FAST_PIXELS) != 0,
        .skins = option(SET_LATE_SKINNING) != 0,
        .sooner = option(SET_LATE_SOONER) != 0,
        .cloth = option(SET_LATE_CLOTH) != 0,
        .direct = option(SET_SKIP_LAST_COPY) != 0,
        .ahead = option(SET_FETCH_AHEAD) != 0,
        .swaps = option(SET_SWAP_COPIES) != 0,
        .lends = option(SET_LEND_DEPTH) != 0,
        .narrow = (u32)option(SET_NARROW_WAITS),
    };
}
