#pragma once

#include "guest.h"

typedef struct {
    u32 *pixels, width, height;
} Canvas;

void canvas_fill(const Canvas *to, u32 x, u32 y, u32 width, u32 height, u32 colour);
u32 canvas_text(const Canvas *to, u32 x, u32 baseline, u32 size, u32 colour, const char *text);
u32 canvas_lines(const Canvas *to, u32 x, u32 baseline, u32 width, u32 size, u32 colour, const char *text);
u32 text_width(u32 size, const char *text);
