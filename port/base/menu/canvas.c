#include "canvas.h"

#include <string.h>

#include "stb_truetype/stb_truetype.h"

enum { INK = 64, LINE = 256 };

extern const u8 menu_font[];

static const stbtt_fontinfo *font(void) {
    static stbtt_fontinfo about;
    if (!about.data) stbtt_InitFont(&about, menu_font, 0);
    return &about;
}

static u32 next_letter(const char **text) {
    const u8 *at = (const u8 *)*text;
    u32 size = *at < 0x80 ? 1 : *at < 0xE0 ? 2 : 3;
    *text += size;
    return size == 1 ? *at : size == 2 ? (at[0] & 31u) << 6 | (at[1] & 63u) : (at[0] & 15u) << 12 | (at[1] & 63u) << 6 | (at[2] & 63u);
}

static u32 blend(u32 under, u32 over, u32 cover) {
    u32 mixed = 0;
    for (u32 shift = 0; shift < 32; shift += 8) mixed |= ((under >> shift & 255) * (255 - cover) + (over >> shift & 255) * cover + 127) / 255 << shift;
    return mixed;
}

static void letter_draw(const Canvas *to, i32 x, i32 baseline, float scale, float shift, int glyph, u32 colour) {
    static u8 ink[INK * INK];
    int left, top, right, bottom;
    stbtt_GetGlyphBitmapBoxSubpixel(font(), glyph, scale, scale, shift, 0, &left, &top, &right, &bottom);
    i32 width = right - left, height = bottom - top;
    if (width > INK || height > INK) return;
    stbtt_MakeGlyphBitmapSubpixel(font(), ink, width, height, INK, scale, scale, shift, 0, glyph);
    for (i32 row = 0; row < height; ++row)
        for (i32 column = 0; column < width; ++column) {
            i32 at_x = x + left + column, at_y = baseline + top + row;
            if (at_x < 0 || at_y < 0 || at_x >= (i32)to->width || at_y >= (i32)to->height) continue;
            u32 *pixel = &to->pixels[(u32)at_y * to->width + (u32)at_x];
            *pixel = blend(*pixel, colour, ink[row * INK + column]);
        }
}

static u32 text_walk(const Canvas *to, u32 x, u32 baseline, u32 size, u32 colour, const char *text) {
    float scale = stbtt_ScaleForPixelHeight(font(), (float)size), at = 0;
    int before = 0;
    while (*text) {
        int glyph = stbtt_FindGlyphIndex(font(), (int)next_letter(&text)), advance, bearing;
        if (before) at += scale * (float)stbtt_GetGlyphKernAdvance(font(), before, glyph);
        if (to) letter_draw(to, (i32)(x + (u32)at), (i32)baseline, scale, at - (float)(u32)at, glyph, colour);
        stbtt_GetGlyphHMetrics(font(), glyph, &advance, &bearing);
        at += scale * (float)advance;
        before = glyph;
    }
    return (u32)(at + 0.5f);
}

void canvas_fill(const Canvas *to, u32 x, u32 y, u32 width, u32 height, u32 colour) {
    for (u32 row = y; row < y + height; ++row)
        for (u32 column = x; column < x + width; ++column) to->pixels[row * to->width + column] = colour;
}

u32 text_width(u32 size, const char *text) { return text_walk(NULL, 0, 0, size, 0, text); }

u32 canvas_text(const Canvas *to, u32 x, u32 baseline, u32 size, u32 colour, const char *text) { return text_walk(to, x, baseline, size, colour, text); }

static size_t line_fits(const char *text, u32 width, u32 size) {
    char line[LINE];
    size_t fits = 0;
    for (size_t end = 0; text[end];) {
        end += strspn(text + end, " ");
        end += strcspn(text + end, " ");
        if (end >= sizeof line) break;
        memcpy(line, text, end);
        line[end] = 0;
        if (fits && text_width(size, line) > width) break;
        fits = end;
    }
    return fits;
}

u32 canvas_lines(const Canvas *to, u32 x, u32 baseline, u32 width, u32 size, u32 colour, const char *text) {
    char line[LINE];
    while (*text) {
        size_t fits = line_fits(text, width, size);
        if (!fits) break;
        memcpy(line, text, fits);
        line[fits] = 0;
        canvas_text(to, x, baseline, size, colour, line);
        baseline += size + size / 4;
        text += fits;
        text += strspn(text, " ");
    }
    return baseline;
}
