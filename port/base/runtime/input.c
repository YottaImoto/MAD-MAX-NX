#include "../gpu/pm4/pm4.h"
#include "../menu/menu.h"
#include "measure.h"
#include "rumble.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { HANDLE = 1, STEPS = 256, CIRCLE = 0x2000, CROSS = 0x4000, SWING_NS = 125000000, SWINGS = 6, AIM = 0x100, TURN_GAP_NS = 200000000, FASTEST = 3 };

static const float TURN_SPEEDS[FASTEST + 1] = {0, 0.7f, 1.2f, 2.0f}, STILL = 0.4f, MOVING = 1.6f;

typedef struct {
    u32 buttons;
    u8 left[2], right[2], triggers[2], pad[2];
    float orientation[4], acceleration[3], rotation[3];
    u8 touches[24];
    u8 connected;
    u64 time;
    u8 extension[16];
    u8 connections, reserved[15];
} PadState;

typedef struct {
    char event[12];
    u64 start, end, period;
    u32 buttons;
    i32 stick, turn, value;
} Step;

_Static_assert(sizeof(PadState) == 120, "pad layout");

static Step steps[STEPS];
static u32 step_count;
static char event[12] = "boot";
static u64 event_at;
static bool away;
static u32 held, pressed;
static float scripted_turn[2];

static const struct {
    const char *name;
    u32 button;
} names[] = {
    {"cross", 0x4000}, {"circle", 0x2000}, {"square", 0x8000}, {"triangle", 0x1000}, {"options", 8}, {"up", 0x10}, {"right", 0x20}, {"down", 0x40}, {"left", 0x80},
    {"l1", 0x400}, {"r1", 0x800}, {"l2", 0x100}, {"r2", 0x200}, {"l3", 2}, {"r3", 4}, {"touch", 0x100000},
};
static const char *const sticks[] = {"lx", "ly", "rx", "ry"}, *const turns[] = {"turn", "tilt"};

static u32 button_of(const char *name) {
    for (size_t k = 0; k < sizeof names / sizeof *names; ++k)
        if (!strcmp(name, names[k].name)) return names[k].button;
    return 0;
}

void input_part(const char *name) {
    bool known = false;
    for (u32 k = 0; k < step_count; ++k) known |= !strcmp(steps[k].event, name);
    if (!known) return;
    say("input script: %s", name);
    event_at = host_now();
    snprintf(event, sizeof event, "%s", name);
}

void input_event(const char *name) {
    if (measure_event(name)) input_part(name);
}

void input_start(void) {
    event_at = host_now();
    const char *at = option_text(SET_INPUT);
    while (at && *at) {
        char *next, name[16];
        if (step_count == STEPS) stop("the input script is longer than %d steps", STEPS);
        Step step = {.event = "boot", .stick = -1, .turn = -1};
        const char *plus = strpbrk(at, "+,");
        if (plus && *plus == '+') {
            snprintf(step.event, sizeof step.event, "%.*s", (int)(plus - at), at);
            at = plus + 1;
        }
        step.start = (u64)(strtod(at, &next) * 1000);
        step.end = step.start + 250;
        if (*next == '-') step.end = (u64)(strtod(next + 1, &next) * 1000);
        if (*next == '/') step.period = (u64)(strtod(next + 1, &next) * 1000);
        if (*next != ':') stop("input script: a colon is missing at %s", next);
        size_t size = strcspn(++next, "=, ");
        snprintf(name, sizeof name, "%.*s", (int)size, next);
        next += size;
        step.buttons = button_of(name);
        for (i32 k = 0; k < 4; ++k)
            if (!strcmp(name, sticks[k])) step.stick = k;
        for (i32 k = 0; k < 2; ++k)
            if (!strcmp(name, turns[k])) step.turn = k;
        if (!step.buttons && step.stick < 0 && step.turn < 0) stop("input script: %s is not a button", name);
        if (*next == '=') step.value = (i32)strtol(next + 1, &next, 10);
        steps[step_count++] = step;
        at = next + strspn(next, ", ");
    }
}

static void scripted(PadState *out) {
    u64 now = (host_now() - event_at) / 1000000;
    memset(scripted_turn, 0, sizeof scripted_turn);
    for (u32 k = 0; k < step_count; ++k) {
        if (now < steps[k].start || now >= steps[k].end || strcmp(steps[k].event, event)) continue;
        if (steps[k].period && (now - steps[k].start) % steps[k].period >= 250) continue;
        out->buttons |= steps[k].buttons;
        if (steps[k].buttons == 0x100) out->triggers[0] = 255;
        if (steps[k].buttons == 0x200) out->triggers[1] = 255;
        if (steps[k].turn >= 0) scripted_turn[steps[k].turn] = (float)steps[k].value;
        if (steps[k].stick >= 0) (steps[k].stick < 2 ? out->left : out->right)[steps[k].stick & 1] = (u8)steps[k].value;
    }
}

static void released(PadState *out) {
    out->buttons = 0;
    out->triggers[0] = out->triggers[1] = 0;
    out->left[0] = out->left[1] = out->right[0] = out->right[1] = 128;
}

bool buttons_by_letter(void) { return !strcmp(option_text(SET_BUTTONS), "nintendo"); }

static u32 laid(u32 buttons, bool by_letter) {
    if (!by_letter) return buttons;
    return (buttons & ~(u32)(CIRCLE | CROSS)) | (buttons & CIRCLE ? CROSS : 0) | (buttons & CROSS ? CIRCLE : 0);
}

static float swing(u32 buttons) {
    static u32 before;
    static u64 shaken_at;
    u64 now = host_now();
    if (buttons & ~before & button_of(option_text(SET_SHAKE_BUTTON))) shaken_at = now;
    before = buttons;
    u64 part = (now - shaken_at) / SWING_NS;
    return !shaken_at || part >= SWINGS ? 1 : part & 1 ? 0.1f : 1.9f;
}

static void motion_read(PadState *out) {
    HostMotion motion;
    if (away || !host_motion(&motion)) motion = (HostMotion){.acceleration = {0, 1, 0}};
    float force = swing(out->buttons);
    for (u32 k = 0; k < 3; ++k) out->acceleration[k] = motion.acceleration[k] * force, out->rotation[k] = motion.rotation[k];
}

static void pressed_give(PadState *out) {
    out->buttons |= pressed;
    if (pressed & 0x100) out->triggers[0] = 255;
    if (pressed & 0x200) out->triggers[1] = 255;
    pressed = 0;
}

static void pad_read(PadState *out, bool whole) {
    memset(out, 0, sizeof *out);
    released(out);
    out->orientation[3] = 1;
    out->connected = 1;
    out->connections = 1;
    out->time = host_now() / 1000;
    bool by_letter = buttons_by_letter();
    HostPad pad;
    if (!measuring() && host_pad(&pad)) {
        out->buttons = laid(pad.buttons, by_letter);
        memcpy(out->left, pad.left, sizeof pad.left);
        memcpy(out->right, pad.right, sizeof pad.right);
        memcpy(out->triggers, pad.triggers, sizeof pad.triggers);
        pressed |= laid(pad.pressed, by_letter);
    }
    if (whole) pressed_give(out);
    scripted(out);
    away = menu_takes(laid(out->buttons, by_letter), out->left);
    if (away) released(out);
    away |= measuring();
    motion_read(out);
    held = out->buttons;
}

bool input_turned(float *left, float *up) {
    static u64 before;
    u64 now = host_now(), gap = now - before, speed = option(SET_GYRO_SPEED);
    float rate[2] = {0};
    before = now;
    host_turning(&rate[0], &rate[1]);
    if (away || gap > TURN_GAP_NS || !(held & AIM) || !option(SET_GYRO)) return false;
    for (u32 k = 0; k < 2; ++k) rate[k] += scripted_turn[k];
    float whole = hypotf(rate[0], rate[1]), share = (whole - STILL) / (MOVING - STILL);
    if (share <= 0) return false;
    float seconds = (float)gap / 1e9f * TURN_SPEEDS[speed > FASTEST ? FASTEST : speed] * fminf(share, 1);
    *left = rate[0] * seconds;
    *up = rate[1] * seconds;
    return true;
}

i32 IMPORT(scePadInit)(void) { return 0; }
i32 IMPORT(scePadClose)(i32 handle) { return 0; }
i32 IMPORT(scePadOpen)(i32 user, i32 type, i32 index, const void *parameters) { return HANDLE; }
i32 IMPORT(scePadReadState)(i32 handle, PadState *out) { return pad_read(out, true), 0; }
i32 IMPORT(scePadRead)(i32 handle, PadState *out, i32 count) { return pad_read(out, false), 1; }
i32 IMPORT(scePadGetControllerInformation)(i32 handle, u8 *out) {
    memset(out, 0, 28);
    *(float *)out = 44.86f;
    *(u16 *)(out + 4) = 1920;
    *(u16 *)(out + 6) = 942;
    out[8] = 2;
    out[9] = 2;
    out[10] = 0;
    out[11] = 1;
    out[12] = 1;
    return 0;
}
i32 IMPORT(scePadSetLightBar)(i32 handle, const u8 *colour) { return 0; }
i32 IMPORT(scePadSetVibration)(i32 handle, const u8 *strength) { return rumble_set(away ? 0 : strength[0], away ? 0 : strength[1]), 0; }
