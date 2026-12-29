#include "runtime.h"

enum { EVERY = 2, REPORT_FRAMES = 600 };

GuestFn f_0712ae0_original, f_07130d0_original, f_0713290_original, f_0713580_original;

static bool rests;

static void report(u32 frames, u64 left_out) {
    if (frames % REPORT_FRAMES || !left_out) return;
    say("late muffling: the walls between the player and the sounds were not asked in %llu of %u frames", left_out, frames);
}

static void choose(void) {
    static u32 frames;
    static u64 left_out;
    rests = option(SET_LATE_MUFFLING) && ++frames % EVERY;
    left_out += rests;
    report(frames, left_out);
}

GUEST Ret f_0712ae0(u64 sounds, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    choose();
    return rests ? (Ret){0} : f_0712ae0_original(sounds, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_07130d0(u64 sounds, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return rests ? (Ret){0} : f_07130d0_original(sounds, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0713290(u64 sounds, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return rests ? (Ret){0} : f_0713290_original(sounds, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0713580(u64 sounds, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return rests ? (Ret){0} : f_0713580_original(sounds, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
