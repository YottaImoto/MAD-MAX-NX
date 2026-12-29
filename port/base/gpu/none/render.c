#include "../pm4/render.h"

bool render_start(void) { return false; }
void render_draw(const GpuState *state, const Draw *draw) {}
void render_dispatch(const GpuState *state, const u32 *groups, u64 arguments) {}
void render_label(u64 at, u32 kind, u64 value, u64 event, bool signal) {}
void render_write(u64 at, const u32 *values, u32 count, bool same) {}
void render_copy(u64 to, u64 from, u64 size) {}
void render_fill(u64 to, u32 value, u64 size) {}
void render_store_set(u32 place, u32 value) {}
void render_store_get(u64 to, u32 place) {}
void render_samples(u64 to) {}
void render_layer(const GpuState *state, const LayerCall *call) {}
bool gpu_layer_saved(u64 key) { return false; }
void render_submit(void) {}
void render_drain(void) {}
void render_stuck(void) {}
void render_scene(void) {}
void render_job(void) {}
void render_pace(void) {}
bool render_makes_frames(void) { return false; }
void render_cut(void) {}
void render_present(const Screen *screen) {}
void render_print(void) {}
u64 render_busy(void) { return 0; }
void render_reload(u64 at, u64 size) {}
void render_archive_read(const char *path, u64 at) {}
