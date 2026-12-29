#pragma once

#include "paint.h"

void stretch_start(void);
bool stretch_images(Image *from, Image *to);
void stretch(u32 kind, u32 from, u32 width, u32 height, PaintTarget to);
