#include "draw.h"
#include "../../menu/panel.h"

#include <algorithm>
#include <math.h>
#include <string.h>

namespace {

struct Attached {
    Image *image;
    u32 level, layer;
    DkImageFormat format;
    bool operator==(const Attached &other) const { return !memcmp(this, &other, sizeof *this); }
};

Attached attached[9], wished[9];

struct Asked {
    using Regs = AmdGpu::Regs;
    static constexpr size_t FIRST = offsetof(Regs, depth_render_control), DEPTH = offsetof(Regs, depth_buffer) + sizeof(Regs::depth_buffer) - FIRST;

    u8 depth[DEPTH], colors[sizeof(Regs::color_buffers)];
    decltype(Regs::color_target_mask) target_mask;
    decltype(Regs::color_shader_mask) shader_mask;
    decltype(Regs::generic_scissor) scissor;
    decltype(Regs::depth_control) depth_control;
    decltype(Regs::color_control) color_control;
    u64 frame, altered;
    Pass pass;
    bool any;

    template <typename Each>
    bool every(const Regs &registers, Each each) {
        return each(&target_mask, &registers.color_target_mask, sizeof target_mask) && each(&shader_mask, &registers.color_shader_mask, sizeof shader_mask) && each(&scissor, &registers.generic_scissor, sizeof scissor) &&
               each(&depth_control, &registers.depth_control, sizeof depth_control) && each(&color_control, &registers.color_control, sizeof color_control) && each(depth, (const u8 *)&registers + FIRST, DEPTH) &&
               each(colors, &registers.color_buffers, sizeof colors);
    }
    bool holds(const Regs &registers) {
        if (frame != frame_number || altered != images_altered || !every(registers, [](const void *a, const void *b, size_t size) { return !memcmp(a, b, size); })) return false;
        return std::none_of(std::begin(pass.colors), std::end(pass.colors), [](const Target &color) { return color.image && color.image->stale; });
    }
    void keep(const Regs &registers, const Pass &found, bool some) {
        every(registers, [](void *a, const void *b, size_t size) { return memcpy(a, b, size); });
        frame = frame_number, altered = images_altered, pass = found, any = some;
        for (Target &color : pass.colors) color.clear = false;
        pass.depth.clear = pass.depth.image && registers.depth_render_control.depth_clear_enable && registers.depth_control.depth_enable && pass.depth_write;
    }
} asked;
u64 attached_batch, attached_since;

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

void clear_color(const AmdGpu::ColorBuffer &target, float *out) {
    u32 a = target.clear_word0, b = target.clear_word1;
    bool real = target.GetNumberFmt() == AmdGpu::NumberFormat::Float;
    auto set = [&](float x, float y, float z, float w) { out[0] = x, out[1] = y, out[2] = z, out[3] = w; };
    switch (target.GetDataFmt()) {
    case AmdGpu::DataFormat::Format8_8_8_8: return set((a & 255) / 255.0f, (a >> 8 & 255) / 255.0f, (a >> 16 & 255) / 255.0f, (a >> 24) / 255.0f);
    case AmdGpu::DataFormat::Format2_10_10_10: return set((a & 1023) / 1023.0f, (a >> 10 & 1023) / 1023.0f, (a >> 20 & 1023) / 1023.0f, (a >> 30) / 3.0f);
    case AmdGpu::DataFormat::Format10_11_11: return set(small(a & 0x7FF, 6), small(a >> 11 & 0x7FF, 6), small(a >> 22, 5), 1);
    case AmdGpu::DataFormat::Format16_16_16_16:
        return real ? set(half(a), half(a >> 16), half(b), half(b >> 16)) : set((a & 0xFFFF) / 65535.0f, (a >> 16) / 65535.0f, (b & 0xFFFF) / 65535.0f, (b >> 16) / 65535.0f);
    case AmdGpu::DataFormat::Format16_16: return real ? set(half(a), half(a >> 16), 0, 1) : set((a & 0xFFFF) / 65535.0f, (a >> 16) / 65535.0f, 0, 1);
    case AmdGpu::DataFormat::Format16: return set(real ? half(a) : (a & 0xFFFF) / 65535.0f, 0, 0, 1);
    case AmdGpu::DataFormat::Format8: return set((a & 255) / 255.0f, 0, 0, 1);
    case AmdGpu::DataFormat::Format8_8: return set((a & 255) / 255.0f, (a >> 8 & 255) / 255.0f, 0, 1);
    case AmdGpu::DataFormat::Format32: {
        float value;
        memcpy(&value, &a, 4);
        return set(value, 0, 0, 1);
    }
    default: return set(0, 0, 0, 0);
    }
}

bool targets_search(const AmdGpu::Regs &registers, Pass &pass) {
    pass = {};
    memset(wished, 0, sizeof wished);
    u32 width = std::min<u32>(registers.screen_scissor.GetWidth(), registers.generic_scissor.GetWidth()), height = std::min<u32>(registers.screen_scissor.GetHeight(), registers.generic_scissor.GetHeight());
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
        out.view = target_view(place, out.format, target.BaseSlice());
        wished[k].image = image;
        wished[k].level = place.level;
        wished[k].layer = target.BaseSlice();
        wished[k].format = out.format;
        AmdGpu::NumberFormat number = target.GetNumberFmt();
        out.whole = number == AmdGpu::NumberFormat::Uint || number == AmdGpu::NumberFormat::Sint;
        if (target.info.fast_clear && target.CmaskAddress()) {
            meta_register(target.CmaskAddress());
            out.clear = meta_take(target.CmaskAddress(), target.BaseSlice());
            clear_color(target, out.color);
        }
        pass.width = std::min(pass.width, std::max(image->surface.width >> place.level, 1u));
        pass.height = std::min(pass.height, std::max(image->surface.height >> place.level, 1u));
        any = true;
    }
    if (registers.depth_buffer.DepthValid() && (registers.depth_control.depth_enable || registers.depth_control.stencil_enable || registers.depth_render_control.depth_clear_enable)) {
        Image *image = image_depth(registers, any ? pass.width : width, any ? pass.height : height);
        if (image) {
            pass.depth.image = image;
            pass.depth.format = image->format;
            pass.depth.view = target_view({image, 0}, image->format, registers.depth_view.slice_start);
            wished[8].image = image;
            wished[8].layer = registers.depth_view.slice_start;
            wished[8].format = image->format;
            pass.stencil = image->format == DkImageFormat_ZF32_X24S8;
            pass.depth_write = registers.depth_control.depth_write_enable && !registers.depth_view.z_read_only;
            pass.clear_depth = registers.depth_clear;
            pass.clear_stencil = registers.stencil_clear & 255;
            if (registers.depth_buffer.z_info.tile_surface_enable && registers.depth_htile_data_base.address) {
                u64 ha = registers.depth_htile_data_base.GetAddress();
                u32 sl = registers.depth_view.slice_start;
                u64 eff = ha;
                if (sl > 0) {
                    u32 tx = 1, ty = 1;
                    u32 w8 = (image->surface.width + 7) / 8, h8 = (image->surface.height + 7) / 8;
                    while (tx < w8) tx <<= 1;
                    while (ty < h8) ty <<= 1;
                    u64 shifted = ha + (u64)sl * ((u64)tx * ty * 4);
                    if (meta_waiting(shifted, sl + 1)) eff = shifted;
                }
                meta_register(eff);
                pass.depth.clear = meta_take(eff, sl);
                image->htile = eff;
                if (sl < Image::MAX_HTILES) image->htiles[sl] = eff;
                if (image->surface.width >= 1000 && image->surface.width == image->surface.height) {
                    static u32 sc_log;
                    if (sc_log++ < 12) say("shadow_clear#%u: slice=%u ha=%#llx eff=%#llx clear=%d z=%.2f", sc_log, sl, ha, eff, (int)pass.depth.clear, registers.depth_clear);
                }
            }
            pass.depth.clear |= registers.depth_render_control.depth_clear_enable && registers.depth_control.depth_enable && pass.depth_write;
            image->empty = registers.depth_clear;
            pass.width = std::min(pass.width, image->surface.width);
            pass.height = std::min(pass.height, image->surface.height);
            any = true;
        }
    }
    if (pass.colors[0].image && pass.colors[0].image->sharp_screen) {
        if (!pass.depth.image) {
            pass.width = SCREEN_WIDTH;
            pass.height = SCREEN_HEIGHT;
        } else {
            static u32 sd_log;
            if (sd_log++ < 8) say("sharp_screen_depth#%u: color=%#llx depth=%#llx (%ux%u) stencil=%d", sd_log, pass.colors[0].image->address, pass.depth.image->address, pass.depth.image->surface.width, pass.depth.image->surface.height, (int)pass.stencil);
        }
    }
    return any;
}

}

const Pass *targets_find(const GpuState *state) {
    static Pass fresh;
    const AmdGpu::Regs &registers = registers_of(state);
    const Pass *pass = &asked.pass;
    if (!ways.images || !asked.holds(registers)) asked.keep(registers, fresh, targets_search(registers, fresh)), pass = &fresh;
    u32 slice = registers.depth_view.slice_start;
    if (pass->depth.image && layer_taken(pass->depth.image, slice)) fresh.depth.clear = asked.pass.depth.clear;
    if (pass->depth_write || pass->depth.clear) pass->depth.image->blank_slices &= ~(1ull << (slice & 63)), layer_drawn(pass->depth.image, slice);
    return asked.any ? pass : nullptr;
}

bool pass_continues(const Pass &pass, const Bound *bounds) {
    if (attached_batch != batch_number || memcmp(attached, wished, sizeof attached)) return false;
    if (pass.depth.clear) return false;
    for (const Target &color : pass.colors)
        if (color.clear) return false;
    for (u32 stage = 0; stage < 2; ++stage)
        for (Image *image : bounds[stage].sampled) {
            for (const Target &color : pass.colors)
                if (color.image == image) return false;
            if (pass.depth.image == image && image->order > attached_since) return false;
        }
    return true;
}

void pass_begin(const Pass &pass) {
    u32 clears = pass.depth.clear;
    for (const Target &color : pass.colors) clears += color.clear || (color.image && color.image->fresh);
    batch_open();
    u32 call = call_add({.kind = CALL_PASS, .count = clears, .width = pass.width, .height = pass.height});
    for (const Target &color : pass.colors)
        if (color.image) hazards.image(color.image->marks, Use::Draw);
    if (pass.depth.image) {
        bool depth_writes = pass.depth.clear || pass.depth_write || pass.stencil || !option(SET_READONLY_DEPTH);
        hazards.image(pass.depth.image->marks, depth_writes ? Use::Draw : Use::Sample);
    }
    hazards_place(false);
    call_waited(call);
    struct Targets {
        DkImageView views[9];
        float colors[8][4];
        bool present[8], clears[8], whole[8], depth, clear_depth, stencil;
        float far;
        u8 mark;
        u32 count, width, height;
    } about = {};
    for (u32 k = 0; k < 8; ++k) {
        const Target &color = pass.colors[k];
        about.present[k] = color.image;
        if (!color.image) continue;
        about.views[k] = color.view;
        about.views[k].pImage = color.image->image;
        about.clears[k] = color.clear || color.image->fresh;
        about.whole[k] = color.whole;
        if (color.clear) memcpy(about.colors[k], color.color, sizeof color.color);
        color.image->fresh = false;
        about.count = k + 1;
    }
    about.depth = pass.depth.image;
    if (about.depth) about.views[8] = pass.depth.view, about.views[8].pImage = pass.depth.image->image;
    about.clear_depth = pass.depth.clear;
    about.stencil = pass.stencil;
    about.far = pass.clear_depth;
    about.mark = (u8)pass.clear_stencil;
    about.width = pass.width;
    about.height = pass.height;
    put([=](DkCmdBuf to) {
        const DkImageView *colors[8];
        for (u32 k = 0; k < about.count; ++k) colors[k] = &about.views[about.present[k] ? k : about.count - 1];
        dkCmdBufBindRenderTargets(to, colors, about.count, about.depth ? &about.views[8] : NULL);
        if (!clears) return;
        DkViewport whole = {0, 0, (float)about.width, (float)about.height, 0, 1};
        DkScissor all = {0, 0, about.width, about.height};
        dkCmdBufSetViewports(to, 0, &whole, 1);
        dkCmdBufSetScissors(to, 0, &all, 1);
        DkColorWriteState writes;
        dkColorWriteStateDefaults(&writes);
        dkCmdBufBindColorWriteState(to, &writes);
        for (u32 k = 0; k < about.count; ++k) {
            const float *color = about.colors[k];
            if (!about.clears[k]) continue;
            if (about.whole[k]) dkCmdBufClearColorUint(to, k, DkColorMask_RGBA, (u32)color[0], (u32)color[1], (u32)color[2], (u32)color[3]);
            else dkCmdBufClearColor(to, k, DkColorMask_RGBA, color);
        }
        if (about.clear_depth) dkCmdBufClearDepthStencil(to, true, about.far, about.stencil ? 255 : 0, about.mark);
    }, call);
    if (clears || attached_batch != batch_number) state_known = false;
    memcpy(attached, wished, sizeof attached);
    attached_batch = batch_number;
    attached_since = work_order;
}

void clears_only(const Pass &pass) {
    bool any = pass.depth.clear;
    for (const Target &color : pass.colors) any |= color.clear;
    if (!any) return;
    for (const Target &color : pass.colors)
        if (color.clear) image_used(color.image);
    if (pass.depth.clear) image_used(pass.depth.image);
    pass_begin(pass);
    for (const Target &color : pass.colors)
        if (color.clear) image_touch(color.image);
    if (pass.depth.clear) image_touch(pass.depth.image);
}

void pass_forget(void) { attached_batch = 0; }

static void layer_empty(Image *image, u32 slice) {
    Pass pass = {};
    pass.depth.image = image;
    pass.depth.format = image->format;
    pass.depth.view = target_view({image, 0}, image->format, slice);
    pass.depth.clear = true;
    pass.clear_depth = image->empty;
    pass.width = image->surface.width;
    pass.height = image->surface.height;
    pass_begin(pass);
    pass_forget();
}

void layers_empty(Image *image) {
    for (u32 slice = 0; slice < image->surface.layers; ++slice) layer_empty(image, slice);
}

static void layer_clear(Image *image, u32 slice) {
    meta_take(image->htile_of(slice), slice);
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
        for (u32 s = 0; s < image->surface.layers && s < 64; ++s) {
            u64 ha = image->htile_of(s);
            if (ha && (meta_waiting(ha, s + 1) >> s & 1)) layer_clear(image, s);
        }
    }
}
