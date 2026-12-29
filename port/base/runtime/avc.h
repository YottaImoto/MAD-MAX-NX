#pragma once

#include "guest.h"

#include <stdbool.h>

typedef struct {
    u32 frame_bits, order_bits, kind;
    bool planes, frames_only;
    i32 previous_high, previous_low;
    u64 base, last, current;
} AvcOrder;

u64 avc_order(AvcOrder *order, const u8 *data, u64 size);
