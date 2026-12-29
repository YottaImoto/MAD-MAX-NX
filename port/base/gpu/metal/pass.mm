#include "draw.h"

#include <string>
#include <string.h>
#include <sys/stat.h>

id<MTLRenderCommandEncoder> encoder;

namespace {

id<MTLTexture> attached[9];
u64 attached_batch, attached_since;
bool depth_sampled;

float half(u32 value) {
    __fp16 number;
    u16 raw = (u16)value;
    memcpy(&number, &raw, 2);
    return number;
}

float small(u32 value, u32 bits) {
    u32 exponent = value >> bits & 31, fraction = value & ((1u << bits) - 1);
    return exponent ? ldexpf(1.0f + (float)fraction / (float)(1u << bits), (int)exponent - 15) : ldexpf((float)fraction / (float)(1u << bits), -14);
}

MTLClearColor clear_color(const AmdGpu::ColorBuffer &target) {
    u32 a = target.clear_word0, b = target.clear_word1;
    bool real = target.GetNumberFmt() == AmdGpu::NumberFormat::Float;
    switch (target.GetDataFmt()) {
    case AmdGpu::DataFormat::Format8_8_8_8: return MTLClearColorMake((a & 255) / 255.0, (a >> 8 & 255) / 255.0, (a >> 16 & 255) / 255.0, (a >> 24) / 255.0);
    case AmdGpu::DataFormat::Format2_10_10_10: return MTLClearColorMake((a & 1023) / 1023.0, (a >> 10 & 1023) / 1023.0, (a >> 20 & 1023) / 1023.0, (a >> 30) / 3.0);
    case AmdGpu::DataFormat::Format10_11_11: return MTLClearColorMake(small(a & 0x7FF, 6), small(a >> 11 & 0x7FF, 6), small(a >> 22, 5), 1);
    case AmdGpu::DataFormat::Format16_16_16_16:
        return real ? MTLClearColorMake(half(a), half(a >> 16), half(b), half(b >> 16)) : MTLClearColorMake((a & 0xFFFF) / 65535.0, (a >> 16) / 65535.0, (b & 0xFFFF) / 65535.0, (b >> 16) / 65535.0);
    case AmdGpu::DataFormat::Format16_16: return real ? MTLClearColorMake(half(a), half(a >> 16), 0, 1) : MTLClearColorMake((a & 0xFFFF) / 65535.0, (a >> 16) / 65535.0, 0, 1);
    case AmdGpu::DataFormat::Format16: return MTLClearColorMake(real ? half(a) : (a & 0xFFFF) / 65535.0, 0, 0, 1);
    case AmdGpu::DataFormat::Format8: return MTLClearColorMake((a & 255) / 255.0, 0, 0, 1);
    case AmdGpu::DataFormat::Format8_8: return MTLClearColorMake((a & 255) / 255.0, (a >> 8 & 255) / 255.0, 0, 1);
    case AmdGpu::DataFormat::Format32: {
        float value;
        memcpy(&value, &a, 4);
        return MTLClearColorMake(value, 0, 0, 1);
    }
    default: return MTLClearColorMake(0, 0, 0, 0);
    }
}

void pass_save(void) {
    static const char *chosen = option_text(SET_SHOT_FOLDER);
    static u32 number;
    if (!chosen) return;
    std::string folder = std::string(chosen) + "/frame";
    mkdir(folder.c_str(), 0755);
    for (u32 k = 0; k < 9; ++k) {
        if (!attached[k]) continue;
        char name[128];
        snprintf(name, sizeof name, "/%03u-%s%u-%lux%lu-f%lu.png", number, k == 8 ? "depth" : "color", k, (unsigned long)attached[k].width, (unsigned long)attached[k].height, (unsigned long)attached[k].pixelFormat);
        image_save(attached[k], false, (folder + name).c_str());
    }
    say("pass %u ends, %llu draws so far", number, drawn);
    ++number;
}

}

bool targets_find(const GpuState *state, Pass &pass) {
    const AmdGpu::Regs &registers = registers_of(state);
    pass = {};
    u32 width = registers.screen_scissor.GetWidth(), height = registers.screen_scissor.GetHeight();
    width = MIN(width, registers.generic_scissor.GetWidth());
    height = MIN(height, registers.generic_scissor.GetHeight());
    width = width ? width : 16384;
    height = height ? height : 16384;
    pass.width = pass.height = 16384;
    bool any = false;
    for (u32 k = 0; k < 8; ++k) {
        const AmdGpu::ColorBuffer &target = registers.color_buffers[k];
        if (!target || !(registers.color_target_mask.GetMask(k) & registers.color_shader_mask.GetMask(k)) || registers.color_control.mode == AmdGpu::ColorControl::OperationMode::Disable) continue;
        Place place = image_color(target, width, height);
        Image *image = place.image;
        if (!image) continue;
        Target &out = pass.colors[k];
        out.image = image;
        out.format = color_format(target.GetDataFmt(), target.GetNumberFmt());
        out.texture = target_view(place, out.format, target.BaseSlice());
        if (target.info.fast_clear && target.CmaskAddress()) {
            meta_register(target.CmaskAddress());
            out.clear = meta_take(target.CmaskAddress(), target.BaseSlice());
            out.color = clear_color(target);
        }
        pass.width = MIN(pass.width, MAX(image->surface.width >> place.level, 1u));
        pass.height = MIN(pass.height, MAX(image->surface.height >> place.level, 1u));
        any = true;
    }
    if (registers.depth_buffer.DepthValid() && (registers.depth_control.depth_enable || registers.depth_control.stencil_enable || registers.depth_render_control.depth_clear_enable)) {
        Image *image = image_depth(registers, any ? pass.width : width, any ? pass.height : height);
        if (image) {
            pass.depth.image = image;
            pass.depth.format = image->format;
            pass.depth.texture = target_view({image, 0}, image->format, registers.depth_view.slice_start);
            pass.stencil = image->format == MTLPixelFormatDepth32Float_Stencil8;
            pass.depth_write = registers.depth_control.depth_write_enable && !registers.depth_view.z_read_only;
            pass.clear_depth = registers.depth_clear;
            pass.clear_stencil = registers.stencil_clear & 255;
            if (registers.depth_buffer.z_info.tile_surface_enable && registers.depth_htile_data_base.address) {
                meta_register(registers.depth_htile_data_base.GetAddress());
                pass.depth.clear = meta_take(registers.depth_htile_data_base.GetAddress(), registers.depth_view.slice_start);
                image->htile = registers.depth_htile_data_base.GetAddress();
            }
            u32 slice = registers.depth_view.slice_start;
            pass.depth.clear &= !layer_taken(image, slice);
            pass.depth.clear |= registers.depth_render_control.depth_clear_enable && registers.depth_control.depth_enable && pass.depth_write;
            image->empty = registers.depth_clear;
            if (pass.depth_write || pass.depth.clear) image->blank_slices &= ~(1ull << (slice & 63)), layer_drawn(image, slice);
            pass.width = MIN(pass.width, image->surface.width);
            pass.height = MIN(pass.height, image->surface.height);
            any = true;
        }
    }
    return any;
}

bool pass_continues(const Pass &pass, const Bound *bounds) {
    if (!encoder || encoder != render_current() || attached_batch != batch_number) return false;
    for (u32 k = 0; k < 8; ++k)
        if (pass.colors[k].texture != attached[k] || pass.colors[k].clear) return false;
    if (pass.depth.texture != attached[8] || pass.depth.clear || (pass.depth_write && depth_sampled)) return false;
    for (u32 stage = 0; stage < 2; ++stage)
        for (Image *image : bounds[stage].sampled) {
            for (u32 k = 0; k < 8; ++k)
                if (pass.colors[k].image == image) return false;
            if (pass.depth.image == image && image->order > attached_since) return false;
        }
    return true;
}

void pass_begin(const Pass &pass) {
    if (watched_frame == frame_number && encoder) pass_save();
    MTLRenderPassDescriptor *about = [MTLRenderPassDescriptor new];
    for (u32 k = 0; k < 8; ++k) {
        attached[k] = pass.colors[k].texture;
        if (!attached[k]) continue;
        about.colorAttachments[k].texture = attached[k];
        about.colorAttachments[k].loadAction = pass.colors[k].clear ? MTLLoadActionClear : MTLLoadActionLoad;
        about.colorAttachments[k].clearColor = pass.colors[k].color;
        about.colorAttachments[k].storeAction = MTLStoreActionStore;
    }
    attached[8] = pass.depth.texture;
    if (attached[8]) {
        about.depthAttachment.texture = attached[8];
        about.depthAttachment.loadAction = pass.depth.clear ? MTLLoadActionClear : MTLLoadActionLoad;
        about.depthAttachment.clearDepth = pass.clear_depth;
        about.depthAttachment.storeAction = MTLStoreActionStore;
        if (pass.stencil) {
            about.stencilAttachment.texture = attached[8];
            about.stencilAttachment.loadAction = pass.depth.clear ? MTLLoadActionClear : MTLLoadActionLoad;
            about.stencilAttachment.clearStencil = pass.clear_stencil;
            about.stencilAttachment.storeAction = MTLStoreActionStore;
        }
    }
    if (watched_frame == frame_number) {
        for (u32 k = 0; k < 9; ++k) {
            const Target &target = k == 8 ? pass.depth : pass.colors[k];
            if (target.image) say("    target %u: %#llx %ux%u of %ux%u format %lu tile %u, clear %d, order %llu", k, target.image->address, pass.width, pass.height, target.image->surface.width, target.image->surface.height, (unsigned long)target.format, target.image->surface.tile_mode, target.clear, target.image->order);
        }
    }
    encoder = render_encoder(about);
    attached_batch = batch_number;
    attached_since = work_order;
    depth_sampled = false;
}

void pass_samples(const Pass &pass, const Bound *bounds) {
    for (u32 stage = 0; stage < 2; ++stage)
        for (const Image *image : bounds[stage].sampled) depth_sampled |= image == pass.depth.image;
}

void clears_only(const Pass &pass) {
    bool any = pass.depth.clear;
    for (const Target &color : pass.colors) any |= color.clear;
    if (!any) return;
    pass_begin(pass);
    for (const Target &color : pass.colors)
        if (color.clear) image_touch(color.image);
    if (pass.depth.clear) image_touch(pass.depth.image);
}

static void layer_empty(Image *image, u32 slice) {
    Pass pass = {};
    pass.depth.image = image;
    pass.depth.format = image->format;
    pass.depth.texture = target_view({image, 0}, image->format, slice);
    pass.depth.clear = true;
    pass.clear_depth = image->empty;
    pass.width = image->surface.width;
    pass.height = image->surface.height;
    pass_begin(pass);
    attached_batch = 0;
}

void layers_empty(Image *image) {
    for (u32 slice = 0; slice < image->surface.layers; ++slice) layer_empty(image, slice);
}

static void layer_clear(Image *image, u32 slice) {
    meta_take(image->htile, slice);
    if (image->blank_slices >> slice & 1) return;
    layer_empty(image, slice);
    image_touch(image);
    image->blank_slices |= 1ull << slice;
    layer_drawn(image, slice);
}

void layers_settle(const Bound &bound) {
    for (Image *image : bound.sampled) {
        if (!image->is_depth) continue;
        layers_taken(image);
        if (image->surface.layers < 2) continue;
        for (u64 waiting = meta_waiting(image->htile, image->surface.layers); waiting; waiting &= waiting - 1) layer_clear(image, (u32)__builtin_ctzll(waiting));
    }
}
