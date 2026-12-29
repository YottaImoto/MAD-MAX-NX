#include "host.h"
#include "memory_switch.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

enum { SIDES = 2, SAMPLES = 16, SETTLED = 32, LOW_HZ = 160, HIGH_HZ = 320, STATES = 17, AWAY_NS = 500000000 };

typedef struct {
    HidNpadIdType id;
    u32 style;
    s32 sides;
} Controller;

static const struct {
    u32 style;
    s32 sides;
    const char *name;
} kinds[] = {
    {HidNpadStyleTag_NpadFullKey, 2, "Pro Controller"},
    {HidNpadStyleTag_NpadJoyDual, 2, "two Joy-Con"},
    {HidNpadStyleTag_NpadJoyLeft, 1, "the left Joy-Con"},
    {HidNpadStyleTag_NpadJoyRight, 1, "the right Joy-Con"},
    {HidNpadStyleTag_NpadHandheld, 2, "the console in hands"},
};

static Controller controller_now(void) {
    static const HidNpadIdType places[] = {HidNpadIdType_No1, HidNpadIdType_Handheld};
    for (size_t place = 0; place < sizeof places / sizeof *places; ++place)
        for (size_t kind = 0; kind < sizeof kinds / sizeof *kinds; ++kind)
            if (hidGetNpadStyleSet(places[place]) & kinds[kind].style) return (Controller){places[place], kinds[kind].style, kinds[kind].sides};
    return (Controller){0};
}

static bool same(const Controller *a, const Controller *b) { return a->id == b->id && a->style == b->style; }

static size_t states_read(const Controller *controller, HidNpadCommonState *out) {
    switch (controller->style) {
    case HidNpadStyleTag_NpadFullKey: return hidGetNpadStatesFullKey(controller->id, out, STATES);
    case HidNpadStyleTag_NpadJoyDual: return hidGetNpadStatesJoyDual(controller->id, out, STATES);
    case HidNpadStyleTag_NpadJoyLeft: return hidGetNpadStatesJoyLeft(controller->id, out, STATES);
    case HidNpadStyleTag_NpadJoyRight: return hidGetNpadStatesJoyRight(controller->id, out, STATES);
    case HidNpadStyleTag_NpadHandheld: return hidGetNpadStatesHandheld(controller->id, out, STATES);
    default: return 0;
    }
}

uint64_t switch_pad_pressed(void) {
    static Controller known;
    static u64 last, held, looked_at;
    HidNpadCommonState states[STATES];
    u64 time = host_now();
    bool here = host_focused() && time - looked_at < AWAY_NS;
    Controller now = controller_now();
    size_t count = states_read(&now, states);
    u64 pressed = 0;
    looked_at = time;
    if (!count) return 0;
    if (!here || !same(&now, &known)) known = now, last = states->sampling_number, held = states->buttons;
    for (size_t k = count; k-- > 0;) {
        if (states[k].sampling_number <= last) continue;
        pressed |= states[k].buttons & ~held;
        held = states[k].buttons;
    }
    last = states->sampling_number;
    return pressed;
}

static void tell(const char *what, const Controller *controller, Result result) {
    char text[96];
    for (size_t kind = 0; kind < sizeof kinds / sizeof *kinds; ++kind)
        if (kinds[kind].style == controller->style) host_log(text, (size_t)snprintf(text, sizeof text, "%s of %s: %#x\n", what, kinds[kind].name, result));
}

static bool silent(const HostRumble *hand) { return hand->low <= 0 && hand->high <= 0; }

static HidVibrationValue fitted(const HostRumble *low, const HostRumble *high) {
    float whole = fmaxf(1, low->low + high->high);
    return (HidVibrationValue){low->low / whole, low->low > 0 ? low->low_hz : LOW_HZ, high->high / whole, high->high > 0 ? high->high_hz : HIGH_HZ};
}

void host_rumble(const HostRumble *left, const HostRumble *right) {
    static Controller known;
    static HidVibrationDeviceHandle motors[SIDES];
    static HidVibrationValue sent[SIDES];
    static bool ready, settled;
    Controller now = controller_now();
    if (!now.sides || (!known.sides && silent(left) && silent(right))) return;
    if (!ready || !same(&now, &known)) {
        Result result = hidInitializeVibrationDevices(motors, now.sides, now.id, now.style);
        if (!same(&now, &known)) tell("vibration", &now, result);
        ready = R_SUCCEEDED(result), settled = false, known = now;
    }
    const HidVibrationValue values[SIDES] = {fitted(left, now.sides == SIDES ? left : right), fitted(right, right)};
    if (!ready || (settled && !memcmp(values, sent, sizeof *values * (size_t)now.sides))) return;
    settled = R_SUCCEEDED(hidSendVibrationValues(motors, values, now.sides));
    memcpy(sent, values, sizeof sent);
}

static float shaken(const HidVector *force) { return fabsf(sqrtf(force->x * force->x + force->y * force->y + force->z * force->z) - 1); }

static bool sensors_start(HidSixAxisSensorHandle *sensors, const Controller *controller, s32 count) {
    Result result = hidGetSixAxisSensorHandles(sensors, count, controller->id, controller->style);
    for (s32 side = 0; side < count && R_SUCCEEDED(result); ++side) result = hidStartSixAxisSensor(sensors[side]);
    tell("motion sensor", controller, result);
    return R_SUCCEEDED(result);
}

static s32 sensors_now(const HidSixAxisSensorHandle **out) {
    static Controller known;
    static HidSixAxisSensorHandle sensors[SIDES];
    static bool ready;
    Controller now = controller_now();
    s32 count = now.style == HidNpadStyleTag_NpadJoyDual ? SIDES : 1;
    if (!now.sides) return 0;
    if (!same(&now, &known)) ready = sensors_start(sensors, &now, count), known = now;
    *out = sensors;
    return ready ? count : 0;
}

bool host_motion(HostMotion *out) {
    const HidSixAxisSensorHandle *sensors;
    HidSixAxisSensorState state, best;
    bool found = false;
    for (s32 side = sensors_now(&sensors) - 1; side >= 0; --side) {
        if (!hidGetSixAxisSensorStates(sensors[side], &state, 1) || !(state.attributes & HidSixAxisSensorAttribute_IsConnected)) continue;
        if (!found) best = state;
        else if (shaken(&state.acceleration) > shaken(&best.acceleration)) best.acceleration = state.acceleration;
        found = true;
    }
    if (!found) return false;
    const HidVector *force = &best.acceleration, *turn = &best.angular_velocity;
    const float circle = 2 * (float)M_PI;
    *out = (HostMotion){{-force->x, -force->z, force->y}, {turn->x * circle, turn->z * circle, -turn->y * circle}};
    return true;
}

static void weigh(HidVector *weight, const HidVector *force) {
    weight->x += (force->x - weight->x) / SETTLED;
    weight->y += (force->y - weight->y) / SETTLED;
    weight->z += (force->z - weight->z) / SETTLED;
}

static float around_weight(const HidVector *weight, const HidVector *turn) {
    float length = sqrtf(weight->x * weight->x + weight->y * weight->y + weight->z * weight->z);
    return length > 0 ? -(turn->x * weight->x + turn->y * weight->y + turn->z * weight->z) / length : 0;
}

bool host_turning(float *left, float *up) {
    static HidSixAxisSensorHandle known;
    static HidVector weight = {0, 0, -1};
    static u64 last;
    const HidSixAxisSensorHandle *sensors;
    HidSixAxisSensorState states[SAMPLES];
    size_t count = 0;
    s32 side = sensors_now(&sensors);
    while (!count && --side >= 0) {
        count = hidGetSixAxisSensorStates(sensors[side], states, SAMPLES);
        if (count && !(states->attributes & HidSixAxisSensorAttribute_IsConnected)) count = 0;
    }
    if (!count) return false;
    bool other = sensors[side].type_value != known.type_value;
    if (other || states[count - 1].sampling_number > last + 1) weight = states[count - 1].acceleration;
    float turned[2] = {0};
    int fresh = 0;
    for (size_t k = count; k-- > 0;) {
        if (!other && states[k].sampling_number <= last) continue;
        const HidVector *turn = &states[k].angular_velocity;
        weigh(&weight, &states[k].acceleration);
        turned[0] += around_weight(&weight, turn);
        turned[1] += turn->x;
        ++fresh;
    }
    last = states->sampling_number;
    known = sensors[side];
    if (!fresh) return false;
    *left = turned[0] / (float)fresh * 360;
    *up = turned[1] / (float)fresh * 360;
    return true;
}
