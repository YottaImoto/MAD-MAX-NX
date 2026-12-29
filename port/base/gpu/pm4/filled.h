#pragma once

#include <iterator>
#include <map>

#include "render.h"

const void *guest_latest(u64 at, u64 size);

class Filled {
    struct Range {
        u64 size;
        u32 value;
    };

    std::map<u64, Range> ranges;
    u64 mappings = 0;

    static bool is_kept(u64 at, u64 size, u32 value) {
        constexpr u64 LOOKS = 64;
        if (guest_latest(at, size) != (const void *)at) return true;
        const u32 *words = (const u32 *)at;
        u64 count = size / 4, step = count / LOOKS ? count / LOOKS : 1;
        for (u64 k = 0; k < count; k += step)
            if (words[k] != value) return false;
        return words[count - 1] == value;
    }

    const Range *covering(u64 at, u64 size) {
        if (mappings != guest_mappings_version()) ranges.clear();
        mappings = guest_mappings_version();
        auto k = ranges.upper_bound(at);
        if (k == ranges.begin()) return nullptr;
        --k;
        return at + size <= k->first + k->second.size ? &k->second : nullptr;
    }

public:
    u64 left_out = 0;

    void wrote(u64 at, u64 size) {
        auto k = ranges.upper_bound(at);
        if (k != ranges.begin() && std::prev(k)->first + std::prev(k)->second.size > at) --k;
        while (k != ranges.end() && k->first < at + size) k = ranges.erase(k);
    }

    void add(u64 at, u64 size, u32 value) {
        wrote(at, size);
        ranges[at] = {size, value};
    }

    bool holds(u64 at, u64 size, u32 value) {
        const Range *range = covering(at, size);
        return range && range->value == value && is_kept(at, size, value) && ++left_out;
    }

    bool copied(u64 from, u64 size, u32 *value) {
        const Range *range = covering(from, size);
        if (!range || !is_kept(from, size, range->value)) return false;
        *value = range->value;
        return true;
    }
};
