#include "../../../base/gpu/pm4/render.h"
#include "../../../base/gpu/shader/edit.h"

enum { COPY_WORDS = 0x82C46B8B, COPY_FEW_WORDS = 0x3F8BAC22, COUNT = 6, FILL = 0x3F8640E, FILL_BYTES = 8, VALUE = 4 };
enum { DEPTH_BLUR_FIRST = 0xE772672A, DEPTH_BLUR_ACROSS = 0x1C79578B, DEPTH_BLUR_DOWN = 0x0506B946, SCENE_TO_SCREEN = 0x0C94A3E5, SCENE_TO_SCREEN_GAMMA = 0x9E182DDB, SMOOTH_EDGES = 0x15D34DCB, COPY_COLOR = 0x3E891345, LAST_COLORS = 0x440CA07C, MOTION_DEPTH = 0xEBC15A8B, MOTION_DEPTH_BIT = 0x10, CLOTH_64 = 0x4DDCC090, CLOTH_128 = 0x106BEAFD, CLOTH_256 = 0x12C24522 };

const ShaderEdit shader_edits[] = {
    {0x42CB16A5, 69, 0x00060010, 0x00060F10},
    {0x75B23A3E, 27, 0xBF8C0F72, 0x262A2AA0},
    {0x951B339E, 22, 0xBF8C0F71, 0x262424A0},
    {0x68306621, 33, 0xBF8C0F73, 0x263232A0},
    {0x45DF1F62, 42, 0xBF8C0F73, 0x263232A0},
    {0x50D0BF57, 38, 0xBF8C0F72, 0x262A2AA0},
};
const u32 shader_edit_count = sizeof shader_edits / sizeof *shader_edits;

const SceneNumber scene_numbers[] = {{0x43F00000, false, false}, {0x43870000, true, false}, {0x3B088889, false, true}, {0x3B72B9D6, true, true}};
const u32 scene_number_count = sizeof scene_numbers / sizeof *scene_numbers;
const u32 scene_sizes[] = {896 << 16 | 504, 768 << 16 | 432, 960 << 16 | 540, 1024 << 16 | 576, 1152 << 16 | 648, 1280 << 16 | 720};
const u32 scene_size_count = sizeof scene_sizes / sizeof *scene_sizes;

const SkinShader *gpu_shader_skin(u64 hash) {
    static const SkinShader list[] = {
        {0x75B23A3E, 0, 1, 3, 5, 1, 1, {4}},
        {0x68306621, 0, 1, 4, 6, 1, 1, {5}},
        {0x951B339E, 0, 1, 2, 4, 1, 1, {3}},
        {0x45DF1F62, 0, 1, 5, 8, 2, 3, {6, 7, 4}},
    };
    for (u32 k = 0; k < sizeof list / sizeof *list; ++k)
        if (list[k].hash == hash) return &list[k];
    return NULL;
}

const ClothShader *gpu_shader_cloth(u64 hash) {
    static const ClothShader list[] = {{CLOTH_128, 6, 26}, {CLOTH_256, 6, 26}};
    for (u32 k = 0; k < sizeof list / sizeof *list; ++k)
        if (list[k].hash == hash) return &list[k];
    return NULL;
}

bool gpu_shader_lone(u64 hash) { return hash == CLOTH_64; }

bool gpu_shader_stretches(u64 hash) { return hash == SCENE_TO_SCREEN || hash == SCENE_TO_SCREEN_GAMMA; }

bool gpu_shader_smooths(u64 hash) { return hash == SMOOTH_EDGES; }

bool gpu_shader_last(u64 hash) { return hash == COPY_COLOR; }

bool gpu_shader_covers(u64 hash) { return hash == LAST_COLORS; }

u32 gpu_shader_stencil(u64 hash) { return hash == MOTION_DEPTH ? MOTION_DEPTH_BIT : 0xFF; }

const FarShader *gpu_shader_far(u64 hash) {
    static const FarShader quad = {0x25E38E31, 0, 5, 2};
    return hash == quad.hash ? &quad : NULL;
}

u32 gpu_shader_copies(u64 hash, const u32 *user) { return hash == COPY_WORDS || hash == COPY_FEW_WORDS ? user[COUNT] : 0; }

u32 gpu_shader_fills(u64 hash, const u32 *user, u32 *value) {
    *value = user[VALUE];
    return hash == FILL && user[VALUE] == user[VALUE + 1] ? FILL_BYTES : 0;
}

EffectStep gpu_effect_step(u64 hash) {
    static const u32 inside[] = {0x87B83D2B, 0x3D93B98C, 0x619CC0F6, 0xD2EA072C, 0xA9205019, 0xB220BBCA, 0x1AB61E6D, 0xACA0953E, 0x55B99965};
    if (hash == DEPTH_BLUR_FIRST) return EFFECT_FIRST;
    if (hash == DEPTH_BLUR_ACROSS) return EFFECT_SOURCE;
    if (hash == DEPTH_BLUR_DOWN) return EFFECT_LAST;
    for (u32 k = 0; k < sizeof inside / sizeof *inside; ++k)
        if (inside[k] == hash) return EFFECT_INSIDE;
    return EFFECT_NONE;
}

bool gpu_effect_empty(const u32 *flat) {
    const float *widest = (const float *)&flat[52];
    return widest[0] == 0 && widest[1] == 0;
}
