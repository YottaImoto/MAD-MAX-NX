#pragma once

#include <unordered_set>

#include "gcn_recompiler.h"
#include "render.h"

template <typename Stage>
bool shared_unsized(const Stage &stage, const u32 *groups) {
    static std::unordered_set<u64> told;
    if (groups) return false;
    for (const gcn_buffer_binding &binding : stage.shader->buffers) {
        if (binding.type != GCN_BUFFER_SHARED_MEMORY) continue;
        u64 hash = stage.shader->info.pgm_hash;
        if (told.insert(hash).second) say("shader %016llx shares memory in a buffer and the GPU chooses its groups, left out", hash);
        return true;
    }
    return false;
}
