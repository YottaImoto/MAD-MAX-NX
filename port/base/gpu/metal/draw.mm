#include "draw.h"

#include <string>
#include <string.h>
#include <sys/stat.h>

#include "../pm4/lone.h"
#include "../pm4/shared.h"
#include "../shader/effect.h"
#include "../smooth/smooth.h"

Hazards hazards;
u64 drawn;
Late<Stage> late;

namespace {

using AmdGpu::PrimitiveType;

enum { SKIP_SHADER, SKIP_TARGET, SKIP_PIPELINE, SKIP_STAGES, SKIP_KIND, SKIP_EMPTY, SKIP_MODE, SKIP_EFFECT };

u64 skipped[16], dispatched, far_away, scene_since;
id<MTLBuffer> global_store, fault_store, zeros;
Marks global_marks;

void textures_prepare(Stage &stage, Bound &bound) {
    for (size_t k = 0; k < stage.shader->images.size(); ++k) {
        const gcn_image_binding &binding = stage.shader->images[k];
        u32 words[8];
        Place place = gcn_shader_fetch_image_sharp(stage.shader->shader, (u32)k, stage.flat.data(), words) ? image_of(words, binding.is_storage) : Place{};
        Image *image = place.image;
        for (u32 level = 0; level < binding.num_bindings; ++level) {
            u32 slot = binding.msl_texture + level;
            if (slot >= 128) continue;
            id<MTLTexture> texture = image ? image_view(place, words, binding, level) : nil;
            bound.textures[slot] = texture ? texture : image_null(binding);
        }
        if (!image) continue;
        (binding.is_storage ? bound.written : bound.sampled).push_back(image);
    }
}

template <typename Set>
void buffers_bind(const GpuState *state, Stage &stage, id<MTLCommandEncoder> where, bool compute, u32 groups, Set set) {
    Built *shader = stage.shader;
    gcn_push_data push = {};
    const AmdGpu::Regs &registers = registers_of(state);
    const AmdGpu::ViewportBounds &port = registers.viewports[0];
    push.xoffset = registers.viewport_control.xoffset_enable ? port.xoffset : 0;
    push.xscale = registers.viewport_control.xscale_enable ? port.xscale : 1;
    push.yoffset = registers.viewport_control.yoffset_enable ? port.yoffset : 0;
    push.yscale = registers.viewport_control.yscale_enable ? port.yscale : 1;
    push.point_size = 1;
    std::vector<u64> table(shader->info.msl_argument_buffer >= 0 ? shader->info.msl_argument_buffer_entries : 0, zeros.gpuAddress);
    MTLResourceUsage usage = MTLResourceUsageRead | MTLResourceUsageWrite;
    for (size_t k = 0; k < shader->buffers.size(); ++k) {
        const gcn_buffer_binding &binding = shader->buffers[k];
        Span span = {zeros, 0, 0};
        switch (binding.type) {
        case GCN_BUFFER_GUEST: {
            u32 words[4];
            gcn_buffer_desc about;
            if (!gcn_shader_fetch_buffer_sharp(shader->shader, (u32)k, stage.flat.data(), stage.code, words)) break;
            gcn_decode_buffer(words, &about);
            if (const std::vector<u8> *held = held_at(stage, about.base_address)) {
                span = upload(held->data(), about.size_bytes);
                if (binding.buffer_slot < GCN_MAX_BUFFERS) push.buf_sizes[binding.buffer_slot] = about.size_bytes;
                break;
            }
            Span found = about.size_bytes ? guest_span(about.base_address) : Span{};
            if (!found.buffer) break;
            span = found;
            u32 size = about.size_bytes < found.room ? about.size_bytes : (u32)found.room;
            if (binding.buffer_slot < GCN_MAX_BUFFERS) push.buf_sizes[binding.buffer_slot] = size;
            if (binding.is_written) guest_written(about.base_address, size), hazards.range(about.base_address, size, true);
            if (binding.is_read || !binding.is_written) hazards.range(about.base_address, size, false);
            break;
        }
        case GCN_BUFFER_FLATBUF: span = upload(stage.flat.data(), stage.flat.size() * 4); break;
        case GCN_BUFFER_GDS: span = {global_store, 0, GLOBAL_STORE}, hazards.image(global_marks, Use::Store); break;
        case GCN_BUFFER_BDA_PAGETABLE:
            span = guest_pages();
            use_guest_memory(where, compute);
            hazards.everything(compute);
            break;
        case GCN_BUFFER_FAULT_BUFFER: span = {fault_store, 0, 0}; break;
        case GCN_BUFFER_SHARED_MEMORY: {
            u8 *data;
            u32 size = shader->info.shared_memory_size * groups;
            span = upload_room(size, &data);
            break;
        }
        case GCN_BUFFER_CLIP_PLANES: span = upload(&registers.clip_user_data[0], 96); break;
        default: break;
        }
        for (u32 n = 0; n < binding.num_msl_buffers; ++n) set(span.buffer, span.offset, binding.msl_buffers[n]);
        if (binding.msl_arg_index != ~0u) {
            table[binding.msl_arg_index] = span.buffer.gpuAddress + span.offset;
            if (compute) [(id<MTLComputeCommandEncoder>)where useResource:span.buffer usage:usage];
            else [(id<MTLRenderCommandEncoder>)where useResource:span.buffer usage:usage stages:MTLRenderStageVertex | MTLRenderStageFragment];
        }
    }
    if (shader->info.msl_argument_buffer >= 0) {
        Span span = upload(table.data(), table.size() * 8);
        set(span.buffer, span.offset, (u32)shader->info.msl_argument_buffer);
    }
    if (shader->info.msl_push_constant_buffer >= 0) {
        u8 block[(sizeof push + 15) & ~15ull] = {};
        memcpy(block, &push, sizeof push);
        Span span = upload(block, sizeof block);
        set(span.buffer, span.offset, (u32)shader->info.msl_push_constant_buffer);
    }
}

id<MTLSamplerState> sampler_at(Stage &stage, size_t k, bool sharp) {
    u32 words[4] = {};
    gcn_shader_fetch_sampler_sharp(stage.shader->shader, (u32)k, stage.flat.data(), words);
    return sampler_of(words, stage.shader->samplers[k].is_depth, sharp);
}

void outputs_save(u64 hash, const Bound &bound) {
    static const char *chosen = option_text(SET_SHOT_FOLDER);
    static u32 number;
    if (!chosen) return;
    std::string folder = std::string(chosen) + "/computed";
    mkdir(folder.c_str(), 0755);
    for (Image *image : bound.written) {
        if (image->surface.volume || image->surface.width < 120) continue;
        char name[128];
        snprintf(name, sizeof name, "/%03u-%08llx-%ux%u-%llx.png", number, hash, image->surface.width, image->surface.height, image->address);
        image_save(image->texture, false, (folder + name).c_str());
    }
    ++number;
}

Span index_convert(PrimitiveType type, const Draw *draw, u32 *count) {
    const u8 *from = (const u8 *)draw->indices + (u64)draw->first * (draw->index_type ? 4 : 2);
    auto at = [&](u32 k) -> u32 { return !draw->indexed ? k : draw->index_type ? ((const u32 *)from)[k] : ((const u16 *)from)[k]; };
    u32 made = type == PrimitiveType::QuadList ? draw->count / 4 * 6 : draw->count < 3 ? 0 : (draw->count - 2) * 3;
    u32 *to;
    Span span = upload_room(made ? made * 4 : 4, (u8 **)&to);
    static const u8 quad[6] = {0, 1, 2, 0, 2, 3};
    if (draw->indexed) guest_wait((u64)from, (u64)draw->count * (draw->index_type ? 4 : 2));
    for (u32 k = 0; k < made; ++k) to[k] = type == PrimitiveType::QuadList ? at(k / 6 * 4 + quad[k % 6]) : at(k % 3 ? k / 3 + k % 3 : 0);
    *count = made;
    return span;
}

void stage_bind(const GpuState *state, Stage &stage, const Bound &bound, bool fragment, bool sharp) {
    id<MTLRenderCommandEncoder> to = encoder;
    buffers_bind(state, stage, to, false, 0, [&](id<MTLBuffer> buffer, u64 offset, u32 slot) {
        if (fragment) [to setFragmentBuffer:buffer offset:offset atIndex:slot];
        else [to setVertexBuffer:buffer offset:offset atIndex:slot];
    });
    for (u32 k = 0; k < stage.shader->info.msl_num_textures && k < 128; ++k) {
        if (!bound.textures[k]) continue;
        if (fragment) [to setFragmentTexture:bound.textures[k] atIndex:k];
        else [to setVertexTexture:bound.textures[k] atIndex:k];
    }
    for (size_t k = 0; k < stage.shader->samplers.size(); ++k) {
        u32 slot = stage.shader->samplers[k].msl_sampler;
        if (slot >= 16) continue;
        if (fragment) [to setFragmentSamplerState:sampler_at(stage, k, sharp) atIndex:slot];
        else [to setVertexSamplerState:sampler_at(stage, k, sharp) atIndex:slot];
    }
}

bool rectangles(const GpuState *state, const Pass &pass, Stage *stages, const Draw *draw) {
    const AmdGpu::Regs &registers = registers_of(state);
    Built *vertex = stages[0].shader, *fragment = stages[1].shader;
    id<MTLRenderPipelineState> capture = pipeline(registers, pass, vertex, nullptr, KIND_CAPTURE, MTLPrimitiveTopologyClassPoint);
    id<MTLRenderPipelineState> expand = pipeline(registers, pass, vertex, fragment, KIND_EXPAND, MTLPrimitiveTopologyClassTriangle);
    if (!capture || !expand || draw->indirect) return false;
    u8 *data;
    u32 parameters[4] = {draw->count, !draw->indexed, 0, 0};
    Span caught = upload_room((u64)vertex->rectangles.vertex_stride * draw->count * draw->instances, &data), numbers = upload(parameters, sizeof parameters);
    [encoder setRenderPipelineState:capture];
    [encoder setVertexBuffer:caught.buffer offset:caught.offset atIndex:vertex->rectangles.capture_buffer];
    [encoder setVertexBuffer:numbers.buffer offset:numbers.offset atIndex:vertex->rectangles.params_buffer];
    [encoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:registers.index_offset vertexCount:draw->count instanceCount:draw->instances];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers afterStages:MTLRenderStageVertex beforeStages:MTLRenderStageVertex];
    [encoder setRenderPipelineState:expand];
    [encoder setVertexBuffer:caught.buffer offset:caught.offset atIndex:0];
    [encoder setVertexBuffer:zeros offset:0 atIndex:1];
    [encoder setVertexBuffer:numbers.buffer offset:numbers.offset atIndex:2];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:draw->count / 3 * 6 instanceCount:draw->instances];
    return true;
}

void stage_trace(Stage &stage, const char *what, u32 count) {
    if (watched_frame != frame_number || !stage.shader) return;
    say("%s %u: shader %llu hash %#llx, workgroup %u %u %u", what, count, stage.shader->number, stage.shader->info.pgm_hash, stage.shader->info.workgroup_size[0], stage.shader->info.workgroup_size[1], stage.shader->info.workgroup_size[2]);
    for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
        u32 words[4];
        gcn_buffer_desc about;
        if (stage.shader->buffers[k].type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
        gcn_decode_buffer(words, &about);
        say("    buffer %zu %#llx+%#x stride %u read %d written %d", k, about.base_address, about.size_bytes, about.stride, stage.shader->buffers[k].is_read, stage.shader->buffers[k].is_written);
    }
    for (size_t k = 0; k < stage.shader->images.size(); ++k) {
        u32 words[8];
        gcn_image_desc about;
        if (!gcn_shader_fetch_image_sharp(stage.shader->shader, (u32)k, stage.flat.data(), words)) continue;
        gcn_decode_image(words, &about);
        say("    image %zu %#llx %ux%ux%u pitch %u levels %u-%u of %u format %u/%u type %u tile %u select %u%u%u%u storage %d", k, about.base_address, about.width, about.height, about.depth, about.pitch, about.base_level, about.last_level, about.num_levels, about.data_format, about.num_format, about.type, about.tiling_index, about.dst_sel[0], about.dst_sel[1], about.dst_sel[2], about.dst_sel[3], stage.shader->images[k].is_storage);
    }
}

void waits_print(void) {
    static u64 time, count, frame;
    double frames = (double)(frame_number - frame);
    say("data waits: %.2f a frame, %.2f ms a frame; at most %llu batches in flight", (double)(waited_count - count) / frames, (double)(waited_time - time) / 1e6 / frames, flying_most);
    flying_most = 0;
    time = waited_time, count = waited_count, frame = frame_number;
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

bool scene_painted(Stage &stage) {
    u64 hash = stage.shader->info.pgm_hash;
    bool smooths = option(SET_ANTIALIASING) == SMOOTH_SMAA && gpu_shader_smooths(hash);
    if (!smooths && !gpu_shader_stretches(hash)) return false;
    Image *from = image_first(stage, false), *to = image_first(stage, true);
    if (!from || !to || !(smooths ? smooth_images(from, to) : stretch_images(from, to))) return false;
    image_touch(to);
    return true;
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

bool dispatch_send(const GpuState *state, Stage &stage, Bound &bound, const u32 *groups, u64 arguments) {
    stage_trace(stage, "dispatch", groups ? groups[0] * groups[1] * groups[2] : 0);
    id<MTLComputeCommandEncoder> to = compute_encoder();
    [to setComputePipelineState:stage.shader->compute];
    const u32 *size = stage.shader->info.workgroup_size;
    u32 counts[3] = {};
    for (u32 k = 0; k < 3 && groups; ++k) counts[k] = groups[3] >> 5 & 1 ? (groups[k] + size[k] - 1) / size[k] : groups[k];
    buffers_bind(state, stage, to, true, counts[0] * counts[1] * counts[2], [&](id<MTLBuffer> buffer, u64 offset, u32 slot) { [to setBuffer:buffer offset:offset atIndex:slot]; });
    images_fill(fill_of(stage, groups));
    for (u32 k = 0; k < stage.shader->info.msl_num_textures && k < 128; ++k)
        if (bound.textures[k]) [to setTexture:bound.textures[k] atIndex:k];
    for (size_t k = 0; k < stage.shader->samplers.size(); ++k)
        if (stage.shader->samplers[k].msl_sampler < 16) [to setSamplerState:sampler_at(stage, k, true) atIndex:stage.shader->samplers[k].msl_sampler];
    for (Image *image : bound.sampled) hazards.image(image->marks, Use::Sample);
    for (Image *image : bound.written) hazards.image(image->marks, Use::Store);
    if (!groups) hazards.range(arguments, 12, false);
    static const bool always = option(SET_ALWAYS_WAIT);
    if (hazards.take(false) || always) [to memoryBarrierWithScope:MTLBarrierScopeBuffers | MTLBarrierScopeTextures];
    MTLSize local = MTLSizeMake(size[0], size[1], size[2]);
    if (groups) {
        [to dispatchThreadgroups:MTLSizeMake(counts[0], counts[1], counts[2]) threadsPerThreadgroup:local];
    } else {
        Span span = guest_span(arguments);
        if (!span.buffer) return false;
        [to dispatchThreadgroupsWithIndirectBuffer:span.buffer indirectBufferOffset:span.offset threadsPerThreadgroup:local];
    }
    ++dispatched;
    shader_running = 0;
    return true;
}

void late_launch(void) {
    static const GpuState nowhere = {};
    late.launch([](Stage &stage, const u32 *groups) {
        Bound nothing = {};
        dispatch_send(&nowhere, stage, nothing, groups, 0);
    });
}

void noise(const Stage &stage) {
    static const bool wanted = option(SET_LATE_NOISE);
    if (!wanted || !gpu_shader_skin(stage.shader->info.pgm_hash)) return;
    static std::vector<float> values;
    while (values.size() < 65536) values.push_back((float)(rand() % 20000) / 100.0f - 100.0f);
    for (size_t k = 0; k < stage.shader->buffers.size(); ++k) {
        u32 words[4];
        gcn_buffer_desc about;
        if (!stage.shader->buffers[k].is_written || !gcn_shader_fetch_buffer_sharp(stage.shader->shader, (u32)k, stage.flat.data(), stage.code, words)) continue;
        gcn_decode_buffer(words, &about);
        Span to = guest_span(about.base_address), from = upload(values.data(), MIN(about.size_bytes, 262144u));
        [blit_encoder() copyFromBuffer:from.buffer sourceOffset:from.offset toBuffer:to.buffer destinationOffset:to.offset size:MIN(about.size_bytes, 262144u)];
        guest_written(about.base_address, about.size_bytes);
    }
}

void start(void) {
    if (zeros) return;
    zeros = [device newBufferWithLength:65536 options:MTLResourceStorageModeShared];
    global_store = [device newBufferWithLength:GLOBAL_STORE options:MTLResourceStorageModeShared];
    fault_store = [device newBufferWithLength:GCN_GUEST_FAULT_DWORDS * 4 options:MTLResourceStorageModeShared];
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

void render_store_set(u32 place, u32 value) {
    @autoreleasepool {
        start();
        Span from = upload(&value, 4);
        [blit_encoder() copyFromBuffer:from.buffer sourceOffset:from.offset toBuffer:global_store destinationOffset:place size:4];
    }
}

void render_store_get(u64 to, u32 place) {
    @autoreleasepool {
        start();
        late_wrote(to, 4);
        Span at = guest_span(to);
        if (!at.buffer) return;
        [blit_encoder() copyFromBuffer:global_store sourceOffset:place toBuffer:at.buffer destinationOffset:at.offset size:4];
        guest_written(to, 4);
    }
}

void render_draw(const GpuState *state, const Draw *draw) {
    @autoreleasepool {
        start();
        const AmdGpu::Regs &registers = registers_of(state);
        Pass pass;
        if (registers.color_control.mode == AmdGpu::ColorControl::OperationMode::FmaskDecompress || registers.color_control.mode == AmdGpu::ColorControl::OperationMode::Resolve) return void(++skipped[SKIP_MODE]);
        if (!targets_find(state, pass)) return void(++skipped[SKIP_TARGET]);
        if (registers.color_control.mode == AmdGpu::ColorControl::OperationMode::EliminateFastClear) return clears_only(pass);
        if (registers.stage_enable.gs_en || registers.stage_enable.hs_en) return clears_only(pass), void(++skipped[SKIP_STAGES]);
        if (!draw->indirect && !draw->count) return clears_only(pass), void(++skipped[SKIP_EMPTY]);
        Stage stages[2] = {};
        bool pixels = registers.ps_program.Address<u64>() != 0;
        if (!shader_prepare(state, GCN_HW_VS, &stages[0]) || (pixels && !shader_prepare(state, GCN_HW_PS, &stages[1]))) return clears_only(pass), void(++skipped[SKIP_SHADER]);
        Bound bounds[2] = {};
        for (u32 k = 0; k < 2; ++k)
            if (stages[k].shader) textures_prepare(stages[k], bounds[k]);
        bool idle = !stages[1].shader || (stages[1].shader->buffers.empty() && stages[1].shader->images.empty());
        if (pass.only_depth() && idle && far_draw(registers, stages[0])) return clears_only(pass), void(++far_away);
        PrimitiveType type = registers.primitive_type;
        bool rectangle = type == PrimitiveType::RectList, converted = type == PrimitiveType::QuadList || type == PrimitiveType::TriangleFan || type == PrimitiveType::Polygon;
        MTLPrimitiveType shape = primitive(type);
        id<MTLRenderPipelineState> plain = rectangle ? nil : pipeline(registers, pass, stages[0].shader, stages[1].shader, KIND_PLAIN, shape == MTLPrimitiveTypePoint ? MTLPrimitiveTopologyClassPoint : MTLPrimitiveTopologyClassUnspecified);
        if (!rectangle && !plain) return clears_only(pass), void(++skipped[SKIP_PIPELINE]);
        u32 count = draw->count;
        Span indices = {};
        if (converted && !draw->indirect) indices = index_convert(type, draw, &count);
        else if (draw->indexed) indices = guest_span(draw->indices + (draw->indirect ? 0 : (u64)draw->first * (draw->index_type ? 4 : 2)));
        if (draw->indexed && !indices.buffer) return clears_only(pass), void(++skipped[SKIP_EMPTY]);
        Span arguments = {};
        u32 draws = draw->draws;
        if (draw->indirect) {
            if (draw->counter) {
                guest_wait(draw->counter, 4);
                draws = MIN(draws, *(const u32 *)draw->counter);
            }
            arguments = guest_span(draw->arguments);
            if (!arguments.buffer || !draws || converted || rectangle) return clears_only(pass), void(++skipped[SKIP_KIND]);
        }
        for (const Bound &bound : bounds) layers_settle(bound);
        for (const Stage &stage : stages) late.uses(stage, false);
        if (draw->indexed) late.read(draw->indices, (u64)(draw->indirect ? draw->index_room : draw->first + draw->count) * (draw->index_type ? 4 : 2));
        if (draw->indirect) late.read(draw->arguments, (u64)draws * (draw->stride ? draw->stride : 20));
        if (late.wanted()) late.cut += pass_continues(pass, bounds), late_launch();
        if (!pass_continues(pass, bounds)) pass_begin(pass);
        pass_samples(pass, bounds);
        state_set(registers, pass);
        for (u32 k = 0; k < 2; ++k)
            if (stages[k].shader) stage_bind(state, stages[k], bounds[k], k, !ways.shadows || !pass.shadow());
        if (rectangle) {
            if (!rectangles(state, pass, stages, draw)) return void(++skipped[SKIP_KIND]);
        } else {
            [encoder setRenderPipelineState:plain];
            MTLIndexType width = converted || draw->index_type ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16;
            if (draw->indirect) {
                u32 stride = draw->stride ? draw->stride : draw->indexed ? 20 : 16;
                for (u32 k = 0; k < draws; ++k) {
                    if (draw->indexed) [encoder drawIndexedPrimitives:shape indexType:width indexBuffer:indices.buffer indexBufferOffset:indices.offset indirectBuffer:arguments.buffer indirectBufferOffset:arguments.offset + (u64)k * stride];
                    else [encoder drawPrimitives:shape indirectBuffer:arguments.buffer indirectBufferOffset:arguments.offset + (u64)k * stride];
                }
            } else if (indices.buffer) {
                [encoder drawIndexedPrimitives:shape indexCount:count indexType:width indexBuffer:indices.buffer indexBufferOffset:indices.offset instanceCount:draw->instances baseVertex:(NSInteger)(int32_t)registers.index_offset baseInstance:0];
            } else {
                [encoder drawPrimitives:shape vertexStart:registers.index_offset vertexCount:count instanceCount:draw->instances];
            }
        }
        for (const Bound &bound : bounds)
            for (Image *image : bound.sampled) hazards.image(image->marks, Use::Sample);
        for (const Target &color : pass.colors)
            if (color.image) hazards.image(color.image->marks, Use::Draw);
        if (pass.depth.image) hazards.image(pass.depth.image->marks, pass.depth_write ? Use::Draw : Use::Sample);
        hazards.take(false);
        ++drawn;
        stage_trace(stages[0], "vertex", count);
        stage_trace(stages[1], "pixel", count);
        for (const Target &color : pass.colors)
            if (color.image) image_touch(color.image), image_answer(color.image);
        if (pass.depth.image && (pass.depth_write || pass.depth.clear || registers.depth_control.stencil_enable)) image_touch(pass.depth.image);
        for (const Bound &bound : bounds)
            for (Image *image : bound.written) image_touch(image);
    }
}

void render_dispatch(const GpuState *state, const u32 *groups, u64 arguments) {
    @autoreleasepool {
        start();
        if (groups && (!groups[0] || !groups[1] || !groups[2])) return;
        Stage stage = {};
        if (!shader_prepare(state, GCN_HW_CS, &stage)) return void(++skipped[SKIP_SHADER]);
        lone_check(stage.shader->info.pgm_hash, groups, stage.shader->info.workgroup_size);
        if (effect_skip(stage.shader->info.pgm_hash, stage.flat.data(), [&](bool written) { return image_first(stage, written); })) return void(++skipped[SKIP_EFFECT]);
        if (scene_painted(stage)) return;
        if (shared_unsized(stage, groups)) return void(++skipped[SKIP_KIND]);
        shader_running = stage.shader->number;
        u32 copies = gpu_shader_copies(stage.shader->info.pgm_hash, stage.user);
        Copy copy = {};
        if (copies && buffer_copy(stage, copies, copy)) return;
        Bound bound = {};
        textures_prepare(stage, bound);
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
        if (late.put_off(stage, groups)) return noise(stage);
        if (late.wanted()) late_launch();
        tables = tables && fill.whole;
        if (tables && ways.fills && filled.holds(fill.at, fill.size, fill.value)) return images_written(fill.at, fill.size), images_fill(fill);
        if (copy.size) guest_copying(copy.to, copy.from, copy.size);
        if (!dispatch_send(state, stage, bound, groups, arguments)) return void(++skipped[SKIP_KIND]);
        if (tables) filled.add(fill.at, fill.size, fill.value);
        for (Image *image : bound.written) image_touch(image);
        if (watched_frame == frame_number) outputs_save(stage.shader->info.pgm_hash, bound);
    }
}

void render_present(const Screen *screen) {
    @autoreleasepool {
        static u64 every = option(SET_SHOT_EVERY);
        static u64 second = option(SET_WATCH_SECOND), began = host_now();
        ++frame_number;
        ways_read();
        late.frame();
        if (frame_number % 600 == 0) late.print();
        static u64 dispatches_before;
        static bool scene = option(SET_WATCH_SCENE);
        if (second && !watched_frame && host_now() - began > second * 1000000000ull) watched_frame = frame_number;
        if (scene && !watched_frame && dispatched - dispatches_before > 300 && frame_number > scene_since + 40) watched_frame = frame_number;
        if (dispatched - dispatches_before <= 300) scene_since = frame_number;
        dispatches_before = dispatched;
        Image *image = image_screen(screen);
        render_submit();
        if (watched_frame != frame_number - 1 && (!every || frame_number % every)) return;
        if (!image) return say("frame %llu: no picture at %#llx", frame_number, screen->address);
        static const char *chosen = option_text(SET_SHOT_FOLDER);
        std::string folder = chosen ? chosen : std::string(host_user_folder()) + "/shots";
        mkdir(folder.c_str(), 0755);
        char name[64];
        snprintf(name, sizeof name, "/%06llu.png", frame_number);
        image_save(stretched(image), !(screen->format & 0x2200), (folder + name).c_str(), true);
        say("frame %llu saved: %llu draws, %llu dispatches; skipped: shader %llu, target %llu, pipeline %llu, stages %llu, kind %llu, empty %llu, mode %llu, empty effects %llu", frame_number, drawn, dispatched, skipped[0], skipped[1],
            skipped[2], skipped[3], skipped[4], skipped[5], skipped[6], skipped[7]);
        say("waits: %llu of %llu calls had to wait", hazards.placed, hazards.asked);
        say("far depth: %llu quads left out; fills: %llu left out", far_away, filled.left_out);
        waits_print();
        reads_print();
        images_print();
        render_print();
    }
}
