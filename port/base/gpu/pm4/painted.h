#pragma once

#include <algorithm>

#include "numbers.h"
#include "tiling.h"

class Painted {
    static constexpr u32 LAYERS = 64;

    u64 layers[MAX_LEVELS];

public:
    void add(u32 level, u32 first, u32 count) { layers[level] |= first + count > LAYERS ? ~0ull : ~0ull >> (LAYERS - count) << first; }
    void add(u32 level) { layers[level] = ~0ull; }
    void all(void) { std::fill_n(layers, MAX_LEVELS, ~0ull); }
    bool has(u32 level, u32 layer) const { return layer >= LAYERS || layers[level] >> layer & 1; }
};
