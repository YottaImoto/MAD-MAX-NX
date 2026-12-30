#include "stopped.h"

#include <algorithm>
#include <string.h>

#include "../../menu/panel.h"
#include "../stretch/stretch.h"
#include "between.h"
#include "memory_switch.h"
#include "stretch.h"
#include "system.h"

namespace {

constexpr u32 IMAGES = 3, COPIES = 3, REFRESH_RATE = 60, HELD_MOST = 4, SHOWS = 8, SHOWS_TOLD = 150, HOLDS = 4, HELD_LONG = 6;

struct Cover {
    DkImage images[COPIES];
    u64 used[COPIES];
    u8 *pixels;
    u32 size, version, turn;
};

struct Show {
    DkFence ready;
    u32 held;
};

DkSwapchain swapchain;
Show shows[SHOWS];
u64 presented;
DkImage images[IMAGES];
u64 shown;
int slot;
const DkImage *onto;
Cover covers[PANELS];

void start(void) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine;
    about.format = DkImageFormat_RGBA8_Unorm;
    about.dimensions[0] = SCREEN_WIDTH;
    about.dimensions[1] = SCREEN_HEIGHT;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    u32 align = dkImageLayoutGetAlignment(&layout), size = ((u32)dkImageLayoutGetSize(&layout) + align - 1) / align * align;
    DkMemBlockMaker memory;
    dkMemBlockMakerDefaults(&memory, device, (size * IMAGES + 0xFFF) & ~0xFFFu);
    memory.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    DkMemBlock block = dkMemBlockCreate(&memory);
    if (!block) stop("no memory for the screen");
    memory_add(block, size * IMAGES, MEMORY_PICTURES);
    const DkImage *list[IMAGES];
    for (u32 k = 0; k < IMAGES; ++k) dkImageInitialize(&images[k], &layout, block, k * size), list[k] = &images[k];
    DkSwapchainMaker way;
    dkSwapchainMakerDefaults(&way, device, system_window(), list, IMAGES);
    swapchain = dkSwapchainCreate(&way);
    if (!swapchain) stop("no swapchain");
    between_start({swapchain, images, IMAGES});
}

const DkImage *image_next(void) {
    slot = dkQueueAcquireImage(queue_main(), swapchain);
    return &images[slot];
}

DkImageView slot_view(u64 blue_first) {
    DkImageView view;
    dkImageViewDefaults(&view, onto);
    if (blue_first) view.format = DkImageFormat_BGRA8_Unorm;
    return view;
}

void cover_make(Cover &cover, const Panel *panel) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.flags = DkImageFlags_PitchLinear | DkImageFlags_Usage2DEngine;
    about.format = DkImageFormat_RGBA8_Unorm;
    about.dimensions[0] = panel->width;
    about.dimensions[1] = panel->height;
    about.pitchStride = panel->width * 4;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    cover.size = panel->width * panel->height * 4;
    DkMemBlockMaker memory;
    dkMemBlockMakerDefaults(&memory, device, (cover.size * COPIES + 0xFFF) & ~0xFFFu);
    memory.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock block = dkMemBlockCreate(&memory);
    if (!block) stop("no memory for a panel");
    memory_add(block, cover.size * COPIES, MEMORY_PICTURES);
    for (u32 k = 0; k < COPIES; ++k) dkImageInitialize(&cover.images[k], &layout, block, k * cover.size);
    cover.pixels = (u8 *)dkMemBlockGetCpuAddr(block);
}

void cover_place(Cover &cover, const Panel *panel) {
    if (!cover.pixels) cover_make(cover, panel);
    for (u32 k = 0; k < COPIES && cover.version != panel->version; ++k) {
        if (cover.used[k] > batch_done()) continue;
        cover.turn = k;
        cover.version = panel->version;
        memcpy(cover.pixels + k * cover.size, panel->pixels, cover.size);
    }
    cover.used[cover.turn] = batch_number;
    const DkImage *over = &cover.images[cover.turn];
    DkImageRect source = {0, 0, 0, panel->width, panel->height, 1}, target = {panel->x, panel->y, 0, panel->width, panel->height, 1};
    put([=](DkCmdBuf list) {
        DkImageView from, to;
        dkImageViewDefaults(&from, over);
        dkImageViewDefaults(&to, onto);
        dkCmdBufBarrier(list, DkBarrier_Full, DkInvalidateFlags_Image);
        dkCmdBufBlitImage(list, &from, &source, &to, &target, DkBlitFlag_FilterNearest | DkBlitFlag_ModePremultBlend, 0xFFFFFFFF);
    }, call_add({.kind = CALL_SCREEN, .width = panel->width, .height = panel->height}));
}

void blit(Image *image, const Screen *screen, bool blue_first) {
    DkImageView from;
    dkImageViewDefaults(&from, image->image);
    from.type = DkImageType_2D;
    from.layerCount = 1;
    u32 src_w = image->sharp_screen ? SCREEN_WIDTH : (image->surface.width < screen->width ? image->surface.width : screen->width);
    u32 src_h = image->sharp_screen ? SCREEN_HEIGHT : (image->surface.height < screen->height ? image->surface.height : screen->height);
    DkImageRect source = {0, 0, 0, src_w, src_h, 1};
    put([=](DkCmdBuf list) {
        DkImageRect target = {0, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 1};
        DkImageView to = slot_view(blue_first);
        dkCmdBufBlitImage(list, &from, &source, &to, &target, DkBlitFlag_FilterLinear, 0);
    }, call_add({.kind = CALL_SCREEN, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT}));
}

bool stretches(const Image *image, const Screen *screen) {
    if (image->sharp_screen) return false;
    return option(SET_UPSCALER) && image->surface.width == screen->width && image->surface.height == screen->height && image->surface.height < SCREEN_HEIGHT;
}

u32 refreshes_held(void) {
    u32 limit = (u32)option(SET_FRAME_LIMIT);
    return option(SET_SCREEN_LEADS) && limit && limit < REFRESH_RATE ? std::min(REFRESH_RATE / limit, HELD_MOST) : 1;
}

void present(u32 width, u32 height) {
    put([width, height, held = refreshes_held()](DkCmdBuf) {
        static u32 before = 1;
        if (held != before) dkSwapchainSetSwapInterval(swapchain, before = held);
        Show &show = shows[presented % SHOWS];
        show.held = held;
        dkQueueSignalFence(queue_main(), &show.ready, false);
        dkQueuePresentImage(queue_main(), swapchain, slot);
        __atomic_store_n(&presented, presented + 1, __ATOMIC_RELEASE);
        switch_monitor_frame(width, height);
    });
}

}

void frame_end(const Screen *screen) {
    if (!swapchain) start(), stretch_start();
    auto [image, blue_first] = image_screen(screen);
    if (!image) return render_submit();
    bool stretched = stretches(image, screen);
    u32 whole = stretched ? image_whole(image) : 0;
    if (between_on()) render_submit();
    barrier_wanted();
    barrier_place();
    put([](DkCmdBuf) { onto = between_on() ? between_open() : image_next(); });
    if (stretched) stretch((u32)option(SET_UPSCALER), whole, image->surface.width, image->surface.height, {slot_view, blue_first});
    else blit(image, screen, blue_first);
    for (u32 k = 0; k < PANELS; ++k)
        if (const Panel *panel = panel_shown(k)) cover_place(covers[k], panel);
    if (between_on()) between_make();
    render_submit();
    between_on() ? between_hand(image->surface.width, image->surface.height) : present(image->surface.width, image->surface.height);
    stream_flush();
    if (!shown++) say("the first picture is on the screen (%ux%u fmt=%u blue=%d addr=%#llx)", image->surface.width, image->surface.height, (u32)image->format, (int)blue_first, screen->address);
}

void screen_refreshed(void) {
    static u64 seen, times[HOLDS];
    static u32 held, least, longest;
    ++held;
    if (seen == __atomic_load_n(&presented, __ATOMIC_ACQUIRE)) return;
    Show &next = shows[seen % SHOWS];
    if (held < least || dkFenceWait(&next.ready, 0) != DkResult_Success) return;
    ++times[std::min(held, (u32)HOLDS) - 1];
    longest = std::max(longest, held);
    if (held >= HELD_LONG) picture_held(held);
    least = next.held;
    held = 0;
    if (++seen % SHOWS_TOLD) return;
    say("screen: %u pictures held for 1 refresh %llu, 2: %llu, 3: %llu, more: %llu; the longest for %u", SHOWS_TOLD, times[0], times[1], times[2], times[3], longest);
    memset(times, 0, sizeof times);
    longest = 0;
}
