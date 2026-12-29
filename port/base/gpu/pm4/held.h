#pragma once

#include <vector>

#include "numbers.h"
#include "render.h"

struct Held {
    u64 at;
    const std::vector<u8> *bytes;
};

constexpr u32 HELD = 2 + SKIN_MOVES;

template <typename Stage>
const std::vector<u8> *held_at(const Stage &stage, u64 at) {
    for (const Held &held : stage.held)
        if (held.bytes && held.at == at) return held.bytes;
    return nullptr;
}
