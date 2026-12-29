#pragma once

#import <CoreGraphics/CoreGraphics.h>
#import <Metal/Metal.h>

#include <vector>

#include "../pm4/filled.h"
#include "../pm4/hazards.h"
#include "../pm4/held.h"
#include "../pm4/painted.h"
#include "../pm4/render.h"
#include "../pm4/tiling.h"
#include "../pm4/ways.h"
#include "gcn_recompiler.h"
#include "settings.h"
#include "video_core/amdgpu/regs.h"
#include "video_core/amdgpu/resource.h"

extern "C" {
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void stop(const char *format, ...) __attribute__((format(printf, 1, 2)));
}

struct Span {
    id<MTLBuffer> buffer;
    u64 offset, room;
};

struct View {
    MTLPixelFormat format;
    MTLTextureType type;
    u32 level, levels, layer, layers, swizzle;
    id<MTLTexture> texture;
};

struct Image {
    u64 address, bytes, print, checked, order, seen, stored, answered;
    Surface surface;
    Level levels[MAX_LEVELS];
    MTLPixelFormat format;
    id<MTLTexture> texture;
    std::vector<View> views;
    bool on_gpu, is_depth, fresh, stale;
    u64 stencil, twin, filled, used, htile;
    u64 blank_slices;
    u32 fill;
    float empty;
    Marks marks;
    Painted painted;
};

struct Place {
    Image *image;
    u32 level;
};

struct Meta {
    u32 value;
    u64 clean_slices;
};

struct Built {
    gcn_shader *shader;
    gcn_shader_info info;
    std::vector<gcn_buffer_binding> buffers;
    std::vector<gcn_image_binding> images;
    std::vector<gcn_sampler_binding> samplers;
    id<MTLFunction> function;
    id<MTLComputePipelineState> compute;
    gcn_rectlist_msl rectangles;
    id<MTLFunction> capture, expand;
    u64 number;
};

struct Stage {
    Built *shader;
    u64 code;
    u32 user[16];
    std::vector<u32> flat;
    Held held[HELD];
};

extern id<MTLDevice> device;
extern u64 watched_frame, shader_running, batch_number, frame_number, work_order, waited_time, waited_count, flying_most;

id<MTLRenderCommandEncoder> render_encoder(MTLRenderPassDescriptor *pass);
id<MTLRenderCommandEncoder> render_current(void);
id<MTLComputeCommandEncoder> compute_encoder(void);
id<MTLBlitCommandEncoder> blit_encoder(void);
void encoder_end(void);

Span guest_span(u64 at);
Span upload_room(u64 size, u8 **data);
Span upload(const void *data, u64 size);
void use_guest_memory(id<MTLCommandEncoder> encoder, bool write);
Span guest_pages(void);
extern Filled filled;
void guest_written(u64 at, u64 size);
void guest_wait(u64 at, u64 size);
const void *guest_latest(u64 at, u64 size);
void guest_copying(u64 to, u64 from, u64 size);
bool guest_read(void *context, u64 at, void *out, u64 size);
void guest_reads_begin(void);
bool guest_read_ready(void *context, u64 at, void *out, u64 size);
void reads_print(void);
bool guest_present(u64 at, u64 size);
u64 batch_done(void);
void batch_wait(u64 number);
bool memory_lend(u64 size, Span *lent);
inline void memory_return(const Span &lent) {}
inline const u8 *lent_data(const Span &lent) { return (const u8 *)lent.buffer.contents; }
void late_read(u64 at, u64 size);
void late_wrote(u64 at, u64 size);

const AmdGpu::Regs &registers_of(const GpuState *state);
struct CatalogName;
void shader_export(const GpuState *state, gcn_hw_stage stage, const CatalogName &name, u64 code, const u32 *user);
bool shader_prepare(const GpuState *state, gcn_hw_stage stage, Stage *out);
id<MTLFunction> function_of(const char *source, MTLFunctionType type, const char *what);
void library_save(MTLComputePipelineDescriptor *about);
void library_save(MTLRenderPipelineDescriptor *about);
void library_print(void);
id<MTLComputePipelineState> compute_pipeline(id<MTLFunction> function, const char *what);
void images_start(void);
Place image_of(const u32 *words, bool written);
id<MTLTexture> image_view(const Place &place, const u32 *words, const gcn_image_binding &binding, u32 level);
id<MTLTexture> image_null(const gcn_image_binding &binding);
void images_flush(u64 at, u64 size);
bool images_copy(u64 to, u64 from, u64 size);
id<MTLSamplerState> sampler_of(const u32 *words, bool compare, bool sharp);
Place image_color(const AmdGpu::ColorBuffer &target, u32 width, u32 height);
Image *image_depth(const AmdGpu::Regs &registers, u32 width, u32 height);
Image *image_screen(const Screen *screen);
id<MTLTexture> stretched(Image *from);
bool stretch_images(Image *from, Image *to);
bool smooth_images(Image *from, Image *to);
id<MTLTexture> target_view(const Place &place, MTLPixelFormat format, u32 layer);
void meta_register(u64 at);
bool meta_clear(u64 at, u64 size, u32 value);
void meta_copy(u64 to, u64 from, u64 size);
bool meta_take(u64 at, u32 slice);
u64 meta_waiting(u64 at, u32 slices);
void image_touch(Image *image);
void image_answer(Image *image);
void layers_empty(Image *image);
bool layer_taken(Image *image, u32 slice);
void layers_taken(Image *image);
void layer_drawn(const Image *image, u32 slice);
void layers_forget(const Image *image);
void layers_step(void);
void layers_print(void);
void image_save(id<MTLTexture> texture, bool reversed, const char *path, bool panels = false);
CGImageRef panels_over(CGImageRef picture, CGColorSpaceRef space);
MTLPixelFormat color_format(AmdGpu::DataFormat data, AmdGpu::NumberFormat number);
void images_print(void);
void images_written(u64 at, u64 size);
void images_filled(u64 at, u64 size, u32 value);
