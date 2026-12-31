#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    ICON_CROSS, ICON_CIRCLE, ICON_SQUARE, ICON_TRIANGLE, ICON_L1, ICON_R1, ICON_L2, ICON_R2, ICON_OPTIONS, ICON_TOUCHPAD, ICON_L3, ICON_R3, ICON_LEFT_STICK, ICON_RIGHT_STICK, ICON_PAD,
    ICON_PAD_UP, ICON_PAD_DOWN, ICON_PAD_LEFT, ICON_PAD_RIGHT, ICON_PAD_ACROSS, ICON_PAD_ALONG, ICON_CONSOLE
} Icon;
typedef enum { PAINT_PLAIN, PAINT_COLOUR, PAINT_COVER, PAINT_BC3, PAINT_BC3_PACK } Paint;

typedef struct {
    Icon icon;
    uint16_t x, y, width, height;
} IconCell;

typedef struct {
    uint64_t print;
    const IconCell *cells;
    uint16_t cell_count, width, height;
    Paint paint;
    float scale;
    bool upside_down;
} IconPicture;

extern const IconPicture game_icons[];
extern const uint32_t game_icon_count;
