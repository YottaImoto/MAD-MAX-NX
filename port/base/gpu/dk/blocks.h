#pragma once

#include "dk.h"

enum MemoryKind : u32 { MEMORY_GAME, MEMORY_COMMANDS, MEMORY_UPLOAD, MEMORY_PICTURES, MEMORY_CODE, MEMORY_PICTURE_LIST, MEMORY_SAMPLER_LIST, MEMORY_OTHER, MEMORY_LIBRARY };

struct Memory {
    DkGpuAddr gpu;
    const u8 *cpu;
    u64 size;
    MemoryKind kind;
};

void memory_add(DkMemBlock block, u64 size, MemoryKind kind);
void blocks_batch(u64 number);
std::vector<Memory> blocks_now(void);
void block_print(DkGpuAddr at);
