#include "draw.h"

#include "../pm4/spares.h"

namespace {

Spares<id<MTLTexture>> spares;

LayerShape shape_of(const Image *image) { return {image->surface.width, image->surface.height, (u32)image->format}; }

id<MTLTexture> picture_make(const LayerShape &shape) {
    MTLTextureDescriptor *about = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:(MTLPixelFormat)shape.format width:shape.width height:shape.height mipmapped:NO];
    about.storageMode = MTLStorageModePrivate;
    about.hazardTrackingMode = MTLHazardTrackingModeUntracked;
    about.usage = MTLTextureUsageRenderTarget;
    return [device newTextureWithDescriptor:about];
}

void picture_drop(const id<MTLTexture> &) {}

}

bool layer_taken(Image *image, u32 slice) {
    bool taken = spares.take(image->address, slice, shape_of(image), frame_number, [&](const id<MTLTexture> &spare) {
        [blit_encoder() copyFromTexture:spare sourceSlice:0 sourceLevel:0 toTexture:image->texture destinationSlice:slice destinationLevel:0 sliceCount:1 levelCount:1];
    });
    if (!taken) return false;
    image->blank_slices &= ~(1ull << (slice & 63));
    image_touch(image);
    return true;
}

void layers_taken(Image *image) {
    for (u32 slice = 0; spares.waits() && slice < image->surface.layers; ++slice)
        if (layer_taken(image, slice)) meta_take(image->htile, slice);
}

void layer_drawn(const Image *image, u32 slice) { spares.drawn(image->address, slice); }

void layers_forget(const Image *image) { spares.forget(image->address); }

void layers_step(void) { spares.step(frame_number, picture_drop); }

void layers_print(void) { spares.print(); }

void render_layer(const GpuState *state, const LayerCall *call) {
    @autoreleasepool {
        if (call->action == LAYER_TAKE) return spares.want(call->address, call->slice, call->key);
        Pass pass;
        if (!targets_find(state, pass) || !pass.shadow() || pass.depth.image->address != call->address || registers_of(state).depth_view.slice_start != call->slice) return spares.refuse();
        clears_only(pass);
        const Image *image = pass.depth.image;
        spares.save(call->address, call->slice, call->key, shape_of(image), frame_number, picture_make, [&](const id<MTLTexture> &spare) {
            [blit_encoder() copyFromTexture:image->texture sourceSlice:call->slice sourceLevel:0 toTexture:spare destinationSlice:0 destinationLevel:0 sliceCount:1 levelCount:1];
        });
    }
}

bool gpu_layer_saved(u64 key) { return option(SET_STILL_LAMPS) && spares.saved(key); }
