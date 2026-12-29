#include "../../../base/gpu/pm4/render.h"
#include "../../../base/gpu/shader/edit.h"

const ShaderEdit shader_edits[] = {};
const u32 shader_edit_count = 0;

const SceneNumber scene_numbers[] = {};
const u32 scene_number_count = 0;
const u32 scene_sizes[] = {960 << 16 | 540, 1280 << 16 | 720};
const u32 scene_size_count = 2;

const SkinShader *gpu_shader_skin(u64 hash) { (void)hash; return NULL; }
const ClothShader *gpu_shader_cloth(u64 hash) { (void)hash; return NULL; }
bool gpu_shader_lone(u64 hash) { (void)hash; return false; }
bool gpu_shader_stretches(u64 hash) { (void)hash; return false; }
bool gpu_shader_smooths(u64 hash) { (void)hash; return false; }
bool gpu_shader_last(u64 hash) { (void)hash; return false; }
bool gpu_shader_covers(u64 hash) { (void)hash; return false; }
u32 gpu_shader_stencil(u64 hash) { (void)hash; return 0xFF; }
const FarShader *gpu_shader_far(u64 hash) { (void)hash; return NULL; }
u32 gpu_shader_copies(u64 hash, const u32 *user) { (void)hash; (void)user; return 0; }
u32 gpu_shader_fills(u64 hash, const u32 *user, u32 *value) { (void)hash; (void)user; *value = 0; return 0; }
EffectStep gpu_effect_step(u64 hash) { (void)hash; return EFFECT_NONE; }
bool gpu_effect_empty(const u32 *flat) { (void)flat; return false; }
