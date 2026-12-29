#include "blocks.h"

#include <string.h>

enum { TEXELS = BLOCK_SIDE * BLOCK_SIDE };

static void ends(const u8 *values, u32 *low, u32 *high) {
    *low = 255, *high = 0;
    for (u32 k = 0; k < TEXELS; ++k) {
        if (values[k] < *low) *low = values[k];
        if (values[k] > *high) *high = values[k];
    }
}

static u32 step_of(u32 value, u32 low, u32 high, u32 steps) { return value <= low ? steps : ((high - value) * steps + (high - low) / 2) / (high - low); }

static u16 narrow(u32 grey) { return (u16)((grey >> 3) << 11 | (grey >> 2) << 5 | grey >> 3); }

void block_grey(u8 *out, const u8 *values) {
    static const u32 codes[] = {0, 2, 3, 1};
    u32 low, high, codes_all = 0;
    ends(values, &low, &high);
    u16 pair[2] = {narrow(high), narrow(low)};
    for (u32 k = 0; k < TEXELS && pair[0] != pair[1]; ++k) codes_all |= codes[step_of(values[k], low, high, 3)] << 2 * k;
    memcpy(out, pair, 4);
    memcpy(out + 4, &codes_all, 4);
}

void block_cover(u8 *out, const u8 *values) {
    static const u64 codes[] = {0, 2, 3, 4, 5, 6, 7, 1};
    u32 low, high;
    ends(values, &low, &high);
    u64 block = high | low << 8;
    for (u32 k = 0; k < TEXELS && low != high; ++k) block |= codes[step_of(values[k], low, high, 7)] << (16 + 3 * k);
    memcpy(out, &block, 8);
}
