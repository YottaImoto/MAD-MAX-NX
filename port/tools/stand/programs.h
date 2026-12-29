#pragma once

#include <stdint.h>

struct Found {
    uint64_t hash, whole;
    uint32_t variant, split, wide, buffers, textures, pictures, registers;
    bool known, fast, own;
};

Found program_at(uint64_t at);
