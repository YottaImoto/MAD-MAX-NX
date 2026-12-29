#include "runtime.h"

#include <math.h>

enum { EVERY = 3, REPORT_LOOKS = 30000 };
enum { CLOCK = 0x1524A70, CLOCK_TIME = 0x18, TIME_FRAME = 0x28, TURN_NUMBER = 0xD0 };
enum { UPDATE_PERSON = 0x08, CASTER = 0x860, RAYS = 0x10, RAY_FLAGS = 0x5A, ASK = 1, ANSWERED = 2 };
enum { PLACE = 0x110, FLAGS = 0x3B8, NO_RAYS = 0x100, STOOD = 0x200, SURFACE = 0x758, BODY = 0x760, BODY_NUMBER = 0x768, GROUND = 0x770, SLOPE = 0x780, LAST_GROUND = 0x7A0 };

GuestFn f_00f4750_original, f_00f4dc0_original, f_00f8910_original;

static u8 *ray_flags(u64 person) { return (u8 *)(LS64(LS64(person + CASTER) + RAYS) + RAY_FLAGS); }

static bool stands(u64 person) { return LS64(person + SURFACE) && (LS16(person + FLAGS) & (NO_RAYS | STOOD)) == STOOD; }

static bool near_the_ground(u64 person) {
    static const float ASIDE = 1, HIGH = 0.5f;
    V way = LSV(person + PLACE) - LSV(person + LAST_GROUND);
    return fabsf(way[0]) < ASIDE && fabsf(way[1]) < HIGH && fabsf(way[2]) < ASIDE;
}

static bool held(u64 person) { return stands(person) && !(*ray_flags(person) & (ASK | ANSWERED)); }

static bool looks_now(u64 person, u64 rsp, Thread *c) {
    V none = {0};
    u64 frame = LS64(LS64((u64)game_image() + CLOCK + CLOCK_TIME) + TIME_FRAME);
    u32 number = (u32)((GuestFn *)LS64(LS64(person) + TURN_NUMBER))(person, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).rax;
    return frame % EVERY == number % EVERY;
}

static bool rests(u64 person, u64 rsp, Thread *c) {
    static u64 looks, left_out;
    if (!option(SET_LATE_GROUND)) return false;
    bool rest = stands(person) && near_the_ground(person) && !looks_now(person, rsp, c);
    u64 left = __atomic_add_fetch(&left_out, rest, __ATOMIC_RELAXED), all = __atomic_add_fetch(&looks, 1, __ATOMIC_RELAXED);
    if (all % REPORT_LOOKS == 0) say("late ground: %llu of %llu looks for the ground under passers-by left out", left, all);
    return rest;
}

static void ground_follow(u64 person) {
    static const float STEEP = 0.5f;
    V place = LSV(person + PLACE), ground = LSV(person + LAST_GROUND), slope = LSV(person + SLOPE), way = place - ground;
    if (near_the_ground(person)) place[1] = ground[1] - (slope[1] > STEEP ? (way[0] * slope[0] + way[2] * slope[2]) / slope[1] : 0);
    *(VP *)(person + GROUND) = place;
}

GUEST Ret f_00f4750(u64 person, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!rests(person, rsp, c)) return f_00f4750_original(person, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    *ray_flags(person) &= (u8)~ASK;
    return (Ret){0};
}

GUEST Ret f_00f4dc0(u64 person, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!held(person)) return f_00f4dc0_original(person, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    ground_follow(person);
    return (Ret){0};
}

GUEST Ret f_00f8910(u64 update, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 person = LS64(update + UPDATE_PERSON), body = LS64(person + BODY);
    u32 number = LS32(person + BODY_NUMBER);
    bool keeps = held(person);
    Ret done = f_00f8910_original(update, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    if (keeps) *(u64p *)(person + BODY) = body, *(u32p *)(person + BODY_NUMBER) = number;
    return done;
}
