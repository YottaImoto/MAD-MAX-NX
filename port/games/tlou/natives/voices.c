#include "runtime.h"

enum { EFFECTS = 0x1BC6C20, EFFECT_COUNT = 5, GROUPS = 0x1BC6BC0, GROUP_COUNT = 0x1BC6C14, GROUP_SIZE = 0x28 };
enum { VOICES = 0x1BC6E48, VOICE_COUNT = 0x1BC6E40, VOICE_SIZE = 0xB0, CHANGED = 0x98, PLAYER = 0xA0 };
enum { DEGREE = 0x11B24C8, PLACE_ROUND = 0x1000, ROUND = 0x168, SPEAKER = 0x80000000, LOW_SPEAKER = 0x80000006 };

GuestFn f_0d32c60_original;
GuestFn f_0d2fa00, f_0d2fa70, f_0d695d0, f_0d2fae0, f_0d24160, f_0d2fb10, f_0d31d20, f_0d31850;

static void place_voice(u64 voice, u64 rsp, Thread *c) {
    V none = {0};
    const float *place = (const float *)voice;
    bool round = *(const u32p *)(voice + 0x28) & PLACE_ROUND;
    u32 degrees = round ? ROUND : *(const u32p *)(voice + 0x24), kind = round ? 0 : *(const u32p *)(voice + 0x20);
    V width = {(float)degrees * *(const float *)((u64)game_image() + DEGREE)};
    V spread = f_0d31d20(kind, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).x0;
    V first = {place[0]}, second = {place[1]};
    if (kind == LOW_SPEAKER) first = none, second = (V){place[0]};
    else if (kind > SPEAKER) second = none;
    f_0d31850(voice, 0, 0, 0, 0, 0, rsp, c, first, second, spread, width, none, none, none, none);
}

static bool plays(u64 player, u64 rsp, Thread *c) {
    V none = {0};
    return f_0d24160(player, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).rax & 1 ||
           f_0d2fb10(player, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none).rax & 1;
}

static void groups_serve(u64 image, u64 rsp, Thread *c) {
    V none = {0};
    for (u32 k = 0; k < *(const u32p *)(image + GROUP_COUNT); ++k) {
        u64 group = *(const u64p *)(image + GROUPS) + (u64)k * GROUP_SIZE;
        if (!*(const u64p *)(group + 0x10)) continue;
        if (*(const u8 *)(group + 0x21) & 1) {
            f_0d2fa00(*(const u64p *)(group + 8), 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none);
            *(u8 *)(group + 0x21) = 0;
        }
        if (*(const u8 *)(group + 0x22) & 1) {
            f_0d2fa70(*(const u64p *)(group + 8), 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none);
            *(u8 *)(group + 0x22) = 0;
        }
    }
}

GUEST Ret f_0d32c60(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!option(SET_CHANGED_VOICES)) return f_0d32c60_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    u64 image = (u64)game_image(), stack = rsp - 0x90;
    for (u32 k = 0; k < *(const u32p *)(image + VOICE_COUNT); ++k) *(u8 *)(*(const u64p *)(image + VOICES) + (u64)k * VOICE_SIZE + CHANGED) = 0;
    groups_serve(image, stack, c);
    f_0d695d0((u32)rdi, rsi, rdx, rcx, r8, r9, stack, c, x0, x1, x2, x3, x4, x5, x6, x7);
    for (u32 k = 0; k < EFFECT_COUNT; ++k) {
        u64 effect = *(const u64p *)(image + EFFECTS + 8 * k);
        if (effect) f_0d2fae0(effect, 0, 0, 0, 0, 0, stack, c, x0, x1, x2, x3, x4, x5, x6, x7);
    }
    for (u32 k = 0; k < *(const u32p *)(image + VOICE_COUNT); ++k) {
        u64 voice = *(const u64p *)(image + VOICES) + (u64)k * VOICE_SIZE;
        if (*(const u8 *)(voice + CHANGED) & 1 && plays(*(const u64p *)(voice + PLAYER), stack, c)) place_voice(voice, stack, c);
    }
    return (Ret){.rax = (u32)rdi, .rdx = rdx, .x0 = x0, .x1 = x1};
}
