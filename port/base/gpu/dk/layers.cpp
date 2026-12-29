#include "draw.h"

#include "../pm4/spares.h"
#include "paint.h"

namespace {

struct Picture {
    DkImage *image;
    Room room;
};

Spares<Picture> spares;

LayerShape shape_of(const Image *image) { return {image->surface.width, image->surface.height, (u32)image->format}; }

Picture picture_make(const LayerShape &shape) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.format = (DkImageFormat)shape.format;
    about.dimensions[0] = shape.width;
    about.dimensions[1] = shape.height;
    about.flags = DkImageFlags_UsageRender;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    Room room = room_take((u32)dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout));
    DkImage *image = new DkImage();
    dkImageInitialize(image, &layout, room_block(room), room.offset);
    return {image, room};
}

void picture_drop(const Picture &picture) { room_give(picture.room), image_drop(picture.image); }

void layer_copy(const Image *image, u32 slice, const Picture &spare, bool out) {
    DkImageView from, to;
    dkImageViewDefaults(out ? &from : &to, image->image);
    dkImageViewDefaults(out ? &to : &from, spare.image);
    DkImageView &layer = out ? from : to;
    layer.type = DkImageType_2D;
    layer.layerOffset = (u16)slice;
    layer.layerCount = 1;
    DkImageRect rect = {0, 0, 0, image->surface.width, image->surface.height, 1};
    gpu_stamp(PAINT_COPY, 0, rect.width, rect.height);
    barrier_wanted();
    barrier_place();
    put([=](DkCmdBuf list) { dkCmdBufCopyImage(list, &from, &rect, &to, &rect, 0); }, call_add({.kind = CALL_PICTURE, .width = rect.width, .height = rect.height, .hash = image->address}));
    barrier_wanted();
    pass_forget();
}

}

bool layer_taken(Image *image, u32 slice) {
    if (!spares.take(image->address, slice, shape_of(image), frame_number, [&](const Picture &spare) { layer_copy(image, slice, spare, false); })) return false;
    image->blank_slices &= ~(1ull << (slice & 63));
    image_touch(image);
    return true;
}

void layers_taken(Image *image) {
    for (u32 slice = 0; spares.waits() && slice < image->surface.layers; ++slice)
        if (layer_taken(image, slice)) meta_take(image->htile_of(slice), slice);
}

void layer_drawn(const Image *image, u32 slice) { spares.drawn(image->address, slice); }

void layers_forget(const Image *image) { spares.forget(image->address); }

void layers_step(void) { spares.step(frame_number, picture_drop); }

void layers_print(void) { spares.print(); }

void render_layer(const GpuState *state, const LayerCall *call) {
    if (call->action == LAYER_TAKE) return spares.want(call->address, call->slice, call->key);
    const Pass *pass = targets_find(state);
    if (!pass || !pass->shadow() || pass->depth.image->address != call->address || registers_of(state).depth_view.slice_start != call->slice) return spares.refuse();
    clears_only(*pass);
    const Image *image = pass->depth.image;
    spares.save(call->address, call->slice, call->key, shape_of(image), frame_number, picture_make, [&](const Picture &spare) { layer_copy(image, call->slice, spare, true); });
}

bool gpu_layer_saved(u64 key) { return option(SET_STILL_LAMPS) && spares.saved(key); }
