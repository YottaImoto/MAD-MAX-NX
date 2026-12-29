#include "../../../base/runtime/measure.h"
#include "passes.h"
#include "sizes.h"

enum { COUNT_FRAMES = 60, REPORT_FRAMES = 600 };
enum { FRAME_SETTINGS = 0xE0, FRAME_CORNERS = 0x820 };
enum { PLAYER_SETTINGS = 0x156A488, LOCKED_TO_30 = 0x2F64 };
enum { RENDER_SETTINGS = 0x1961CD8, SOFT_SHADOW_WEIGHT = 0x1DC, SOFT_SHADOW_OFFSET = 0x1E0 };

GuestFn f_0007830_original, f_000ef90_original, f_00fd1b0, f_0b3cba0;

static float part(Setting setting, u64 most) {
    u64 percent = option(setting);
    return (float)(percent < 25 ? 25 : percent > most ? most : percent) / 100;
}

static u32 people;

u32 measure_people(void) { return __atomic_load_n(&people, __ATOMIC_RELAXED); }

static void crowd_report(u64 rsp, Thread *c) {
    static u32 frames;
    if (++frames % (measuring() ? COUNT_FRAMES : REPORT_FRAMES)) return;
    V none = {0};
    u32 now = (u32)f_00fd1b0(0, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).rax;
    __atomic_store_n(&people, now, __ATOMIC_RELAXED);
    if (now && !(frames % REPORT_FRAMES)) say("people in the street: %u, the most asked for %u", now, (u32)option(SET_CROWD));
}

static void lock_open(u64 rsp, Thread *c) {
    static bool told;
    V none = {0};
    u64 settings = LS64((u64)game_image() + PLAYER_SETTINGS);
    if (!option(SET_SHORT_MENU) || !LS32(settings + LOCKED_TO_30)) return;
    say_once(&told, "the limit of 30 frames of the game was on in the saves of the player, it is turned off");
    SS32(settings + LOCKED_TO_30, 0);
    f_0b3cba0(0, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none);
}

GUEST Ret f_0007830(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_0007830_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    vanish_frame();
    lock_open(rsp, c);
    crowd_report(rsp, c);
    return done;
}

static void soft_shadows(bool rimless) {
    u64 settings = *(const u64p *)((u64)game_image() + RENDER_SETTINGS);
    *(float *)(settings + SOFT_SHADOW_WEIGHT) = rimless ? 6 : 1;
    *(float *)(settings + SOFT_SHADOW_OFFSET) = rimless ? 0.125f : 0;
}

GUEST Ret f_000ef90(u64 frame, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_000ef90_original(frame, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    if (!option(SET_CORNER_SHADE)) SS8(frame + FRAME_CORNERS, 0);
    soft_shadows(option(SET_RIMLESS_SHADOWS));
    sun_steps(*(const u64p *)(frame + FRAME_SETTINGS), part(SET_SHADOW_DISTANCE, shadows_farthest()));
    return done;
}
