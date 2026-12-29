#include "icons.h"
#include "panel.h"

#include <stdlib.h>
#include <string.h>

#include "../gpu/pm4/render.h"
#include "blocks.h"
#include "menu.h"
#include "signs.h"

enum { PICTURES = 48, TOLD = 8 };

static const struct {
    u16 letter;
    float size;
} signs[] = {
    [ICON_CROSS] = {0xE005, 96},
    [ICON_CIRCLE] = {0xE007, 96},
    [ICON_SQUARE] = {0xE01B, 96},
    [ICON_TRIANGLE] = {0xE019, 96},
    [ICON_L1] = {0xE00B, 96},
    [ICON_R1] = {0xE011, 96},
    [ICON_L2] = {0xE01D, 96},
    [ICON_R2] = {0xE01F, 96},
    [ICON_OPTIONS] = {0xE00F, 96},
    [ICON_TOUCHPAD] = {0xE00D, 96},
    [ICON_L3] = {0xE05E, 98},
    [ICON_R3] = {0xE066, 98},
    [ICON_LEFT_STICK] = {0xE05A, 104},
    [ICON_RIGHT_STICK] = {0xE062, 104},
    [ICON_PAD] = {0xE039, 132},
    [ICON_PAD_UP] = {0xE03D, 132},
    [ICON_PAD_DOWN] = {0xE034, 132},
    [ICON_PAD_LEFT] = {0xE038, 132},
    [ICON_PAD_RIGHT] = {0xE03B, 132},
    [ICON_PAD_ACROSS] = {0xE036, 132},
    [ICON_PAD_ALONG] = {0xE03F, 132},
    [ICON_CONSOLE] = {0xE000, 94},
};

static Tone *cells_draw(const IconPicture *picture) {
    static Tone *drawn;
    static u32 room;
    u32 size = (u32)picture->width * picture->height;
    if (room < size) free(drawn), drawn = malloc(size * sizeof *drawn), room = size;
    memset(drawn, 0, size * sizeof *drawn);
    for (const IconCell *cell = picture->cells; cell < picture->cells + picture->cell_count; ++cell)
        sign_draw(drawn + cell->y * picture->width + cell->x, picture->width, cell->width, cell->height, signs[cell->icon].letter, signs[cell->icon].size * picture->scale);
    return drawn;
}

static void plain_paint(const IconPicture *picture, const Tone *drawn, u8 *pixels, u64 row) {
    for (const IconCell *cell = picture->cells; cell < picture->cells + picture->cell_count; ++cell)
        for (u32 y = cell->y; y < (u32)cell->y + cell->height; ++y)
            for (u32 x = cell->x; x < (u32)cell->x + cell->width; ++x) {
                Tone tone = drawn[y * picture->width + x];
                memcpy(pixels + y * row + x * 4ull, &(u32){(u32)tone.alpha << 24 | tone.grey * 0x10101u}, 4);
            }
}

static u32 least(u32 a, u32 b) { return a < b ? a : b; }

static u32 side_of(u32 side, u32 level) { return side >> level ? side >> level : 1; }

static u8 shrunk(const IconPicture *picture, const Tone *drawn, u32 level, u32 x, u32 y) {
    u32 wide = side_of(picture->width, level), tall = side_of(picture->height, level), across = picture->width / wide, along = picture->height / tall, sum = 0;
    x = least(x, wide - 1), y = least(y, tall - 1);
    if (picture->upside_down) y = tall - 1 - y;
    for (u32 v = 0; v < along; ++v)
        for (u32 h = 0; h < across; ++h) {
            Tone tone = drawn[(y * along + v) * picture->width + x * across + h];
            sum += picture->paint == PAINT_COVER ? tone.alpha : tone.grey;
        }
    sum /= across * along;
    return (u8)(picture->paint == PAINT_COVER ? sum : least(sum * (4 + least(level, 3)) / 4, SIGN_LIGHT));
}

static void blocks_paint(const IconPicture *picture, const Tone *drawn, u32 level, u8 *pixels, u64 row) {
    for (u32 y = 0; y < side_of(picture->height, level); y += BLOCK_SIDE)
        for (u32 x = 0; x < side_of(picture->width, level); x += BLOCK_SIDE) {
            u8 values[BLOCK_SIDE * BLOCK_SIDE], *out = pixels + y / BLOCK_SIDE * row + x / BLOCK_SIDE * BLOCK_BYTES;
            for (u32 k = 0; k < sizeof values; ++k) values[k] = shrunk(picture, drawn, level, x + k % BLOCK_SIDE, y + k / BLOCK_SIDE);
            if (picture->paint == PAINT_COVER) block_cover(out, values);
            else block_grey(out, values);
        }
}

static u64 places[PICTURES];

static u64 bytes_of(const IconPicture *picture) { return (u64)picture->width * picture->height * (picture->paint == PAINT_PLAIN ? 8 : 1) / 2; }

void icons_changed(void) {
    for (u32 k = 0; k < game_icon_count; ++k)
        if (places[k]) render_reload(places[k], bytes_of(&game_icons[k]));
}

static u64 print_of(u64 address, u64 bytes) {
    const u64 *words = (const u64 *)address;
    u64 hash = 0xCBF29CE484222325ull;
    for (u64 k = 0; k < bytes / 8; ++k) hash = (hash ^ words[k]) * 0x100000001B3ull;
    return hash;
}

static const IconPicture *picture_find(u64 address, u32 width, u32 height, u32 bits) {
    static u32 told;
    u64 print = 0;
    for (u32 k = 0; k < game_icon_count; ++k) {
        const IconPicture *picture = &game_icons[k];
        if (width != picture->width || height != picture->height || bits != (picture->paint == PAINT_PLAIN ? 32 : 64)) continue;
        if (!print) print = print_of(address, bytes_of(picture));
        if (print != picture->print) continue;
        places[k] = address;
        if (buttons_by_letter()) say("buttons: icons of the console drawn at %#llx, picture %u", address, k);
        return picture;
    }
    if (print && bits == 32 && told++ < TOLD) say("buttons: the picture at %#llx is not the one with the icons, its print is %#llx", address, print);
    return NULL;
}

void picture_loaded(u64 address, u32 level, u32 width, u32 height, u32 bits, u8 *pixels, u64 row) {
    static const IconPicture *found;
    static const Tone *drawn;
    static u64 found_at;
    static u32 last;
    if (address != found_at || level <= last) {
        found = picture_find(address, width, height, bits);
        if (found && buttons_by_letter()) drawn = cells_draw(found);
        found_at = address;
    }
    last = level;
    if (!found || found->width != width || found->height != height || !buttons_by_letter()) return;
    if (found->paint == PAINT_PLAIN) plain_paint(found, drawn, pixels, row);
    else blocks_paint(found, drawn, level, pixels, row);
}
