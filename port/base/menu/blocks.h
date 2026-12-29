#pragma once

#include "guest.h"

enum { BLOCK_SIDE = 4, BLOCK_BYTES = 8 };

void block_grey(u8 *out, const u8 *values);
void block_cover(u8 *out, const u8 *values);
