#include "draw.h"

#include <algorithm>

#include "../../menu/panel.h"
#include "../pm4/lone.h"
#include "../pm4/shared.h"
#include "../shader/effect.h"
#include "../smooth/smooth.h"
#include "between.h"
#include "smooth.h"
#include "stretch.h"

Late<Stage> late;

namespace {

enum { SKIP_SHADER, SKIP_TARGET, SKIP_STAGES, SKIP_KIND, SKIP_EMPTY, SKIP_MODE, SKIP_EFFECT, SKIPS };

u64 skipped[SKIPS], drawn, dispatched, dispatched_fast, unaligned, programs_kept, far_away;

const DkShader *programs_last[2];
u64 programs_batch;

void programs_set(const DkShader *vertex, const DkShader *fragment) {
    if (programs_batch == batch_number && programs_last[0] == vertex && programs_last[1] == fragment) return void(++programs_kept);
    programs_last[0] = vertex, programs_last[1] = fragment, programs_batch = batch_number;
    put([=](DkCmdBuf to) {
        const DkShader *codes[2] = {vertex, fragment};
        dkCmdBufBindShaders(to, DkStageFlag_GraphicsMask, codes, fragment ? 2 : 1);
    });
}

void waits_print(void) {
    static u64 time, count, bytes, frame;
    double frames = (double)(frame_number - frame);
    say("data waits: %.2f a frame, %.2f ms a frame; %.1f MB of cache written back a frame", (double)(waited_count - count) / frames, (double)(waited_time - time) / 1e6 / frames, (double)(cleaned_bytes - bytes) / 1048576 / frames);
    cache_print(frames);
    time = waited_time, count = waited_count, bytes = cleaned_bytes, frame = frame_number;
}

struct Fill {
    u64 at, size;
    u32 value;
    bool whole;
};

Fill fill_of(const Stage &stage, const u32 *groups) {
    u32 value, words[4], bytes = gpu_shader_fills(stage.shader->info.pgm_hash, stage.user, &value);
    gcn_buffer_desc about;
    if (!bytes || !groups || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, 0, stage.flat.data(), stage.code, words)) return {};
    gcn_decode_buffer(words, &about);
    u64 threads = groups[3] >> 5 & 1 ? groups[0] : (u64)groups[0] * stage.shader->info.workgroup_size[0];
    return {about.base_address, std::min<u64>(about.size_bytes, threads * bytes), value, threads * bytes >= about.size_bytes};
}

void images_fill(const Fill &fill) {
    if (fill.size) images_filled(fill.at, fill.size, fill.value);
}

struct Copy {
    u64 to, from, size;
};

Image *image_first(Stage &stage, bool written) {
    for (size_t k = 0; k < stage.shader->images.size(); ++k) {
        u32 words[8];
        if (stage.shader->images[k].is_storage == written && gcn_shader_fetch_image_sharp(stage.shader->shader, (u32)k, stage.flat.data(), words)) return image_of(words, written).image;
    }
    return nullptr;
}

bool buffer_copy(Stage &stage, u32 count, Copy &copy) {
    gcn_buffer_desc ends[2] = {};
    for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
        const gcn_buffer_binding &binding = stage.shader->buffers[k];
        u32 words[4];
        if (binding.type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
        gcn_decode_buffer(words, &ends[binding.is_written]);
    }
    if (!ends[0].size_bytes || ends[0].size_bytes != ends[1].size_bytes) return false;
    if (images_copy(ends[1].base_address, ends[0].base_address, ends[0].size_bytes)) return true;
    meta_copy(ends[1].base_address, ends[0].base_address, ends[0].size_bytes);
    if (count * 4ull >= ends[0].size_bytes) copy = {ends[1].base_address, ends[0].base_address, ends[0].size_bytes};
    return false;
}

void scene_finished(const Image *image) {
    if (image->surface.width == SCREEN_WIDTH && image->surface.height == SCREEN_HEIGHT) between_scene(image);
}

bool scene_painted(Stage &stage) {
    if (!stage.shader) return false;
    u64 hash = stage.shader->info.pgm_hash;
    bool smooths = option(SET_ANTIALIASING) == SMOOTH_SMAA && gpu_shader_smooths(hash);
    if (!smooths && !gpu_shader_stretches(hash)) return false;
    Image *from = image_first(stage, false), *to = image_first(stage, true);
    if (from && to) image_read(from), image_used(to);
    if (!from || !to || !(smooths ? smooth_images(from, to) : stretch_images(from, to))) return false;
    programs_batch = 0;
    image_painted(to, 0, 0, 1);
    image_touch(to);
    scene_finished(to);
    return true;
}

void moved_settle(const Bound &bound) {
    if (!moved.empty) return;
    for (const Image *image : bound.sampled) image_read(image);
    for (Image *image : bound.written) image_used(image);
}

void moved_settle(const AmdGpu::Regs &registers, const Pass &pass, const Stage &stage) {
    if (!moved.empty) return;
    const Target &color = pass.colors[0];
    bool plain = !registers.blend_control[0].enable && registers.color_target_mask.GetMask(0) == 15 && color.image == moved.empty && pass.width == color.image->surface.width && pass.height == color.image->surface.height;
    if (plain && stage.shader && gpu_shader_covers(stage.shader->info.pgm_hash)) image_covered(color.image);
    for (const Target &target : pass.colors)
        if (target.image) image_used(target.image);
}

u32 stencil_written(const AmdGpu::Regs &registers) {
    using enum AmdGpu::StencilFunc;
    if (!registers.depth_control.stencil_enable) return 0;
    const auto &ops = registers.stencil_control;
    bool front = ops.stencil_fail_front != Keep || ops.stencil_zpass_front != Keep || ops.stencil_zfail_front != Keep;
    bool back = registers.depth_control.backface_enable && (ops.stencil_fail_back != Keep || ops.stencil_zpass_back != Keep || ops.stencil_zfail_back != Keep);
    return (front ? registers.stencil_ref_front.stencil_write_mask : 0) | (back ? registers.stencil_ref_back.stencil_write_mask : 0);
}

bool last_copy(Stage &stage, const Pass &pass) {
    u32 words[8];
    return ways.direct && stage.shader && gpu_shader_last(stage.shader->info.pgm_hash) && gcn_shader_fetch_image_sharp(stage.shader->shader, 0, stage.flat.data(), words) && image_shows(pass.colors[0].image, words, pass.colors[0].format);
}

void late_launch(void);

void dispatch_send(const GpuState *state, Stage &stage, const Bound &bound, const u32 *groups, u64 arguments, DkGpuAddr indirect) {
    const u32 *size = stage.shader->info.workgroup_size;
    u32 counts[3] = {};
    for (u32 k = 0; k < 3 && groups; ++k) counts[k] = groups[3] >> 5 & 1 ? (groups[k] + size[k] - 1) / size[k] : groups[k];
    bool aligned = stage_bind(state, stage, bound, DkStage_Compute, counts[0] * counts[1] * counts[2], true);
    images_fill(fill_of(stage, groups));
    if (!groups) hazards.arguments(arguments, 12);
    hazards_place(!groups);
    gpu_stamp(stage.shader->pack->hash, 6, 0, 0);
    u32 split = stage.shader->pack->split;
    bool fast = stage.shader->fast() && aligned && (groups || split == 1);
    dispatched_fast += fast;
    unaligned += stage.shader->fast() && !aligned;
    const DkShader *code = fast ? stage.shader->fast() : stage.shader->code;
    u32 x = counts[0] * (fast ? split : 1), y = counts[1], z = counts[2];
    u32 call = call_add({.kind = CALL_COMPUTE, .count = x, .width = y, .height = z, .hash = stage.shader->pack->hash, .arguments = arguments, .fast = fast});
    put([=](DkCmdBuf to) {
        dkCmdBufBindShaders(to, DkStageFlag_Compute, &code, 1);
        if (x) dkCmdBufDispatchCompute(to, x, y, z);
        else dkCmdBufDispatchComputeIndirect(to, indirect);
    }, call);
    ++dispatched;
}

void late_launch(void) {
    static const GpuState nowhere = {};
    static const Bound nothing = {};
    hazards.forget();
    late.launch([](Stage &stage, const u32 *groups) { dispatch_send(&nowhere, stage, nothing, groups, 0, 0); });
}

}

void late_read(u64 at, u64 size) {
    late.read(at, size);
    if (late.wanted()) late_launch();
}

void late_wrote(u64 at, u64 size) {
    late.wrote(at, size, true);
    if (late.wanted()) late_launch();
}

void render_draw(const GpuState *state, const Draw *draw) {
    const AmdGpu::Regs &registers = registers_of(state);
    using Mode = AmdGpu::ColorControl::OperationMode;
    Mode mode = registers.color_control.mode;
    if (mode == Mode::FmaskDecompress || mode == Mode::Resolve) return void(++skipped[SKIP_MODE]);
    const Pass *targets = targets_find(state);
    if (!targets) return void(++skipped[SKIP_TARGET]);
    const Pass &pass = *targets;
    if (mode == Mode::EliminateFastClear) return clears_only(pass);
    if (registers.stage_enable.gs_en || registers.stage_enable.hs_en) return clears_only(pass), void(++skipped[SKIP_STAGES]);
    if (!draw->indirect && !draw->count) return clears_only(pass), void(++skipped[SKIP_EMPTY]);
    static Stage stages[2];
    static Bound bounds[2];
    bool pixels = registers.ps_program.Address<u64>() != 0;
    stages[1].shader = nullptr;
    bool vs_ok = shader_prepare(state, GCN_HW_VS, &stages[0]);
    bool ps_ok = !pixels || shader_prepare(state, GCN_HW_PS, &stages[1]);
    if (!vs_ok || !ps_ok) return clears_only(pass), void(++skipped[SKIP_SHADER]);
    if (stages[1].shader && stages[1].shader->pack->idle) stages[1].shader = nullptr;
    u32 bits = (pass.depth_write || pass.depth.clear ? Loaned::DEPTH : 0) | stencil_written(registers);
    if (pass.depth.image && bits) depth_written(pass.depth.image, bits);
    for (u32 k = 0; k < 2; ++k) {
        bounds[k].written.clear();
        bounds[k].sampled.clear();
        if (stages[k].shader) textures_prepare(stages[k], bounds[k]);
    }
    if (pass.only_depth() && !stages[1].shader && far_draw(registers, stages[0])) return clears_only(pass), void(++far_away);
    for (const Bound &bound : bounds) moved_settle(bound);
    if (last_copy(stages[1], pass)) return clears_only(pass);
    u32 draws = draw->draws, width = draw->index_type ? 4 : 2;
    DkGpuAddr indices = 0, arguments = 0;
    u64 index_at = 0, index_size = 0;
    if (draw->indexed) {
        index_at = draw->indices + (draw->indirect ? 0 : (u64)draw->first * width);
        index_size = (u64)(draw->indirect ? draw->index_room : draw->count) * width;
        indices = guest_gpu(index_at, index_size, false);
        if (indices == DK_GPU_ADDR_INVALID) return clears_only(pass), void(++skipped[SKIP_EMPTY]);
    }
    if (draw->indirect) {
        if (draw->counter) {
            u64 wc = waited_count;
            guest_wait(draw->counter, 4);
            draws = std::min(draws, *(const u32 *)draw->counter);
            if (waited_count != wc) {
                static u32 iw_log;
                if (iw_log++ < 6) say("indirect_wait#%u: counter=%#llx draws=%u", iw_log, draw->counter, draws);
            }
        }
        arguments = guest_gpu(draw->arguments, (u64)draws * (draw->stride ? draw->stride : 20), false);
        if (arguments == DK_GPU_ADDR_INVALID || !draws) return clears_only(pass), void(++skipped[SKIP_KIND]);
    }
    moved_settle(registers, pass, stages[1]);
    for (const Bound &bound : bounds) layers_settle(bound);
    bool continues = pass_continues(pass, bounds);
    if (!continues) pass_begin(pass);
    bool sharp = !ways.shadows || !pass.shadow();
    const DkShader *codes[2] = {};
    auto bind = [&] {
        for (u32 k = 0; k < 2; ++k)
            if (Built *shader = stages[k].shader) codes[k] = stage_bind(state, stages[k], bounds[k], k ? DkStage_Fragment : DkStage_Vertex, 0, sharp) && shader->fast() ? shader->fast() : shader->code;
        for (const Target &color : pass.colors)
            if (color.image) hazards.image(color.image->marks, Use::Draw);
        if (pass.depth.image) hazards.image(pass.depth.image->marks, pass.depth_write || registers.depth_control.stencil_enable ? Use::Draw : Use::Sample);
        if (draw->indexed) hazards.range(index_at, index_size, false), late.read(index_at, index_size);
        if (draw->indirect) hazards.arguments(draw->arguments, (u64)draws * (draw->stride ? draw->stride : 20)), late.read(draw->arguments, (u64)draws * (draw->stride ? draw->stride : 20));
    };
    bind();
    if (late.wanted()) late.cut += continues, late_launch(), bind();
    hazards_place(draw->indirect || (draw->indexed && !ways.waits));
    gpu_stamp(stages[1].shader ? stages[1].shader->pack->hash : stages[0].shader->pack->hash, stages[1].shader ? 0 : 1, pass.width, pass.height);
    u32 call = call_add({.kind = CALL_DRAW,
                         .count = draw->indirect ? draws : draw->count,
                         .width = pass.width,
                         .height = pass.height,
                         .hash = stages[1].shader ? stages[1].shader->pack->hash : 0,
                         .other = stages[0].shader->pack->hash,
                         .arguments = draw->indirect ? draw->arguments : 0,
                         .fast = stages[1].shader && codes[1] == stages[1].shader->fast()});
    state_set(registers, pass);
    programs_set(codes[0], codes[1]);
    DkPrimitive shape = primitive(registers.primitive_type);
    bool indexed = draw->indexed, wide = draw->index_type;
    if (indexed) put([=](DkCmdBuf to) { dkCmdBufBindIdxBuffer(to, wide ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16, indices); });
    if (draw->indirect) {
        u32 stride = draw->stride ? draw->stride : draw->indexed ? 20 : 16;
        put([=](DkCmdBuf to) {
            for (u32 k = 0; k < draws; ++k) {
                if (indexed) dkCmdBufDrawIndexedIndirect(to, shape, arguments + (u64)k * stride);
                else dkCmdBufDrawIndirect(to, shape, arguments + (u64)k * stride);
            }
        }, call);
    } else {
        u32 count = draw->count, instances = draw->instances, vertex = registers.index_offset;
        put([=](DkCmdBuf to) {
            if (indexed) dkCmdBufDrawIndexed(to, shape, count, instances, 0, (int32_t)vertex, 0);
            else dkCmdBufDraw(to, shape, count, instances, vertex, 0);
        }, call);
    }
    ++drawn;
    for (const Target &color : pass.colors)
        if (color.image) image_touch(color.image), image_answer(color.image);
    if (pass.depth.image && (pass.depth_write || pass.depth.clear || registers.depth_control.stencil_enable)) image_touch(pass.depth.image);
    for (const Bound &bound : bounds)
        for (Image *image : bound.written) image_touch(image);
}

void render_dispatch(const GpuState *state, const u32 *groups, u64 arguments) {
    if (groups && (!groups[0] || !groups[1] || !groups[2])) return;
    static Stage stage;
    static Bound bound;
    bool ready = shader_prepare(state, GCN_HW_CS, &stage);
    if (scene_painted(stage)) return;
    if (!ready) return void(++skipped[SKIP_SHADER]);
    lone_check(stage.shader->info.pgm_hash, groups, stage.shader->info.workgroup_size);
    if (effect_skip(stage.shader->info.pgm_hash, stage.flat.data(), [&](bool written) { return image_first(stage, written); })) return void(++skipped[SKIP_EFFECT]);
    if (shared_unsized(stage, groups)) return void(++skipped[SKIP_KIND]);
    u32 copies = gpu_shader_copies(stage.shader->info.pgm_hash, stage.user);
    Copy copy = {};
    if (copies && buffer_copy(stage, copies, copy)) return;
    Fill cs_fill = {};
    if (stage.shader->info.pgm_hash == 0x338a9e88ull) {
        gcn_buffer_desc dst = {};
        bool have_dst = false;
        for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
            const gcn_buffer_binding &b = stage.shader->buffers[k];
            u32 words[4];
            if (b.type == GCN_BUFFER_GUEST && b.is_written && gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) {
                gcn_decode_buffer(words, &dst);
                have_dst = true;
                break;
            }
        }
        if (have_dst && dst.size_bytes) {
            for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
                const gcn_buffer_binding &b = stage.shader->buffers[k];
                u32 words[4];
                if (b.type != GCN_BUFFER_GUEST || b.is_written || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
                gcn_buffer_desc src = {};
                gcn_decode_buffer(words, &src);
                if (src.size_bytes == dst.size_bytes && src.size_bytes >= 16) {
                    static u32 c338_copy;
                    if (c338_copy++ < 6) say("cs338_copy#%u: to=%#llx from=%#llx size=%llu", c338_copy, dst.base_address, src.base_address, dst.size_bytes);
                    if (images_copy(dst.base_address, src.base_address, dst.size_bytes)) return;
                    meta_copy(dst.base_address, src.base_address, dst.size_bytes);
                    break;
                }
                if (src.size_bytes == 4) {
                    u32 val = 0;
                    if (guest_read_ready(nullptr, src.base_address, &val, 4)) {
                        cs_fill = {dst.base_address, dst.size_bytes, val, true};
                        if (val == 0xfffffff0u || val == 0xf0u) {
                            meta_register(dst.base_address);
                            meta_clear(dst.base_address, dst.size_bytes, val);
                            static u32 c338_htile;
                            if (c338_htile++ < 10) say("cs338_htile_skip#%u: to=%#llx size=%llu val=%#x", c338_htile, dst.base_address, dst.size_bytes, val);
                            return;
                        }
                        static u32 c338_fill;
                        if (c338_fill++ < 10) say("cs338_fill#%u: to=%#llx size=%llu val=%#x", c338_fill, dst.base_address, dst.size_bytes, val);
                    }
                    break;
                }
            }
        }
    }
    if (copy_put(copy.to, copy.from, copy.size)) return;
    bound.written.clear();
    bound.sampled.clear();
    textures_prepare(stage, bound);
    moved_settle(bound);
    layers_settle(bound);
    Fill fill = fill_of(stage, groups);
    bool tables = false;
    late.uses(stage, copy.size || fill.whole || gpu_shader_skin(stage.shader->info.pgm_hash));
    if (!groups) late.read(arguments, 12);
    for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
        const gcn_buffer_binding &binding = stage.shader->buffers[k];
        u32 words[4];
        gcn_buffer_desc about;
        if (binding.type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
        gcn_decode_buffer(words, &about);
        if (binding.is_written && !copies && !stage.shader->info.has_bitwise_xor) tables |= meta_clear(about.base_address, about.size_bytes, 0);
        if (binding.is_read && about.size_bytes >= 65536 && about.size_bytes <= 64u << 20) images_flush(about.base_address, about.size_bytes);
    }
    if (late.wanted()) late_launch();
    if (copy.size && filled.copied(copy.from, copy.size, &fill.value)) tables = true, fill.at = copy.to, fill.size = copy.size, fill.whole = true;
    if (late.put_off(stage, groups)) return;
    if (late.wanted()) late_launch();
    tables = tables && fill.whole;
    if (tables && ways.fills && filled.holds(fill.at, fill.size, fill.value)) return images_written(fill.at, fill.size), images_fill(fill);
    DkGpuAddr indirect = 0;
    if (!groups && (indirect = guest_gpu(arguments, 12, false)) == DK_GPU_ADDR_INVALID) return void(++skipped[SKIP_KIND]);
    if (copy.size) guest_copying(copy.to, copy.from, copy.size);
    dispatch_send(state, stage, bound, groups, arguments, indirect);
    if (cs_fill.size) images_fill(cs_fill);
    if (tables) filled.add(fill.at, fill.size, fill.value);
    for (Image *image : bound.written) image_touch(image);
    if (gpu_shader_smooths(stage.shader->info.pgm_hash)) std::for_each(bound.written.begin(), bound.written.end(), scene_finished);
}

void render_present(const Screen *screen) {
    ++frame_number;
    ways_read();
    late.frame();
    shaders_frame();
    frame_end(screen);
    gpu_watch();
    calls_frame();
    static u64 every = option(SET_PRINT_EVERY);
    if (frame_number % every) return;
    say("frame %llu: %llu draws, %llu dispatches; skipped: shader %llu, target %llu, stages %llu, kind %llu, empty %llu, mode %llu, empty effects %llu", frame_number, drawn, dispatched, skipped[SKIP_SHADER], skipped[SKIP_TARGET], skipped[SKIP_STAGES],
        skipped[SKIP_KIND], skipped[SKIP_EMPTY], skipped[SKIP_MODE], skipped[SKIP_EFFECT]);
    StreamCounts ring = stream_counts();
    say("waits: %llu of %llu calls had to wait, %llu in full; %llu states and %llu programs kept, %llu waits for the recorder, %llu constants copied by the GPU, %llu small copies put into the commands", hazards.placed, hazards.asked, waits_full, states_kept, programs_kept, ring.waits, constants_copied, copies_put);
    say("recorder: %llu KB in all, woken %llu times, at most %llu KB behind", ring.bytes >> 10, ring.wakes, ring.behind >> 10);
    say("fast compute: %llu of %llu dispatches, %llu kept from it, %llu of them by buffers that share memory", dispatched_fast, dispatched, unaligned, sharing);
    say("far depth: %llu quads left out; fills: %llu left out", far_away, filled.left_out);
    waits_print();
    late.print();
    render_print();
}
