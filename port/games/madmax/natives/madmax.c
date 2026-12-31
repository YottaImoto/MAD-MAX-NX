#include <string.h>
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
    if (h >= 1080) return 800;
    u64 q = option(SET_CORNER_SHADE);
    if (q >= 3) return ((madmax_res_w() / 2) + 15u) & ~15u;
    if (q <= 1) return ((madmax_res_w() / 3) + 15u) & ~15u;
    return ((madmax_res_w() * 2 / 5) + 15u) & ~15u;
}
u32 madmax_ssao_h(void) {
    u32 h = madmax_res_h();
    if (h >= 1080) return 450;
    u64 q = option(SET_CORNER_SHADE);
    if (q >= 3) return (h / 2) & ~1u;
    if (q <= 1) return (h / 3) & ~1u;
    return (h * 2 / 5) & ~1u;
}
u32 madmax_fog_w(void) {
    u32 h = madmax_res_h();
    if (h >= 1080) return 600;
    u64 q = option(SET_DETAILS);
    if (q >= 3) return ((madmax_res_w() / 3) + 15u) & ~15u;
    if (q <= 1) return ((madmax_res_w() / 5) + 15u) & ~15u;
    return ((madmax_res_w() / 4) + 15u) & ~15u;
}
u32 madmax_fog_h(void) {
    u32 h = madmax_res_h();
    if (h >= 1080) return 340;
    u64 q = option(SET_DETAILS);
    if (q >= 3) return (h / 3) & ~1u;
    if (q <= 1) return (h / 5) & ~1u;
    return (h / 4) & ~1u;
}
u32 madmax_shadow_res(void) {
    u64 s = option(SET_SHADOWS);
    if (madmax_res_h() >= 1080 || s >= 3) return 1600;
    if (s == 2) return 1280;
    return 1024;
}

static void patch_f32_pair(u8 *image, u32 off, u32 expect_a, u32 expect_b, float a, float b, const char *name) {
    u32 cur[2];
    memcpy(cur, image + off, sizeof cur);
    if (cur[0] != expect_a || cur[1] != expect_b) {
        say("madmax: skip patch %s at +%#x (got %#x,%#x)", name, off, cur[0], cur[1]);
        return;
    }
    float vals[2] = {a, b};
    memcpy(image + off, vals, sizeof vals);
}

void game_patch(u8 *image) {
    saved_image = image;
    float sw = (float)madmax_ssao_w(), sh = (float)madmax_ssao_h();
    float fw = (float)madmax_fog_w(), fh = (float)madmax_fog_h();
    patch_f32_pair(image, 0x114681c, 0x44480000u, 0x43e10000u, sw, sh, "hqblur_ssao");
    patch_f32_pair(image, 0x1144674, 0x44480000u, 0x43e10000u, sw, sh, "pass2b_ssao");
    patch_f32_pair(image, 0x113f9c0, 0x3ada740eu, 0x3b40c0c1u, 1.0f / fw, 1.0f / fh, "hqblur_fog_inv");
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
    {SET_UPSCALER, "3"},
    {SET_SKIP_LEVEL_FROM, "0"},
    {SET_SHADOWS, "1"},
    {SET_CORNER_SHADE, "2"},
    {SET_DETAILS, "2"},
    {SET_ANISOTROPY, "4"},
    {SET_SHARP_SIGNS, "1"},
    {SET_BUTTONS, "nintendo"},
    {SET_GPU_WATCH, "0"},
    {SET_TRACE_FILES, "0"},
};
const uint32_t game_setting_count = sizeof game_settings / sizeof *game_settings;

const SettingGroup setting_groups[] = {};
const uint32_t setting_group_count = 0;

static bool native_720p(void) { return option(SET_SCENE_HEIGHT) >= 720; }

const MenuItem game_items[] = {
    {PAGE_PICTURE, SET_SCENE_HEIGHT, {"Resolution", "Разрешение 3D"},
     {"3D rendering resolution while HUD and text stay sharp at 720p. Lower is smoother.",
      "Разрешение 3D-сцены при чётком 720p интерфейсе. Ниже — выше и стабильнее FPS."},
     CHOICES({"432", {"432p", "432p"}}, {"504", {"504p", "504p"}}, {"540", {"540p", "540p"}},
             {"576", {"576p", "576p"}}, {"648", {"648p", "648p"}}, {"720", {"720p", "720p"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_UPSCALER, {"Upscaling", "Масштабирование"},
     {"How the 3D scene is upscaled to 720p when drawn below native resolution.",
      "Способ масштабирования 3D-картинки до 720p. MAKO и FSR делают изображение чётче."},
     CHOICES({"0", {"Bilinear", "Билинейное"}}, {"1", {"FSR Lite", "FSR Lite"}},
             {"2", {"FSR Full", "FSR Full"}}, {"3", {"MAKO", "MAKO"}}), false, native_720p, NULL},
    {PAGE_PICTURE, SET_SKIP_LEVEL_FROM, {"Texture quality", "Качество текстур"},
     {"Full textures avoid terrain tile seams and look sharpest. Lower saves RAM.",
      "Высокое держит полные мипы без стыков на земле. Ниже — экономит RAM."},
     CHOICES({"0", {"High (Full)", "Высокое (полное)"}}, {"1024", {"Medium", "Среднее"}},
             {"512", {"Low", "Низкое"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_SHADOWS, {"Shadow quality", "Качество теней"},
     {"Sun cascade shadow map resolution (1024 / 1280 / 1600). Low is fastest.",
      "Разрешение каскадных теней солнца (1024 / 1280 / 1600). Низкое — быстрее всего."},
     CHOICES({"1", {"Low (1024)", "Низкое (1024)"}}, {"2", {"Medium (1280)", "Среднее (1280)"}},
             {"3", {"High (1600)", "Высокое (1600)"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_CORNER_SHADE, {"SSAO quality", "Качество SSAO"},
     {"Resolution of ambient occlusion and low-res dust particles.",
      "Разрешение затенения SSAO и мягких частиц пыли."},
     CHOICES({"1", {"Low", "Низкое"}}, {"2", {"Medium", "Среднее"}}, {"3", {"High", "Высокое"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_DETAILS, {"Volumetric fog", "Объёмный туман"},
     {"Resolution of atmospheric fog and sandstorm volume passes.",
      "Разрешение прохода объёмного тумана и атмосферной дымки."},
     CHOICES({"1", {"Low", "Низкое"}}, {"2", {"Medium", "Среднее"}}, {"3", {"High", "Высокое"}}), true, NULL, NULL},
    {PAGE_PICTURE, SET_ANISOTROPY, {"Anisotropic filtering", "Анизотропия"},
     {"Sharpness of ground and road textures at oblique angles.",
      "Чёткость текстур земли и дорог под острым углом."},
     CHOICES({"1", {"1x", "1x"}}, {"2", {"2x", "2x"}}, {"4", {"4x", "4x"}}, {"8", {"8x", "8x"}}), false, NULL, NULL},
    {PAGE_PICTURE, SET_SHARP_SIGNS, {"Sharp 720p HUD", "Чёткий 720p интерфейс"},
     {"Renders UI, text, and minimap at native 720p over the scaled 3D scene.",
      "Рисует HUD, шрифты и миникарту в нативных 720p поверх масштабированной 3D-сцены."},
     OFF_ON, true, native_720p, NULL},
};
const u32 game_item_count = sizeof game_items / sizeof *game_items;
const Words game_note = {"Mad Max NX", "Mad Max NX"};

#include "madmax_trophies.h"
#include "madmax_icons.h"

const MeasurePlace measure_places[1] = {{0}};
const u32 measure_place_count = 0;
const MeasuredSetting measured_settings[1] = {{0}};
const u32 measured_setting_count = 0;
u32 measure_people(void) { return 0; }

bool gpu_memory_still(u64 at) {
    (void)at;
    return false;
}
