#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "api/gcn_shader_internal.h"
#include "gpu/shader/profile.h"
#include "gpu/shader/record.h"
#include "shader_recompiler/frontend/decode.h"
#include "shader_recompiler/frontend/opcodes.h"

namespace {

using Shader::SrtOp;
using Words = std::vector<uint32_t>;

constexpr uint32_t SOME_PLACE = 0x100000, COLOR_FORMAT = 10 << 20, DEPTH_FORMAT = 2 << 20, PLAIN_IMAGE = 0x90000FAC, CUBE_IMAGE = 0xB0000FAC, ARRAY_IMAGE = 0xD0000FAC, SOME_RECORDS = 0x10000, EVERY_FLAG = 0x7FFFFFFF;
constexpr uint32_t SOME_SAMPLER[] = {0x92, 0xFFF000, 0x4000000, 0x40000000};
constexpr uint64_t TABLES = 0x500000000000ull;
constexpr uint64_t ADDRESS = 0xFFFFFFFFFFFFull, INVENTED = 0x600000000000ull, APART = 0x100000, CHUNK = 1024, LOOK = 32;
constexpr int TURNS = 6;

struct Job {
    RecordHead head;
    uint32_t number, code_size, flat_count, bare_size;
};

struct State {
    RecordHead head;
    Words flat;

    void change(const gcn_sharp_fetch &sharp, uint32_t word, uint32_t value) {
        if (sharp.kind && !(sharp.load_mask >> word & 1)) return;
        uint32_t at = sharp.kind ? sharp.offsets[word] : sharp.offsets[0] + word;
        if (at < std::size(head.user)) head.user[at] = value;
        if (at < flat.size()) flat[at] = value;
    }
};

struct Memory {
    std::map<uint64_t, uint32_t> words;
    const uint8_t *code;
    uint64_t code_at, code_size, invented;
    bool changed, bare;

    void put(uint64_t at, uint32_t word) {
        if (at >= code_at && at < code_at + code_size) return;
        if (bare && !word && words.contains(at)) return;
        auto [place, fresh] = words.try_emplace(at, word);
        changed |= fresh || place->second != word;
        place->second = word;
    }

    uint64_t pointer(uint64_t at) {
        invented += APART;
        if (!words.contains(at) || !words.contains(at + 4) || (bare && !words[at] && !words[at + 4])) put(at, (uint32_t)invented), put(at + 4, (uint32_t)(invented >> 32));
        return (words[at] | (uint64_t)words[at + 4] << 32) & ADDRESS;
    }
};

bool remember(void *context, uint64_t at, void *out, uint64_t size) {
    const Memory &memory = *(const Memory *)context;
    memset(out, 0, size);
    if (at >= memory.code_at && at < memory.code_at + APART) {
        uint64_t from = at - memory.code_at;
        if (from < memory.code_size) memcpy(out, memory.code + from, std::min(size, memory.code_size - from));
        return true;
    }
    for (uint64_t k = 0; k < size; k += 4)
        if (auto word = memory.words.find(at + k); word != memory.words.end()) memcpy((uint8_t *)out + k, &word->second, std::min<uint64_t>(4, size - k));
    return true;
}

gcn_shader *translate(const RecordHead &head, Memory &memory, std::string &why) {
    static const gcn_profile profile = profile_switch();
    gcn_compile_desc about = {};
    about.hw_stage = head.stage;
    about.sw_stage = head.runtime.sw_stage;
    about.code_addr = head.code;
    memcpy(about.user_data, head.user, sizeof about.user_data);
    about.runtime = &head.runtime;
    about.profile = &profile;
    about.read_guest = remember;
    about.read_ctx = &memory;
    char problem[512] = "";
    gcn_shader *made = nullptr;
    if (gcn_compile(&about, &made, problem, sizeof problem) == GCN_OK) return made;
    why = problem;
    return nullptr;
}

void tell(uint64_t shader, const std::string &what) {
    static std::set<std::string> told;
    if (told.insert(std::to_string(shader) + what).second) fprintf(stderr, "%016llx: %s\n", (unsigned long long)shader, what.c_str());
}

struct Values {
    Words stack;

    uint32_t pop() {
        uint32_t value = stack.back();
        stack.pop_back();
        return value;
    }

    template <typename Function>
    void both(Function function) {
        uint32_t second = pop(), first = pop();
        stack.push_back(function(first, second));
    }

    bool step(SrtOp op) {
        switch (op) {
        case SrtOp::Add: return both([](uint32_t a, uint32_t b) { return a + b; }), true;
        case SrtOp::Sub: return both([](uint32_t a, uint32_t b) { return a - b; }), true;
        case SrtOp::Mul: return both([](uint32_t a, uint32_t b) { return a * b; }), true;
        case SrtOp::Shl: return both([](uint32_t a, uint32_t b) { return a << (b & 31); }), true;
        case SrtOp::Shr: return both([](uint32_t a, uint32_t b) { return a >> (b & 31); }), true;
        case SrtOp::And: return both([](uint32_t a, uint32_t b) { return a & b; }), true;
        case SrtOp::Or: return both([](uint32_t a, uint32_t b) { return a | b; }), true;
        case SrtOp::Xor: return both([](uint32_t a, uint32_t b) { return a ^ b; }), true;
        case SrtOp::UMin: return both([](uint32_t a, uint32_t b) { return std::min(a, b); }), true;
        case SrtOp::UMax: return both([](uint32_t a, uint32_t b) { return std::max(a, b); }), true;
        case SrtOp::ULt: return both([](uint32_t a, uint32_t b) { return (uint32_t)(a < b); }), true;
        case SrtOp::SLt: return both([](uint32_t a, uint32_t b) { return (uint32_t)((int32_t)a < (int32_t)b); }), true;
        case SrtOp::Not: return stack.push_back(~pop()), true;
        case SrtOp::BfeU: {
            uint32_t count = pop(), offset = pop() & 31, base = pop();
            return stack.push_back(base >> offset & (count >= 32 ? ~0u : (1u << count) - 1)), true;
        }
        default: return false;
        }
    }
};

void restore(const Words &program, const RecordHead &head, const Words &flat, Memory &memory) {
    std::vector<uint64_t> kept;
    Values values;
    uint64_t current = 0;
    memory.changed = false;
    memory.invented = INVENTED;
    auto copy = [&](uint64_t from, uint32_t to) {
        if (to < flat.size()) memory.put(current + from * 4, flat[to]);
    };
    auto enter = [&](uint64_t next) { kept.push_back(current), current = next; };
    for (size_t at = 0; at < program.size();) {
        SrtOp op = (SrtOp)program[at++];
        const uint32_t *rest = &program[at];
        if (values.step(op)) continue;
        switch (op) {
        case SrtOp::PushPtrUd: enter((head.user[rest[0]] | (uint64_t)head.user[rest[0] + 1] << 32) & ADDRESS), at += 1; break;
        case SrtOp::PushPtrImm: enter(memory.pointer(current + rest[0] * 4ull)), at += 1; break;
        case SrtOp::PushPtrDyn: enter(memory.pointer(current + values.pop() * 4ull)); break;
        case SrtOp::PopPtr: current = kept.back(), kept.pop_back(); break;
        case SrtOp::CopyImm: copy(rest[0], rest[1]), at += 2; break;
        case SrtOp::CopyDyn: copy(values.pop(), rest[0]), at += 1; break;
        case SrtOp::LoadFlat: values.stack.push_back(rest[0] < flat.size() ? flat[rest[0]] : 0), at += 1; break;
        case SrtOp::Imm: values.stack.push_back(rest[0]), at += 1; break;
        case SrtOp::StorePtr: at += 1; break;
        case SrtOp::ClearUnless: case SrtOp::End: return;
        default: return tell(head.hash, "the tables take an unknown step, " + std::to_string((uint32_t)op));
        }
    }
}

void write(FILE *file, uint64_t at, const void *data, uint64_t size) {
    RecordRead about = {at, size};
    fwrite(&about, sizeof about, 1, file);
    fwrite(data, 1, size, file);
}

void save(const std::filesystem::path &path, const RecordHead &head, const Memory &memory) {
    FILE *file = fopen(path.c_str(), "wb");
    fwrite(&head, sizeof head, 1, file);
    std::vector<uint8_t> code(memory.code, memory.code + memory.code_size);
    code.resize((code.size() / CHUNK + 1) * CHUNK + LOOK);
    write(file, memory.code_at, code.data(), code.size());
    for (auto first = memory.words.begin(); first != memory.words.end();) {
        Words run;
        auto next = first;
        for (; next != memory.words.end() && next->first == first->first + run.size() * 4; ++next) run.push_back(next->second);
        write(file, first->first, run.data(), run.size() * 4);
        first = next;
    }
    fclose(file);
}

Memory remembered(const Job &job, const uint8_t *code, const Words &program, const State &state) {
    Memory memory = {{}, code, job.head.code, job.code_size, 0, false, job.bare_size > 0};
    int turns = 0;
    do restore(program, state.head, state.flat, memory);
    while (memory.changed && ++turns < TURNS);
    return memory;
}

std::vector<State> filled(const gcn_shader *shader, const State &state) {
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    State made = state;
    bool changed = false;
    for (uint32_t k = 0; k < info.num_images; ++k) {
        gcn_image_binding binding;
        uint32_t words[8];
        gcn_shader_get_image(shader, k, &binding);
        if (binding.is_storage || binding.table != UINT32_MAX || gcn_shader_fetch_image_sharp(shader, k, state.flat.data(), words)) continue;
        made.change(binding.sharp, 0, SOME_PLACE);
        made.change(binding.sharp, 1, binding.is_depth ? DEPTH_FORMAT : COLOR_FORMAT);
        made.change(binding.sharp, 2, 0);
        made.change(binding.sharp, 3, binding.is_array ? ARRAY_IMAGE : PLAIN_IMAGE);
        changed = true;
    }
    return changed ? std::vector<State>{made} : std::vector<State>{};
}

struct Given {
    uint32_t second, fourth;
};

struct Tables {
    std::map<uint32_t, std::string> paths;
    std::set<uint32_t> flags, built;

    Tables(uint64_t shader, const Words &program) {
        std::vector<std::string> kept;
        std::vector<uint32_t> asked;
        std::string now;
        for (size_t at = 0; at < program.size();) {
            SrtOp op = (SrtOp)program[at++];
            const uint32_t *rest = &program[at];
            if (op == SrtOp::LoadFlat) asked.push_back(rest[0]);
            else if (op == SrtOp::ClearUnless) flags.insert(asked.begin(), asked.end());
            if (op < SrtOp::LoadFlat || op == SrtOp::ClearUnless) asked.clear();
            switch (op) {
            case SrtOp::PushPtrUd: kept.push_back(now), now = "s" + std::to_string(rest[0]), at += 1; break;
            case SrtOp::PushPtrImm: kept.push_back(now), now += "." + std::to_string(rest[0]), at += 1; break;
            case SrtOp::PopPtr: now = kept.back(), kept.pop_back(); break;
            case SrtOp::CopyImm: paths[rest[1]] = now + "." + std::to_string(rest[0]), at += 2; break;
            case SrtOp::ClearUnless: at += 2; break;
            case SrtOp::StorePtr: built.insert(rest[0]), at += 1; break;
            case SrtOp::LoadFlat: case SrtOp::Imm: at += 1; break;
            case SrtOp::End: return;
            default:
                if ((op < SrtOp::Add || op > SrtOp::BfeU) && op != SrtOp::ULt && op != SrtOp::SLt) {
                    tell(shader, "the places of its resources end at an unknown step, " + std::to_string((uint32_t)op));
                    return;
                }
            }
        }
    }

    std::string path(const gcn_sharp_fetch &sharp) const {
        auto known = paths.find(sharp.offsets[0]);
        return known == paths.end() ? "s" + std::to_string(sharp.offsets[0]) : known->second;
    }
};

std::set<std::string> cubes_of(const uint8_t *code, uint32_t size) {
    using namespace Shader::Gcn;
    constexpr uint32_t ADDRESSES = 6, SHARP = 8;
    Words words(size / 4);
    memcpy(words.data(), code, words.size() * 4);
    GcnCodeSlice slice(words.data(), words.data() + words.size());
    GcnDecodeContext decoder;
    std::map<uint32_t, std::string> loaded;
    std::set<uint32_t> faces;
    std::set<std::string> cubes;
    while (!slice.atEnd()) {
        GcnInst inst = decoder.decodeInstruction(slice);
        if (inst.encoding == InstEncoding::SMRD && inst.opcode >= Opcode::S_LOAD_DWORD && inst.opcode <= Opcode::S_LOAD_DWORDX16) {
            uint32_t base = inst.src[0].code * 2;
            std::string from = loaded.contains(base) ? loaded[base] : "s" + std::to_string(base);
            for (uint32_t k = 0; k < 1u << ((uint32_t)inst.opcode - (uint32_t)Opcode::S_LOAD_DWORD); ++k) loaded[inst.dst[0].code + k] = from + "." + std::to_string(inst.control.smrd.offset + k);
        } else if (inst.encoding == InstEncoding::MIMG) {
            bool cube = std::any_of(faces.begin(), faces.end(), [&](uint32_t face) { return face - inst.src[0].code < ADDRESSES; });
            for (uint32_t k = 1; cube && k < 4; ++k)
                if (uint32_t sharp = inst.src[k].code * 4; loaded.contains(sharp) && loaded.contains(sharp + SHARP - 1)) cubes.insert(loaded[sharp]), cube = false;
            for (uint32_t k = 0; k < 4; ++k) faces.erase(inst.dst[0].code + k);
        } else if (inst.dst_count && inst.dst[0].field == OperandField::VectorGPR) {
            faces.erase(inst.dst[0].code);
            if (inst.opcode == Opcode::V_CUBEID_F32) faces.insert(inst.dst[0].code);
        }
    }
    return cubes;
}

void point_tables(const Words &program, State &state) {
    uint64_t place = TABLES;
    for (size_t at = 0; at + 1 < program.size(); ++at) {
        uint32_t first = program[at + 1];
        if ((SrtOp)program[at] != SrtOp::PushPtrUd || first + 1 >= std::size(state.head.user) || state.head.user[first + 1]) continue;
        place += APART;
        state.head.user[first] = state.flat[first] = (uint32_t)place;
        state.head.user[first + 1] = state.flat[first + 1] = (uint32_t)(place >> 32);
    }
}

std::string place_of(uint32_t place) {
    std::string path = "s" + std::to_string(place >> 24 & 15);
    if (place >> 28 > 1) path += "." + std::to_string(place >> 12 & 0xFFF);
    if (place >> 28 > 2) path += "." + std::to_string(place & 0xFFF);
    return path;
}

bool comes_with_code(const Job &job, const std::string &path) {
    uint32_t table = (uint32_t)std::stoul(path.substr(1));
    return path.contains('.') && table + 1 < std::size(job.head.user) && job.head.user[table + 1];
}

State invented(const gcn_shader *shader, const Job &job, const uint8_t *code, const Words &program, const Words &streams) {
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    State state = {job.head, Words(std::max<uint32_t>(info.flatbuf_size_dw, 16))};
    point_tables(program, state);
    Tables tables(job.head.hash, program);
    std::map<std::string, Given> given;
    for (size_t at = 0; at + 2 < streams.size(); at += 3) given[place_of(streams[at])] = {streams[at + 1], streams[at + 2]};
    for (uint32_t k = 0; k < info.num_buffers; ++k) {
        gcn_buffer_binding binding;
        gcn_shader_get_buffer(shader, k, &binding);
        if (binding.type != GCN_BUFFER_GUEST) continue;
        auto known = given.find(tables.path(binding.sharp));
        if (known == given.end() && !tables.built.contains(binding.sharp.offsets[0]) && !comes_with_code(job, tables.path(binding.sharp))) tell(job.head.hash, "nothing says what the buffer at " + tables.path(binding.sharp) + " is");
        Given words = known == given.end() ? Given() : known->second;
        state.change(binding.sharp, 0, SOME_PLACE), state.change(binding.sharp, 1, words.second), state.change(binding.sharp, 2, SOME_RECORDS), state.change(binding.sharp, 3, words.fourth);
    }
    for (uint32_t k = 0; k < info.num_samplers; ++k) {
        gcn_sampler_binding binding;
        gcn_shader_get_sampler(shader, k, &binding);
        for (uint32_t word = 0; word < std::size(SOME_SAMPLER); ++word) state.change(binding.sharp, word, SOME_SAMPLER[word]);
    }
    for (uint32_t flag : tables.flags)
        if (flag < state.flat.size()) state.flat[flag] = EVERY_FLAG;
    std::vector<State> full = filled(shader, state);
    if (!full.empty()) state = full[0];
    std::set<std::string> cubes = cubes_of(code, job.bare_size);
    for (uint32_t k = 0; k < info.num_images; ++k) {
        gcn_image_binding binding;
        gcn_shader_get_image(shader, k, &binding);
        std::string path = tables.path(binding.sharp);
        if (cubes.contains(path)) state.change(binding.sharp, 3, CUBE_IMAGE);
        if (!given.contains(path) && binding.is_storage) tell(job.head.hash, "nothing says what the image to write at " + path + " is");
        if (!given.contains(path)) continue;
        state.change(binding.sharp, 0, SOME_PLACE), state.change(binding.sharp, 1, given[path].second), state.change(binding.sharp, 2, 0), state.change(binding.sharp, 3, given[path].fourth);
    }
    return state;
}

struct Completed {
    State state;
    bool settled;
};

std::optional<Completed> completed(const Job &job, const uint8_t *code, const Words &program, State state) {
    std::string why;
    bool settled = false;
    for (int turn = 0; turn < TURNS; ++turn) {
        Memory memory = remembered(job, code, program, state);
        gcn_shader *made = translate(state.head, memory, why);
        if (!made) return std::nullopt;
        std::vector<State> next = filled(made, state);
        gcn_shader_destroy(made);
        if (next.empty()) {
            settled = true;
            break;
        }
        state = next[0];
    }
    return Completed{std::move(state), settled};
}

bool foresee(const std::filesystem::path &folder, const Job &job, const uint8_t *code, const Words &flat) {
    State state = {job.head, flat};
    Memory memory = {{}, code, job.head.code, job.code_size, 0, false, false};
    std::string why;
    gcn_shader *made = translate(state.head, memory, why);
    if (!made) return fprintf(stderr, "%016llx stage %u: %s\n", (unsigned long long)job.head.hash, job.head.stage, why.c_str()), false;
    Words program = made->info.srt_info.program;
    if (job.bare_size) state = invented(made, job, code, program, flat);
    gcn_shader_destroy(made);
    bool settled = false;
    if (job.bare_size) {
        std::optional<Completed> whole = completed(job, code, program, state);
        if (!whole) return false;
        state = std::move(whole->state);
        settled = whole->settled;
    }
    memory = remembered(job, code, program, state);
    char name[64];
    int length = snprintf(name, sizeof name, "%016llx_%u_", (unsigned long long)job.head.hash, job.head.stage);
    snprintf(name + length, sizeof name - (size_t)length, "f%03u.rec", job.number);
    save(folder / name, state.head, memory);
    if (job.head.stage == GCN_HW_VS || settled) return true;
    made = translate(state.head, memory, why);
    std::vector<State> others = filled(made, state);
    gcn_shader_destroy(made);
    for (size_t k = 0; k < others.size(); ++k) {
        snprintf(name + length, sizeof name - (size_t)length, "g%03u_%zu.rec", job.number, k);
        save(folder / name, others[k].head, remembered(job, code, program, others[k]));
    }
    return true;
}

int work(const std::vector<uint8_t> &data, const std::filesystem::path &folder, uint32_t part, uint32_t parts) {
    uint32_t count = 0, good = 0;
    for (size_t at = 0; at < data.size(); ++count) {
        Job job;
        memcpy(&job, &data[at], sizeof job);
        const uint8_t *code = &data[at + sizeof job];
        size_t flat_bytes = (size_t)job.flat_count * 4;
        if (count % parts == part) {
            Words flat(job.flat_count);
            memcpy(flat.data(), code + job.code_size, flat_bytes);
            good += foresee(folder, job, code, flat);
        }
        at += sizeof job + job.code_size + flat_bytes;
    }
    uint32_t mine = (count + parts - 1 - part) / parts;
    if (good != mine) fprintf(stderr, "%u of %u states were not foreseen\n", mine - good, mine);
    return good != mine;
}

}

int main(int, char **arguments) {
    std::ifstream file(arguments[1], std::ios::binary);
    std::vector<uint8_t> data(std::istreambuf_iterator<char>(file), {});
    uint32_t parts = (uint32_t)atoi(arguments[3]);
    for (uint32_t part = 0; part < parts; ++part)
        if (!fork()) _exit(work(data, arguments[2], part, parts));
    int failed = 0;
    for (uint32_t part = 0; part < parts; ++part) {
        int status;
        wait(&status);
        failed |= status;
    }
    if (failed) fprintf(stderr, "a part of the shaders was not foreseen\n");
    return failed != 0;
}
