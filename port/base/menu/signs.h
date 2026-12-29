#pragma once

#include "guest.h"

enum { SIGN_SIDE = 128, SIGN_LIGHT = 198 };

typedef struct {
    u8 grey, alpha;
} Tone;

void sign_draw(Tone *to, u32 row, u32 width, u32 height, u32 letter, float size);
