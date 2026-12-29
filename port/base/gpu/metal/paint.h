#pragma once

#include "metal.h"

#include "../stretch/stretch.h"

struct Paint {
    const char *text, *name;
    StretchSizes sizes;
    NSArray<id<MTLTexture>> *from, *to;
    id<MTLTexture> mask;
    float depth;
    bool marks, clears;
};

id<MTLTexture> paint_target(MTLPixelFormat format, NSUInteger width, NSUInteger height);
void paint(const Paint &what);
