#include "passes.h"
#include "../../../base/gpu/pm4/render.h"

#include <math.h>
#include <string.h>

enum { SLOT_BITS = 13, SLOTS = 1 << SLOT_BITS, KEEP = 4, KEEP_RAY = 16, KEEP_SHADOW = 32, OWED = 240, BORDERS_MOST = 16, AWAY = 2, WHOLE_EVERY = 8, FIGURES_MOST = 2048, NEWCOMERS = 512, REPORT_FRAMES = 600 };
enum { SCENE_VIEW = 0x40, FIGURES = 0x98, LIT_FIGURES = 0x40A0, VIEW_SHOT = 0x30, VIEW_BORDERS = 0x48, SHOT_EYE = 0x240, BORDER = 16 };
enum { RAY_AXES = 0x10, AXES = 0x50, PLACE = 0x30, WHOLE_BOX = 0x90, CLOTH = 0xD8, FACES = 0xE0, BONES = 0xE8, PARTS = 0x150, PART_ROW = 0x158 };
enum { PART_BOX = 0x300 };
enum { MIRROR_PASS = 14, SHOT_WIDTH = 0xC0, SHOT_HEIGHT = 0xD0 };
enum { UPDATE_FIGURES = 0x08, UPDATE_FROM = 0x18, UPDATE_SIZE = 0x40, LIGHT_FROM = 0x10, LIGHT_SIZE = 0x18 };
enum { RAY_QUEUES = 5, RAY_QUEUE = 0x7D40, RAY_QUEUE_SIZE = 0x3420, RAY_COUNT = 8, RAY_ROW = 0x10, RAY_ROOM = 0x18, RAY_SIZE = 0xD0, RAY_END = 0x10, RAY_FLAGS = 0x34, RAY_WAITS = 3 };
enum { NO_RAYS = 7, CHOOSY = 0x200, FOR_ALL = ~0, FOR_SPECIAL = 8, FOR_ARROWS = 0x10 };

typedef struct {
    u64 mesh;
    u32 drawn, shown, shaded, chosen, rests, dark, prepared, owed, called, listed;
} Slot;

typedef struct {
    u64 borders;
    u32 count;
    bool cut;
} Sight;

typedef u32 Marks[FIGURES_MOST / 32];

GuestFn f_0b23b50_original, f_0c25cd0_original, f_0ab1ab0_original, f_0b776c0_original, f_0b77d60_original, f_0ab33a0_original, f_0b5c090_original, f_0b78460_original;

static Slot slots[SLOTS];
static Marks resting, dark;
static struct {
    u64 count, figures[FIGURES_MOST];
} showing;
static bool active;
static u32 frame = KEEP + 1, used, watched_count, newcomers_count, left_out;
static u16 watched[SLOTS];
static u32 watched_rays[SLOTS];
static float balls[4][SLOTS];
static u64 newcomers[NEWCOMERS], scene;
static u64 asked, rested, lit_asked, unlit, late_main, late_others, late_twice, late_soon, stale, rays_held, rays_blind, mirrors, mirrors_left_out, short_passes, passed_over;
static Sight sight;

static void count(u64 *what) { __atomic_fetch_add(what, 1, __ATOMIC_RELAXED); }

static Slot *slot_at(u64 mesh) {
    u32 at = (u32)((mesh >> 4) * 0x9E3779B97F4A7C15ull >> (64 - SLOT_BITS));
    while (slots[at].mesh && slots[at].mesh != mesh) at = (at + 1) % SLOTS;
    return &slots[at];
}

static Slot *slot_make(u64 mesh) {
    Slot *slot = slot_at(mesh);
    if (!slot->mesh) *slot = (Slot){.mesh = mesh, .drawn = frame, .shown = frame}, ++used;
    return slot;
}

static void slots_forget(void) { memset(slots, 0, sizeof slots), used = 0; }

static void newcomers_take(void) {
    for (u32 k = 0; k < newcomers_count && k < NEWCOMERS; ++k) slot_make(newcomers[k]);
    newcomers_count = 0;
}

static float dot3(V a, V b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

typedef struct {
    V corner, sides[3];
} Box;

static Box box_at(u64 axes, u64 box) {
    V least = LSV(box), size = LSV(box + 16) - least;
    Box out = {.corner = LSV(axes + PLACE)};
    for (u32 k = 0; k < 3; ++k) out.corner += LSV(axes + 16 * k) * least[k], out.sides[k] = LSV(axes + 16 * k) * size[k];
    return out;
}

static bool outside(u64 mesh) {
    static const float SLACK = 0.02f;
    Box box = box_at(mesh + AXES, LS32(mesh + PARTS) == 1 ? LS64(mesh + PART_ROW) + PART_BOX : mesh + WHOLE_BOX);
    for (u32 k = 0; k < sight.count; ++k) {
        V border = LSV(sight.borders + BORDER * (1 + (u64)k));
        float reach = dot3(box.corner, border) + border[3];
        for (u32 side = 0; side < 3; ++side) reach += fmaxf(dot3(box.sides[side], border), 0);
        if (reach < -SLACK) return true;
    }
    return false;
}

static bool jumped(V eye, V border) {
    static V last_eye, last_border;
    V moved = eye - last_eye;
    bool far = dot3(moved, moved) > 4 || dot3(border, last_border) < 0.8f;
    last_eye = eye, last_border = border;
    return far;
}

static struct {
    V eye, borders[BORDERS_MOST];
    u32 count;
} edges;

static void edges_keep(u64 borders, V eye) {
    u32 count = LS32(borders) < BORDERS_MOST ? LS32(borders) : BORDERS_MOST;
    for (u32 k = 0; k < count; ++k) edges.borders[k] = LSV(borders + BORDER * (1 + (u64)k));
    edges.eye = eye, edges.count = count;
}

bool unseen_away(V place) {
    V way = place - edges.eye;
    float near = AWAY + sqrtf(dot3(way, way)) / 2;
    for (u32 k = 0; k < edges.count; ++k)
        if (dot3(place, edges.borders[k]) + edges.borders[k][3] < -near) return true;
    return false;
}

static void look(void) {
    u64 view = LS64(scene + SCENE_VIEW), borders = LS64(view + VIEW_BORDERS);
    V eye = LSV(LS64(view + VIEW_SHOT) + SHOT_EYE);
    edges_keep(borders, eye);
    sight = (Sight){.borders = borders, .count = LS32(borders), .cut = jumped(eye, LSV(borders + BORDER))};
    if (sight.cut) render_cut();
}

static bool recent(const u32 *when, u32 most) { return frame - __atomic_load_n(when, __ATOMIC_RELAXED) <= most; }

static u64 mesh_of(u64 figures, u32 k) { return LS64(figures + 8 + 8ull * k) + FIGURE_MESH; }

static u32 count_of(u64 figures) { return LS32(figures) < FIGURES_MOST ? LS32(figures) : FIGURES_MOST; }

static void mark(Marks marks, u32 k) { marks[k / 32] |= 1u << k % 32; }

static bool marked(const Marks marks, u32 k) { return k < FIGURES_MOST && marks[k / 32] >> k % 32 & 1; }

static bool bends(u64 mesh) { return LS64(mesh + BONES) || LS64(mesh + FACES) || LS64(mesh + CLOTH); }

static u32 rays_of(const Slot *slot) {
    if (!bends(slot->mesh)) return 0;
    if (slot->listed != frame) return (u32)FOR_ALL;
    u32 flags = LS32(slot->mesh - FIGURE_MESH + FIGURE_FLAGS);
    if (flags & NO_RAYS) return 0;
    return flags & CHOOSY ? FOR_SPECIAL | (flags >> 10 & FOR_ARROWS) : (u32)FOR_ALL;
}

static V ball_of(const Box *box) {
    V ball = box->corner + (box->sides[0] + box->sides[1] + box->sides[2]) * (V){0.5f, 0.5f, 0.5f, 0.5f};
    ball[3] = (sqrtf(dot3(box->sides[0], box->sides[0])) + sqrtf(dot3(box->sides[1], box->sides[1])) + sqrtf(dot3(box->sides[2], box->sides[2]))) / 2;
    return ball;
}

static void watch(Slot *slot) {
    u64 mesh = slot->mesh;
    Box drawn_at = box_at(mesh + AXES, mesh + WHOLE_BOX), cast_at = box_at(mesh + RAY_AXES, mesh + WHOLE_BOX);
    V ball = ball_of(&drawn_at), other = ball_of(&cast_at), apart = other - ball;
    u32 at = __atomic_fetch_add(&watched_count, 1, __ATOMIC_RELAXED);
    watched[at] = (u16)(slot - slots), watched_rays[at] = rays_of(slot);
    for (u32 k = 0; k < 3; ++k) balls[k][at] = ball[k];
    balls[3][at] = fmaxf(ball[3], sqrtf(dot3(apart, apart)) + other[3]);
}

static bool since(const u32 *when, u32 most) { return *when && recent(when, most); }

static bool choose(Slot *slot) {
    if (slot->chosen == frame) return slot->rests != frame;
    bool called = since(&slot->called, KEEP_RAY), awake = called || sight.cut || since(&slot->owed, OWED) || !outside(slot->mesh);
    slot->chosen = frame;
    slot->rests = awake || recent(&slot->drawn, KEEP) || since(&slot->shaded, KEEP_SHADOW) ? 0 : frame;
    slot->dark = awake || recent(&slot->shown, KEEP) ? 0 : frame;
    count(&asked);
    if (called || slot->rests == frame) watch(slot);
    if (slot->rests != frame) return true;
    count(&rested);
    return false;
}

static void choose_figures(u64 figures) {
    memset(resting, 0, sizeof resting);
    for (u32 k = 0; k < count_of(figures); ++k) {
        Slot *slot = slot_make(mesh_of(figures, k));
        slot->listed = frame;
        if (!choose(slot)) mark(resting, k);
    }
}

static void choose_showing(u64 figures) {
    bool whole = !option(SET_SHORT_LISTS) || frame % WHOLE_EVERY == 0;
    memset(dark, 0, sizeof dark);
    showing.count = left_out = 0;
    for (u32 k = 0; k < count_of(figures); ++k) {
        u64 figure = LS64(figures + 8 + 8ull * k);
        const Slot *slot = slot_at(figure + FIGURE_MESH);
        if (slot->dark == frame) mark(dark, k), ++unlit;
        if (slot->rests == frame && !whole) ++left_out;
        else if (!early_depth_people() || !figure_hidden(figure)) showing.figures[showing.count++] = figure;
    }
    lit_asked += count_of(figures);
}

static u64 list_showing(void) {
    if (left_out) count(&short_passes);
    __atomic_fetch_add(&passed_over, left_out, __ATOMIC_RELAXED);
    return (u64)&showing;
}

static void report(void) {
    if (frame % REPORT_FRAMES) return;
    say("unseen: %llu of %llu people and things left out, %llu of %llu without light; wanted all the same: %llu in the main picture, %llu in others, %llu twice in a row, %llu soon after its shadow; drawn unprepared %llu; rays held for a frame %llu, blind %llu; mirrors outside the picture %llu of %llu",
        rested, asked, unlit, lit_asked, late_main, late_others, late_twice, late_soon, stale, rays_held, rays_blind, mirrors_left_out, mirrors);
    if (short_passes) say("short lists: %llu passes of the camera went over %llu people and things nobody prepared", short_passes, passed_over);
}

GUEST Ret f_0b23b50(u64 rdi, u64 figures, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    bool wanted = option(SET_SKIP_UNSEEN) != 0;
    scene = figures - LIT_FIGURES;
    early_depth_frame();
    lamp_maps_frame();
    sun_maps_frame();
    ++frame, watched_count = 0;
    if (used > SLOTS / 2 || wanted != active) slots_forget(), newcomers_count = 0;
    active = wanted;
    if (active) {
        newcomers_take();
        look();
        choose_figures(scene + FIGURES);
        report();
    }
    choose_showing(figures);
    return f_0b23b50_original(rdi, figures, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static void run_awake(GuestFn *work, u64 job, u32 size, u32 range, const Marks left_out, u64 rsp, Thread *c) {
    u8 piece[UPDATE_SIZE] __attribute__((aligned(16)));
    u32 at = LS32(job + range), end = LS32(job + range + 4);
    memcpy(piece, (const void *)job, size);
    while (at < end) {
        u32 to = at + 1;
        while (to < end && marked(left_out, to) == marked(left_out, at)) ++to;
        SS32(piece + range, at), SS32(piece + range + 4, to);
        if (!marked(left_out, at)) work((u64)piece, 0, 0, 0, 0, 0, rsp, c, (V){0}, (V){0}, (V){0}, (V){0}, (V){0}, (V){0}, (V){0}, (V){0});
        at = to;
    }
}

GUEST Ret f_0c25cd0(u64 job, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!active) return f_0c25cd0_original(job, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    run_awake(f_0c25cd0_original, job, LIGHT_SIZE, LIGHT_FROM, dark, rsp, c);
    return (Ret){0};
}

GUEST Ret f_0ab1ab0(u64 job, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!active || LS64(job + UPDATE_FIGURES) != scene + FIGURES) return f_0ab1ab0_original(job, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    run_awake(f_0ab1ab0_original, job, UPDATE_SIZE, UPDATE_FROM, resting, rsp, c);
    return (Ret){0};
}

static bool to_prepare(u64 mesh) {
    Slot *slot = slot_at(mesh);
    if (!slot->mesh) {
        u32 at = __atomic_fetch_add(&newcomers_count, 1, __ATOMIC_RELAXED);
        if (at < NEWCOMERS) newcomers[at] = mesh;
        return true;
    }
    if (!choose(slot)) return false;
    slot->prepared = frame;
    return true;
}

GUEST Ret f_0b776c0(u64 mesh, u64 streams, u64 work, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (active && !to_prepare(mesh)) return (Ret){0};
    return f_0b776c0_original(mesh, streams, work, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0b77d60(u64 mesh, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (active && slot_at(mesh)->rests == frame) return (Ret){0};
    return f_0b77d60_original(mesh, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static bool mirror_outside(u64 shot) {
    ++mirrors;
    if (!option(SET_SKIP_MIRROR) || (isfinite(LSV(shot + SHOT_WIDTH)[0]) && isfinite(LSV(shot + SHOT_HEIGHT)[1]))) return false;
    ++mirrors_left_out;
    return true;
}

GUEST Ret f_0ab33a0(u64 rdi, u64 rsi, u64 rdx, u64 pass, u64 view, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    static u64 nobody[64];
    if ((u32)pass == MIRROR_PASS && mirror_outside(LS64(rsp + ARGUMENT_SHOT))) return (Ret){0};
    bool ours = LS64(rsp + ARGUMENT_FIGURES) == scene + LIT_FIGURES;
    early_depth_pass((u32)pass, (u32)view, ours);
    if (ours && main_camera((u32)view)) SS64(rsp + ARGUMENT_FIGURES, list_showing());
    if ((u32)pass == SUN_PASS && (u32)view == SUN_VIEW) return sun_draw(LS64(LS64(scene + SCENE_VIEW) + VIEW_SHOT), rsi, rdx, view, r9, rsp, c, x1);
    if ((u32)pass == LAMP_PASS) return lamp_draw(rsi, rdx, r9, rsp, c, x1);
    if (active && (u32)pass == EMPTY_PASS) SS64(rsp + ARGUMENT_FIGURES, (u64)nobody), SS64(rsp + ARGUMENT_PLACES, (u64)nobody);
    return f_0ab33a0_original(rdi, rsi, rdx, pass, view, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static void refuse(Slot *slot, bool main) {
    u32 before = __atomic_exchange_n(&slot->owed, frame, __ATOMIC_RELAXED);
    if (before != frame && since(&before, OWED)) count(&late_twice);
    if (since(&slot->shaded, 2 * KEEP_SHADOW)) count(&late_soon);
    count(main ? &late_main : &late_others);
}

static void drawn(Slot *slot, u32 pass) {
    if (slot->prepared != frame) count(&stale);
    __atomic_store_n(&slot->owed, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&slot->drawn, frame, __ATOMIC_RELAXED);
    if (pass == SUN_PASS || pass == LAMP_PASS) __atomic_store_n(&slot->shaded, frame, __ATOMIC_RELAXED);
    else if (pass != DEPTH_PASS) __atomic_store_n(&slot->shown, frame, __ATOMIC_RELAXED);
}

bool unseen_shown(u64 mesh) {
    const Slot *slot = active ? slot_at(mesh) : NULL;
    return !slot || !slot->mesh || (slot->rests != frame && slot->dark != frame);
}

bool unseen_ready(u64 part, u32 view, u32 pass, u64 mesh) {
    Slot *slot = active ? slot_at(mesh) : NULL;
    if (!slot || !slot->mesh || !part_in_view(part, view)) return true;
    bool lit = pass != DEPTH_PASS && pass != SUN_PASS && pass != LAMP_PASS;
    if (slot->rests == frame || (lit && slot->dark == frame)) return refuse(slot, view == MAIN_VIEW || view == DEPTH_VIEW), false;
    drawn(slot, pass);
    return true;
}

static bool call(Slot *slot) {
    __atomic_store_n(&slot->called, frame, __ATOMIC_RELAXED);
    return slot->rests == frame;
}

static bool wakes(u64 ray) {
    V from = LSV(ray), half = (LSV(ray + RAY_END) - from) * (V){0.5f, 0.5f, 0.5f, 0.5f}, middle = from + half;
    float32x4_t reach = vdupq_n_f32(sqrtf(dot3(half, half)));
    bool any = false;
    for (u32 k = 0; k < watched_count; k += 4) {
        float32x4_t most = vaddq_f32(vld1q_f32(balls[3] + k), reach), apart = vdupq_n_f32(0);
        for (u32 axis = 0; axis < 3; ++axis) {
            float32x4_t along = vsubq_f32(vld1q_f32(balls[axis] + k), vdupq_n_f32(middle[axis]));
            apart = vaddq_f32(apart, vmulq_f32(along, along));
        }
        uint32x4_t near = vcleq_f32(apart, vmulq_f32(most, most));
        if (!vmaxvq_u32(near)) continue;
        u32 flags[4];
        vst1q_u32(flags, near);
        for (u32 lane = 0; lane < 4 && k + lane < watched_count; ++lane)
            if (flags[lane] && watched_rays[k + lane] & LS32(ray + RAY_FLAGS)) any |= call(&slots[watched[k + lane]]);
    }
    return any;
}

static bool rays_wake(u64 caster) {
    bool any = false;
    for (u32 q = 0; q < RAY_QUEUES; ++q) {
        u64 queue = caster + RAY_QUEUE + RAY_QUEUE_SIZE * (u64)q;
        for (u32 k = 0; k < __atomic_load_n((const u32 *)(queue + RAY_COUNT), __ATOMIC_ACQUIRE); ++k) any |= wakes(LS64(queue + RAY_ROW) + RAY_SIZE * (u64)((LS32(queue) + k) % LS32(queue + RAY_ROOM)));
    }
    return any;
}

GUEST Ret f_0b5c090(u64 caster, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    static u32 waits;
    bool touched = active && rays_wake(caster);
    if (touched && ++waits < RAY_WAITS) return count(&rays_held), (Ret){0};
    waits = 0;
    return f_0b5c090_original(caster, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0b78460(u64 mesh, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Slot *slot = active ? slot_at(mesh) : NULL;
    if (slot && slot->mesh && slot->rests == frame && bends(mesh)) return call(slot), count(&rays_blind), (Ret){0};
    return f_0b78460_original(mesh, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
