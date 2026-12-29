#include "metal.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unordered_map>

#include "../shader/catalog.h"
#include "../shader/edit.h"

namespace {

struct Program {
    std::vector<Built *> variants;
    std::vector<const gcn_shader *> list;
    std::unordered_map<u64, u32> chosen;
    bool failed, simple;
    CatalogName name;
    u32 size;
};

gcn_profile profile;
gcn_msl_options options;
std::unordered_map<u64, Program> programs;
CatalogPlaces looks;
u64 shader_count, failures, chosen_fast, chosen_slow, chosen_wrong;

Program &program_of(u64 code, u32 stage) {
    auto found = programs.find(looks.look(code, stage, guest_read));
    if (found == programs.end()) {
        CatalogName name = looks.learn(code, stage, guest_read);
        if (!name.whole) stop("the code of shader %016llx is not readable to its end", name.name);
        found = programs.try_emplace(looks.look(code, stage, guest_read)).first;
        found->second.name = name;
        u64 known;
        gcn_find_binary_info(guest_read, nullptr, code, &found->second.size, &known);
    }
    return found->second;
}

struct Source {
    u64 hash, code, end;
    bool other;
};

bool source_read(void *context, u64 at, void *out, u64 size) {
    Source *source = (Source *)context;
    if (!guest_read(nullptr, at, out, size)) return false;
    source->other |= !shader_edit(source->hash, source->code, at, out, size);
    if (at >= source->code && at < source->end) scene_fit((u32 *)out, std::min(size, source->end - at) / 4, gpu_scene);
    return true;
}

Built *build(const GpuState *state, gcn_hw_stage stage, const Stage &use, const gcn_runtime_info &runtime, Program &program) {
    std::vector<const gcn_shader *> pool;
    for (Built *shader : program.variants) pool.push_back(shader->shader);
    gcn_compile_desc about = {};
    about.hw_stage = stage;
    about.sw_stage = runtime.sw_stage;
    about.code_addr = use.code;
    memcpy(about.user_data, use.user, sizeof about.user_data);
    about.runtime = &runtime;
    about.profile = &profile;
    Source source = {program.name.name, use.code, use.code + program.size, false};
    about.read_guest = source_read;
    about.read_ctx = &source;
    about.flags = GCN_COMPILE_EMIT_MSL;
    about.msl = &options;
    about.pool = pool.data();
    about.pool_count = (u32)pool.size();
    char problem[512] = "";
    gcn_shader *made = nullptr;
    gcn_status status = gcn_compile(&about, &made, problem, sizeof problem);
    if (source.other) say("shader %#llx is not edited: its words are not the expected ones", source.hash);
    if (status != GCN_OK) {
        if (failures++ < 20) say("shader at %#llx, stage %u is not translated: %s", use.code, stage, problem);
        if (made) gcn_shader_destroy(made);
        return nullptr;
    }
    Built *shader = new Built();
    shader->shader = made;
    shader->number = ++shader_count;
    gcn_shader_get_info(made, &shader->info);
    shader->buffers.resize(shader->info.num_buffers);
    shader->images.resize(shader->info.num_images);
    shader->samplers.resize(shader->info.num_samplers);
    for (u32 k = 0; k < shader->info.num_buffers; ++k) gcn_shader_get_buffer(made, k, &shader->buffers[k]);
    for (u32 k = 0; k < shader->info.num_images; ++k) gcn_shader_get_image(made, k, &shader->images[k]);
    for (u32 k = 0; k < shader->info.num_samplers; ++k) gcn_shader_get_sampler(made, k, &shader->samplers[k]);
    bool rectangle = registers_of(state).primitive_type == AmdGpu::PrimitiveType::RectList;
    char name[64];
    snprintf(name, sizeof name, "shader %llu at %#llx stage %u", shader->number, use.code, stage);
    if (option(SET_DUMP_SHADERS)) {
        say("%s: hash %#llx, %u bytes", name, shader->info.pgm_hash, shader->info.code_size);
        std::string path = std::string(host_user_folder()) + "/shaders";
        mkdir(path.c_str(), 0755);
        path += "/" + std::to_string(shader->number) + ".metal";
        if (FILE *file = fopen(path.c_str(), "w")) fputs(gcn_shader_msl(made), file), fclose(file);
    }
    shader->function = function_of(gcn_shader_msl(made), stage == GCN_HW_CS ? MTLFunctionTypeKernel : stage == GCN_HW_PS ? MTLFunctionTypeFragment : MTLFunctionTypeVertex, name);
    if (!shader->function) return delete shader, nullptr;
    if (stage == GCN_HW_CS) {
        shader->compute = compute_pipeline(shader->function, name);
        u32 threads = shader->info.workgroup_size[0] * shader->info.workgroup_size[1] * shader->info.workgroup_size[2];
        if (shader->compute && shader->compute.maxTotalThreadsPerThreadgroup < threads) say("%s wants %u threads in a group, Metal gives %lu, hash %#llx, shared %u", name, threads, (unsigned long)shader->compute.maxTotalThreadsPerThreadgroup, shader->info.pgm_hash, shader->info.shared_memory_size);
        if (!shader->compute) return delete shader, nullptr;
    }
    if (stage == GCN_HW_VS && rectangle && gcn_shader_rectlist_msl(made, &options, &shader->rectangles, problem, sizeof problem) == GCN_OK) {
        shader->capture = function_of(shader->rectangles.capture_msl, MTLFunctionTypeVertex, name);
        shader->expand = function_of(shader->rectangles.expand_msl, MTLFunctionTypeVertex, name);
    }
    gcn_shader_release_code(made, 1);
    return shader;
}

void setup(void) {
    if (profile.supported_spirv) return;
    gcn_profile_default_metal(&profile);
    profile.emulate_absent_lanes = true;
    profile.lower_lane_pointers = true;
    profile.open_table_entries = 16;
    gcn_msl_options_default(&options);
    options.msl_version_major = 3;
    options.msl_version_minor = 1;
}

}

id<MTLComputePipelineState> compute_pipeline(id<MTLFunction> function, const char *what) {
    NSError *error = nil;
    MTLComputePipelineDescriptor *about = [MTLComputePipelineDescriptor new];
    about.computeFunction = function;
    id<MTLComputePipelineState> made = [device newComputePipelineStateWithDescriptor:about options:MTLPipelineOptionNone reflection:nil error:&error];
    if (made) library_save(about);
    if (!made && failures++ < 20) say("Metal refused the pipeline of %s: %.300s", what, error.localizedDescription.UTF8String);
    return made;
}

const AmdGpu::Regs &registers_of(const GpuState *state) { return *reinterpret_cast<const AmdGpu::Regs *>(state->registers); }

extern "C" void render_archive_read(const char *path, u64 at) {}

extern "C" void render_scene(void) {
    render_drain();
    programs.clear();
}

static void flatten(const Built *shader, Stage *out) {
    out->flat.resize(shader->info.flatbuf_size_dw > 16 ? shader->info.flatbuf_size_dw : 16);
    guest_reads_begin();
    gcn_shader_build_flatbuf(shader->shader, out->user, guest_read_ready, nullptr, out->flat.data(), out->flat.size());
}

bool shader_prepare(const GpuState *state, gcn_hw_stage stage, Stage *out) {
    setup();
    out->shader = nullptr;
    if (!gcn_stage_from_regs(state->registers, REGISTERS, stage, &out->code, out->user) || !guest_present(out->code, 256)) return false;
    Program &program = program_of(out->code, stage);
    static const u64 skipped = option(SET_SKIP_SHADER);
    if (skipped && program.name.name == skipped) return false;
    static const bool exports = option(SET_EXPORT_SHADERS);
    if (exports) shader_export(state, stage, program.name, out->code, out->user);
    if (program.failed) return false;
    gcn_sw_stage logical = stage == GCN_HW_CS ? GCN_SW_COMPUTE : stage == GCN_HW_PS ? GCN_SW_FRAGMENT : GCN_SW_VERTEX;
    gcn_runtime_info runtime;
    gcn_runtime_info_from_regs(state->registers, REGISTERS, stage, logical, &profile, &runtime);
    if (!program.variants.empty()) {
        static const bool check = option(SET_CHECK_CHOICE);
        const std::vector<const gcn_shader *> &list = program.list;
        flatten(program.variants[0], out);
        u64 key = program.simple ? catalog_key(list[0], &program.variants[0]->info, out->flat.data(), out->user, out->code, &runtime, guest_read) : 0;
        auto known = program.simple ? program.chosen.find(key) : program.chosen.end();
        int found = known == program.chosen.end() ? -1 : (int)known->second;
        if (found < 0 || check) {
            int full = gcn_shader_find_compatible_flat(list.data(), (u32)list.size(), out->user, out->flat.data(), out->flat.size(), &runtime, guest_read, nullptr);
            chosen_wrong += found >= 0 && full != found;
            chosen_slow += found < 0;
            found = full;
            if (program.simple && found >= 0) program.chosen[key] = (u32)found;
        } else {
            ++chosen_fast;
        }
        if (found >= 0) {
            out->shader = program.variants[(size_t)found];
            if (found && !gcn_shader_same_srt(list[0], list[(size_t)found])) flatten(out->shader, out);
            return true;
        }
    }
    out->shader = build(state, stage, *out, runtime, program);
    if (!out->shader) {
        program.failed = program.variants.empty();
        return false;
    }
    program.variants.push_back(out->shader);
    program.list.push_back(out->shader->shader);
    program.chosen.clear();
    program.simple = catalog_simple(program.list.data(), program.list.size());
    flatten(out->shader, out);
    return true;
}

void render_print(void) { say("shader choice: %llu fast, %llu slow, %llu wrong", chosen_fast, chosen_slow, chosen_wrong), say("shaders: %llu made for %zu programs, %llu problems", shader_count, programs.size(), failures), library_print(); }
