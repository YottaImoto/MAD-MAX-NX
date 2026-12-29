#include "passes.h"
#include "../../../base/gpu/pm4/render.h"

#include <string.h>

enum { TARGETS = 0x17A1290, SET_ROW = 0x50, SET_DEPTH = 0x4898, FIRST_MAP = 0x3D, LAST_MAP = 0x41, ADDRESS_HIGH = 0x3F };
enum { LAMP_MATRIX = 0x100, MATRIX = 0x40, AXES = 0x50, CLOTH = 0xD8, FACES = 0xE0, BONES = 0xE8, JOINT_PLACES = 0x30, JOINT_COUNT = 0x50, JOINT = 0x30, HEAD_JOINTS = 3 };
enum { PART_POINTS = 0x00, PART_MODEL = 0x28, PART_INDICES = 0x10, PART_LOOK = 0x60, PART_STREAMS = 0x140, STREAMS = 4, ARGUMENT_PIECES = 0x60 };
enum { LAYERS = 16, POSES = 8192, RESTS = 16, WASTED_MOST = 8, DRAW_WORTH = 512 * 512 / 16, SIDE_BITS = 14, SIDE_MASK = 0x3FFF, WAITS = 120, LATENCY = 4, REPORT_FRAMES = 600 };
enum { ORDERS_AT = 0x10, ORDER_WORDS = 1 + LAYER_WORDS };
enum : u32 { ORDER = 0xC0001000 | (LAYER_WORDS - 1) << 16 };

typedef struct {
    u64 mesh, head, sum;
    u32 frame, since;
    u32 lock;
} Pose;

typedef struct {
    u64 lamp, sum, address;
    u32 slice, size, drawn, wasted, waits;
} Layer;

typedef enum { STILL_ONLY, MOVING_ONLY } Half;

typedef struct {
    Half half;
    u64 sum;
    u32 still, moving;
} Work;

GuestFn f_0ab33a0_original, f_0abd6e0_original;

static Pose poses[POSES];
static u32 poses_used, frame = RESTS;
static Layer layers[LAYERS];
static u64 passes, taken, filled, missed, poor, left_out;

static u64 mix(u64 sum, u64 value) {
    sum = (sum ^ value) * 0x9E3779B97F4A7C15ull;
    return sum ^ sum >> 29;
}

static u64 mix_all(u64 sum, u64 from, u64 bytes) {
    for (u64 at = 0; at < bytes; at += 8) sum = mix(sum, LS64(from + at));
    return sum;
}

static void count(u64 *what, u64 by) { __atomic_fetch_add(what, by, __ATOMIC_RELAXED); }

static void report(void) {
    if (frame % REPORT_FRAMES || !passes) return;
    say("lamp maps: %llu drawn, of %llu the still half was kept from before, for %llu made anew, %llu had changed after all, %llu had too little of it; %llu draws left out", passes, taken, filled, missed, poor, left_out);
}

void lamp_maps_frame(void) {
    report();
    ++frame;
    if (poses_used > POSES / 2) memset(poses, 0, sizeof poses), poses_used = 0;
}

static Pose *pose_at(u64 mesh) {
    for (u32 at = (u32)((mesh >> 4) * 0x9E3779B97F4A7C15ull >> 51);; at = (at + 1) % POSES) {
        u64 have = __atomic_load_n(&poses[at].mesh, __ATOMIC_ACQUIRE);
        if (have == mesh) return &poses[at];
        if (have) continue;
        if (__atomic_compare_exchange_n(&poses[at].mesh, &have, mesh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return __atomic_fetch_add(&poses_used, 1, __ATOMIC_RELAXED), &poses[at];
        if (have == mesh) return &poses[at];
    }
}

static void pose_look(Pose *pose, u64 mesh) {
    u64 bones = LS64(mesh + BONES), joints = bones ? LS64(bones + JOINT_PLACES) : 0, bytes = joints ? (u64)LS32(bones + JOINT_COUNT) * JOINT : 0;
    u64 first = bytes < HEAD_JOINTS * JOINT ? bytes : HEAD_JOINTS * JOINT, head = mix_all(mix_all(mesh, mesh + AXES, MATRIX), joints, first);
    u64 sum = head == pose->head ? mix_all(head, joints + first, bytes - first) : 0;
    if (!sum || sum != pose->sum) pose->since = frame;
    pose->head = head, pose->sum = sum, pose->frame = frame;
}

static bool mesh_still(u64 mesh, u64 *sum) {
    if (LS64(mesh + CLOTH) || LS64(mesh + FACES)) return false;
    Pose *pose = pose_at(mesh);
    lock_take(&pose->lock);
    if (pose->frame != frame) pose_look(pose, mesh);
    bool still = frame - pose->since >= RESTS;
    *sum = pose->sum;
    lock_give(&pose->lock);
    return still;
}

static u64 part_sum(u64 part, u64 mesh, u32 fade) {
    u64 sum = mix(mix(mix(part, mesh), LS64(part + PART_LOOK)), LS64(part + PART_INDICES)) + LS32(part + PART_POINTS);
    sum = mix(mix(sum, LS64(part + PART_MODEL)), (u64)fade << 1 | part_in_view(part, 0));
    return LS64(mesh + BONES) ? sum : mix_all(sum, part + PART_STREAMS, STREAMS * 8);
}

bool lamp_part_waits(u64 part, u64 mesh, u32 fade, bool known) {
    Work *work = thread_current()->pass;
    if (!work) return false;
    u64 pose;
    bool still = known && mesh_still(mesh, &pose);
    if (still) work->sum += mix(part_sum(part, mesh, fade), pose), ++work->still;
    else ++work->moving;
    return still != (work->half == STILL_ONLY);
}

static Layer *layer_now(void) {
    u32 code = thread_current()->layer, target = code >> 8, slice = code & 0xFF;
    if (!code || slice >= LAYERS) return NULL;
    Layer *layer = &layers[slice];
    layer->slice = slice;
    const u32 *words = *(const u32 *const *)LS64((u64)game_image() + TARGETS + target * SET_ROW + SET_DEPTH);
    layer->size = words[2];
    layer->address = ((u64)(words[1] & ADDRESS_HIGH) << 32 | words[0]) << 8;
    return layer;
}

static u64 key_of(const Layer *layer) { return mix(layer->lamp, layer->sum); }

static u32 *order_put(u64 commands, u32 action, const Layer *layer) {
    u32 *to = (u32 *)LS64(commands + ORDERS_AT);
    u64 key = key_of(layer);
    const u32 order[ORDER_WORDS] = {ORDER, LAYER_MARK, action, (u32)(layer->address >> 8), layer->slice, (u32)key, (u32)(key >> 32)};
    memcpy(to, order, sizeof order);
    SS64(commands + ORDERS_AT, (u64)(to + ORDER_WORDS));
    return to + 2;
}

GUEST Ret f_0abd6e0(u64 targets, u64 commands, u64 target, u64 slice, u64 level, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    thread_current()->layer = (u32)target >= FIRST_MAP && (u32)target <= LAST_MAP ? (u32)target << 8 | (u32)slice : 0;
    __attribute__((musttail)) return f_0abd6e0_original(targets, commands, target, slice, level, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

typedef struct {
    u64 commands, rdx, lens, rsp;
    Thread *thread;
    V x1;
} Pass;

static Ret half_draw(const Pass *pass, Work *work) {
    u64 pieces = LS64(pass->rsp + ARGUMENT_PIECES);
    if (work && work->half == STILL_ONLY) SS64(pass->rsp + ARGUMENT_PIECES, 0);
    thread_current()->pass = work;
    Ret done = f_0ab33a0_original(0, pass->commands, pass->rdx, LAMP_PASS, 0, pass->lens, pass->rsp, pass->thread, (V){0}, pass->x1, (V){0}, (V){0}, (V){0}, (V){0}, (V){0}, (V){0});
    thread_current()->pass = NULL;
    SS64(pass->rsp + ARGUMENT_PIECES, pieces);
    return done;
}

static void layer_rests(Layer *layer) { layer->wasted = 0, layer->waits = frame + WAITS; }

static bool worth_keeping(const Layer *layer, u32 still) {
    u32 points = ((layer->size & SIDE_MASK) + 1) * ((layer->size >> SIDE_BITS & SIDE_MASK) + 1);
    return still * DRAW_WORTH >= points;
}

static void layer_wasted(Layer *layer) {
    if (++layer->wasted >= WASTED_MOST) layer_rests(layer);
    else layer->waits = frame + LATENCY;
}

static Ret layer_take(const Pass *pass, Layer *layer) {
    Work moving = {.half = MOVING_ONLY}, still = {.half = STILL_ONLY};
    u32 *action = order_put(pass->commands, LAYER_TAKE, layer);
    Ret done = half_draw(pass, &moving);
    if (moving.sum == layer->sum) return layer->wasted = 0, count(&taken, 1), count(&left_out, moving.still), done;
    *action = LAYER_NOTHING;
    layer->sum = 0;
    layer_wasted(layer), count(&missed, 1);
    half_draw(pass, &still);
    return done;
}

static Ret layer_fill(const Pass *pass, Layer *layer) {
    Work still = {.half = STILL_ONLY}, moving = {.half = MOVING_ONLY};
    half_draw(pass, &still);
    layer->sum = still.sum;
    layer_wasted(layer);
    if (!worth_keeping(layer, still.still)) layer_rests(layer), count(&poor, 1);
    else order_put(pass->commands, LAYER_SAVE, layer), count(&filled, 1);
    return half_draw(pass, &moving);
}

Ret lamp_draw(u64 commands, u64 rdx, u64 lens, u64 rsp, Thread *c, V x1) {
    Pass pass = {commands, rdx, lens, rsp, c, x1};
    Layer *layer = option(SET_STILL_LAMPS) ? layer_now() : NULL;
    if (!layer || layer->drawn == frame) return half_draw(&pass, NULL);
    layer->drawn = frame;
    u64 lamp = mix_all(mix(mix(layer->address, thread_current()->layer), layer->size), LS64(rsp + ARGUMENT_SHOT) + LAMP_MATRIX, MATRIX);
    bool same = layer->lamp == lamp;
    layer->lamp = lamp;
    count(&passes, 1);
    if (!same) layer->sum = 0, layer->wasted = 0, layer->waits = 0;
    if (layer->sum && gpu_layer_saved(key_of(layer))) return layer_take(&pass, layer);
    return same && layer->waits <= frame ? layer_fill(&pass, layer) : half_draw(&pass, NULL);
}
