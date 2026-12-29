#pragma once

#include "numbers.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MAX_LEVELS = 16 };

typedef struct {
    u32 width, height, depth, pitch, levels, layers, bits, tile_mode, bank_swizzle;
    bool block, pow2, volume;
} Surface;

typedef struct {
    u32 columns, rows, pitch, height, slices;
    u64 offset, slice_size;
    bool macro;
} Level;

static inline bool surface_is_point(const Surface *surface) {
    return surface->width == 1 && surface->height == 1 && surface->levels == 1 && surface->layers == 1 && !surface->volume;
}

u32 format_bits(u32 data_format);
bool format_block(u32 data_format);
u64 surface_layout(const Surface *surface, Level *levels);
void surface_read(const Surface *surface, const Level *level, const u8 *tiled, u32 slice, u8 *linear, u64 row);
void surface_write(const Surface *surface, const Level *level, u8 *tiled, u32 slice, const u8 *linear, u64 row);
void surface_write_rows(const Surface *surface, const Level *level, u8 *tiled, u32 slice, const u8 *linear, u64 row, u32 first, u32 count);

#ifdef __cplusplus
}
#endif
