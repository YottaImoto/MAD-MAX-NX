#include "rumble.h"

#include <math.h>

#include "runtime.h"

enum { TICK_NS = 10000000, STACK = 64 << 10, STRONGEST = 3 };

typedef struct {
    float level, asked, used_soon, used_late;
} Motor;

static const float UNFELT = 0.05f, LIGHTEST = 0.14f, HARDEST = 0.66f, QUIET = 0.01f;
static const float SOON_MS = 30, LATE_MS = 170, LET_GO_MS = 12, HIT = 0.5f, OTHER_HAND = 0.7f;
static const float HEAVY_HZ = 160, HEAVY_HIT_HZ = 120, LIGHT_HZ = 260, LIGHT_HIT_HZ = 320;

static struct {
    u32 heavy, light, heavy_most, light_most, rang, started;
} asked;

static float felt(u32 value) {
    float part = ((float)value / 255 - UNFELT) / (1 - UNFELT);
    return part <= 0 ? 0 : LIGHTEST + (HARDEST - LIGHTEST) * part;
}

static float nearer(float from, float to, float ms, float pace) { return to + (from - to) * expf(-ms / pace); }

static float played(Motor *motor, float now, float most, float ms) {
    motor->used_soon = nearer(motor->used_soon, motor->level, ms, SOON_MS);
    motor->used_late = nearer(motor->used_late, motor->level, ms, LATE_MS);
    motor->level = nearer(motor->level, motor->asked, ms, LET_GO_MS);
    motor->used_soon = fminf(motor->used_soon, motor->level);
    motor->used_late = fminf(motor->used_late, motor->level);
    motor->level = fmaxf(motor->level, most);
    motor->asked = now;
    float out = HIT * (motor->level - motor->used_soon) + (1 - HIT) * (motor->level - motor->used_late);
    return out < QUIET ? 0 : out;
}

static float pitch(float soft, float hit, float out) { return roundf(soft + (hit - soft) * out / HARDEST); }

static float strength(void) {
    u64 chosen = option(SET_RUMBLE);
    return (float)(chosen > STRONGEST ? STRONGEST : chosen) / STRONGEST;
}

static u32 taken(u32 *most, u32 now) {
    u32 before = __atomic_exchange_n(most, 0, __ATOMIC_RELAXED);
    return before > now ? before : now;
}

static float motor_now(Motor *motor, u32 *value, u32 *most, float ms, bool heard) {
    u32 now = __atomic_load_n(value, __ATOMIC_RELAXED);
    float out = played(motor, felt(now), felt(taken(most, now)), ms);
    if (!heard) motor->used_soon = motor->used_late = motor->level;
    return heard ? out : 0;
}

static bool play(Motor *motors, float ms) {
    bool heard = host_focused();
    float heavy = motor_now(&motors[0], &asked.heavy, &asked.heavy_most, ms, heard);
    float light = motor_now(&motors[1], &asked.light, &asked.light_most, ms, heard);
    float share = strength(), heavy_hz = pitch(HEAVY_HZ, HEAVY_HIT_HZ, heavy), light_hz = pitch(LIGHT_HZ, LIGHT_HIT_HZ, light);
    host_rumble(&(HostRumble){heavy * share, heavy_hz, light * share * OTHER_HAND, light_hz}, &(HostRumble){heavy * share * OTHER_HAND, heavy_hz, light * share, light_hz});
    return heavy > 0 || light > 0;
}

static void rumble_main(void *unused) {
    Motor motors[2] = {0};
    u64 before = host_now();
    for (;;) {
        u32 seen = __atomic_load_n(&asked.rang, __ATOMIC_ACQUIRE);
        u64 now = host_now();
        bool sounds = play(motors, (float)(now - before) / 1000000);
        before = now;
        host_wait(&asked.rang, seen, sounds ? TICK_NS : HOST_FOREVER);
    }
}

static bool asks(u32 *value, u32 *most, u32 now) {
    __atomic_fetch_max(most, now, __ATOMIC_RELAXED);
    return __atomic_exchange_n(value, now, __ATOMIC_RELAXED) != now;
}

void rumble_set(u8 heavy, u8 light) {
    if (!option(SET_RUMBLE)) heavy = light = 0;
    bool changed = asks(&asked.heavy, &asked.heavy_most, heavy);
    changed |= asks(&asked.light, &asked.light_most, light);
    if (!changed) return;
    if (!__atomic_exchange_n(&asked.started, 1, __ATOMIC_RELAXED)) host_thread_start(rumble_main, NULL, STACK, "rumble", HOST_PRIORITY_NORMAL, HOST_ANY_CORE);
    __atomic_fetch_add(&asked.rang, 1, __ATOMIC_RELEASE);
    host_wake(&asked.rang, false);
}
