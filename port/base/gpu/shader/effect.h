#pragma once

#include <utility>

#include "../pm4/render.h"
#include "settings.h"

template <typename Find>
bool effect_skip(u64 hash, const u32 *flat, Find find) {
    static bool off, broken, empty;
    static u64 address, size;
    EffectStep step = gpu_effect_step(hash);
    if (step == EFFECT_NONE) return false;
    if (step == EFFECT_FIRST) {
        bool before = std::exchange(empty, gpu_effect_empty(flat));
        off = !broken && option(SET_SKIP_EMPTY_EFFECTS) && before && empty;
    }
    if (!off || step == EFFECT_FIRST || step == EFFECT_INSIDE) return off;
    auto *image = find(step == EFFECT_LAST);
    if (step == EFFECT_SOURCE && image) return address = image->address, size = image->bytes, true;
    off = false;
    if (image && images_copy(image->address, address, size)) return true;
    broken = true;
    say("an empty effect cannot be passed by: no picture to copy at shader %#llx", hash);
    return false;
}
