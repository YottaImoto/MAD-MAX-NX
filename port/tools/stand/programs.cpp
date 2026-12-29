#include "programs.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdio.h>
#include <string.h>
#include <unordered_map>
#include <vector>

#include <lsfg/common/cache_store.hpp>

#include "../../base/gpu/pm4/render.h"
#include "../../base/gpu/shader/pack.h"
#include "../../base/gpu/smooth/generated/switch.h"
#include "../../base/gpu/stretch/generated/switch.h"
#include "../../base/third_party/lz4/lz4.h"

extern "C" {
const char *switch_shader_file(void);
const char *switch_library_file(void);
const char *switch_frames_folder(void);
}
uint8_t *cpu_of(uint64_t at, uint64_t size);
void trouble(const char *kind, const char *format, ...);

namespace {

constexpr u32 CODE_ALIGN = 256, OPENING = 32, FRAMES_FROM = 0x100;
constexpr const char *FRAMES[] = {"/Performance", "/Quality"};

struct Head {
    u32 mark, head_size, control_size, code_size, programs_at, programs;
};

struct Code {
    Found found;
    u64 sum;
    u32 inside, size;
};

std::unordered_map<u64, std::vector<Code>> codes;
std::unordered_map<u64, Found> met;

u64 sum_of(const u8 *data, size_t size) {
    u64 sum = 0xCBF29CE484222325ull;
    for (size_t k = 0; k < size; ++k) sum = (sum ^ data[k]) * 0x100000001B3ull;
    return sum;
}

std::vector<u8> file_read(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return {};
    fseek(file, 0, SEEK_END);
    std::vector<u8> data((size_t)ftell(file));
    fseek(file, 0, SEEK_SET);
    data.resize(fread(data.data(), 1, data.size(), file));
    fclose(file);
    return data;
}

void code_keep(Found found, const u8 *dksh) {
    Head head;
    u32 about[3];
    memcpy(&head, dksh, sizeof head);
    memcpy(about, dksh + head.programs_at, sizeof about);
    const u8 *code = dksh + head.control_size;
    found.registers = about[2];
    codes[sum_of(code + about[1], OPENING)].push_back({found, sum_of(code, head.code_size), about[1], head.code_size});
}

void code_add(const PackEntry &entry, const u8 *dksh, bool fast) {
    code_keep({entry.hash, entry.whole, entry.variant, fast ? entry.split : 1, fast ? entry.wide : 0, entry.buffer_count, entry.texture_count, entry.storage_count, 0, true, fast}, dksh);
}

void own_add(void) {
    code_keep({.hash = 1, .whole = 1, .split = 1, .known = true, .own = true}, screen_code);
    u64 number = 1;
    const std::pair<const u8 *, u32> list[] = {{easu_code, 1}, {rcas_code, 1}, {mako_code, 1}, {edges_code, 1}, {weights_code, 3}, {blend_code, 2}, {signs_code, 2}};
    for (auto [own, textures] : list) ++number, code_keep({.hash = number, .whole = number, .split = 1, .textures = textures, .known = true, .own = true}, own);
}

void frames_add(void) {
    for (u32 way = 0; way < std::size(FRAMES); ++way) {
        lsfg::cache::Loaded set;
        if (!lsfg::succeeded(lsfg::cache::read(std::string(switch_frames_folder()) + FRAMES[way], set))) continue;
        for (const lsfg::cache::LoadedPass &pass : set.passes) {
            u64 name = FRAMES_FROM * (way + 1) + pass.entry.block_index;
            code_keep({.hash = name, .whole = name, .split = 1, .textures = pass.entry.texture_slot_count, .pictures = pass.entry.storage_image_count, .known = true, .own = true}, pass.dksh.data());
        }
    }
}

struct Pack {
    std::vector<u8> data;
    std::map<std::pair<u64, u32>, const PackProgram *> firsts;
    std::set<u32> scenes;
    PackHead head = {};
    const PackProgram *programs = nullptr;
} pack;

bool pack_open(void) {
    own_add();
    frames_add();
    pack.data = file_read(switch_library_file());
    if (pack.data.empty()) pack.data = file_read(switch_shader_file());
    memcpy(&pack.head, pack.data.data(), std::min(sizeof pack.head, pack.data.size()));
    if (pack.head.mark != PACK_MARK || pack.head.entry_size != sizeof(PackEntry) || pack.head.bytes != pack.data.size()) {
        trouble("stand", "the pack of shaders has another layout than this code");
        return false;
    }
    pack.programs = (const PackProgram *)&pack.data[sizeof pack.head];
    for (u32 k = 0; k < pack.head.programs; ++k)
        if (pack.programs[k].scene == pack.head.scene) pack.firsts[{pack.programs[k].whole, pack.programs[k].stage}] = &pack.programs[k];
    return true;
}

std::vector<u8> program_plain(const PackProgram &program) {
    std::vector<u8> plain(program.plain), like;
    const char *known = (const char *)(pack.programs + pack.head.programs);
    size_t size = pack.head.dictionary;
    if (program.scene && program.scene != pack.head.scene) like = program_plain(*pack.firsts.at({program.whole, program.stage})), known = (const char *)like.data(), size = like.size();
    int done = LZ4_decompress_safe_usingDict((const char *)&pack.data[program.at], (char *)plain.data(), (int)program.packed, (int)program.plain, known, (int)size);
    if (done == (int)program.plain) return plain;
    trouble("stand", "shader %016llx is broken in the pack", program.hash);
    return {};
}

void scene_read(u32 scene) {
    for (u32 k = 0; k < pack.head.programs; ++k) {
        const PackProgram &program = pack.programs[k];
        if (program.scene != scene) continue;
        std::vector<u8> plain = program_plain(program);
        const PackEntry *entries = (const PackEntry *)plain.data();
        for (u32 n = 0; n < program.variants && !plain.empty(); ++n) {
            if (entries[n].code_size) code_add(entries[n], &plain[entries[n].code_at], false);
            if (entries[n].fast_size) code_add(entries[n], &plain[entries[n].fast_at], true);
        }
    }
}

bool scene_new(u32 scene) {
    static const bool ready = pack_open();
    if (!ready || !pack.scenes.insert(scene).second) return false;
    scene_read(scene);
    return true;
}

Found search(u64 at) {
    const u8 *opening = cpu_of(at, OPENING);
    if (!opening) return {};
    auto near = codes.find(sum_of(opening, OPENING));
    if (near == codes.end()) return {};
    for (const Code &one : near->second) {
        const u8 *there = (at - one.inside) % CODE_ALIGN ? nullptr : cpu_of(at - one.inside, one.size);
        if (there && sum_of(there, one.size) == one.sum) return one.found;
    }
    return {};
}

}

Found program_at(uint64_t at) {
    static const bool always = scene_new(0);
    auto [place, fresh] = met.try_emplace(at);
    if (fresh && always) place->second = search(at);
    if (!place->second.known && scene_new(__atomic_load_n(&gpu_scene, __ATOMIC_ACQUIRE))) place->second = search(at);
    return place->second;
}
