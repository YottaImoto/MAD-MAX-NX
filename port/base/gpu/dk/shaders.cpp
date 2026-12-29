#include "stopped.h"

#include <algorithm>
#include <set>
#include <stdio.h>
#include <string.h>
#include <unordered_map>
#include <unordered_set>

#include "../shader/catalog.h"
#include "../shader/profile.h"
#include "library.h"

namespace {

constexpr u32 KEPT = 2048, CODE_BLOCK = 4 << 20, SIMILAR = 16, DROPS = 8, CODE_END = DK_SHADER_CODE_UNUSABLE_SIZE;
constexpr u64 IDLE_LOOK = 60;

struct Program {
    Built *first, *latest;
    u64 latest_key, used;
    const PackProgram *known;
    bool simple, rated, filled, latest_own_list;
    std::vector<Built *> variants;
    std::vector<const gcn_shader *> list;
    std::vector<u8> own_lists;
    std::unordered_map<u64, u32> chosen;
    u32 drawn_similar, left_out;
    CatalogName name;
    Program *similar;
};

struct alignas(64) Kept {
    u64 code, frame, look, footer;
    u32 stage;
    Program *program;
};

struct DkshHead {
    u32 mark, head_size, control_size, code_size, programs_at, programs;
};

gcn_profile profile;
std::unordered_map<u64, Program> programs;
std::unordered_map<u64, Program *> by_place;
std::vector<Program *> leaving;
CatalogPlaces looks;
Kept kept[KEPT];
std::unordered_map<u64, DkShader> placed;
std::vector<Placed> places;
std::set<std::pair<u64, u32>> broken;
struct Room {
    std::vector<DkMemBlock> blocks;
    std::unordered_set<u64> names;
    u32 used = CODE_BLOCK, held = 0;
};

Room common_room, scene_room;
u32 code_total;
u64 built_count, dropped_count, missing, chosen_fast, chosen_slow, similar_programs, similar_draws, made_programs, made_time, made_frame, frame_time, longest_time;

void room_grow(Room &room, u32 size) {
    if (room.used + size + CODE_END <= CODE_BLOCK) return;
    if (size + CODE_END > CODE_BLOCK) stop("a shader of %u KB does not fit a block of code", size >> 10);
    DkMemBlockMaker about;
    dkMemBlockMakerDefaults(&about, device, CODE_BLOCK);
    about.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
    DkMemBlock block = dkMemBlockCreate(&about);
    if (!block) stop("no memory for shader code");
    memory_add(block, CODE_BLOCK, MEMORY_CODE);
    room.blocks.push_back(block);
    room.used = 0;
}

void room_empty(Room &room) {
    std::erase_if(places, [&](const Placed &one) { return room.names.contains(one.in_pack); });
    for (u64 name : room.names) placed.erase(name);
    for (DkMemBlock block : room.blocks) dkMemBlockDestroy(block);
    code_total -= room.held;
    room = Room();
}

const DkShader *code_place(Room &room, const u8 *data, u64 name, u32 size) {
    if (!size) return nullptr;
    auto [at, fresh] = placed.try_emplace(name);
    DkShader *shader = &at->second;
    if (fresh) {
        DkshHead head;
        memcpy(&head, data, sizeof head);
        room_grow(room, head.code_size);
        DkMemBlock block = room.blocks.back();
        memcpy((u8 *)dkMemBlockGetCpuAddr(block) + room.used, data + head.control_size, head.code_size);
        DkShaderMaker about;
        dkShaderMakerDefaults(&about, block, room.used);
        about.control = data;
        about.programId = 0;
        dkShaderInitialize(shader, &about);
        places.push_back({name, dkMemBlockGetGpuAddr(block) + room.used, head.code_size});
        room.names.insert(name);
        u32 taken = (head.code_size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
        room.used += taken;
        room.held += taken;
        code_total += taken;
        barrier_wanted();
    }
    return dkShaderIsValid(shader) ? shader : nullptr;
}

}

const DkShader *code_own(const u8 *data, u32 size) {
    const DkShader *shader = code_place(common_room, data, ~(u64)data, size);
    if (!shader) stop("deko3d refuses a shader of the port itself");
    return shader;
}

namespace {

Built *build(const PackEntry *entry, const PackProgram *from, const u8 *data, u64 code) {
    Built *shader = new Built();
    char problem[256] = "";
    if (gcn_shader_deserialize(data + entry->blob_at, entry->blob_size, code, &shader->shader, problem, sizeof problem) != GCN_OK) stop("shader %016llx is not readable: %s", entry->hash, problem);
    gcn_shader_get_info(shader->shader, &shader->info);
    shader->buffers.resize(shader->info.num_buffers);
    shader->images.resize(shader->info.num_images);
    shader->samplers.resize(shader->info.num_samplers);
    for (u32 k = 0; k < shader->info.num_buffers; ++k) gcn_shader_get_buffer(shader->shader, k, &shader->buffers[k]);
    for (u32 k = 0; k < shader->info.num_images; ++k) gcn_shader_get_image(shader->shader, k, &shader->images[k]);
    for (u32 k = 0; k < shader->info.num_samplers; ++k) gcn_shader_get_sampler(shader->shader, k, &shader->samplers[k]);
    shader->pack = new PackEntry(*entry);
    Room &room = from->scene ? scene_room : common_room;
    shader->code = code_place(room, data + entry->code_at, PACK_PLACE(from->at, entry->code_at), entry->code_size);
    shader->quick = option(entry->stage == GCN_HW_CS ? SET_FAST_COMPUTE : SET_FAST_PIXELS) ? code_place(room, data + entry->fast_at, PACK_PLACE(from->at, entry->fast_at), entry->fast_size) : nullptr;
    if (!shader->code && broken.insert({entry->hash, entry->variant}).second) say("BROKEN shader %016llx variant %u has no code, its calls are left out", entry->hash, entry->variant);
    gcn_shader_release_code(shader->shader, 1);
    shader->steps = gcn_shader_walk(shader->shader, &shader->steps_count);
    shader->flat_words = std::max<u32>(shader->info.flatbuf_size_dw, 16);
    ++built_count;
    return shader;
}

void spent(u64 time) {
    if (made_frame != frame_number) frame_time = 0;
    made_frame = frame_number;
    frame_time += time;
    longest_time = std::max(longest_time, frame_time);
    made_time += time;
    ++made_programs;
    beside(BESIDE_SHADERS, 1);
    beside(BESIDE_SHADER_TIME, time);
}

void fill(Program &program, const PackProgram *known, u64 code) {
    u64 began = host_now();
    std::vector<u8> data = library_take(known);
    const PackEntry *entries = (const PackEntry *)data.data();
    for (u32 k = 0; k < known->variants; ++k) {
        program.variants.push_back(build(&entries[k], known, data.data(), code));
        program.list.push_back(program.variants.back()->shader);
        program.rated |= entries[k].rated;
    }
    program.first = program.variants[0];
    program.own_lists.clear();
    for (const gcn_shader *shader : program.list) program.own_lists.push_back(shader != program.list[0] && !gcn_shader_same_srt(program.list[0], shader));
    program.simple = catalog_simple(program.list.data(), program.list.size());
    program.filled = true;
    spent(host_now() - began);
}

void drop(Program &program);

void drop_similar(Program &program) {
    if (program.similar) drop(*program.similar);
    delete program.similar;
    program.similar = nullptr;
}

void drop(Program &program) {
    for (Built *shader : program.variants) {
        gcn_shader_destroy(shader->shader);
        delete shader->pack;
        delete shader;
    }
    dropped_count += program.variants.size();
    program.variants = {};
    program.list = {};
    program.own_lists = {};
    program.chosen = {};
    program.first = program.latest = nullptr;
    program.filled = false;
    drop_similar(program);
}

u64 loaded(void) { return built_count - dropped_count; }

bool idle(const Program &program) {
    static const u64 frames = option(SET_SHADERS_IDLE);
    return program.filled && program.used + frames < frame_number;
}

Program *program_ready(Program *program, u64 code) {
    program->used = frame_number;
    if (!program->filled && program->known) fill(*program, program->known, code);
    return program;
}

Program *program_of(u64 code, u32 stage) {
    Kept &last = kept[(code >> 8 ^ stage) % KEPT];
    if (last.code == code && last.stage == stage && last.frame == frame_number) return last.program;
    if (!guest_present(code, 256)) return nullptr;
    if (last.code == code && last.stage == stage && last.look == CatalogPlaces::signed_look(CatalogPlaces::start(code, stage), last.footer, guest_read)) {
        last.frame = frame_number;
        return program_ready(last.program, code);
    }
    auto found = by_place.find(looks.look(code, stage, guest_read));
    if (found == by_place.end()) {
        CatalogName name = looks.learn(code, stage, guest_read);
        if (!name.whole) stop("the code of shader %016llx is not readable to its end", name.name);
        auto [kept_at, fresh] = programs.try_emplace(catalog_mix(name.whole, stage));
        if (fresh) kept_at->second.name = name, kept_at->second.known = library_find(name.whole, stage);
        found = by_place.insert_or_assign(looks.look(code, stage, guest_read), &kept_at->second).first;
    }
    last = {code, frame_number, found->first, looks.footer_of(code, stage), stage, found->second};
    return program_ready(found->second, code);
}

Program &similar_of(Program &program, u64 code, u32 stage) {
    if (program.similar) return *program.similar;
    program.similar = new Program();
    for (const PackProgram *other : library_similar(program.name.name, stage))
        if (other->whole != program.name.whole && program.similar->variants.size() < SIMILAR) fill(*program.similar, other, code);
    return *program.similar;
}

void flatten(const Built *shader, Stage *out) {
    out->flat.resize(shader->flat_words);
    guest_reads_begin();
    if (!shader->steps_count) {
        gcn_shader_build_flatbuf(shader->shader, out->user, guest_read_ready, nullptr, out->flat.data(), out->flat.size());
        return;
    }
    std::fill(out->flat.begin() + std::size(out->user), out->flat.end(), 0);
    std::copy(std::begin(out->user), std::end(out->user), out->flat.begin());
    guest_walk(shader->steps, shader->steps_count, out->user, out->flat.data());
}

}

const AmdGpu::Regs &registers_of(const GpuState *state) { return *reinterpret_cast<const AmdGpu::Regs *>(state->registers); }

extern "C" void render_scene(void) {
    images_scene();
    render_drain();
    std::vector<Program *> sized;
    for (auto &[key, program] : programs) {
        drop_similar(program);
        if (program.known && program.known->scene) sized.push_back(&program);
    }
    for (Program *program : sized) drop(*program);
    std::fill(kept, kept + KEPT, Kept());
    room_empty(scene_room);
    library_scene();
    for (Program *program : sized) program->known = library_find(program->name.whole, program->known->stage);
}

void shaders_start(void) {
    profile = profile_switch();
    library_start();
}

static int variant_find(Program &program, u64 key, const gcn_runtime_info &runtime, Stage *out) {
    if (auto known = program.simple ? program.chosen.find(key) : program.chosen.end(); known != program.chosen.end()) return ++chosen_fast, (int)known->second;
    int found = gcn_shader_find_compatible_flat(program.list.data(), (u32)program.list.size(), out->user, out->flat.data(), out->flat.size(), &runtime, guest_read, nullptr);
    if (program.simple && found >= 0) program.chosen[key] = (u32)found;
    ++chosen_slow;
    return found;
}
static bool choose(Program &program, gcn_runtime_info &runtime, Stage *out) {
    if (!program.first) return false;
    if (!program.rated) runtime.vs_sw.step_rate_0 = runtime.vs_sw.step_rate_1 = 1;
    flatten(program.first, out);
    u64 key = program.simple ? catalog_key(program.first->shader, &program.first->info, out->flat.data(), out->user, out->code, &runtime, guest_read) : 0;
    if (program.simple && program.latest && program.latest_key == key) {
        ++chosen_fast;
    } else {
        int found = variant_find(program, key, runtime, out);
        if (found < 0) return false;
        program.latest = program.variants[(size_t)found], program.latest_key = key, program.latest_own_list = program.own_lists[(size_t)found];
    }
    out->shader = program.latest;
    if (program.latest_own_list) flatten(out->shader, out);
    return true;
}

static bool choose_similar(Program &program, gcn_runtime_info &runtime, u32 stage, Stage *out) {
    if (stage != GCN_HW_PS || !choose(similar_of(program, out->code, stage), runtime, out) || !out->shader->code) return false;
    if (!program.drawn_similar++ && similar_programs++ < 200) say("shader %016llx (%016llx) is not known, drawn with the similar %016llx variant %u", program.name.name, program.name.whole, out->shader->pack->whole, out->shader->pack->variant);
    ++similar_draws;
    return true;
}

static void shader_ahead(const Built *shader) {
    __builtin_prefetch(shader->pack);
    __builtin_prefetch(shader->images.data());
    __builtin_prefetch(shader->buffers.data());
}

bool shader_prepare(const GpuState *state, gcn_hw_stage stage, Stage *out) {
    out->shader = nullptr;
    if (!gcn_stage_from_regs(state->registers, REGISTERS, stage, &out->code, out->user)) return false;
    Program *program = program_of(out->code, stage);
    if (!program) return false;
    gcn_runtime_info runtime;
    gcn_runtime_info_from_regs(state->registers, REGISTERS, stage, catalog_stage(stage), &profile, &runtime);
    const auto rates = runtime.vs_sw;
    if (choose(*program, runtime, out)) {
        if (ways.ahead) shader_ahead(out->shader);
        return out->shader->code;
    }
    runtime.vs_sw = rates;
    shader_export(state, stage, program->name, out->code, out->user);
    if (choose_similar(*program, runtime, stage, out)) return true;
    out->shader = nullptr;
    if (!program->left_out++ && missing++ < 200) say("missing shader %016llx (%016llx) stage %u, %zu variants known", program->name.name, program->name.whole, stage, program->variants.size());
    return false;
}

const std::vector<Placed> &shaders_placed(void) { return places; }

void shaders_frame(void) {
    static const u64 most = option(SET_SHADERS_KEPT);
    if (!most) return;
    if (frame_number % IDLE_LOOK == 0) {
        leaving.clear();
        if (loaded() > most)
            for (auto &[key, program] : programs)
                if (idle(program)) leaving.push_back(&program);
        std::sort(leaving.begin(), leaving.end(), [](const Program *a, const Program *b) { return a->used > b->used; });
    }
    for (u32 k = 0; k < DROPS && !leaving.empty() && loaded() > most; ++k) {
        if (idle(*leaving.back())) drop(*leaving.back());
        leaving.pop_back();
    }
}

void shaders_print(void) {
    say("shaders: %llu loaded, %llu made and %llu dropped, %zu programs at %zu places, %u KB of code in %u blocks, %llu programs missing; choice %llu fast, %llu slow", loaded(), built_count, dropped_count, programs.size(), by_place.size(), code_total >> 10, (u32)(common_room.blocks.size() + scene_room.blocks.size()), missing, chosen_fast, chosen_slow);
    if (!broken.empty()) say("BROKEN shaders: %zu without code, their calls are left out, the first is %016llx", broken.size(), broken.begin()->first);
    say("shaders: %llu programs drawn with a similar one, %llu draws", similar_programs, similar_draws);
    say("shaders: %llu programs made inside frames in %llu ms, %.1f ms in the longest frame since the last line", made_programs, made_time / 1000000, (double)longest_time / 1e6);
    longest_time = 0;
    library_print();
}
