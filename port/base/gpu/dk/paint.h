#pragma once

#include "calls.h"

#include "../stretch/stretch.h"

struct PaintTarget {
    DkImageView (*view)(u64 detail);
    u64 detail;
};

enum PaintName : u64 { PAINT_NONE, PAINT_EASU, PAINT_RCAS, PAINT_MAKO, PAINT_EDGES, PAINT_WEIGHTS, PAINT_BLEND, PAINT_BETWEEN, PAINT_SIGNS, PAINT_COPY };

struct Paint {
    PaintName name;
    const DkShader *shader;
    StretchSizes sizes;
    u32 width, height;
    u32 pictures;
    DkResHandle from[3];
    PaintTarget to[2], mask;
    float depth;
    bool marks, clears;
};

void paint_start(void);
u32 paint_sampler(void);
PaintTarget paint_image(const DkImage *image);
void paint_wait(void);
void paint(const Paint &what);
void paint_end(void);
