#include "../../../base/gpu/pm4/render.h"
#include "../../../base/gpu/shader/edit.h"
#include "../../../base/menu/icons.h"
#include "../../../base/menu/menu.h"
#include "../../../base/platform/settings.h"
#include "../../../base/runtime/measure.h"
#include "../../../base/runtime/runtime.h"

static const u8 *saved_image;

u32 madmax_res_h(void) {
    u64 h = option(SET_SCENE_HEIGHT);
    if (h >= 1080) return 1080;
    if (h >= 720) return 720;
    if (h >= 648) return 648;
    if (h >= 576) return 576;
    if (h >= 540) return 540;
    if (h >= 504) return 504;
    if (h >= 432) return 432;
    return 540;
}
u32 madmax_res_w(void) {
    return (madmax_res_h() * 16 / 9) & ~15u;
}
u32 madmax_ui_h(void) {
    return madmax_res_h() >= 1080 ? 1080 : 720;
}
u32 madmax_ui_w(void) {
    return madmax_res_h() >= 1080 ? 1920 : 1280;
}
u32 madmax_ssao_w(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 800 : (((madmax_res_w() * 2 / 5) + 15u) & ~15u);
}
u32 madmax_ssao_h(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 450 : ((h * 2 / 5) & ~1u);
}
u32 madmax_fog_w(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 600 : (((madmax_res_w() / 4) + 15u) & ~15u);
}
u32 madmax_fog_h(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 340 : ((h / 4) & ~1u);
}
u32 madmax_shadow_res(void) {
    return madmax_res_h() >= 1080 ? 1600 : 1024;
}

void game_patch(u8 *image) {
    saved_image = image;
    say("madmax: ui=%ux%u scene=%ux%u ssao=%ux%u fog=%ux%u shadow=%u (upscaler=%llu aniso=%llu)", madmax_ui_w(), madmax_ui_h(), madmax_res_w(), madmax_res_h(), madmax_ssao_w(), madmax_ssao_h(), madmax_fog_w(), madmax_fog_h(), madmax_shadow_res(), option(SET_UPSCALER), option(SET_ANISOTROPY));
}
const u8 *game_image(void) { return saved_image; }
void game_report(void) {}
void game_memory_print(void) {}
u32 game_layers(u64 address, u32 pitch) {
    (void)address;
    return (pitch >= 1600 && pitch <= 1664) ? 3 : 1;
}

const GameSetting game_settings[] = {
    {SET_FRAME_LIMIT, "30"},
    {SET_SCENE_HEIGHT, "540"},
    {SET_UPSCALER, "2"},
    {SET_TRACE_FILES, "0"},
};
const uint32_t game_setting_count = sizeof game_settings / sizeof *game_settings;

const SettingGroup setting_groups[] = {};
const uint32_t setting_group_count = 0;

const MenuItem game_items[] = {};
const u32 game_item_count = 0;
const Words game_note = {"Mad Max NX (early build)", "Mad Max NX (ранняя сборка)"};

const IconPicture game_icons[] = {};
const uint32_t game_icon_count = 0;

const MeasurePlace measure_places[1] = {{0}};
const u32 measure_place_count = 0;
const MeasuredSetting measured_settings[1] = {{0}};
const u32 measured_setting_count = 0;
u32 measure_people(void) { return 0; }

bool gpu_memory_still(u64 at) {
    (void)at;
    return false;
}
