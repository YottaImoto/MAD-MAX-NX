#include "paint.h"

#include "../../third_party/smaa/AreaTex.h"
#include "../../third_party/smaa/SearchTex.h"
#include "../smooth/generated/mac.h"
#include "../smooth/smooth.h"

namespace {

id<MTLTexture> table_make(MTLPixelFormat format, NSUInteger width, NSUInteger height, const u8 *data, NSUInteger row) {
    MTLTextureDescriptor *about = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
    about.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> made = [device newTextureWithDescriptor:about];
    [made replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0 withBytes:data bytesPerRow:row];
    return made;
}

void smooth(id<MTLTexture> from, id<MTLTexture> to) {
    static id<MTLTexture> areas = table_make(MTLPixelFormatRG8Unorm, AREATEX_WIDTH, AREATEX_HEIGHT, areaTexBytes, AREATEX_PITCH);
    static id<MTLTexture> lengths = table_make(MTLPixelFormatR8Unorm, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, searchTexBytes, SEARCHTEX_PITCH);
    static id<MTLTexture> edges, weights, mask;
    if (edges.width != from.width || edges.height != from.height) {
        edges = paint_target(MTLPixelFormatRG8Unorm, from.width, from.height);
        weights = paint_target(MTLPixelFormatRGBA8Unorm, from.width, from.height);
        mask = paint_target(MTLPixelFormatDepth16Unorm, from.width, from.height);
    }
    StretchSizes sizes = smooth_sizes((float)from.width, (float)from.height);
    paint({.text = edges_text, .name = "the edges of SMAA", .sizes = sizes, .from = @[from], .to = @[edges, to], .mask = mask, .marks = true});
    paint({.text = weights_text, .name = "the weights of SMAA", .sizes = sizes, .from = @[edges, areas, lengths], .to = @[weights], .mask = mask, .depth = SMOOTH_ON_EDGES, .clears = true});
    paint({.text = blend_text, .name = "the blending of SMAA", .sizes = sizes, .from = @[from, weights], .to = @[to], .mask = mask, .depth = SMOOTH_NEAR_EDGES});
}

}

bool smooth_images(Image *from, Image *to) {
    if (to->texture.width != from->texture.width || to->texture.height != from->texture.height) return false;
    smooth(target_view({from, 0}, from->format, 0), target_view({to, 0}, to->format, 0));
    return true;
}
