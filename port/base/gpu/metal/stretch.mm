#include "paint.h"

#include "../stretch/generated/mac.h"
#include "../../menu/panel.h"

namespace {

id<MTLTexture> target_make(void) { return paint_target(MTLPixelFormatRGB10A2Unorm, SCREEN_WIDTH, SCREEN_HEIGHT); }

id<MTLTexture> draw(id<MTLTexture> from, id<MTLTexture> to, const char *text, const char *name, const StretchSizes &sizes) {
    paint({.text = text, .name = name, .sizes = sizes, .from = @[from], .to = @[to]});
    return to;
}

id<MTLTexture> stretch(u32 kind, id<MTLTexture> from, id<MTLTexture> to) {
    static id<MTLTexture> between = target_make();
    float width = (float)from.width, height = (float)from.height;
    if (kind == STRETCH_MAKO) return draw(from, to, mako_text, "MAKO", mako_sizes(width, height));
    StretchSizes sizes = easu_sizes(kind, width, height, SCREEN_WIDTH, SCREEN_HEIGHT);
    if (kind != STRETCH_FSR_FULL) return draw(from, to, easu_text, "FSR", sizes);
    return draw(draw(from, between, easu_text, "FSR", sizes), to, rcas_text, "the sharpening of FSR", rcas_sizes());
}

}

id<MTLTexture> stretched(Image *from) {
    static u32 kind = (u32)option(SET_UPSCALER);
    static id<MTLTexture> whole = target_make();
    return kind && from->surface.height < SCREEN_HEIGHT ? stretch(kind, target_view({from, 0}, from->format, 0), whole) : from->texture;
}

bool stretch_images(Image *from, Image *to) {
    if (to->texture.width != SCREEN_WIDTH || to->texture.height != SCREEN_HEIGHT) return false;
    stretch((u32)option(SET_UPSCALER), target_view({from, 0}, from->format, 0), target_view({to, 0}, to->format, 0));
    return true;
}
