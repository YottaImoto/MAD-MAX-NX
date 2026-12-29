#include "sizes.h"

#include "../../../base/runtime/measure.h"

enum { SUN_WIDTH = 0x7A44, SUN_HEIGHT = 0x7A48, LAMP_SIZE = 0x7A4C, STEP = 128, NEAR = 25 };

static bool halved;

static void shrink(u64 at, u64 percent) {
    u32p *size = (u32p *)at;
    *size = (u32)(*size * percent / 100 / STEP * STEP);
}

static void halve(u64 at) {
    u32p *size = (u32p *)at;
    *size = (*size / 2 + STEP - 1) / STEP * STEP;
}

u64 shadows_farthest(void) { return halved ? 50 : 100; }

bool shadows_end_near(void) { return option(SET_SHADOW_DISTANCE) <= NEAR; }

void shadows_shrink(u64 targets) {
    u64 percent = option(SET_SHADOW_SIZE);
    percent = percent < 25 ? 25 : percent > 100 ? 100 : percent;
    shrink(targets + SUN_WIDTH, percent);
    shrink(targets + SUN_HEIGHT, percent);
    shrink(targets + LAMP_SIZE, percent);
    halved = shadows_end_near() && !measure_pictures();
    if (halved) halve(targets + SUN_WIDTH), halve(targets + SUN_HEIGHT);
    say("shadow maps: sun %ux%u, lamps %u", *(const u32p *)(targets + SUN_WIDTH), *(const u32p *)(targets + SUN_HEIGHT), *(const u32p *)(targets + LAMP_SIZE));
}
