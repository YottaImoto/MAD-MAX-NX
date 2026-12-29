#include "avc.h"

typedef struct {
    const u8 *at, *end;
    u32 bit, zeros;
} Bits;

static u32 one(Bits *bits) {
    if (bits->at >= bits->end) return 0;
    u32 value = *bits->at >> (7 - bits->bit) & 1;
    if (++bits->bit == 8) {
        bits->zeros = *bits->at ? 0 : bits->zeros + 1;
        bits->bit = 0;
        if (++bits->at < bits->end && bits->zeros >= 2 && *bits->at == 3) ++bits->at, bits->zeros = 0;
    }
    return value;
}

static u32 many(Bits *bits, u32 count) {
    u32 value = 0;
    while (count--) value = value << 1 | one(bits);
    return value;
}

static u32 golomb(Bits *bits) {
    u32 zeros = 0;
    while (zeros < 31 && !one(bits) && bits->at < bits->end) ++zeros;
    return (1u << zeros) - 1 + many(bits, zeros);
}

static void sequence(AvcOrder *order, Bits bits) {
    u32 profile = many(&bits, 8);
    many(&bits, 16);
    golomb(&bits);
    order->planes = false;
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244) {
        u32 chroma = golomb(&bits);
        if (chroma == 3) order->planes = one(&bits);
        golomb(&bits);
        golomb(&bits);
        one(&bits);
        if (one(&bits)) {
            for (u32 list = 0; list < (chroma == 3 ? 12u : 8u); ++list) {
                if (!one(&bits)) continue;
                i32 last = 8, next = 8;
                for (u32 k = 0; k < (list < 6 ? 16u : 64u); ++k) {
                    if (next) {
                        u32 code = golomb(&bits);
                        next = (last + (code & 1 ? (i32)(code + 1) / 2 : -(i32)(code / 2)) + 256) % 256;
                    }
                    last = next ? next : last;
                }
            }
        }
    }
    order->frame_bits = golomb(&bits) + 4;
    order->kind = golomb(&bits);
    if (order->kind == 0) order->order_bits = golomb(&bits) + 4;
    if (order->kind == 1) {
        one(&bits);
        golomb(&bits);
        golomb(&bits);
        for (u32 count = golomb(&bits); count; --count) golomb(&bits);
    }
    golomb(&bits);
    one(&bits);
    golomb(&bits);
    golomb(&bits);
    order->frames_only = one(&bits);
}

static void slice(AvcOrder *order, Bits bits, bool key, bool reference) {
    golomb(&bits);
    golomb(&bits);
    golomb(&bits);
    if (order->planes) many(&bits, 2);
    many(&bits, order->frame_bits);
    if (!order->frames_only && one(&bits)) one(&bits);
    if (key) {
        golomb(&bits);
        order->previous_high = order->previous_low = 0;
        order->base = order->last + 1;
    }
    if (order->kind) {
        order->current = ++order->last;
        return;
    }
    i32 low = (i32)many(&bits, order->order_bits), whole = 1 << order->order_bits, high = order->previous_high;
    if (low < order->previous_low && order->previous_low - low >= whole / 2) high += whole;
    else if (low > order->previous_low && low - order->previous_low > whole / 2) high -= whole;
    if (reference) order->previous_high = high, order->previous_low = low;
    order->current = order->base + (u64)(high + low);
    order->last = order->current > order->last ? order->current : order->last;
}

u64 avc_order(AvcOrder *order, const u8 *data, u64 size) {
    const u8 *end = data + size;
    for (const u8 *at = data; at + 4 < end; ++at) {
        if (at[0] || at[1] || at[2] != 1) continue;
        u32 kind = at[3] & 31;
        Bits bits = {at + 4, end, 0, 0};
        if (kind == 7) sequence(order, bits);
        if (kind == 1 || kind == 5) {
            slice(order, bits, kind == 5, at[3] >> 5 & 3);
            break;
        }
    }
    return order->current;
}
