#pragma once

#include <string.h>

#include "../pm4/numbers.h"
#include "gcn_recompiler.h"

static inline void walk_copy(u32 *to, const void *from, u32 count) {
    const u8 *next = (const u8 *)from;
    for (; count >= 4; count -= 4, to += 4, next += 16) memcpy(to, next, 16);
    for (; count; --count, ++to, next += 4) memcpy(to, next, 4);
}

template <typename Calm, typename Read>
void walk(const gcn_walk_step *steps, size_t count, const u32 *user, u32 *flat, Calm calm, Read read) {
    constexpr u64 ADDRESS = 0xFFFFFFFFFFFF;
    u64 places[GCN_WALK_PLACES];
    for (const gcn_walk_step *step = steps; step < steps + count; ++step) {
        u64 at = step->source ? places[step->source] + step->from * 4ull : 0;
        if (step->count) {
            u32 *to = flat + step->to;
            if (calm(at, step->count * 4ull)) walk_copy(to, (const void *)at, step->count);
            else if (!read(at, to, step->count * 4ull))
                for (u32 k = 0; k < step->count; ++k)
                    if (!read(at + 4ull * k, to + k, 4)) to[k] = 0;
            continue;
        }
        u64 next = 0;
        if (!step->source) memcpy(&next, user + step->from, sizeof next);
        else if (calm(at, sizeof next)) memcpy(&next, (const void *)at, sizeof next);
        else if (!read(at, &next, sizeof next)) next = 0;
        next &= ADDRESS;
        __builtin_prefetch((const void *)(next + step->first * 4ull));
        places[step->to] = next;
    }
}
