#include "smooth.h"

#include "../../third_party/smaa/AreaTex.h"
#include "../../third_party/smaa/SearchTex.h"
#include "../smooth/generated/switch.h"
#include "../smooth/smooth.h"
#include "../../menu/panel.h"
#include "paint.h"

namespace {

struct Picture {
    DkImageFormat format;
    u32 flags;
    Room room;
    DkImage *image;
    u32 id;
};

const DkShader *edges, *weights, *blend;
Picture areas, lengths, found, amounts, mask;
u32 width, height;

DkImageView whole(const Picture &picture) {
    DkImageView view;
    dkImageViewDefaults(&view, picture.image);
    return view;
}

DkImageLayout layout_of(const Picture &picture, u32 wide, u32 high) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.flags = picture.flags;
    about.format = picture.format;
    about.dimensions[0] = wide;
    about.dimensions[1] = high;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    return layout;
}

Picture picture_make(DkImageFormat format, u32 flags, u32 most_wide, u32 most_high) {
    Picture made = {.format = format, .flags = flags};
    DkImageLayout layout = layout_of(made, most_wide, most_high);
    made.room = room_take((u32)dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout));
    return made;
}

void picture_fit(Picture &picture, u32 wide, u32 high) {
    if (picture.image) descriptor_release(picture.id), image_drop(picture.image);
    DkImageLayout layout = layout_of(picture, wide, high);
    picture.image = new DkImage();
    dkImageInitialize(picture.image, &layout, room_block(picture.room), picture.room.offset);
    picture.id = descriptor_image(whole(picture), false);
}

Picture table_make(DkImageFormat format, u32 wide, u32 high, const u8 *data, u32 size) {
    Picture made = picture_make(format, 0, wide, high);
    picture_fit(made, wide, high);
    DkCopyBuf source = {upload(data, size).gpu, 0, 0};
    DkImageRect rect = {0, 0, 0, wide, high, 1};
    DkImageView view = whole(made);
    put([=](DkCmdBuf list) { dkCmdBufCopyBufferToImage(list, &source, &view, &rect, 0); }, call_add({.kind = CALL_PICTURE, .width = wide, .height = high}));
    barrier_wanted();
    return made;
}

void start(void) {
    if (edges) return;
    paint_start();
    edges = code_own(edges_code, sizeof edges_code);
    weights = code_own(weights_code, sizeof weights_code);
    blend = code_own(blend_code, sizeof blend_code);
    areas = table_make(DkImageFormat_RG8_Unorm, AREATEX_WIDTH, AREATEX_HEIGHT, areaTexBytes, AREATEX_SIZE);
    lengths = table_make(DkImageFormat_R8_Unorm, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, searchTexBytes, SEARCHTEX_SIZE);
    found = picture_make(DkImageFormat_RG8_Unorm, DkImageFlags_UsageRender, SCREEN_WIDTH, SCREEN_HEIGHT);
    amounts = picture_make(DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender, SCREEN_WIDTH, SCREEN_HEIGHT);
    mask = picture_make(DkImageFormat_Z16, DkImageFlags_UsageRender, SCREEN_WIDTH, SCREEN_HEIGHT);
}

void targets_fit(u32 wide, u32 high) {
    if (wide == width && high == height) return;
    width = wide, height = high;
    for (Picture *picture : {&found, &amounts, &mask}) picture_fit(*picture, wide, high);
}

DkResHandle read(u32 id) { return dkMakeTextureHandle(id, paint_sampler()); }

}

bool smooth_images(Image *from, Image *to) {
    u32 wide = from->surface.width, high = from->surface.height;
    if (to->surface.width != wide || to->surface.height != high) return false;
    start();
    targets_fit(wide, high);
    DkResHandle picture = read(image_whole(from));
    StretchSizes sizes = smooth_sizes((float)wide, (float)high);
    PaintTarget marked = paint_image(mask.image), out = paint_image(to->image);
    barrier_wanted();
    barrier_place();
    hazards.image(to->marks, Use::Draw);
    paint({.name = PAINT_EDGES, .shader = edges, .sizes = sizes, .width = wide, .height = high, .pictures = 1, .from = {picture}, .to = {paint_image(found.image), out}, .mask = marked, .marks = true});
    paint_wait();
    paint({.name = PAINT_WEIGHTS, .shader = weights, .sizes = sizes, .width = wide, .height = high, .pictures = 3, .from = {read(found.id), read(areas.id), read(lengths.id)}, .to = {paint_image(amounts.image)}, .mask = marked, .depth = SMOOTH_ON_EDGES, .clears = true});
    paint_wait();
    paint({.name = PAINT_BLEND, .shader = blend, .sizes = sizes, .width = wide, .height = high, .pictures = 2, .from = {picture, read(amounts.id)}, .to = {out}, .mask = marked, .depth = SMOOTH_NEAR_EDGES});
    paint_end();
    return true;
}
