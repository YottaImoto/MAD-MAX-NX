#include "tiling.h"

#include <string.h>

enum { LINEAR_GENERAL, LINEAR_ALIGNED, MICRO_THIN, MICRO_THICK, MACRO_THIN, PRT_THIN, PRT_MACRO_THIN, MACRO_THICK, MACRO_XTHICK, PRT_THICK, PRT_MACRO_THICK, PRT_3D_THIN, VOLUME_THIN, VOLUME_THICK, VOLUME_XTHICK, PRT_3D_THICK };
enum { ORDER_DISPLAY, ORDER_THIN, ORDER_DEPTH, ORDER_ROTATED, ORDER_THICK };
enum { TILE = 8, PIPES = 8, PIPE_BITS = 3, INTERLEAVE_BITS = 8, PIECES = 32 };

typedef struct {
    u8 array, order, narrow_pipes, thickness;
    u16 split;
    u8 samples;
} Mode;

static const Mode modes[32] = {
    [0] = {MACRO_THIN, ORDER_DEPTH, 0, 1, 64, 1},      [1] = {MACRO_THIN, ORDER_DEPTH, 0, 1, 128, 1},    [2] = {MACRO_THIN, ORDER_DEPTH, 0, 1, 256, 1},
    [3] = {MACRO_THIN, ORDER_DEPTH, 0, 1, 512, 1},     [4] = {MACRO_THIN, ORDER_DEPTH, 0, 1, 1024, 1},   [5] = {MICRO_THIN, ORDER_DEPTH, 0, 1, 64, 1},
    [6] = {PRT_MACRO_THIN, ORDER_DEPTH, 0, 1, 256, 1}, [7] = {PRT_MACRO_THIN, ORDER_DEPTH, 0, 1, 1024, 1}, [8] = {LINEAR_ALIGNED, ORDER_DISPLAY, 0, 1, 64, 1},
    [9] = {MICRO_THIN, ORDER_DISPLAY, 0, 1, 64, 1},    [10] = {MACRO_THIN, ORDER_DISPLAY, 0, 1, 0, 2},   [11] = {PRT_THIN, ORDER_DISPLAY, 1, 1, 0, 2},
    [12] = {PRT_MACRO_THIN, ORDER_DISPLAY, 0, 1, 0, 2}, [13] = {MICRO_THIN, ORDER_THIN, 0, 1, 0, 1},     [14] = {MACRO_THIN, ORDER_THIN, 0, 1, 0, 2},
    [15] = {VOLUME_THIN, ORDER_THIN, 1, 1, 0, 2},      [16] = {PRT_THIN, ORDER_THIN, 1, 1, 0, 2},        [17] = {PRT_MACRO_THIN, ORDER_THIN, 0, 1, 0, 2},
    [18] = {PRT_3D_THIN, ORDER_THIN, 0, 1, 0, 2},      [19] = {MICRO_THICK, ORDER_THICK, 0, 4, 0, 1},    [20] = {MACRO_THICK, ORDER_THICK, 0, 4, 0, 1},
    [21] = {VOLUME_THICK, ORDER_THICK, 1, 4, 0, 1},    [22] = {PRT_THICK, ORDER_THICK, 1, 4, 0, 1},      [23] = {PRT_MACRO_THICK, ORDER_THICK, 0, 4, 0, 1},
    [24] = {PRT_3D_THICK, ORDER_THICK, 1, 4, 0, 1},    [25] = {MACRO_XTHICK, ORDER_THICK, 0, 8, 0, 1},   [26] = {VOLUME_XTHICK, ORDER_THICK, 1, 8, 0, 1},
    [31] = {LINEAR_GENERAL, ORDER_DISPLAY, 0, 1, 64, 1},
};

static const u8 bank_heights[16] = {4, 2, 1, 1, 1, 1, 1, 1, 8, 4, 2, 1, 1, 1, 1, 1};
static const u8 bank_counts[16] = {16, 16, 16, 16, 8, 4, 2, 2, 16, 16, 16, 16, 8, 4, 2, 2};
static const u8 aspects[16] = {4, 2, 2, 2, 1, 1, 1, 1, 4, 4, 2, 2, 1, 1, 1, 1};

typedef struct {
    Mode mode;
    u32 bytes, tile_bytes, split, bank_height, banks, bank_bits, aspect, width, height;
} Macro;

static u32 least(u32 a, u32 b) { return a < b ? a : b; }
static u32 most(u32 a, u32 b) { return a > b ? a : b; }
static u32 above(u32 value, u32 step) { return (value + step - 1) / step * step; }
static u32 power(u32 value) { return value < 2 ? 1 : 1u << (32 - __builtin_clz(value - 1)); }
static u32 bit(u32 value, u32 at) { return value >> at & 1; }
static u32 digits(u32 value) { return 31 - (u32)__builtin_clz(value); }

u32 format_bits(u32 data_format) {
    static const u8 bits[64] = {
        [1] = 8, [2] = 16, [3] = 16, [4] = 32, [5] = 32, [6] = 32, [7] = 32, [8] = 32, [9] = 32, [10] = 32, [11] = 64, [12] = 64, [13] = 96, [14] = 128,
        [16] = 16, [17] = 16, [18] = 16, [19] = 16, [20] = 32, [21] = 32, [22] = 64, [32] = 16, [33] = 16, [34] = 32, [35] = 64, [36] = 128, [37] = 128,
        [38] = 64, [39] = 128, [40] = 128, [41] = 128,
    };
    return bits[data_format & 63];
}
bool format_block(u32 data_format) { return data_format >= 35 && data_format <= 41; }

static bool is_macro(u32 array) { return array >= MACRO_THIN; }
static bool is_partial(u32 array) { return array == PRT_THIN || array == PRT_MACRO_THIN || array == PRT_THICK || array == PRT_MACRO_THICK || array == PRT_3D_THIN || array == PRT_3D_THICK; }

static Macro macro_of(const Surface *surface) {
    Mode mode = modes[surface->tile_mode & 31];
    Macro m = {.mode = mode, .bytes = surface->bits / 8, .tile_bytes = surface->bits * 8 * mode.thickness};
    m.split = least(1024, mode.order == ORDER_DEPTH ? mode.split : most(256, mode.samples * m.tile_bytes));
    u32 index = digits(least(m.split, m.tile_bytes) / 64) + (is_partial(mode.array) ? 8 : 0);
    m.bank_height = bank_heights[index];
    m.banks = bank_counts[index];
    m.bank_bits = digits(m.banks);
    m.aspect = aspects[index];
    m.width = TILE * PIPES * m.aspect;
    m.height = TILE * m.bank_height * m.banks / m.aspect;
    return m;
}

u64 surface_layout(const Surface *surface, Level *levels) {
    Mode mode = modes[surface->tile_mode & 31];
    Macro macro = is_macro(mode.array) ? macro_of(surface) : (Macro){0};
    u64 total = 0;
    for (u32 k = 0; k < surface->levels; ++k) {
        u32 pitch = surface->pitch >> k, height = surface->height >> k, slices = most(surface->volume ? surface->depth >> k : 1, 1), bits = surface->bits;
        u32 columns = most(surface->width >> k, 1), rows = most(height, 1);
        if (surface->block) pitch = (pitch + 3) / 4, height = (height + 3) / 4, columns = (columns + 3) / 4, rows = (rows + 3) / 4;
        pitch = most(pitch, 1);
        height = most(height, 1);
        u32 padded = slices;
        if (surface->pow2) pitch = power(pitch), height = power(height), padded = power(padded);
        Level level = {.columns = columns, .rows = rows, .slices = surface->volume ? slices : surface->layers, .offset = total};
        level.macro = is_macro(mode.array) && !surface->block && (!k || (pitch >= macro.width && height >= macro.height));
        if (mode.array == LINEAR_ALIGNED || mode.array == LINEAR_GENERAL) {
            u32 step = most(8, 64 / (bits / 8));
            pitch = above(pitch, step);
            while ((u64)pitch * height % most(64, 256 / (bits / 8))) pitch += step;
        } else if (level.macro) {
            pitch = above(pitch, macro.width);
            height = above(height, macro.height);
            padded = above(padded, mode.thickness);
        } else {
            pitch = above(pitch, TILE);
            height = above(height, TILE);
            padded = above(padded, mode.thickness);
            while ((u64)pitch * height * bits / 8 * mode.thickness % 256) pitch += TILE;
        }
        level.pitch = pitch;
        level.height = height;
        level.slice_size = (u64)pitch * height * bits / 8;
        levels[k] = level;
        total += level.slice_size * padded * (surface->volume ? 1 : surface->layers);
    }
    return total;
}

static u32 element_index(const Mode *mode, u32 bits, u32 x, u32 y, u32 z) {
    u32 x0 = bit(x, 0), x1 = bit(x, 1), x2 = bit(x, 2), y0 = bit(y, 0), y1 = bit(y, 1), y2 = bit(y, 2), z0 = bit(z, 0), z1 = bit(z, 1);
    if (mode->order == ORDER_DISPLAY) {
        switch (bits) {
        case 8: return x0 | x1 << 1 | x2 << 2 | y1 << 3 | y0 << 4 | y2 << 5;
        case 16: return x0 | x1 << 1 | x2 << 2 | y0 << 3 | y1 << 4 | y2 << 5;
        case 32: return x0 | x1 << 1 | y0 << 2 | x2 << 3 | y1 << 4 | y2 << 5;
        case 64: return x0 | y0 << 1 | x1 << 2 | x2 << 3 | y1 << 4 | y2 << 5;
        default: return y0 | x0 << 1 | x1 << 2 | x2 << 3 | y1 << 4 | y2 << 5;
        }
    }
    if (mode->order != ORDER_THICK) return x0 | y0 << 1 | x1 << 2 | y1 << 3 | x2 << 4 | y2 << 5;
    u32 index = bits <= 16   ? x0 | y0 << 1 | x1 << 2 | y1 << 3 | z0 << 4 | z1 << 5
                : bits == 32 ? x0 | y0 << 1 | x1 << 2 | z0 << 3 | y1 << 4 | z1 << 5
                             : x0 | y0 << 1 | z0 << 2 | x1 << 3 | y1 << 4 | z1 << 5;
    index |= x2 << 6 | y2 << 7;
    return mode->thickness == 8 ? index | bit(z, 2) << 8 : index;
}

static u64 macro_tile(const Surface *surface, const Macro *m, const Level *level, u32 x, u32 y, u32 slice, u32 part, u32 inside) {
    u32 parts = m->mode.thickness == 1 && m->tile_bytes > m->split ? m->tile_bytes / m->split : 1, tile_bytes = m->tile_bytes / parts;
    u32 group = slice / m->mode.thickness, across = level->pitch / m->width;
    u64 macro_bytes = (u64)tile_bytes * (m->width / TILE) * (m->height / TILE) / (PIPES * m->banks);
    u64 total = across * (u64)(level->height / m->height) * macro_bytes * (part + (u64)parts * group) + ((u64)(y / m->height) * across + x / m->width) * macro_bytes;
    total += (u64)(y / TILE % m->bank_height) * tile_bytes + inside;
    if (is_partial(m->mode.array)) x %= m->width, y %= m->height;
    u32 tx = x / TILE, ty = y / TILE;
    u32 pipe = m->mode.narrow_pipes ? (bit(tx, 1) ^ bit(ty, 0) ^ bit(tx, 2)) | (bit(tx, 0) ^ bit(ty, 1)) << 1 | (bit(tx, 2) ^ bit(ty, 2)) << 2
                                    : (bit(tx, 0) ^ bit(ty, 0) ^ bit(tx, 1)) | (bit(tx, 1) ^ bit(ty, 1)) << 1 | (bit(tx, 2) ^ bit(ty, 2)) << 2;
    bool volume = m->mode.array >= VOLUME_THIN && m->mode.array <= VOLUME_XTHICK;
    if (volume) pipe ^= (PIPES / 2 - 1) * group & (PIPES - 1);
    u32 bx = tx / PIPES, by = ty / m->bank_height, bank;
    switch (m->banks) {
    case 16: bank = (bit(bx, 0) ^ bit(by, 3)) | (bit(bx, 1) ^ bit(by, 2) ^ bit(by, 3)) << 1 | (bit(bx, 2) ^ bit(by, 1)) << 2 | (bit(bx, 3) ^ bit(by, 0)) << 3; break;
    case 8: bank = (bit(bx, 0) ^ bit(by, 2)) | (bit(bx, 1) ^ bit(by, 1) ^ bit(by, 2)) << 1 | (bit(bx, 2) ^ bit(by, 0)) << 2; break;
    case 4: bank = (bit(bx, 0) ^ bit(by, 1)) | (bit(bx, 1) ^ bit(by, 0)) << 1; break;
    default: bank = bit(bx, 0) ^ bit(by, 0);
    }
    u32 turn = m->mode.array == MACRO_THIN || m->mode.array == MACRO_THICK || m->mode.array == MACRO_XTHICK ? (m->banks / 2 - 1) * group : volume ? (PIPES / 2 - 1) * group / PIPES : 0;
    bank ^= surface->bank_swizzle + turn;
    if (m->mode.array == MACRO_THIN || m->mode.array == VOLUME_THIN || m->mode.array == PRT_MACRO_THIN || m->mode.array == PRT_3D_THIN) bank ^= (m->banks / 2 + 1) * part;
    bank &= m->banks - 1;
    return (total & 255) | (u64)pipe << INTERLEAVE_BITS | (u64)bank << (INTERLEAVE_BITS + PIPE_BITS) | total >> INTERLEAVE_BITS << (INTERLEAVE_BITS + PIPE_BITS + m->bank_bits);
}

static inline __attribute__((always_inline)) void element_copy(u8 *to, const u8 *from, u32 bytes) {
    switch (bytes) {
    case 1: *to = *from; break;
    case 2: memcpy(to, from, 2); break;
    case 4: memcpy(to, from, 4); break;
    case 8: memcpy(to, from, 8); break;
    default: memcpy(to, from, 16);
    }
}

static inline __attribute__((always_inline)) void walk(const Surface *surface, const Level *level, u8 *tiled, u32 slice, u8 *linear, u64 row, u32 first, u32 count, bool store) {
    Mode mode = modes[surface->tile_mode & 31];
    u32 bytes = surface->bits / 8;
    tiled += level->offset;
    if (mode.array <= LINEAR_ALIGNED) {
        tiled += level->slice_size * slice;
        for (u32 y = first; y < first + count; ++y) {
            u8 *a = tiled + (u64)y * level->pitch * bytes, *b = linear + (y - first) * row;
            if (store) memcpy(a, b, (u64)level->columns * bytes);
            else memcpy(b, a, (u64)level->columns * bytes);
        }
        return;
    }
    Macro m = macro_of(surface);
    u32 part_bytes = level->macro && mode.thickness == 1 && m.tile_bytes > m.split ? m.split : m.tile_bytes;
    u32 piece = level->macro ? least(part_bytes, 1 << INTERLEAVE_BITS) : m.tile_bytes, pieces = m.tile_bytes / piece;
    struct {
        u16 base, delta;
    } offsets[TILE * TILE];
    for (u32 k = 0; k < TILE * TILE; ++k) {
        u32 off = element_index(&mode, surface->bits, k % TILE, k / TILE, slice) * bytes;
        offsets[k].base = (u16)(off / piece);
        offsets[k].delta = (u16)(off % piece);
    }
    for (u32 y = first; y < first + count; y += TILE) {
        for (u32 x = 0; x < level->columns; x += TILE) {
            u8 *bases[PIECES];
            for (u32 k = 0; k < pieces; ++k)
                bases[k] = tiled + (level->macro ? macro_tile(surface, &m, level, x, y, slice, k * piece / part_bytes, k * piece % part_bytes)
                                                 : level->slice_size * mode.thickness * (slice / mode.thickness) + ((u64)(y / TILE) * (level->pitch / TILE) + x / TILE) * m.tile_bytes);
            u32 wide = least(TILE, level->columns - x), tall = least(TILE, first + count - y);
            for (u32 v = 0; v < tall; ++v) {
                u8 *line = linear + (y - first + v) * row + (u64)x * bytes;
                for (u32 h = 0; h < wide; ++h) {
                    u32 i = v * TILE + h;
                    u8 *at = bases[offsets[i].base] + offsets[i].delta;
                    if (store) element_copy(at, line + h * bytes, bytes);
                    else element_copy(line + h * bytes, at, bytes);
                }
            }
        }
    }
}

void surface_read(const Surface *surface, const Level *level, const u8 *tiled, u32 slice, u8 *linear, u64 row) {
    walk(surface, level, (u8 *)tiled, slice, linear, row, 0, level->rows, false);
}
void surface_write(const Surface *surface, const Level *level, u8 *tiled, u32 slice, const u8 *linear, u64 row) {
    surface_write_rows(surface, level, tiled, slice, linear, row, 0, level->rows);
}
void surface_write_rows(const Surface *surface, const Level *level, u8 *tiled, u32 slice, const u8 *linear, u64 row, u32 first, u32 count) {
    walk(surface, level, tiled, slice, (u8 *)linear, row, first, count, true);
}
