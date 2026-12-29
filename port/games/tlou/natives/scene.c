#include "scene.h"
#include "sizes.h"

#include "../../../base/gpu/pm4/pm4.h"

enum { SHARP_HEIGHT = 720 };
enum { MODE_SEEN = 0x178C2D0, SCREEN = 0x179F820, TARGETS = 0x17A1290, OPTIONS = 0x181A770, POST = 0x1A75F30, FLARE_PART = 0x115FB9C, FLARE_HEIGHT = 0x115FBA0 };
enum { SCREEN_SIZE = 8, SCREEN_SCALE = 0x10, SCREEN_SHAPE = 0x18, SCENE_SIZE = 0x24, SMOOTH_AT_THE_END = 0x1B7, STRETCH = 0x4C8 };
enum { TARGET = 0x58, SCENE = 0x1B, WHOLE = 0x1C, SMOOTH = 0x24, MOVIE = 0x27, FORMAT = 0x1A };
enum { VIEW = 8, SURFACES = 0x20, WRITABLE = 0x30 };
enum { SETS = 0x4850, SET = 0x50, MOVIE_SET = 0x5B, SCREEN_SURFACES = 0x7A08, SCREEN_WRITABLE = 0x7A10, BUFFERS = 3 };
enum { PICTURE_WORDS = 0x20, TABLE_BYTES = 0x64, TABLE_KIND = 0x45, TABLE_ALIGN = 0x40, WRITTEN_BY_SHADERS = 0x6E, CACHES = 0x2000000, GROUP = 8 };
enum { FRAME_LABEL = 0x20, LOOK_NS = 1000000 };

typedef struct {
    u64 rsp;
    Thread *thread;
} Caller;

GuestFn f_0a87010_original, f_0abcc40_original, f_0ac4390_original, f_0b32df0_original;
GuestFn f_09b1f00, f_0abc160, f_0abc2a0, f_0b28560, f_0b30340, f_0b305b0, f_0b30710, f_0b309c0, f_0b31ad0, f_0b327b0, f_0b43be0, f_0b8b730, f_0b8b920, f_0c81270, f_0e08d30;

static struct {
    u32 height;
    bool sharp;
} shown;
static u64 post_commands;
static bool movie, again;

static u32 scene_height(void) {
    static const u32 heights[] = {720, 648, 576, 540, 504, 432};
    u64 wanted = option(SET_SCENE_HEIGHT);
    u32 k = 0;
    while (k + 1 < sizeof heights / sizeof *heights && wanted < heights[k]) ++k;
    return heights[k];
}

static u32 screen_height(void) { return shown.sharp ? SHARP_HEIGHT : shown.height; }
static u32 width_of(u32 height) { return height * 16 / 9; }

void scene_again(void) { again = true; }

void scene_screen(u64 *width, u64 *height) {
    *height = screen_height();
    *width = width_of(screen_height());
}

static Ret call(Caller at, GuestFn *function, u64 a, u64 b, u64 c, u64 d, u64 e) {
    V none = {0};
    return function(a, b, c, d, e, 0, ((at.rsp - 256) & ~63ull) - 8, at.thread, none, none, none, none, none, none, none, none);
}

static u64 target_at(u64 targets, u32 target) { return targets + target * TARGET; }
static u64 part_of(u32 target, u32 part) { return *(const u64p *)(target_at((u64)game_image() + TARGETS, target) + part); }

GUEST Ret f_0ab0600(u64 screen, u64 mode, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 image = (u64)game_image();
    u64 whole_width, whole_height;
    u32 height = scene_height(), width = width_of(height);
    blur_return();
    shown.height = height;
    shown.sharp = option(SET_SHARP_SIGNS);
    scene_screen(&whole_width, &whole_height);
    *(u32p *)(screen + SCREEN_SIZE) = (u32)whole_width;
    *(u32p *)(screen + SCREEN_SIZE + 4) = (u32)whole_height;
    *(float *)(screen + SCREEN_SCALE) = (float)whole_height * *(const float *)(screen + SCREEN_SHAPE) / (float)whole_width;
    *(u32p *)(screen + SCENE_SIZE) = width;
    *(u32p *)(screen + SCENE_SIZE + 4) = height;
    *(float *)(image + FLARE_PART) = 1 / (float)height;
    *(float *)(image + FLARE_HEIGHT) = (float)height;
    gpu_submit_scene(width, height);
    say("scene: %ux%u on a screen of %llux%llu", width, height, whole_width, whole_height);
    return (Ret){0};
}

static void last_frame_wait(Caller at) {
    u64 last = *(const u64p *)call(at, f_09b1f00, 0, 0, 0, 0, 0).rax - 1;
    const u64 *label = *(const u64 *const *)(call(at, f_0b28560, last, 0, 0, 0, 0).rax + FRAME_LABEL);
    while (__atomic_load_n(label, __ATOMIC_ACQUIRE) != last) host_sleep(LOOK_NS);
    gpu_wait_idle();
}

GUEST Ret f_0a87010(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (again || scene_height() != shown.height || option(SET_SHARP_SIGNS) != shown.sharp) {
        again = false;
        last_frame_wait((Caller){rsp, c});
        *(u32p *)((u64)game_image() + MODE_SEEN) = ~0u;
    }
    return f_0a87010_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

void scene_target_size(u64 target, u64 *width, u64 *height) {
    if ((u32)target == WHOLE) scene_screen(width, height);
}

static void target_add(u64 targets, u64 device, u64 heap, u32 target, u64 width, u64 height, u64 rsp, Thread *c) {
    V none = {0};
    Caller at = {rsp, c};
    f_0abcc40_original(targets, device, heap, target, width, height, rsp, c, none, none, none, none, none, none, none, none);
    sizes_placed();
    call(at, f_0abc160, target_at(targets, target), device, FORMAT, 0, 0);
    call(at, f_0abc2a0, target_at(targets, target), device, FORMAT, 0, 0);
}

void scene_target_made(u64 targets, u64 device, u64 heap, u64 target, u64 width, u64 height, u64 rsp, Thread *c) {
    if ((u32)target == SCENE) target_add(targets, device, heap, SMOOTH, width, height, rsp, c);
    if ((u32)target != WHOLE) return;
    target_add(targets, device, heap, MOVIE, width, height, rsp, c);
    *(u32p *)(targets + SETS + MOVIE_SET * SET) = 1;
    *(u64p *)(targets + SETS + MOVIE_SET * SET + 8) = target_at(targets, MOVIE);
}

GUEST Ret f_0b32df0(u64 commands, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    post_commands = commands;
    movie = false;
    return f_0b32df0_original(commands, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0ac4390(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    movie = true;
    return f_0ac4390_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static void last_pass(Caller at, GuestFn *pass, u64 commands, u32 from, u32 list, u64 to) {
    u64 targets = (u64)game_image() + TARGETS, screens[BUFFERS] = {to, to, to};
    u64p *source = (u64p *)(target_at(targets, WHOLE) + VIEW), *surfaces = (u64p *)(targets + list);
    u64 whole = *source, buffers = *surfaces;
    call(at, f_0b309c0, commands, part_of(from, SURFACES), 0, 0, 0);
    *source = part_of(from, VIEW);
    *surfaces = (u64)screens;
    call(at, pass, commands, 0, 0, 0, 0);
    *source = whole;
    *surfaces = buffers;
}

static void picture_describe(Caller at, u64 out, u32 target) {
    u64 view = part_of(target, VIEW);
    call(at, f_0b43be0, out, (u64)&view, 0, 0, 0);
}

static void stretch(Caller at, u64 commands, u32 from) {
    u32 kind = TABLE_KIND;
    u64 table = call(at, f_0c81270, TABLE_BYTES, (u64)&kind, TABLE_ALIGN, 0, 0).rax, end = 0;
    picture_describe(at, table, from);
    picture_describe(at, table + PICTURE_WORDS, from);
    picture_describe(at, table + 2 * PICTURE_WORDS, WHOLE);
    call(at, f_0e08d30, table + 2 * PICTURE_WORDS, WRITTEN_BY_SHADERS, 0, 0, 0);
    *(u32p *)(table + 3 * PICTURE_WORDS) = 0;
    call(at, f_0b327b0, commands, *(const u64p *)((u64)game_image() + POST + STRETCH), 0, 0, 0);
    call(at, f_0b31ad0, commands, (u64)&table, sizeof table, 0, 0);
    call(at, f_0b30340, commands, width_of(SHARP_HEIGHT) / GROUP, SHARP_HEIGHT / GROUP, 1, (u64)&end);
    call(at, f_0b30710, commands, end, 0, 0, 0);
    call(at, f_0b305b0, commands, CACHES, 0, 0, 0);
}

GUEST Ret f_08d01b0(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Caller at = {rsp, c};
    bool same = shown.height == SHARP_HEIGHT, smooths = option(SET_ANTIALIASING);
    *((u8 *)game_image() + OPTIONS + SMOOTH_AT_THE_END) = smooths && !shown.sharp;
    if (movie || !shown.sharp || (same && !smooths)) {
        last_pass(at, f_0b8b920, post_commands, movie ? MOVIE : SCENE, SCREEN_SURFACES, *(const u64p *)part_of(WHOLE, SURFACES));
    } else {
        if (smooths) last_pass(at, f_0b8b730, post_commands, SCENE, SCREEN_WRITABLE, part_of(same ? WHOLE : SMOOTH, WRITABLE));
        else call(at, f_0b309c0, post_commands, part_of(SCENE, SURFACES), 0, 0, 0);
        if (!same) stretch(at, post_commands, smooths ? SMOOTH : SCENE);
    }
    return (Ret){0};
}
