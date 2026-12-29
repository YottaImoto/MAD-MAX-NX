#pragma once

#include "numbers.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { REGISTERS = 0xD000, CONFIG_BASE = 0x2000, SHADER_BASE = 0x2C00, CONTEXT_BASE = 0xA000, UCONFIG_BASE = 0xC000 };
enum { GLOBAL_STORE = 65536 };
enum { LAYER_MARK = 0x4C415952, LAYER_WORDS = 6, LAYER_NOTHING = 0, LAYER_SAVE = 1, LAYER_TAKE = 2 };
enum { LABEL_32 = 1, LABEL_64 = 2, LABEL_CLOCK = 3, LABEL_SAMPLES = 8 };

typedef struct {
    u32 registers[REGISTERS];
    u64 index_base, indirect_base;
    u32 index_size, index_type, instances;
} GpuState;

typedef struct {
    bool indexed, indirect;
    u32 count, first, instances, index_type, index_room;
    u64 indices, arguments, counter;
    u32 draws, stride, vertex_slot, instance_slot;
} Draw;

typedef struct {
    u64 address;
    u32 width, height, pitch, format, tiling;
} Screen;

u32 memory_writes(u64 at);
void movie_picture_loaded(u64 address);

enum { SKIN_MOVES = 3 };

typedef struct {
    u64 hash;
    u32 counts, positions, weights, out, tables, moves, moving[SKIN_MOVES];
} SkinShader;

typedef struct {
    u64 hash;
    u32 points, step, matrix;
} FarShader;

typedef struct {
    u64 hash;
    u32 out, state;
} ClothShader;

typedef struct {
    u64 address, key;
    u32 action, slice;
} LayerCall;

extern u64 gpu_frame;
extern u32 gpu_scene;

bool render_start(void);
void render_draw(const GpuState *state, const Draw *draw);
void render_dispatch(const GpuState *state, const u32 *groups, u64 arguments);
void render_label(u64 at, u32 kind, u64 value, u64 event, bool signal);
void render_write(u64 at, const u32 *values, u32 count, bool same);
void render_copy(u64 to, u64 from, u64 size);
void render_fill(u64 to, u32 value, u64 size);
void render_store_set(u32 place, u32 value);
void render_store_get(u64 to, u32 place);
void render_samples(u64 to);
void render_layer(const GpuState *state, const LayerCall *call);
bool gpu_layer_saved(u64 key);
void render_submit(void);
void screen_refreshed(void);
bool render_makes_frames(void);
void render_cut(void);
void render_job(void);
void render_pace(void);
void render_drain(void);
void render_scene(void);
void render_present(const Screen *screen);
void render_print(void);
void render_stuck(void);
u64 render_busy(void);
void render_reload(u64 at, u64 size);
void render_archive_read(const char *path, u64 at);

void gpu_label_write(u64 at, u32 kind, u64 value);
void gpu_event(u64 id);
void gpu_labels_done(u32 count);
u32 gpu_shader_copies(u64 hash, const u32 *user);
u32 gpu_shader_fills(u64 hash, const u32 *user, u32 *value);
const SkinShader *gpu_shader_skin(u64 hash);
bool gpu_memory_still(u64 at);
const ClothShader *gpu_shader_cloth(u64 hash);
const FarShader *gpu_shader_far(u64 hash);
bool gpu_shader_lone(u64 hash);
bool gpu_shader_stretches(u64 hash);
bool gpu_shader_smooths(u64 hash);
bool gpu_shader_last(u64 hash);
bool gpu_shader_covers(u64 hash);
u32 gpu_shader_stencil(u64 hash);

typedef enum { EFFECT_NONE, EFFECT_FIRST, EFFECT_INSIDE, EFFECT_SOURCE, EFFECT_LAST } EffectStep;

EffectStep gpu_effect_step(u64 hash);
bool gpu_effect_empty(const u32 *flat);

typedef struct {
    u64 start, end;
    u32 state;
} GuestMapping;

bool guest_mapping(u64 at, u64 *start, u64 *end);
bool guest_mapping_known(GuestMapping *last, u64 at, u64 *start, u64 *end);
u64 guest_mappings_version(void);
u64 skip_level_from(void);

#ifdef __cplusplus
}
#endif
