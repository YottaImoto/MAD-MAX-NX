#pragma once

#include <deko3d.h>

#include <stddef.h>
#include <vector>

#include "stream.h"

#include "../pm4/filled.h"
#include "../pm4/hazards.h"
#include "../pm4/held.h"
#include "../pm4/loan.h"
#include "../pm4/painted.h"
#include "../pm4/render.h"
#include "../pm4/tiling.h"
#include "../pm4/ways.h"
#include "../../runtime/long_frame.h"
#include "../shader/pack.h"
#include "gcn_recompiler.h"
#include "settings.h"
#include "video_core/amdgpu/regs.h"
#include "video_core/amdgpu/resource.h"

extern "C" {
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void stop(const char *format, ...) __attribute__((format(printf, 1, 2)));
u32 game_layers(u64 address, u32 pitch);
bool video_is_screen_address(u64 address);
}

struct Span {
    DkGpuAddr gpu;
    u8 *cpu;
    u64 room;
};

struct Block {
    DkMemBlock memory;
    DkGpuAddr gpu;
    u8 *cpu;
};

struct Room {
    u32 block;
    u32 offset, size;
};

struct View {
    DkImageFormat format;
    DkImageType type;
    u32 level, levels, layer, layers, swizzle;
    bool storage, stencil;
    u32 id;

    bool same(const View &other) const {
        return format == other.format && type == other.type && level == other.level && levels == other.levels && layer == other.layer && layers == other.layers && swizzle == other.swizzle && storage == other.storage && stencil == other.stencil;
    }
};

struct alignas(64) Image {
    u64 address, bytes, order, seen, checked, used, print;
    bool on_gpu, is_depth, stale, is_target, squeezed, fresh, changes, is_screen;
    View last;
    Marks marks;
    DkImageFormat format;
    DkImage *image;
    Surface surface;
    u32 skipped;
    std::vector<View> views;
    u64 stored, answered, stencil, twin, filled, htile;
    Room room;
    u64 blank_slices;
    u32 fill;
    float empty;
    Level levels[MAX_LEVELS];
    Painted painted;
    static constexpr u32 MAX_HTILES = 16;
    u64 htiles[MAX_HTILES];
    bool sharp_screen;
    u64 htile_of(u32 slice) const { return slice < MAX_HTILES && htiles[slice] ? htiles[slice] : htile; }
};
static_assert(offsetof(Image, last) == 64 && offsetof(Image, surface) == 128);

struct Place {
    Image *image;
    u32 level;
};

struct Shown {
    Image *image;
    bool blue_first;
};

struct Moved {
    Image *empty, *holder;
};

using Loaned = Loan<Image>;

struct Meta {
    u32 value;
    u64 clean_slices;
};

struct Built {
    gcn_shader *shader;
    const PackEntry *pack;
    const DkShader *code, *quick;
    const gcn_walk_step *steps;
    size_t steps_count;
    u32 flat_words;
    std::vector<gcn_buffer_binding> buffers;
    std::vector<gcn_image_binding> images;
    std::vector<gcn_sampler_binding> samplers;
    gcn_shader_info info;

    const DkShader *fast(void) const { return (pack->stage == GCN_HW_CS ? ways.compute : ways.pixels) ? quick : nullptr; }
};

struct Stage {
    Built *shader;
    u64 code;
    u32 user[16];
    std::vector<u32> flat;
    Held held[HELD];
};

extern DkDevice device;
extern u64 images_altered;
extern u64 batch_number, frame_number, work_order, waited_time, waited_count, waits_full, cleaned_bytes, copies_put;
extern Hazards hazards;
extern Moved moved;
extern Loaned loan;
extern Filled filled;

void batch_open(void);
void image_drop(DkImage *image);
void cache_clean_now(u64 at, u64 size);
void cache_print(double frames);
void barrier_wanted(void);
void barrier_place(void);
void hazards_place(bool commands_read);
Span upload_room(u64 size, u8 **data);
Span upload(const void *data, u64 size);
bool copy_put(u64 to, u64 from, u64 size);
DkGpuAddr guest_gpu(u64 at, u64 size, bool write);
DkGpuAddr guest_gpu(u64 at, u64 size, bool write, u64 end);
DkGpuAddr guest_window(u32 index);
void guest_window_ready(void);
void guest_written(u64 at, u64 size);
void guest_bent(u64 at, u64 size);
void guest_wait(u64 at, u64 size);
const void *guest_latest(u64 at, u64 size);
void guest_copying(u64 to, u64 from, u64 size);
bool guest_present(u64 at, u64 size);
bool guest_piece(u64 at, u64 *start, u64 *end);
bool guest_read(void *context, u64 at, void *out, u64 size);
void guest_reads_begin(void);
bool guest_read_ready(void *context, u64 at, void *out, u64 size);
void guest_walk(const gcn_walk_step *steps, size_t count, const u32 *user, u32 *flat);
u64 batch_done(void);
void batch_wait(u64 number);
bool memory_lend(u64 size, Block *lent);
void memory_return(const Block &lent);
inline const u8 *lent_data(const Block &lent) { return lent.cpu; }
void late_read(u64 at, u64 size);
void late_wrote(u64 at, u64 size);
void gpu_stamp(u64 hash, u32 stage, u32 width, u32 height);
void gpu_watch(void);
DkQueue queue_main(void);

Room room_take(u32 size, u32 align);
void room_give(Room room);
DkMemBlock room_block(const Room &room);

u32 descriptor_image(const DkImageView &view, bool storage);
void descriptor_release(u32 id);
u32 descriptor_sampler(const DkSampler &sampler);

const AmdGpu::Regs &registers_of(const GpuState *state);
void shaders_start(void);
const DkShader *code_own(const u8 *data, u32 size);
bool shader_prepare(const GpuState *state, gcn_hw_stage stage, Stage *out);
void shaders_print(void);
void shaders_frame(void);
struct CatalogName;
void shader_export(const GpuState *state, gcn_hw_stage stage, const CatalogName &name, u64 code, const u32 *user);

void images_start(void);
u32 image_place(const u32 *words);
void image_ahead(u32 place);
Place image_of(const u32 *words, bool written);
Place image_kept(const u32 *words, u32 place);
u32 image_view(const Place &place, const u32 *words, const gcn_image_binding &binding, u32 level);
u32 image_null(u32 view_type, bool storage);
void images_flush(u64 at, u64 size);
bool images_copy(u64 to, u64 from, u64 size);
u32 sampler_of(const u32 *words, bool compare, bool sharp);
Place image_color(const AmdGpu::ColorBuffer &target, u32 width, u32 height);
Image *image_depth(const AmdGpu::Regs &registers, u32 width, u32 height);
Shown image_screen(const Screen *screen);
bool image_shows(Image *screen, const u32 *words, DkImageFormat format);
u32 image_whole(Image *image);
DkImageView target_view(const Place &place, DkImageFormat format, u32 layer);
void meta_register(u64 at);
bool meta_clear(u64 at, u64 size, u32 value);
void meta_copy(u64 to, u64 from, u64 size);
bool meta_take(u64 at, u32 slice);
u64 meta_waiting(u64 at, u32 slices);
void image_touch(Image *image);
void image_answer(Image *image);
void image_read(const Image *image);
void image_used(Image *image);
void image_covered(const Image *image);
void depth_written(Image *image, u32 bits);
Image *image_held(Image *image, const u32 *words, u64 hash);
void image_painted(Image *image, u32 level, u32 layer, u32 layers);
void layers_empty(Image *image);
void pass_forget(void);
bool layer_taken(Image *image, u32 slice);
void layers_taken(Image *image);
void layer_drawn(const Image *image, u32 slice);
void layers_forget(const Image *image);
void layers_step(void);
void layers_print(void);
DkImageFormat color_format(AmdGpu::DataFormat data, AmdGpu::NumberFormat number);
void images_written(u64 at, u64 size);
void images_filled(u64 at, u64 size, u32 value);
void images_print(void);
void images_spare(void);
void images_scene(void);

void frame_end(const Screen *screen);
