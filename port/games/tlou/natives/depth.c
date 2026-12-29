#include "passes.h"

#include <string.h>

enum { OPTIONS = 0x181A770, ASYNC_DEPTH = 0x7D1, READ_BEFORE_NORMALS = 0x7D0, LABELS = 0x180CB98, DEPTH_DONE = 0x28, SMALL_DEPTH_DONE = 0x38, TARGETS = 0x17A1290, SCENE_DEPTH = 0x5478 };
enum { DEPTH_LOOK = 0xA8, NORMAL_LOOK = 0xA0, FADING_DEPTH = 0x118, LOOK_PIXELS = 0x10, LOOK_STATE = 0x20, PIXEL_SHADER = 0x30, EMPTY_SHADER = 0x0C };
enum { STATE_CLEAR = 0x39, STATE_FUNCTION = 0x6C };
enum { ARGUMENT_STATE = 0x20, ARGUMENT_FADE = 0x28, STATES = 256, REPORT_FRAMES = 600 };
enum { FIGURE, PLACE, OTHER, THING = 3, MERGED = 4, CHECKED = 8 };
enum { CHOICES = 16384, JOINS = 1, LEFT = 2, WROTE = 4, SHADED = 8, FRAME_AT = 4, FRAMES = 0xFFFFF, NAME_AT = 24 };

typedef struct {
    u8 stencil, read, write, mark;
    u32 failed, hidden, passed, test, back_failed, back_hidden, back_passed, back_test;
    u8 sides[3], own_offset;
    u32 offset;
    u8 own_function, blank[3];
    u32 function;
    u8 own_check, check, own_write, writes;
} State;

GuestFn f_0b74860_original, f_0a9c7f0_original, f_0c16590_original, f_0b311a0_original, f_0b2ecb0_original, f_0b30a70;

static const V none;

static State states[STATES];
static u32 states_used, states_lock;
static bool merges, people;

static u64 image(u64 at) { return (u64)game_image() + at; }

static u64 label_at(u64 at) { return LS64(image(LABELS)) + at; }

static u64 choices[CHOICES], joined, kept_early, written_alone, lost, hidden;
static u32 frame;
static i32 left_alone, wrote_alone;

static u32 torn(void) {
    u32 count = 0;
    for (u32 at = 0; at < CHOICES; ++at) count += (choices[at] >> FRAME_AT & FRAMES) == frame && (choices[at] & (LEFT | WROTE | SHADED)) == (LEFT | SHADED);
    return count;
}

static void check(void) {
    static bool told;
    u32 now = left_alone ? torn() : 0;
    if (now) say_once(&told, "BROKEN early depth: %u solid things left the early pass, missed their normals and were shaded all the same", now);
    lost += now, hidden += (u64)left_alone - now, written_alone += (u64)wrote_alone;
    left_alone = wrote_alone = 0;
}

static void report(void) {
    if (frame % REPORT_FRAMES || !joined) return;
    say("early depth: %llu solid things joined with their normals, %llu of them lost, %llu hidden by the game before their normals, %llu drawn with their normals alone, %llu draws kept early, %u kinds of depth states", joined, lost, hidden, written_alone, kept_early, states_used);
}

void early_depth_frame(void) {
    check();
    report();
    frame = frame % FRAMES + 1;
    merges = option(SET_JOINED_DEPTH) && LS8(image(OPTIONS) + ASYNC_DEPTH) && !LS8(image(OPTIONS) + READ_BEFORE_NORMALS);
    people = merges && option(SET_JOINED_PEOPLE);
}

bool early_depth_people(void) { return people; }

void early_depth_pass(u32 pass, u32 view, bool scene) {
    bool ours = scene && merges && ((pass == DEPTH_PASS && view == DEPTH_VIEW) || ((pass == NORMAL_PASS || pass == COLOR_PASS) && view == MAIN_VIEW));
    bool checked = main_camera(view) && !(scene && people);
    thread_current()->drawing = (u8)(FIGURE | (ours ? MERGED : 0) | (checked ? CHECKED : 0));
}

static bool shades_pixels(u64 pixels) {
    u64 shader = LS64(pixels + PIXEL_SHADER);
    return shader && !LS8(LS64(shader) + EMPTY_SHADER);
}

static bool solid(u64 part, u32 fade) {
    u64 depth = LS64(part + DEPTH_LOOK), normal = LS64(part + NORMAL_LOOK);
    if (!depth || !normal || (fade == 1 && LS64(part + FADING_DEPTH))) return false;
    u64 pixels = LS64(depth + LOOK_PIXELS), state = LS64(normal + LOOK_STATE);
    if (!pixels || shades_pixels(pixels) || !state || LS8(state + STATE_CLEAR)) return false;
    return part_in_view(part, DEPTH_VIEW) && part_in_view(part, MAIN_VIEW);
}

static u64 *choice_of(u64 part, u64 mesh, u32 fade) {
    u64 name = (part ^ mesh * 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull, key = name >> NAME_AT << (NAME_AT - FRAME_AT) | frame;
    name ^= name >> 32;
    for (u32 step = 0, at = (u32)(name % CHOICES); step < CHOICES; ++step, at = (at + 1) % CHOICES) {
        u64 have = __atomic_load_n(&choices[at], __ATOMIC_RELAXED);
        if ((have >> FRAME_AT & FRAMES) != frame) {
            u64 made = key << FRAME_AT | (solid(part, fade) && unseen_shown(mesh) ? JOINS : 0);
            if (__atomic_compare_exchange_n(&choices[at], &have, made, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return &choices[at];
        }
        if (have >> FRAME_AT == key) return &choices[at];
    }
    return NULL;
}

static bool joins(u64 part, u64 mesh, u32 fade, u64 mark) {
    u64 *choice = choice_of(part, mesh, fade);
    if (!choice || !(__atomic_load_n(choice, __ATOMIC_RELAXED) & JOINS)) return false;
    u64 before = __atomic_fetch_or(choice, mark, __ATOMIC_RELAXED);
    if (before & mark || mark == SHADED) return true;
    if (mark == LEFT) __atomic_fetch_add(&joined, 1, __ATOMIC_RELAXED);
    if (before & (LEFT | WROTE)) __atomic_fetch_sub(mark == LEFT ? &wrote_alone : &left_alone, 1, __ATOMIC_RELAXED);
    else __atomic_fetch_add(mark == LEFT ? &left_alone : &wrote_alone, 1, __ATOMIC_RELAXED);
    return true;
}

static u8 mark_of(u64 mesh, u8 thing) {
    u32 flags = LS32(mesh - FIGURE_MESH + FIGURE_FLAGS);
    return thing == PLACE ? 0 : flags & 0x20 ? 0x40 : (u8)((flags >> 8 & 0x40) ^ 0xC0);
}

static bool may_join(u8 drawing) { return drawing & MERGED && ((drawing & THING) == PLACE || ((drawing & THING) == FIGURE && people)); }

static u64 trace_of(u32 pass) { return pass == DEPTH_PASS ? LEFT : pass == NORMAL_PASS ? WROTE : SHADED; }

static u64 state_found(const State *state) {
    for (u32 k = 0; k < __atomic_load_n(&states_used, __ATOMIC_ACQUIRE); ++k)
        if (!memcmp(&states[k], state, sizeof *state)) return (u64)&states[k];
    return 0;
}

static u64 state_added(const State *state) {
    u32 at = states_used;
    if (at == STATES) stop("early depth: more than %u kinds of depth states", STATES);
    states[at] = *state;
    __atomic_store_n(&states_used, at + 1, __ATOMIC_RELEASE);
    return (u64)&states[at];
}

static u64 state_kept(const State *state) {
    u64 kept = state_found(state);
    if (kept) return kept;
    lock_take(&states_lock);
    kept = state_found(state);
    if (!kept) kept = state_added(state);
    lock_give(&states_lock);
    return kept;
}

static u64 writing_state(u64 part, u64 mesh, u8 thing, u64 before) {
    State state = *(const State *)before;
    if (!state.own_offset) state.offset = 0;
    memset(state.blank, 0, sizeof state.blank);
    state.stencil = 1, state.read = state.write = 0xFF, state.mark = mark_of(mesh, thing);
    state.failed = state.hidden = state.back_failed = state.back_hidden = 1;
    state.passed = state.back_passed = 2, state.test = state.back_test = 7;
    state.own_function = 1, state.function = LS32(LS64(LS64(part + DEPTH_LOOK) + LOOK_STATE) + STATE_FUNCTION);
    state.own_check = state.check = state.own_write = state.writes = 1;
    return state_kept(&state);
}

GUEST Ret f_0b74860(u64 part, u64 rsi, u64 view, u64 pass, u64 r8, u64 mesh, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u8 drawing = thread_current()->drawing;
    if ((drawing & (CHECKED | THING)) == (CHECKED | FIGURE) && figure_hidden(mesh - DRAW_MESH - FIGURE_MESH)) return (Ret){0};
    if (!unseen_ready(part, (u32)view, (u32)pass, mesh - DRAW_MESH)) return (Ret){0};
    if ((u32)pass == LAMP_PASS && lamp_part_waits(part, mesh - DRAW_MESH, LS32(rsp + ARGUMENT_FADE), (drawing & THING) != OTHER)) return (Ret){0};
    if ((u32)pass == SUN_PASS && sun_part_aside(part, mesh - DRAW_MESH)) return (Ret){0};
    if (may_join(drawing) && joins(part, mesh - DRAW_MESH, LS32(rsp + ARGUMENT_FADE), trace_of((u32)pass))) {
        if ((u32)pass == DEPTH_PASS) return (Ret){0};
        if ((u32)pass == NORMAL_PASS) SS64(rsp + ARGUMENT_STATE, writing_state(part, mesh - DRAW_MESH, drawing & THING, LS64(rsp + ARGUMENT_STATE)));
    } else if (drawing & MERGED && (u32)pass == DEPTH_PASS) {
        __atomic_fetch_add(&kept_early, 1, __ATOMIC_RELAXED);
    }
    return f_0b74860_original(part, rsi, view, pass, r8, mesh, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

static void thing_set(u8 thing) {
    GuestThread *thread = thread_current();
    thread->drawing = (thread->drawing & ~THING) | thing;
}

GUEST Ret f_0a9c7f0(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    thing_set(PLACE);
    Ret done = f_0a9c7f0_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    thing_set(FIGURE);
    return done;
}

GUEST Ret f_0c16590(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    thing_set(OTHER);
    Ret done = f_0c16590_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    thing_set(FIGURE);
    return done;
}

GUEST Ret f_0b311a0(u64 commands, u64 label, u64 value, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (merges && label == label_at(DEPTH_DONE)) return (Ret){0};
    return f_0b311a0_original(commands, label, value, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0b2ecb0(u64 commands, u64 label, u64 value, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (merges && label == label_at(SMALL_DEPTH_DONE)) {
        f_0b30a70(commands, LS64(LS64(image(TARGETS) + SCENE_DEPTH) + 0x10), 0, 1, 0, 0, rsp, c, none, none, none, none, none, none, none, none);
        f_0b311a0_original(commands, label_at(DEPTH_DONE), 1, 0, 0, 0, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    }
    return f_0b2ecb0_original(commands, label, value, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
