#include "signs.h"

#include <string.h>

#include "stb_truetype/stb_truetype.h"

enum { PLATE = 170, HALF = 128 };

extern const u8 sign_font[];

static const stbtt_fontinfo *font(void) {
    static stbtt_fontinfo about;
    if (!about.data) stbtt_InitFont(&about, sign_font, 0);
    return &about;
}

static void outside_find(const u8 *cover, u8 *outside, u32 width, u32 height) {
    static u16 waiting[SIGN_SIDE * SIGN_SIDE];
    u32 count = 0;
    memset(outside, 0, width * height);
    for (u32 k = 0; k < width * height; ++k)
        if ((k < width || k >= width * (height - 1) || k % width == 0 || k % width == width - 1) && cover[k] < HALF) outside[k] = 1, waiting[count++] = (u16)k;
    while (count) {
        u32 at = waiting[--count], x = at % width, y = at / width;
        const u32 near[] = {x ? at - 1 : at, x < width - 1 ? at + 1 : at, y ? at - width : at, y < height - 1 ? at + width : at};
        for (u32 k = 0; k < 4; ++k)
            if (!outside[near[k]] && cover[near[k]] < HALF) outside[near[k]] = 1, waiting[count++] = (u16)near[k];
    }
}

void sign_draw(Tone *to, u32 row, u32 width, u32 height, u32 letter, float size) {
    static u8 cover[SIGN_SIDE * SIGN_SIDE], outside[SIGN_SIDE * SIGN_SIDE];
    int glyph = stbtt_FindGlyphIndex(font(), (int)letter), left, top, right, bottom;
    float scale = stbtt_ScaleForMappingEmToPixels(font(), size);
    stbtt_GetGlyphBitmapBox(font(), glyph, scale, scale, &left, &top, &right, &bottom);
    u32 wide = (u32)(right - left), tall = (u32)(bottom - top), x = (width - wide) / 2, y = (height - tall) / 2;
    memset(cover, 0, width * height);
    stbtt_MakeGlyphBitmap(font(), cover + y * width + x, (int)wide, (int)tall, (int)width, scale, scale, glyph);
    outside_find(cover, outside, width, height);
    for (u32 k = 0; k < width * height; ++k) {
        u32 line = cover[k], alpha = line + (outside[k] ? 0 : PLATE * (255 - line) / 255);
        to[k / width * row + k % width] = (Tone){alpha ? (u8)(line * SIGN_LIGHT / alpha) : 0, (u8)alpha};
    }
}
