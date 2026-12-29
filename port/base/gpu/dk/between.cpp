#include "between.h"

#include <algorithm>
#include <array>

#include "../stretch/generated/switch.h"
#include "../../menu/panel.h"
#include "blocks.h"
#include "generator.h"
#include "memory_switch.h"
#include "paint.h"
#include "system.h"

namespace {

constexpr u32 SLOTS = GENERATOR_PICTURES, SWAPS = 4, LIST_ROOM = 64 << 10, SMOOTH = 8, TOLD = 300, CUT_FRAMES = 3;
constexpr u32 PIXELS = SCREEN_WIDTH * SCREEN_HEIGHT;
constexpr u64 USUAL_NS = 33333333, SLOW_NS = 66000000, QUICK_NS = 55000000, BREAK_NS = 200000000, EARLY_NS = 2000000, HUNG_NS = 4000000000;

struct Pictures {
    std::array<DkImage, SLOTS> scenes, made, whole;
};

struct Job {
    bool made;
    u64 step;
};

struct Counted {
    u64 pixels, time;
};

struct Slot {
    DkFence ready, done;
    Job job;
    std::array<DkCmdList, SWAPS> shows_made, shows_whole;
};

Pictures pictures;
Slot slots[SLOTS];
Swap swap;
DkQueue queue;
const DkShader *signs;
std::array<DkResHandle, SLOTS> scene_handles, whole_handles;
const volatile Counted (*counts)[2];
DkGpuAddr counts_at;
Job next;
bool on, scene_known;
u32 cut_left;
alignas(64) u32 handed;
alignas(64) u32 shown;

DkMemBlock pictures_make(void) {
    DkImageLayoutMaker about;
    dkImageLayoutMakerDefaults(&about, device);
    about.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoadStore | DkImageFlags_Usage2DEngine;
    about.format = DkImageFormat_RGBA8_Unorm;
    about.dimensions[0] = SCREEN_WIDTH;
    about.dimensions[1] = SCREEN_HEIGHT;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &about);
    u32 align = dkImageLayoutGetAlignment(&layout), size = ((u32)dkImageLayoutGetSize(&layout) + align - 1) / align * align, place = 0;
    DkMemBlockMaker memory;
    dkMemBlockMakerDefaults(&memory, device, (size * SLOTS * 3 + 0xFFF) & ~0xFFFu);
    memory.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit;
    DkMemBlock block = dkMemBlockCreate(&memory);
    if (!block) return nullptr;
    memory_add(block, memory.size, MEMORY_PICTURES);
    for (std::array<DkImage, SLOTS> *kind : {&pictures.scenes, &pictures.made, &pictures.whole})
        for (DkImage &image : *kind) dkImageInitialize(&image, &layout, block, place), place += size;
    return block;
}

void blit(DkCmdBuf list, const DkImageView &from, const DkImageView &to) {
    DkImageRect all = {0, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 1};
    dkCmdBufBarrier(list, DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufBlitImage(list, &from, &all, &to, &all, DkBlitFlag_FilterNearest, 0);
    dkCmdBufBarrier(list, DkBarrier_Full, DkInvalidateFlags_Image);
}

DkImageView view_of(const DkImage *image) {
    DkImageView view;
    dkImageViewDefaults(&view, image);
    return view;
}

DkResHandle handle_of(const DkImage *image) { return dkMakeTextureHandle(descriptor_image(view_of(image), false), paint_sampler()); }

DkMemBlock room_make(u32 size, MemoryKind kind) {
    DkMemBlockMaker memory;
    dkMemBlockMakerDefaults(&memory, device, size);
    memory.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock room = dkMemBlockCreate(&memory);
    if (!room) stop("no memory for the commands of the screen");
    memory_add(room, size, kind);
    return room;
}

void counts_make(void) {
    DkMemBlock room = room_make(DK_MEMBLOCK_ALIGNMENT, MEMORY_OTHER);
    counts = (const volatile Counted(*)[2])dkMemBlockGetCpuAddr(room);
    counts_at = dkMemBlockGetGpuAddr(room);
}

void lists_make(void) {
    DkMemBlock room = room_make(LIST_ROOM, MEMORY_COMMANDS);
    DkCmdBufMaker about;
    dkCmdBufMakerDefaults(&about, device);
    DkCmdBuf list = dkCmdBufCreate(&about);
    dkCmdBufAddMemory(list, room, 0, LIST_ROOM);
    auto copy = [&](const DkImage *from, u32 target) {
        blit(list, view_of(from), view_of(&swap.images[target]));
        return dkCmdBufFinishList(list);
    };
    for (u32 slot = 0; slot < SLOTS; ++slot)
        for (u32 target = 0; target < swap.count; ++target) slots[slot].shows_made[target] = copy(&pictures.made[slot], target), slots[slot].shows_whole[target] = copy(&pictures.whole[slot], target);
}

void queue_make(void) {
    DkQueueMaker way;
    dkQueueMakerDefaults(&way, device);
    way.flags = DkQueueFlags_Graphics;
    way.commandMemorySize = DK_QUEUE_MIN_CMDMEM_SIZE;
    way.flushThreshold = DK_QUEUE_MIN_CMDMEM_SIZE / 8;
    queue = dkQueueCreate(&way);
    if (!queue) stop("no GPU queue for the screen");
}

void show(const std::array<DkCmdList, SWAPS> &lists) {
    int target = dkQueueAcquireImage(queue, swap.chain);
    dkQueueSubmitCommands(queue, lists[target]);
    dkQueuePresentImage(queue, swap.chain, target);
}

void tell(bool made_one, u64 signs, u64 since) {
    static u64 before = since, covered;
    static u32 frames, made, late;
    u64 now = host_now();
    ++frames, made += made_one, covered += signs, late += now - since > BREAK_NS;
    if (frames < TOLD) return;
    say("frames between: %u of the game and %u of its own in %.1f s, signs cover %llu%% of them, %u waited long for the screen", frames, made, (double)(now - before) / 1e9, made ? covered * 100 / made / PIXELS : 0, late);
    before = now;
    frames = made = late = 0;
    covered = 0;
}

void ready_wait(DkFence *fence) {
    while (dkFenceWait(fence, HUNG_NS) == DkResult_Timeout) say("frames between: the GPU has not finished a picture in %llu seconds", HUNG_NS / 1000000000);
}

void health_check(void) {
    if (!dkQueueIsInErrorState(queue)) return;
    char text[256];
    system_gpu_problem(text, sizeof text);
    stop("the GPU queue of the screen stopped: %s", text);
}

void worker(void *unused) {
    for (u32 turn = 0;; ++turn) {
        for (u32 seen; (seen = __atomic_load_n(&handed, __ATOMIC_ACQUIRE)) == turn;) host_wait(&handed, seen, HOST_FOREVER);
        Slot &slot = slots[turn % SLOTS];
        ready_wait(&slot.ready);
        u64 since = host_now();
        if (slot.job.made) {
            show(slot.shows_made);
            u64 now = host_now(), until = now + slot.job.step - std::min(slot.job.step, EARLY_NS);
            if (until > now) host_sleep(until - now);
        }
        show(slot.shows_whole);
        dkQueueSignalFence(queue, &slot.done, false);
        dkQueueFlush(queue);
        health_check();
        const volatile Counted *count = counts[turn % SLOTS];
        tell(slot.job.made, slot.job.made ? count[1].pixels - count[0].pixels : 0, since);
        __atomic_store_n(&shown, turn + 1, __ATOMIC_SEQ_CST);
        host_wake(&shown, true);
    }
}

u64 length_of(void) {
    static u64 before;
    u64 now = host_now(), length = now - before;
    before = now;
    return length;
}

u64 usual_of(u64 length) {
    static u64 usual = USUAL_NS;
    if (length < BREAK_NS) usual = (usual * (SMOOTH - 1) + length) / SMOOTH;
    return usual;
}

bool rests(u64 length, u64 usual) {
    static bool slow;
    slow = usual > (slow ? QUICK_NS : SLOW_NS);
    return slow || length > usual * 2;
}

bool cut(void) {
    u32 left = __atomic_load_n(&cut_left, __ATOMIC_RELAXED);
    if (left) __atomic_store_n(&cut_left, left - 1, __ATOMIC_RELAXED);
    return left;
}

void pixels_count(DkGpuAddr at) {
    put([=](DkCmdBuf list) { dkCmdBufReportCounter(list, DkCounter_SamplesPassed, at); });
}

void signs_draw(u32 slot) {
    DkGpuAddr count = counts_at + slot * sizeof *counts;
    pixels_count(count);
    paint({.name = PAINT_SIGNS, .shader = signs, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT, .pictures = 2, .from = {whole_handles[slot], scene_handles[slot]}, .to = {paint_image(&pictures.made[slot])}});
    pixels_count(count + sizeof(Counted));
    paint_end();
}

}

void between_start(const Swap &from) {
    u32 way = (u32)option(SET_FRAME_GENERATION);
    if (!way) return;
    if (way > GENERATOR_WAYS) return say("frames between: off, there is no way %u", way);
    DkMemBlock block = pictures_make();
    if (!block) return say("frames between: off, no memory for the pictures");
    GeneratorPictures shared;
    for (u32 slot = 0; slot < SLOTS; ++slot) shared.scenes[slot] = &pictures.scenes[slot], shared.made[slot] = &pictures.made[slot];
    if (!generator_start(way - 1, shared)) return dkMemBlockDestroy(block);
    swap = from;
    paint_start();
    signs = code_own(signs_code, sizeof signs_code);
    for (u32 slot = 0; slot < SLOTS; ++slot) scene_handles[slot] = handle_of(&pictures.scenes[slot]), whole_handles[slot] = handle_of(&pictures.whole[slot]);
    lists_make();
    counts_make();
    queue_make();
    if (!host_thread_start(worker, NULL, 64 << 10, "screen", HOST_PRIORITY_GPU, HOST_ANY_CORE)) stop("cannot start the thread of the screen");
    on = true;
}

bool between_on(void) { return on; }

void render_cut(void) { __atomic_store_n(&cut_left, CUT_FRAMES, __ATOMIC_RELAXED); }

void between_scene(const Image *scene) {
    if (!on) return;
    DkImageView from = view_of(scene->image), to = view_of(&pictures.scenes[generator_turn()]);
    from.type = DkImageType_2D;
    from.layerCount = from.mipLevelCount = 1;
    put([=](DkCmdBuf list) { blit(list, from, to); }, call_add({.kind = CALL_SCREEN, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT}));
    scene_known = true;
}

const DkImage *between_open(void) {
    for (u32 seen; handed - (seen = __atomic_load_n(&shown, __ATOMIC_ACQUIRE)) >= SLOTS;) host_wait(&shown, seen, HOST_FOREVER);
    u32 slot = handed % SLOTS;
    if (handed >= SLOTS) dkQueueWaitFence(queue_main(), &slots[slot].done);
    return &pictures.whole[slot];
}

void between_make(void) {
    u64 length = length_of(), usual = usual_of(length);
    u32 slot = generator_turn();
    bool resting = rests(length, usual), jumped = cut();
    next = {!resting && !jumped && scene_known ? generator_make() : generator_skip(), usual / 2};
    if (next.made) signs_draw(slot);
    scene_known = false;
}

void between_hand(u32 width, u32 height) {
    put([job = next, width, height](DkCmdBuf) {
        Slot &slot = slots[handed % SLOTS];
        slot.job = job;
        dkQueueSignalFence(queue_main(), &slot.ready, true);
        dkQueueFlush(queue_main());
        __atomic_store_n(&handed, handed + 1, __ATOMIC_SEQ_CST);
        host_wake(&handed, false);
        switch_monitor_frame(width, height);
    });
}
