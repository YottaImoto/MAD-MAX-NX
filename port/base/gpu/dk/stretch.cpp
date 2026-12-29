#include "stretch.h"

#include "../stretch/generated/switch.h"
#include "../stretch/stretch.h"
#include "../../menu/panel.h"
#include "draw.h"

namespace {

const DkShader *easu, *rcas, *mako;
DkImage between;
DkResHandle between_handle;

DkImageView between_view(u64) {
    DkImageView view;
    dkImageViewDefaults(&view, &between);
    return view;
}

void between_make(void) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.flags = DkImageFlags_UsageRender;
    about.format = DkImageFormat_RGB10A2_Unorm;
    about.dimensions[0] = SCREEN_WIDTH;
    about.dimensions[1] = SCREEN_HEIGHT;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    u32 align = dkImageLayoutGetAlignment(&layout), size = ((u32)dkImageLayoutGetSize(&layout) + align - 1) / align * align;
    Room room = room_take(size, align);
    dkImageInitialize(&between, &layout, room_block(room), room.offset);
    between_handle = dkMakeTextureHandle(descriptor_image(between_view(0), false), paint_sampler());
}

void draw(PaintName name, DkResHandle from, PaintTarget to, const DkShader *shader, const StretchSizes &sizes) {
    paint({.name = name, .shader = shader, .sizes = sizes, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT, .pictures = 1, .from = {from}, .to = {to}});
}

}

void stretch_start(void) {
    if (easu) return;
    paint_start();
    easu = code_own(easu_code, sizeof easu_code);
    rcas = code_own(rcas_code, sizeof rcas_code);
    mako = code_own(mako_code, sizeof mako_code);
    between_make();
}

void stretch(u32 kind, u32 from, u32 width, u32 height, PaintTarget to) {
    DkResHandle picture = dkMakeTextureHandle(from, paint_sampler());
    if (kind == STRETCH_MAKO) {
        draw(PAINT_MAKO, picture, to, mako, mako_sizes((float)width, (float)height));
    } else {
        bool sharpens = kind == STRETCH_FSR_FULL;
        draw(PAINT_EASU, picture, sharpens ? PaintTarget{between_view, 0} : to, easu, easu_sizes(kind, (float)width, (float)height, SCREEN_WIDTH, SCREEN_HEIGHT));
        if (sharpens) {
            paint_wait();
            draw(PAINT_RCAS, between_handle, to, rcas, rcas_sizes());
        }
    }
    paint_end();
}

bool stretch_images(Image *from, Image *to) {
    if (to->surface.width != SCREEN_WIDTH || to->surface.height != SCREEN_HEIGHT) return false;
    stretch_start();
    u32 whole = image_whole(from);
    barrier_wanted();
    barrier_place();
    hazards.image(to->marks, Use::Draw);
    stretch((u32)option(SET_UPSCALER), whole, from->surface.width, from->surface.height, paint_image(to->image));
    return true;
}
