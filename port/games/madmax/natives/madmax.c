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
u32 madmax_ssao_w(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 800 : (((madmax_res_w() / 2) + 15u) & ~15u);
}
u32 madmax_ssao_h(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 450 : ((h / 2) & ~1u);
}
u32 madmax_fog_w(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 600 : (((madmax_res_w() / 3) + 15u) & ~15u);
}
u32 madmax_fog_h(void) {
    u32 h = madmax_res_h();
    return h >= 1080 ? 340 : ((h / 3) & ~1u);
}
u32 madmax_shadow_res(void) {
    return madmax_res_h() >= 1080 ? 1600 : 1024;
}

void game_patch(u8 *image) {
    saved_image = image;
    say("madmax: render=%ux%u ssao=%ux%u fog=%ux%u shadow=%u (upscaler=%llu)", madmax_res_w(), madmax_res_h(), madmax_ssao_w(), madmax_ssao_h(), madmax_fog_w(), madmax_fog_h(), madmax_shadow_res(), option(SET_UPSCALER));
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

const ShaderEdit shader_edits[] = {};
const u32 shader_edit_count = 0;

const SceneNumber scene_numbers[] = {};
const u32 scene_number_count = 0;
const u32 scene_sizes[] = {1280 << 16 | 720};
const u32 scene_size_count = 1;

bool gpu_memory_still(u64 at) {
    (void)at;
    return false;
}
const SkinShader *gpu_shader_skin(u64 hash) {
    (void)hash;
    return NULL;
}
const ClothShader *gpu_shader_cloth(u64 hash) {
    (void)hash;
    return NULL;
}
bool gpu_shader_lone(u64 hash) {
    (void)hash;
    return false;
}
bool gpu_shader_stretches(u64 hash) {
    (void)hash;
    return false;
}
bool gpu_shader_smooths(u64 hash) {
    (void)hash;
    return false;
}
bool gpu_shader_last(u64 hash) {
    (void)hash;
    return false;
}
bool gpu_shader_covers(u64 hash) {
    (void)hash;
    return false;
}
u32 gpu_shader_stencil(u64 hash) {
    (void)hash;
    return 0xFF;
}
const FarShader *gpu_shader_far(u64 hash) {
    (void)hash;
    return NULL;
}
u32 gpu_shader_copies(u64 hash, const u32 *user) {
    (void)hash;
    (void)user;
    return 0;
}
u32 gpu_shader_fills(u64 hash, const u32 *user, u32 *value) {
    (void)hash;
    (void)user;
    *value = 0;
    return 0;
}
EffectStep gpu_effect_step(u64 hash) {
    (void)hash;
    return EFFECT_NONE;
}
bool gpu_effect_empty(const u32 *flat) {
    (void)flat;
    return false;
}
