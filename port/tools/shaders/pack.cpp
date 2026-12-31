#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <queue>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <errno.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include "gpu/shader/catalog.h"
#include "gpu/shader/edit.h"
#include "gpu/shader/pack.h"
#include "gpu/shader/profile.h"
#include "gpu/shader/record.h"
#include "lz4.h"
#include "lz4hc.h"
#include "spirv_glsl.hpp"
#include "uam_api.h"

namespace {

using Bytes = std::vector<uint8_t>;

struct Combined {
    uint16_t image, sampler;

    bool operator==(const Combined &) const = default;
};

struct Made {
    std::string glsl;
    std::vector<Combined> textures;
    std::vector<uint16_t> storage, buffers;
    std::vector<std::pair<uint16_t, uint16_t>> constants;
    uint32_t push, flat, words, idle;

    auto places(void) const { return std::tie(textures, storage, buffers, constants, push, flat, words); }
};

Bytes read(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(file), {});
}

template <typename Binding, bool (*get)(const gcn_shader *, uint32_t, Binding *)>
uint16_t find(const gcn_shader *shader, uint32_t count, uint32_t wanted) {
    for (uint32_t k = 0; k < count; ++k) {
        Binding binding;
        get(shader, k, &binding);
        uint32_t several = 1;
        if constexpr (requires { binding.num_bindings; }) several = binding.num_bindings;
        if (wanted >= binding.spirv_binding && wanted < binding.spirv_binding + several) return (uint16_t)k;
    }
    return UINT16_MAX;
}

constexpr char uam_version[] = "uam sw8 bnx 3", wide_version[] = " wide 3", bare_version[] = " wide 3 branches", rest_version[] = " rest 2", shared_version[] = " shared 1", ordered_version[] = " ordered 2";

constexpr char SUBGROUPS[] = R"(
#extension GL_ARB_shader_ballot : require
#extension GL_ARB_shader_group_vote : require
#define gl_SubgroupInvocationID gl_SubGroupInvocationARB
#define gl_SubgroupSize 32u
#define subgroupAny(v) anyInvocationARB(v)
#define subgroupAll(v) allInvocationsARB(v)
#define subgroupAllEqual(v) allInvocationsEqualARB(v)
#define subgroupBallot(v) uvec4(unpackUint2x32(ballotARB(v)), 0u, 0u)
#define subgroupBallotFindLSB(v) uint(findLSB((v).x))
#define subgroupBallotFindMSB(v) uint(findMSB((v).x))
#define subgroupInverseBallot(v) ((((v).x >> gl_SubGroupInvocationARB) & 1u) != 0u)
#define subgroupBroadcast(v, i) readInvocationARB(v, i)
#define subgroupBroadcastFirst(v) readFirstInvocationARB(v)
#define subgroupBarrier() memoryBarrierShared()
#define subgroupMemoryBarrierShared() memoryBarrierShared()
#define subgroupMemoryBarrierBuffer() memoryBarrierBuffer()
#define subgroupMemoryBarrierImage() memoryBarrierImage()
#define subgroupMemoryBarrier() memoryBarrier()
)";

std::vector<uint32_t> prepare(const uint32_t *code, size_t words) {
    constexpr uint32_t DEMOTE = 5380, EMIT_VERTEX = 218;
    std::vector<uint32_t> out(code, code + words);
    for (size_t k = 5; k < words; k += out[k] >> 16)
        if ((out[k] & 0xFFFF) == DEMOTE) out[k] = 1u << 16 | EMIT_VERTEX;
    return out;
}

void replace(std::string &text, const std::string &from, const std::string &to) {
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}

void share(std::string &glsl) {
    static const std::regex meeting("\\bbarrier\\(\\);");
    if (std::regex_search(glsl, meeting)) replace(glsl, "std430) buffer ", "std430) coherent buffer ");
}

std::string adapt(const std::string &source) {
    std::istringstream lines(source);
    std::string out, line, block;
    uint32_t depth = 0;
    bool wide = source.find("int64_t") != std::string::npos || source.find("Uint2x32") != std::string::npos, groups = false;
    while (std::getline(lines, line)) {
        bool start = line.starts_with("#if"), end = line.starts_with("#endif");
        depth += start;
        if (!depth) {
            out += line + "\n";
            continue;
        }
        block += line + "\n";
        depth -= end;
        if (depth) continue;
        groups |= block.find("subgroup") != std::string::npos;
        block.clear();
    }
    size_t body = out.find('\n') + 1;
    std::string head;
    if (wide || groups) head += "#extension GL_ARB_gpu_shader_int64 : require\n";
    if (groups) head += SUBGROUPS;
    bool small = out.find("int16_t") != std::string::npos || out.find("int8_t") != std::string::npos;
    if (small) head += "#define uint16_t uint\n#define uint8_t uint\n#define int16_t int\n#define int8_t int\n";
    out.insert(body, head);
    if (small) out = std::regex_replace(out, std::regex("\\b([0-9]+)us\\b"), "$1u");
    if (out.find("float16BitsToUint16") != std::string::npos) out = std::regex_replace(out, std::regex("float16BitsToUint16\\(float16_t\\((_\\d+(?:\\.[xyzw])?)\\)\\)"), "packHalf2x16(vec2($1, 0.0))");
    if (out.find("SPIRV_Cross_BaseInstance") != std::string::npos) {
        out.insert(body, "#extension GL_ARB_shader_draw_parameters : require\n");
        replace(out, "SPIRV_Cross_BaseInstance", "gl_BaseInstanceARB");
    }
    replace(out, "EmitVertex();", "discard;");
    replace(out, " sample in ", " in ");
    replace(out, " flat sample ", " flat ");
    if (out.find("e-45") != std::string::npos) {
        out = std::regex_replace(
            out,
            std::regex("floatBitsToUint\\(([^()]+) \\? 0\\.0 : \\(([^()]+) \\? 1\\.401298[0-9]*e-45 : 2\\.802596[0-9]*e-45\\)\\)"),
            "($1 ? 0u : ($2 ? 1u : 2u))");
        out = std::regex_replace(
            out,
            std::regex("floatBitsToUint\\(([^;]+?) \\? 1\\.401298[0-9]*e-45 : 0\\.0\\)"),
            "($1 ? 1u : 0u)");
        out = std::regex_replace(
            out,
            std::regex("floatBitsToUint\\(([^;]+?) \\? 0\\.0 : 1\\.401298[0-9]*e-45\\)"),
            "($1 ? 0u : 1u)");
    }
    if (out.find("log2(") != std::string::npos) {
        replace(out, "log2(", "safe_log2(");
        size_t ins = 0;
        while (ins < out.size() && (out[ins] == '#' || out[ins] == '\n')) {
            size_t nl = out.find('\n', ins);
            if (nl == std::string::npos) break;
            ins = nl + 1;
        }
        out.insert(ins,
            "float safe_log2(float x) { return log2(max(x, 1.17549435e-38)); }\n"
            "vec2 safe_log2(vec2 x) { return log2(max(x, vec2(1.17549435e-38))); }\n"
            "vec3 safe_log2(vec3 x) { return log2(max(x, vec3(1.17549435e-38))); }\n"
            "vec4 safe_log2(vec4 x) { return log2(max(x, vec4(1.17549435e-38))); }\n");
    }
    if (out.find("0.125 * (vec4(textureGrad(") != std::string::npos) {
        size_t pos = 0;
        while ((pos = out.find("0.125 * (vec4(textureGrad(", pos)) != std::string::npos) {
            size_t end = out.find(';', pos);
            if (end == std::string::npos) break;
            std::string expr = out.substr(pos, end - pos);
            static const std::regex tap_re("vec4\\(textureGrad\\([^;]+?\\), 0\\.0, 0\\.0, 0\\.0\\)\\.x");
            std::vector<std::string> taps;
            for (std::sregex_iterator it(expr.begin(), expr.end(), tap_re), fin; it != fin; ++it)
                taps.push_back(it->str());
            if (taps.size() == 8) {
                std::string rep = "0.25 * ((" + taps[0] + " + " + taps[2] + ") + (" + taps[4] + " + " + taps[6] + "))";
                out.replace(pos, end - pos, rep);
                pos += rep.size();
            } else {
                pos = end;
            }
        }
    }
    return out;
}

struct Block {
    size_t from, size;
    uint32_t slot;
    bool readonly;
    std::string kind, name;
};

struct Read {
    size_t from, size;
    uint32_t word;
    std::string kind;
};

template <typename Found>
void each(const std::string &text, const std::string &start, const std::regex &shape, Found found) {
    std::smatch about;
    for (size_t at = 0; (at = text.find(start, at)) != std::string::npos;) {
        bool good = std::regex_search(text.begin() + (std::ptrdiff_t)at, text.end(), about, shape, std::regex_constants::match_continuous);
        if (good) found(at, about);
        at += good ? (size_t)about.length() : start.size();
    }
}

std::vector<Block> blocks_of(const std::string &text) {
    static const std::regex shape("layout\\(binding = (\\d+), std430\\)([a-z ]*) buffer (\\w+)\\s*\\{\\s*(\\w+) data\\[\\];\\s*\\} (\\w+);");
    std::vector<Block> out;
    each(text, "layout(binding = ", shape, [&](size_t at, const std::smatch &about) {
        bool flat = about[3].str().starts_with("srt_flatbuf");
        if (flat || about[3].str().starts_with("ssbo_")) out.push_back({at, (size_t)about.length(), flat ? UINT32_MAX : (uint32_t)std::stoul(about[1]), about[2].str().find("readonly") != std::string::npos, about[4], about[5]});
    });
    return out;
}

bool reads_of(const std::string &text, const Block &block, std::vector<Read> &out) {
    static const std::regex literal("(\\d+)u?\\]");
    std::string start = block.name + ".data[";
    if (!block.readonly || (block.kind != "uint" && block.kind != "float" && block.kind != "int")) return false;
    for (size_t at = block.from + block.size; (at = text.find(block.name, at)) != std::string::npos;) {
        std::smatch word;
        bool whole = !isalnum((uint8_t)text[at - 1]) && text[at - 1] != '_';
        char after = text[at + block.name.size()];
        if (!whole || isalnum((uint8_t)after) || after == '_') {
            at += block.name.size();
            continue;
        }
        std::string rest = text.substr(at, start.size() + 16);
        if (!rest.starts_with(start)) return false;
        std::string index = rest.substr(start.size());
        if (!std::regex_search(index, word, literal, std::regex_constants::match_continuous) || word[1].length() > 5) return false;
        size_t size = start.size() + (size_t)word.length();
        out.push_back({at, size, (uint32_t)std::stoul(word[1]), block.kind});
        at += size;
    }
    return true;
}

void constants_place(Made &made) {
    constexpr uint32_t MOST = 1024, ALL = 16384;
    std::vector<Block> blocks = blocks_of(made.glsl);
    std::map<uint32_t, std::vector<Read>> reads;
    std::map<uint32_t, bool> fits;
    for (const Block &block : blocks) {
        bool fine = reads_of(made.glsl, block, reads[block.slot]);
        fits[block.slot] = fine && (fits.contains(block.slot) ? fits[block.slot] : true);
    }
    struct Change {
        size_t from, size;
        std::string text;
    };
    std::vector<Change> changes;
    uint32_t words = 0;
    made.constants.assign(made.buffers.size(), {0, 0});
    auto place = [&](uint32_t slot) {
        uint32_t first = UINT32_MAX, last = 0;
        for (const Read &read : reads[slot]) first = std::min(first, read.word), last = std::max(last, read.word);
        first = slot == UINT32_MAX ? 0 : first & ~3u;
        uint32_t count = (last - first + 4) & ~3u;
        if (slot != UINT32_MAX && (reads[slot].empty() || count > MOST || last > UINT16_MAX || words + count > ALL)) return;
        for (const Read &read : reads[slot]) {
            uint32_t word = words + read.word - first;
            std::string value = "constants_1.data[" + std::to_string(word / 4) + "u]." + "xyzw"[word % 4];
            changes.push_back({read.from, read.size, read.kind == "uint" ? value : read.kind == "int" ? "int(" + value + ")" : "uintBitsToFloat(" + value + ")"});
        }
        for (const Block &block : blocks)
            if (block.slot == slot) changes.push_back({block.from, block.size, ""});
        if (slot == UINT32_MAX) made.flat = count;
        else made.constants[slot] = {(uint16_t)first, (uint16_t)count};
        words += count;
    };
    if (made.flat && !fits[UINT32_MAX]) throw spirv_cross::CompilerError("the flat buffer is read by a variable index");
    if (made.flat) place(UINT32_MAX);
    for (const auto &[slot, fine] : fits)
        if (fine && slot != UINT32_MAX) place(slot);
    made.words = words;
    if (!words) return;
    size_t head = blocks.front().from;
    changes.push_back({head, 0, "layout(binding = " + std::to_string(PACK_FLAT) + ", std140) uniform constants\n{\n    uvec4 data[" + std::to_string(words / 4) + "];\n} constants_1;\n\n"});
    std::stable_sort(changes.begin(), changes.end(), [](const Change &a, const Change &b) { return std::tie(a.from, a.size) < std::tie(b.from, b.size); });
    std::string out;
    size_t from = 0;
    for (const Change &change : changes) {
        out.append(made.glsl, from, change.from - from);
        out += change.text;
        from = change.from + change.size;
    }
    out.append(made.glsl, from);
    made.glsl = out;
}

Made translate(const gcn_shader *shader, const gcn_shader_info &info) {
    size_t words;
    const uint32_t *code = gcn_shader_spirv(shader, &words);
    spirv_cross::CompilerGLSL compiler(prepare(code, words));
    spirv_cross::CompilerGLSL::Options options;
    options.version = 450;
    options.es = false;
    options.vulkan_semantics = false;
    options.separate_shader_objects = true;
    options.enable_420pack_extension = true;
    options.emit_push_constant_as_uniform_buffer = true;
    options.vertex.support_nonzero_base_instance = true;
    compiler.set_common_options(options);
    compiler.build_dummy_sampler_for_combined_images();
    compiler.build_combined_image_samplers();
    Made made = {};
    uint32_t next = 0;
    for (const auto &pair : compiler.get_combined_image_samplers()) {
        uint32_t image = compiler.get_decoration(pair.image_id, spv::DecorationBinding);
        bool sampled = compiler.has_decoration(pair.sampler_id, spv::DecorationBinding);
        uint32_t sampler = sampled ? compiler.get_decoration(pair.sampler_id, spv::DecorationBinding) : 0;
        compiler.set_decoration(pair.combined_id, spv::DecorationBinding, next++);
        made.textures.push_back({find<gcn_image_binding, gcn_shader_get_image>(shader, info.num_images, image),
                                 sampled ? find<gcn_sampler_binding, gcn_shader_get_sampler>(shader, info.num_samplers, sampler) : (uint16_t)UINT16_MAX});
    }
    auto resources = compiler.get_shader_resources();
    std::map<uint32_t, uint32_t> storage, buffers;
    uint32_t storage_next = 0;
    for (const auto &image : resources.storage_images) {
        uint32_t binding = compiler.get_decoration(image.id, spv::DecorationBinding);
        auto [at, fresh] = storage.try_emplace(binding, storage_next);
        const auto &type = compiler.get_type(image.type_id);
        uint32_t several = type.array.empty() ? 1 : type.array[0];
        uint16_t number = find<gcn_image_binding, gcn_shader_get_image>(shader, info.num_images, binding);
        for (uint32_t level = 0; fresh && level < several; ++level, ++storage_next) made.storage.push_back((uint16_t)(number | level << 8));
        compiler.set_decoration(image.id, spv::DecorationBinding, at->second);
    }
    for (const auto &buffer : resources.storage_buffers) {
        uint32_t binding = compiler.get_decoration(buffer.id, spv::DecorationBinding);
        gcn_buffer_binding about;
        gcn_shader_get_buffer(shader, find<gcn_buffer_binding, gcn_shader_get_buffer>(shader, info.num_buffers, binding), &about);
        if (about.type == GCN_BUFFER_FLATBUF) {
            made.flat = 1;
            continue;
        }
        auto [at, fresh] = buffers.try_emplace(binding, (uint32_t)buffers.size());
        if (fresh) made.buffers.push_back(find<gcn_buffer_binding, gcn_shader_get_buffer>(shader, info.num_buffers, binding));
        compiler.set_decoration(buffer.id, spv::DecorationBinding, at->second);
    }
    for (const auto &block : resources.push_constant_buffers) compiler.set_decoration(block.id, spv::DecorationBinding, 0), made.push = 1;
    made.glsl = adapt(compiler.compile());
    share(made.glsl);
    constants_place(made);
    static const std::regex nothing("void main\\(\\)\\s*\\{\\s*\\}");
    each(made.glsl, "void main()", nothing, [&](size_t, const std::smatch &) { made.idle = true; });
    return made;
}

struct Line {
    std::string name;
    uint32_t scale, rest;
};

struct Table {
    std::string glsl;
    uint32_t slot, from, words;
};

class Tables {
    static constexpr uint32_t MOST = 1024, ALL = 16384, FAR = 1u << 16;

    struct Change {
        size_t from, size;
        Line line;
    };

    const Made &made;
    const std::string &text;
    std::map<std::string, std::string> meanings;
    std::vector<Change> changes;
    uint32_t last = 0;

    void learn(std::string_view row, std::vector<std::string> &again) {
        row.remove_prefix(std::min(row.find_first_not_of(' '), row.size()));
        bool fresh = row.starts_with("uint ") || row.starts_with("uint64_t ");
        if (fresh) row.remove_prefix(row.find(' ') + 1);
        size_t end = row.starts_with('_') ? row.find_first_not_of("0123456789", 1) : 0;
        if (end < 2 || end == std::string::npos || row.substr(end, 3) != " = ") return;
        std::string name(row.substr(0, end));
        size_t last = row.rfind(';');
        if (!fresh) again.push_back(name);
        else if (last != std::string::npos && last >= end + 3) meanings[name] = row.substr(end + 3, last - end - 3);
    }

    static uint32_t number(const std::string &from) { return from.size() > 6 ? FAR : (uint32_t)std::stoul(from); }

    std::optional<Line> unit(const std::string &from, size_t &at) const {
        if (from[at] == '(') {
            std::optional<Line> line = sum(from, ++at);
            return line && from[at++] == ')' ? line : std::nullopt;
        }
        size_t start = at;
        while (isalnum((uint8_t)from[at]) || from[at] == '_') ++at;
        std::string word = from.substr(start, at - start);
        if (word.empty()) return std::nullopt;
        if (isdigit((uint8_t)word[0])) {
            word.resize(word.find_first_not_of("0123456789") == std::string::npos ? word.size() : word.find_first_not_of("0123456789"));
            return Line{"", 0, number(word)};
        }
        auto known = meanings.find(word);
        if (known == meanings.end()) return std::nullopt;
        std::optional<Line> line = whole(known->second);
        return line ? line : Line{word, 1, 0};
    }

    std::optional<Line> product(const std::string &from, size_t &at) const {
        std::optional<Line> line = unit(from, at);
        while (line && from.compare(at, 3, " * ") == 0) {
            std::optional<Line> other = unit(from, at += 3);
            if (!other || (!line->name.empty() && !other->name.empty())) return std::nullopt;
            if (line->name.empty()) std::swap(line, other);
            uint64_t scale = (uint64_t)line->scale * other->rest, rest = (uint64_t)line->rest * other->rest;
            if (scale >= FAR || rest >= FAR) return std::nullopt;
            line->scale = (uint32_t)scale, line->rest = (uint32_t)rest;
        }
        return line;
    }

    std::optional<Line> sum(const std::string &from, size_t &at) const {
        std::optional<Line> line = product(from, at);
        while (line && from.compare(at, 3, " + ") == 0) {
            std::optional<Line> other = product(from, at += 3);
            if (!other || (!line->name.empty() && !other->name.empty())) return std::nullopt;
            if (line->name.empty()) line->name = other->name, line->scale = other->scale;
            line->rest += other->rest;
            if (line->rest >= FAR) return std::nullopt;
        }
        return line;
    }

    std::optional<Line> whole(const std::string &from) const {
        size_t at = 0;
        std::optional<Line> line = sum(from, at);
        return line && at == from.size() ? line : std::nullopt;
    }

    std::optional<uint32_t> most(const std::string &name) const {
        static const std::regex bits("uintBitsToFloat\\(([\\w.\\[\\]]+)\\)"), test("float\\([\\w.\\[\\]]+ [<>]=? [\\w.\\[\\]]+\\)");
        if (name.empty()) return 0;
        std::string plain = std::regex_replace(meanings.at(name), bits, "$1"), rest = std::regex_replace(plain, test, "");
        if (rest.find_first_not_of("uint()+ ") != std::string::npos) return std::nullopt;
        return (uint32_t)std::distance(std::sregex_iterator(plain.begin(), plain.end(), test), std::sregex_iterator());
    }

    bool add(size_t from, size_t size, const std::optional<Line> &line) {
        std::optional<uint32_t> times = line ? most(line->name) : std::nullopt;
        if (!times || line->scale % 4) return false;
        last = std::max(last, line->scale * *times + line->rest);
        changes.push_back({from, size, *line});
        return last < MOST;
    }

    bool buffer(uint32_t slot, const std::vector<Block> &blocks) {
        changes.clear(), last = 0;
        for (const Block &block : blocks) {
            if (block.slot != slot) continue;
            if (!block.readonly || (block.kind != "uint" && block.kind != "float")) return false;
            std::string start = block.name + ".data[";
            for (size_t at = block.from + block.size; (at = text.find(block.name, at)) != std::string::npos;) {
                size_t end = text.find(']', at);
                if (text.compare(at, start.size(), start) || !add(at, end + 1 - at, whole(text.substr(at + start.size(), end - at - start.size())))) return false;
                at = end;
            }
        }
        return !changes.empty();
    }

    bool load(size_t at, const std::smatch &found, uint32_t &from) {
        static const std::regex shape("packUint2x32\\(uvec2\\((_\\d+), constants_1\\.data\\[(\\d+)u\\]\\.([yw]) \\+ uint\\((_\\d+) < constants_1\\.data\\[(\\d+)u\\]\\.([xz])\\)\\)\\) \\+ uint64_t\\(0u\\)");
        std::smatch about;
        const std::string &meaning = meanings[found[2].matched ? found[2] : found[3]];
        if (meanings[found[1]] != "packUint2x32(uvec2(0u))" || !std::regex_match(meaning, about, shape)) return false;
        if (about[1] != about[4] || about[2] != about[5] || (about[3] == "y") != (about[6] == "x")) return false;
        uint32_t word = number(about[2]) * 4 + (about[6] == "x" ? 0 : 2);
        std::string low = "constants_1.data[" + about[2].str() + "u]." + about[6].str() + " + ", address = meanings[about[1]];
        if (word + 1 >= made.flat || (from != UINT32_MAX && word != from) || !address.starts_with(low)) return false;
        from = word;
        std::optional<Line> line = whole(address.substr(low.size()));
        if (!line) return false;
        line->rest += found[4].matched ? number(found[4]) : 0;
        if (line->rest % 4 || line->scale % 4) return false;
        line->rest /= 4, line->scale /= 4;
        return add(at + 2, (size_t)found.length() - 3, line);
    }

    bool pointer(uint32_t &from) {
        static const std::regex call("= guest_load\\((_\\d+) \\+ (?:(_\\d+)|\\((_\\d+) \\+ (\\d+)ul\\))\\);");
        changes.clear(), last = 0, from = UINT32_MAX;
        size_t calls = 0;
        for (size_t at = 0; (at = text.find("guest_load(", at)) != std::string::npos; ++at) ++calls;
        bool good = calls > 1;
        if (good) each(text, "= guest_load(", call, [&](size_t at, const std::smatch &found) { good = good && load(at, found, from); });
        return good && !changes.empty() && changes.size() + 1 == calls;
    }

    std::string written(uint32_t words) const {
        std::string out, size = "std140) uniform constants\n{\n    uvec4 data[", start = "layout(binding = " + std::to_string(PACK_FLAT) + ", " + size;
        std::vector<Change> order = changes;
        std::sort(order.begin(), order.end(), [](const Change &a, const Change &b) { return a.from < b.from; });
        size_t from = 0;
        for (const Change &change : order) {
            uint32_t word = made.words + change.line.rest;
            std::string index = (change.line.name.empty() ? "" : "(" + change.line.name + " * " + std::to_string(change.line.scale / 4) + "u) + ") + std::to_string(word / 4) + "u";
            std::string value = "constants_1.data[" + index + "]." + "xyzw"[word % 4];
            bool bits = text.compare(change.from, 11, "guest_load(") && text.find("float data[];\n} " + text.substr(change.from, text.find('.', change.from) - change.from) + ";") != std::string::npos;
            out.append(text, from, change.from - from);
            out += bits ? "uintBitsToFloat(" + value + ")" : value;
            from = change.from + change.size;
        }
        out.append(text, from);
        std::string all = std::to_string((made.words + words) / 4) + "]";
        size_t at = out.find(start);
        if (at == std::string::npos) return out.insert(out.find("layout(binding = "), start + all + ";\n} constants_1;\n\n");
        at += start.size();
        return out.replace(at, out.find(']', at) + 1 - at, all);
    }

public:
    explicit Tables(const Made &from) : made(from), text(from.glsl) {
        std::vector<std::string> again;
        for (size_t at = text.find('\n'), next; at != std::string::npos; at = next) next = text.find('\n', at + 1), learn(std::string_view(text).substr(at + 1, next - at - 1), again);
        for (const std::string &name : again) meanings.erase(name);
    }

    Table find(void) {
        std::vector<Block> blocks = blocks_of(text);
        uint32_t from = 0, slot = UINT32_MAX;
        for (const Block &block : blocks)
            if (slot == UINT32_MAX && buffer(block.slot, blocks)) slot = block.slot;
        if (slot == UINT32_MAX && !pointer(from)) return {};
        uint32_t words = (last + 4) & ~3u;
        if (made.words + words > ALL) return {};
        Table table = {written(words), slot == UINT32_MAX ? PACK_POINTER : slot, from, words};
        if (table.slot == PACK_POINTER) table.glsl = std::regex_replace(table.glsl, std::regex("\\(unpackUint2x32\\(_\\d+\\)\\.x & 3u\\) != 0u"), "false");
        return table;
    }
};

std::string discards_first(std::string text) {
    static const std::string END = "\n    }\n    discard;\n}\n", OPEN = "\n    {\n", RETURN = "\n    return;\n";
    static const std::regex test("    if \\((!?)(_\\d+)\\)");
    text.resize(text.find_last_not_of('\n') + 1);
    text += '\n';
    while (text.ends_with(END)) {
        size_t close = text.size() - END.size(), open = text.rfind(OPEN, close), line = text.rfind('\n', open - 1) + 1;
        std::smatch about;
        std::string head = text.substr(line, open - line), body, row;
        if (!std::regex_match(head, about, test)) break;
        std::string name = about[2], stop = "    if (" + std::string(about[1].length() ? "" : "!") + name + ")\n    {\n        discard;\n    }\n";
        std::istringstream rows(text.substr(open + OPEN.size(), close + 1 - open - OPEN.size()));
        while (std::getline(rows, row)) body += (row.starts_with("    ") ? row.substr(4) : row) + "\n";
        if (("\n" + body).ends_with(RETURN)) body.resize(body.size() + 1 - RETURN.size());
        else body += "    discard;\n";
        size_t set = text.find(" " + name + " = ");
        if (text.find(" " + name + " = ", set + 1) == std::string::npos) replace(body, stop, "");
        text = text.substr(0, line) + stop + body + "}\n";
    }
    return text;
}

uint32_t groups_split(std::string &text) {
    constexpr uint32_t SMALL = 128;
    static const std::regex shape("layout\\(local_size_x = (\\d+), local_size_y = 1, local_size_z = 1\\) in;"), whole("gl_WorkGroupID|gl_LocalInvocation|gl_NumWorkGroups|gl_SubGroup|barrier|Barrier|shared |ARB");
    std::smatch found;
    if (!std::regex_search(text, found, shape)) return 1;
    uint32_t size = (uint32_t)std::stoul(found[1]);
    if (size <= SMALL || size % SMALL) return 1;
    std::string from = "(gl_WorkGroupID.x * " + std::to_string(size) + "u) + gl_LocalInvocationID.x", rest = text;
    replace(rest, from, "");
    if (std::regex_search(rest, whole)) return 1;
    replace(text, from, "(gl_WorkGroupID.x * " + std::to_string(SMALL) + "u) + gl_LocalInvocationID.x");
    replace(text, "local_size_x = " + std::to_string(size) + ",", "local_size_x = " + std::to_string(SMALL) + ",");
    return size / SMALL;
}

uam::Stage stage_of(uint32_t stage) { return stage == GCN_SW_COMPUTE ? uam::Stage::Compute : stage == GCN_SW_FRAGMENT ? uam::Stage::Fragment : uam::Stage::Vertex; }

struct Input {
    RecordHead head;
    CatalogName name;
    std::vector<std::pair<RecordRead, const uint8_t *>> reads;
    Bytes data;
    bool other, sized;
    uint64_t code_end;
    uint32_t scene;
    std::filesystem::path path;
};

bool replay(void *context, uint64_t at, void *out, uint64_t size) {
    for (const auto &[head, data] : ((const Input *)context)->reads)
        if (at >= head.at && at + size <= head.at + head.size) return memcpy(out, data + (at - head.at), size), true;
    return false;
}

void measure(Input &input) {
    uint32_t size, word;
    uint64_t known;
    if (!gcn_find_binary_info(replay, &input, input.head.code, &size, &known)) return;
    input.code_end = input.head.code + size;
    for (uint64_t at = input.head.code; at < input.code_end && replay(&input, at, &word, sizeof word); at += sizeof word) input.sized |= scene_number(word) != nullptr;
}

Input input_of(const std::filesystem::path &path) {
    Input input = {};
    input.path = path;
    input.data = read(path);
    memcpy(&input.head, input.data.data(), sizeof input.head);
    for (size_t at = sizeof input.head; at < input.data.size();) {
        RecordRead head;
        memcpy(&head, &input.data[at], sizeof head);
        input.reads.push_back({head, &input.data[at + sizeof head]});
        at += sizeof head + head.size;
    }
    input.name = catalog_name(input.head.code, replay, &input);
    if (!input.name.whole) fprintf(stderr, "%s: the code is cut short\n", path.c_str()), _exit(1);
    input.head.hash = input.name.name;
    measure(input);
    return input;
}

bool replay_edited(void *context, uint64_t at, void *out, uint64_t size) {
    Input *input = (Input *)context;
    if (!replay(context, at, out, size)) return false;
    input->other |= !shader_edit(input->head.hash, input->head.code, at, out, size);
    if (input->scene && at >= input->head.code && at < input->code_end) scene_fit((uint32_t *)out, std::min(size, input->code_end - at) / 4, input->scene);
    return true;
}

uint32_t program_word(const Bytes &dksh, uint32_t at) {
    uint32_t program, word;
    memcpy(&program, &dksh[16], 4);
    memcpy(&word, &dksh[program + at], 4);
    return word;
}

uint32_t scratch_of(const Bytes &dksh) { return program_word(dksh, 20); }
uint32_t registers_of(const Bytes &dksh) { return program_word(dksh, 8); }

bool served(Input &input, const std::vector<gcn_shader *> &pool) {
    return !pool.empty() && gcn_shader_find_compatible(pool.data(), (uint32_t)pool.size(), input.head.user, &input.head.runtime, replay, &input) >= 0;
}

bool has_tables(const std::vector<gcn_shader *> &pool) {
    if (pool.empty()) return false;
    gcn_shader_info info;
    gcn_image_binding binding;
    gcn_shader_get_info(pool[0], &info);
    for (uint32_t k = 0; k < info.num_images; ++k)
        if (gcn_shader_get_image(pool[0], k, &binding); binding.table != UINT32_MAX) return true;
    return false;
}

gcn_shader *compile(Input &input, const std::vector<gcn_shader *> &pool, std::string &why, bool fast = false) {
    gcn_profile profile = profile_switch();
    profile.fast_code = fast;
    gcn_compile_desc about = {};
    about.hw_stage = input.head.stage;
    about.sw_stage = input.head.runtime.sw_stage;
    about.code_addr = input.head.code;
    memcpy(about.user_data, input.head.user, sizeof about.user_data);
    about.runtime = &input.head.runtime;
    about.profile = &profile;
    about.read_guest = replay_edited;
    about.read_ctx = &input;
    about.pool = pool.data();
    about.pool_count = has_tables(pool) ? (uint32_t)pool.size() : 0;
    char problem[512] = "";
    gcn_shader *made = nullptr;
    if (gcn_compile(&about, &made, problem, sizeof problem) == GCN_OK) return made;
    why = std::string("translator: ") + problem;
    return nullptr;
}

std::vector<uint32_t> meaning(Input &input, uint32_t first, uint32_t second) {
    input.head.runtime.vs_sw.step_rate_0 = first;
    input.head.runtime.vs_sw.step_rate_1 = second;
    std::string why;
    gcn_shader *shader = compile(input, {}, why);
    if (!shader) return {};
    size_t count;
    const uint32_t *words = gcn_shader_spirv(shader, &count);
    std::vector<uint32_t> result(words, words + count);
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    for (uint32_t k = 0; k < info.num_vertex_attribs; ++k) {
        gcn_vertex_attrib attribute;
        gcn_shader_get_vertex_attrib(shader, k, &attribute);
        result.push_back(attribute.divisor);
    }
    gcn_shader_destroy(shader);
    return result;
}

bool settle_rates(Input &input) {
    if (input.head.stage != GCN_HW_VS) return false;
    const auto own = input.head.runtime.vs_sw;
    bool rated = meaning(input, 5, 7) != meaning(input, 1, 1);
    if (rated) input.head.runtime.vs_sw = own;
    return rated;
}

struct Output {
    std::vector<PackEntry> entries;
    std::map<Bytes, uint64_t> codes;
    Bytes data;

    uint64_t add(const void *bytes, size_t size, size_t align) {
        data.resize((data.size() + align - 1) / align * align);
        uint64_t at = data.size();
        data.insert(data.end(), (const uint8_t *)bytes, (const uint8_t *)bytes + size);
        return at;
    }

    uint64_t add_code(const Bytes &code) {
        auto [at, fresh] = codes.try_emplace(code);
        if (fresh) at->second = add(code.data(), code.size(), 256);
        return at->second;
    }
};

enum class Way { Plain, Wide, Branches };

const std::string &uam_flags() {
    static const std::string flags = getenv("UAM_FLAGS") ? getenv("UAM_FLAGS") : "";
    return flags;
}

struct Code : uam::Result {
    uint64_t name = 0;
};

std::filesystem::path place_in(const std::filesystem::path &folder, uint64_t name, const char *kind) {
    char file[32];
    snprintf(file, sizeof file, "%016llx.%s", (unsigned long long)name, kind);
    return folder / file;
}

template <typename Fill>
void keep(const std::filesystem::path &path, Fill fill) {
    std::filesystem::path unfinished = path;
    unfinished += "." + std::to_string(getpid());
    std::ofstream file(unfinished, std::ios::binary);
    fill(file);
    file.close();
    std::filesystem::rename(unfinished, path);
}

Code code_named(const std::filesystem::path &folder, uint64_t name, bool wide) {
    Code code;
    code.name = name;
    code.dksh = read(place_in(folder / "cache", name, "dksh"));
    code.ok = true;
    if (wide) memcpy(&code.wide, &code.dksh[code.dksh.size() - 4], 4), code.dksh.resize(code.dksh.size() - 4);
    return code;
}

Code compile_cached(const std::filesystem::path &folder, uint32_t stage, const std::string &glsl, Way way) {
    uint64_t name = 0xCBF29CE484222325ull + stage;
    bool wide = way != Way::Plain;
    bool rest = wide && glsl.find("layout(binding = " + std::to_string(PACK_BOUND) + ", std430)") != std::string::npos;
    bool shared = wide && glsl.find("std430) coherent buffer ") != std::string::npos;
    bool ordered = wide && glsl.find("\nshared ") != std::string::npos;
    for (char letter : glsl + uam_version + (way == Way::Wide ? wide_version : wide ? bare_version : "") + (rest ? rest_version : "") + (shared ? shared_version : "") + (ordered ? ordered_version : "") + uam_flags()) name = (name ^ (uint8_t)letter) * 0x100000001B3ull;
    std::filesystem::path path = place_in(folder / "cache", name, "dksh");
    if (std::filesystem::exists(path)) return code_named(folder, name, wide);
    Code code = {wide ? uam::compileWide(stage_of(stage), glsl.c_str(), way == Way::Wide, rest) : uam::compile(stage_of(stage), glsl.c_str()), name};
    if (!code.ok) return code;
    keep(path, [&](std::ofstream &file) {
        file.write((const char *)code.dksh.data(), (std::streamsize)code.dksh.size());
        if (wide) file.write((const char *)&code.wide, 4);
    });
    return code;
}

struct Fast {
    uint64_t name;
    uint32_t split, wide;
    Table table;
};

Fast fast_code(const std::filesystem::path &folder, uint32_t stage, std::string glsl, size_t plain) {
    uint32_t split = groups_split(glsl);
    Code code = compile_cached(folder, stage, glsl, Way::Wide);
    if (!code.ok) fprintf(stderr, "no fast code: %.400s\n", code.log.c_str());
    if (!code.ok || scratch_of(code.dksh) > PACK_SCRATCH || (split == 1 && !code.wide && code.dksh.size() >= plain)) return {0, 1, 0, {}};
    return {code.name, split, code.wide, {}};
}

Fast pixels_code(const std::filesystem::path &folder, uint32_t stage, Made made, const Bytes &plain) {
    constexpr uint32_t CHEAP_REGISTERS = 32;
    made.glsl = discards_first(made.glsl);
    Table table = Tables(made).find();
    if (!table.words) table.glsl = made.glsl;
    Code best = compile_cached(folder, stage, table.glsl, Way::Wide);
    bool best_ok = best.ok && scratch_of(best.dksh) <= PACK_SCRATCH;
    if (!best_ok || registers_of(best.dksh) > CHEAP_REGISTERS) {
        Code other = compile_cached(folder, stage, table.glsl, Way::Branches);
        bool other_ok = other.ok && scratch_of(other.dksh) <= PACK_SCRATCH;
        if (!best_ok && !other_ok) {
            if (!best.ok && !other.ok) throw spirv_cross::CompilerError("the fast code: " + best.log + other.log);
            return {0, 1, 0, {}};
        }
        if (!best_ok || (other_ok && registers_of(best.dksh) > registers_of(other.dksh))) best = other;
    }
    if (best.dksh == plain) return {0, 1, 0, {}};
    return {best.name, 1, best.wide, table};
}

struct Group {
    std::vector<std::filesystem::path> files;
    uint32_t levels;
    bool recorded;
};

using Groups = std::map<std::pair<uint64_t, uint32_t>, Group>;

struct Levels {
    std::vector<std::string> names;
    std::unordered_map<uint64_t, uint32_t> masks;

    void read(const std::filesystem::path &path) {
        std::ifstream file(path);
        if (!file) fprintf(stderr, "no %s, run tools/shaders/pack.sh\n", path.c_str()), _exit(1);
        std::string line, word;
        std::getline(file, line);
        for (std::istringstream words(line); words >> word;) names.push_back(word);
        for (uint64_t shader; file >> std::hex >> shader >> masks[shader];) {}
    }

    uint32_t mask_of(const Input &input) const {
        uint32_t size;
        uint64_t shader;
        if (!gcn_find_binary_info(replay, (void *)&input, input.head.code, &size, &shader)) return 0;
        auto mask = masks.find(shader);
        return mask == masks.end() ? 0 : mask->second;
    }

    uint32_t mask_of(const std::string &wanted) const {
        uint32_t mask = 0;
        std::istringstream words(wanted);
        for (std::string word; words >> word;) mask |= 1u << (std::find(names.begin(), names.end(), word) - names.begin());
        return mask;
    }
};

void gather(const std::filesystem::path &from, const Levels &levels, bool recorded, Groups &groups, std::set<uint64_t> &names) {
    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(from))
        if (entry.path().extension() == ".rec") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    for (const auto &path : files) {
        Input input = input_of(path);
        names.insert(input.name.name);
        Group &group = groups[{input.name.whole, input.head.stage}];
        group.files.push_back(path);
        group.levels |= levels.mask_of(input);
        group.recorded |= recorded;
    }
}

std::unordered_map<uint64_t, std::string> own_texts, own_fast_texts;

void read_own_texts(const std::filesystem::path &folder) {
    if (folder.empty()) return;
    if (!std::filesystem::exists(folder)) {
        fprintf(stderr, "warning: own_texts folder does not exist: %s\n", folder.c_str());
        return;
    }
    for (const auto &entry : std::filesystem::directory_iterator(folder)) {
        bool fast = entry.path().extension() == ".fast";
        if (!fast && entry.path().extension() != ".glsl") continue;
        std::ifstream file(entry.path());
        (fast ? own_fast_texts : own_texts)[std::stoull(entry.path().stem().string(), nullptr, 16)] = std::string(std::istreambuf_iterator<char>(file), {});
    }
}

void find_lost_texts(const std::set<uint64_t> &names) {
    bool lost = false;
    for (const auto *texts : {&own_texts, &own_fast_texts})
        for (const auto &[name, text] : *texts)
            if (!names.contains(name)) lost = true, fprintf(stderr, "no shader has the name %016llx, its own text would be lost\n", (unsigned long long)name);
    if (lost) _exit(1);
}

const std::string &same_places(const std::string &own, const std::string &translated) {
    static const std::regex place("layout\\((binding|local_size_x)[^\n]*");
    for (std::sregex_iterator found(own.begin(), own.end(), place), last; found != last; ++found)
        if (translated.find(found->str()) == std::string::npos) fprintf(stderr, "an own text has a place the translation lacks: %s\n", found->str().c_str()), _exit(1);
    return own;
}

bool colors_turned(const std::string &translated) {
    size_t at = translated.find("imageStore(");
    if (at == std::string::npos || (at = translated.find(", vec4(", at)) == std::string::npos) return false;
    int depth = 0;
    for (at += strlen(", vec4("); translated[at] != ',' || depth; ++at) depth += (translated[at] == '(') - (translated[at] == ')');
    return translated[at - 2] == '.' && translated[at - 1] != 'x';
}

const char *format_of(const uint32_t *image) {
    static const std::map<std::pair<uint32_t, uint32_t>, const char *> names = {
        {{1, 0}, "r8"}, {{2, 7}, "r16f"}, {{3, 0}, "rg8"}, {{4, 7}, "r32f"}, {{5, 7}, "rg16f"}, {{6, 7}, "r11f_g11f_b10f"}, {{10, 0}, "rgba8"}, {{12, 7}, "rgba16f"}, {{14, 7}, "rgba32f"},
    };
    auto name = names.find({image[1] >> 20 & 63, image[1] >> 26 & 15});
    return name == names.end() ? nullptr : name->second;
}

void name_formats(Made &made, const gcn_shader *shader, const gcn_shader_info &info, Input &input) {
    static const std::string extension = "#extension GL_EXT_shader_image_load_formatted : require\n";
    size_t at = made.glsl.find(extension);
    if (at == std::string::npos) return;
    std::vector<uint32_t> flat(std::max<uint32_t>(info.flatbuf_size_dw, 16));
    gcn_shader_build_flatbuf(shader, input.head.user, replay, &input, flat.data(), flat.size());
    std::string glsl = made.glsl;
    glsl.erase(at, extension.size());
    for (size_t slot = 0; slot < made.storage.size(); ++slot) {
        uint32_t image[8];
        std::string place = "layout(binding = " + std::to_string(slot), from = place + ") uniform image";
        size_t line = glsl.find(from);
        if (line == std::string::npos) continue;
        const char *format = gcn_shader_fetch_image_sharp(shader, made.storage[slot] & 255, flat.data(), image) ? format_of(image) : nullptr;
        if (!format) return;
        glsl.insert(line + place.size(), std::string(", ") + format);
    }
    made.glsl = glsl;
}

Made text_of(const gcn_shader *shader, Input &input) {
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    Made made = translate(shader, info);
    name_formats(made, shader, info, input);
    if (auto own = own_texts.find(input.name.name); own != own_texts.end()) made.glsl = same_places(own->second, made.glsl);
    return made;
}

Made fast_text(Input &input, const gcn_shader *shader, const Made &plain, std::string &why) {
    Made made = plain;
    try {
        if (shader) made = text_of(shader, input);
        if (made.places() != plain.places()) why = "it is bound to other places";
    } catch (const spirv_cross::CompilerError &error) {
        why = std::string("spirv-cross: ") + error.what();
    }
    return why.empty() ? made : plain;
}

struct Cooked {
    PackEntry entry;
    uint64_t code, fast;
    uint32_t shown, plain_size, fast_size, packed_size;
};

struct Dish {
    Cooked about;
    std::string glsl, quick;
};

PackEntry entry_of(const Made &made, const Fast &fast) {
    PackEntry entry = {};
    entry.push = made.push;
    entry.flat = made.flat;
    entry.words = made.words;
    entry.idle = made.idle;
    for (size_t k = 0; k < made.constants.size(); ++k) entry.constants[k][0] = made.constants[k].first, entry.constants[k][1] = made.constants[k].second;
    entry.texture_count = (uint32_t)made.textures.size();
    entry.storage_count = (uint32_t)made.storage.size();
    entry.buffer_count = (uint32_t)made.buffers.size();
    for (size_t k = 0; k < made.textures.size(); ++k) entry.textures[k][0] = made.textures[k].image, entry.textures[k][1] = made.textures[k].sampler;
    std::copy(made.storage.begin(), made.storage.end(), entry.storage);
    std::copy(made.buffers.begin(), made.buffers.end(), entry.buffers);
    entry.split = fast.split;
    entry.wide = fast.wide;
    entry.table_slot = fast.table.slot;
    entry.table_from = fast.table.from;
    entry.table_words = fast.table.words;
    return entry;
}

uint64_t mix(uint64_t name, const std::string &text) { return catalog_mix_all(catalog_mix(name, text.size()), text.data(), text.size()); }

uint64_t mix_shader(uint64_t name, const gcn_shader *shader, Input &input) {
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    size_t count;
    const uint32_t *code = gcn_shader_spirv(shader, &count);
    std::vector<uint32_t> flat(std::max<uint32_t>(info.flatbuf_size_dw, 16)), places = {info.sw_stage, info.num_images, info.num_samplers, info.num_buffers};
    gcn_shader_build_flatbuf(shader, input.head.user, replay, &input, flat.data(), flat.size());
    for (uint32_t k = 0; k < info.num_images; ++k) {
        gcn_image_binding image;
        uint32_t words[8] = {};
        gcn_shader_get_image(shader, k, &image);
        bool named = image.is_storage && gcn_shader_fetch_image_sharp(shader, k, flat.data(), words);
        places.insert(places.end(), {image.spirv_binding, image.num_bindings, image.is_storage, named ? words[1] >> 20 & 1023 : UINT32_MAX});
    }
    for (uint32_t k = 0; k < info.num_samplers; ++k) {
        gcn_sampler_binding sampler;
        gcn_shader_get_sampler(shader, k, &sampler);
        places.push_back(sampler.spirv_binding);
    }
    for (uint32_t k = 0; k < info.num_buffers; ++k) {
        gcn_buffer_binding buffer;
        gcn_shader_get_buffer(shader, k, &buffer);
        places.insert(places.end(), {buffer.spirv_binding, (uint32_t)buffer.type});
    }
    name = catalog_mix_all(name, places.data(), places.size() * sizeof places[0]);
    return catalog_mix_all(catalog_mix(name, count), code, count * sizeof *code);
}

uint64_t dish_name(Input &input, const gcn_shader *shader, const gcn_shader *quick) {
    static const uint64_t maker = mix(0, std::string(TEXT_MAKER) + uam_version + wide_version + bare_version + rest_version + shared_version + ordered_version + uam_flags());
    uint64_t name = mix_shader(maker, shader, input);
    if (quick) name = mix_shader(name, quick, input);
    for (const auto *texts : {&own_texts, &own_fast_texts})
        if (auto own = texts->find(input.name.name); own != texts->end()) name = mix(name, own->second);
    return name;
}

std::optional<Dish> dish_read(const std::filesystem::path &folder, uint64_t name, bool shown) {
    Bytes data = read(place_in(folder / "dishes", name, "dish"));
    Dish dish = {};
    if (data.empty()) return std::nullopt;
    memcpy(&dish.about, data.data(), sizeof dish.about);
    if (shown > dish.about.shown) return std::nullopt;
    for (uint64_t code : {dish.about.code, dish.about.fast})
        if (code && !std::filesystem::exists(place_in(folder / "cache", code, "dksh"))) return std::nullopt;
    std::string text(dish.about.plain_size + dish.about.fast_size, 0);
    LZ4_decompress_safe((const char *)&data[sizeof dish.about], text.data(), (int)dish.about.packed_size, (int)text.size());
    dish.glsl = text.substr(0, dish.about.plain_size);
    dish.quick = text.substr(dish.about.plain_size);
    return dish;
}

void dish_keep(const std::filesystem::path &path, const Dish &dish, bool shown) {
    std::string text = shown ? dish.glsl + dish.quick : "";
    std::string packed((size_t)LZ4_compressBound((int)text.size()), 0);
    Cooked about = dish.about;
    about.shown = shown;
    about.plain_size = shown ? (uint32_t)dish.glsl.size() : 0;
    about.fast_size = (uint32_t)text.size() - about.plain_size;
    about.packed_size = (uint32_t)LZ4_compress_default(text.data(), packed.data(), (int)text.size(), (int)packed.size());
    keep(path, [&](std::ofstream &file) {
        file.write((const char *)&about, sizeof about);
        file.write(packed.data(), about.packed_size);
    });
}

uint32_t rank_of(uint32_t scene) { return scene ? (uint32_t)(std::find(scene_sizes, scene_sizes + scene_size_count, scene) - scene_sizes) : 0; }

std::vector<uint32_t> scenes_of(const std::filesystem::path &path) {
    if (!input_of(path).sized) return {0};
    return {scene_sizes, scene_sizes + scene_size_count};
}

bool reads_push(const std::string &glsl) { return glsl.find("push_data.") != std::string::npos; }

Dish cook(Input &input, const gcn_shader *shader, const gcn_shader *quick, uint32_t stage, const std::filesystem::path &folder, std::string &unfit, std::string &why, FILE *log) {
    Dish dish = {};
    Made made = {};
    Fast fast = {0, 1, 0, {}};
    std::string name = input.path.stem().string();
    try {
        made = text_of(shader, input);
        Made other = quick || !unfit.empty() ? fast_text(input, quick, made, unfit) : made;
        if (auto own = own_fast_texts.find(input.name.name); own != own_fast_texts.end() && !colors_turned(made.glsl)) other.glsl = same_places(own->second, made.glsl);
        if (!unfit.empty()) fprintf(log, "%s has no fast text: %.400s\n", name.c_str(), unfit.c_str());
        dish.glsl = made.glsl;
        if (other.glsl != made.glsl) dish.quick = other.glsl;
        if (made.textures.size() > PACK_TEXTURES || made.storage.size() > PACK_STORAGE || made.buffers.size() > PACK_BUFFERS)
            why = "limits: " + std::to_string(made.textures.size()) + " textures, " + std::to_string(made.storage.size()) + " storage images, " + std::to_string(made.buffers.size()) + " buffers";
        auto begun = std::chrono::steady_clock::now();
        Code code = why.empty() ? compile_cached(folder, stage, made.glsl, Way::Plain) : Code();
        bool fits = code.ok && scratch_of(code.dksh) <= PACK_SCRATCH;
        if (why.empty() && !fits && other.glsl != made.glsl) code = compile_cached(folder, stage, other.glsl, Way::Plain);
        double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
        if (spent > 1) fprintf(log, "slow: %s stage %u, %.1f s, %zu KB of text\n", name.c_str(), input.head.stage, spent, made.glsl.size() >> 10);
        if (code.ok && scratch_of(code.dksh) > PACK_SCRATCH) why = "scratch: " + std::to_string(scratch_of(code.dksh)) + " bytes";
        else if (code.ok) dish.about.code = code.name;
        else if (why.empty()) why = code.log;
        if (dish.about.code) fast = stage == GCN_SW_COMPUTE ? fast_code(folder, stage, other.glsl, code.dksh.size()) : stage == GCN_SW_FRAGMENT ? pixels_code(folder, stage, other, code.dksh) : fast;
        if (!fast.table.glsl.empty()) dish.quick = fast.table.glsl;
    } catch (const spirv_cross::CompilerError &error) {
        why = std::string("spirv-cross: ") + error.what();
    }
    if (made.textures.size() > PACK_TEXTURES || made.storage.size() > PACK_STORAGE || made.buffers.size() > PACK_BUFFERS) made = {};
    made.push = made.push && (reads_push(dish.glsl) || reads_push(dish.quick));
    dish.about.entry = entry_of(made, fast);
    dish.about.fast = fast.name;
    return dish;
}

Dish dish_of(Input &input, const std::vector<gcn_shader *> &pool, const gcn_shader *shader, const std::filesystem::path &folder, bool shown, FILE *log, FILE *fresh) {
    gcn_shader_info info;
    gcn_shader_get_info(shader, &info);
    std::string unfit, why;
    bool twice = info.sw_stage == GCN_SW_COMPUTE || info.sw_stage == GCN_SW_FRAGMENT;
    gcn_shader *quick = twice ? compile(input, pool, unfit, true) : nullptr;
    uint64_t kept = dish_name(input, shader, quick);
    std::optional<Dish> dish = unfit.empty() ? dish_read(folder, kept, shown) : std::nullopt;
    if (!dish) {
        dish = cook(input, shader, quick, info.sw_stage, folder, unfit, why, log);
        fprintf(fresh, "%016llx\n", (unsigned long long)input.head.hash);
        if (!why.empty()) fprintf(log, "%s stage %u: %.400s\n", input.path.stem().c_str(), input.head.stage, why.c_str());
        else if (unfit.empty()) dish_keep(place_in(folder / "dishes", kept, "dish"), *dish, shown);
    }
    gcn_shader_destroy(quick);
    return *dish;
}

void show(const std::filesystem::path &folder, const std::string &name, const Dish &dish) {
    if (!dish.glsl.empty()) std::ofstream(folder / "glsl" / (name + ".glsl")) << dish.glsl;
    if (!dish.quick.empty()) std::ofstream(folder / "glsl" / (name + ".fast")) << dish.quick;
}

void add(Output &out, const std::filesystem::path &folder, const Input &input, bool rated, uint32_t variant, const gcn_shader *shader, const Cooked &about) {
    PackEntry entry = about.entry;
    entry.hash = input.head.hash;
    entry.whole = input.name.whole;
    entry.rated = rated;
    entry.stage = input.head.stage;
    entry.scene = input.scene;
    entry.variant = variant;
    void *blob;
    size_t size;
    gcn_shader_serialize(shader, &blob, &size);
    entry.blob_at = out.add(blob, size, 16);
    entry.blob_size = (uint32_t)size;
    gcn_free(blob);
    const Bytes code = about.code ? code_named(folder, about.code, false).dksh : Bytes(), fast = about.fast ? code_named(folder, about.fast, true).dksh : Bytes();
    entry.code_at = out.add_code(code);
    entry.code_size = (uint32_t)code.size();
    entry.fast_at = out.add_code(fast);
    entry.fast_size = (uint32_t)fast.size();
    out.entries.push_back(entry);
}

void pack_one(const std::filesystem::path &path, uint32_t scene, const std::filesystem::path &folder, std::vector<gcn_shader *> &pool, Output &out, FILE *log, FILE *fresh) {
    Input input = input_of(path);
    input.scene = scene;
    bool shown = !rank_of(scene), rated = settle_rates(input);
    if (served(input, pool)) return;
    std::string why;
    gcn_shader *shader = compile(input, pool, why);
    if (input.other) fprintf(stderr, "%s is not edited: its words are not the expected ones\n", path.stem().c_str());
    if (!shader) {
        fprintf(log, "%s stage %u: %.400s\n", path.stem().c_str(), input.head.stage, why.c_str());
        return;
    }
    const Dish dish = dish_of(input, pool, shader, folder, shown, log, fresh);
    if (shown) show(folder, path.stem().string(), dish);
    pool.push_back(shader);
    gcn_shader_release_code(shader, 1);
    add(out, folder, input, rated, (uint32_t)pool.size() - 1, shader, dish.about);
}

struct Doubts {
    std::map<std::string, std::set<uint64_t>> said;
    uint64_t shader;

    static void hear(void *context, int, const char *message) {
        static const std::regex numbers("0x[0-9a-f]+|[0-9]+");
        Doubts &doubts = *(Doubts *)context;
        doubts.said[std::regex_replace(message, numbers, "#")].insert(doubts.shader);
    }

    void read(const std::filesystem::path &path) {
        std::ifstream file(path);
        std::string message, shaders;
        while (std::getline(file, message) && std::getline(file, shaders)) {
            std::istringstream words(shaders);
            for (uint64_t shader; words >> std::hex >> shader;) said[message].insert(shader);
        }
    }

    void write(const std::filesystem::path &path) const {
        std::ofstream file(path);
        for (const auto &[message, shaders] : said) {
            file << message << "\n" << std::hex;
            for (uint64_t shader : shaders) file << shader << " ";
            file << "\n";
        }
    }
};

struct Scheduled {
    const Group *group;
    size_t cost;
};

int work(const std::vector<Scheduled> &order, const std::filesystem::path &folder, uint32_t part, uint32_t *cursor) {
    constexpr int WARNINGS = 3;
    std::string base = (folder / ("part" + std::to_string(part))).string();
    FILE *log = fopen((base + ".log").c_str(), "w"), *fresh = fopen((base + ".new").c_str(), "w");
    Output out;
    Doubts doubts = {};
    gcn_set_log_level(WARNINGS);
    gcn_set_log_callback(Doubts::hear, &doubts);
    uam::init();
    if (!uam_flags().empty()) uam::setBanjoFlags((unsigned)std::stoul(uam_flags()));
    for (;;) {
        uint32_t idx = __atomic_fetch_add(cursor, 1, __ATOMIC_RELAXED);
        if (idx >= order.size()) break;
        const Group &group = *order[idx].group;
        doubts.shader = std::stoull(group.files.front().stem().string().substr(0, 16), nullptr, 16);
        for (uint32_t scene : scenes_of(group.files.front())) {
            std::vector<gcn_shader *> pool;
            for (const auto &path : group.files) pack_one(path, scene, folder, pool, out, log, fresh);
            for (gcn_shader *shader : pool) gcn_shader_destroy(shader);
        }
    }
    fclose(log);
    fclose(fresh);
    doubts.write(base + ".doubts");
    std::ofstream file(base + ".bin", std::ios::binary);
    uint64_t count = out.entries.size();
    file.write((const char *)&count, sizeof count);
    file.write((const char *)out.entries.data(), (std::streamsize)(count * sizeof(PackEntry)));
    file.write((const char *)out.data.data(), (std::streamsize)out.data.size());
    return 0;
}

struct Piece {
    PackProgram about;
    bool recorded;
    std::vector<PackEntry> entries;
    Bytes plain, packed;
};

uint64_t put(Bytes &to, const Bytes &from, uint64_t at, uint32_t size, std::map<uint64_t, uint64_t> &known) {
    if (!size) return 0;
    auto [place, fresh] = known.try_emplace(at, (to.size() + 15) / 16 * 16);
    if (fresh) to.resize(place->second), to.insert(to.end(), from.begin() + (std::ptrdiff_t)at, from.begin() + (std::ptrdiff_t)(at + size));
    return place->second;
}

void fill(Piece &piece, const std::vector<Bytes> &bodies, const std::vector<uint32_t> &parts) {
    std::map<uint64_t, uint64_t> known;
    piece.plain.resize(piece.entries.size() * sizeof(PackEntry));
    for (size_t k = 0; k < piece.entries.size(); ++k) {
        PackEntry &entry = piece.entries[k];
        const Bytes &body = bodies[parts[k]];
        entry.blob_at = put(piece.plain, body, entry.blob_at, entry.blob_size, known);
        entry.code_at = put(piece.plain, body, entry.code_at, entry.code_size, known);
        entry.fast_at = put(piece.plain, body, entry.fast_at, entry.fast_size, known);
    }
    memcpy(piece.plain.data(), piece.entries.data(), piece.entries.size() * sizeof(PackEntry));
}

struct Phrases {
    static constexpr size_t SAMPLE = 8 << 20, PHRASE = 256, STEP = 128, GRAM = 8;
    std::unordered_map<uint64_t, uint32_t> seen;
    std::vector<const uint8_t *> all;

    static uint64_t gram(const uint8_t *at) {
        uint64_t value;
        memcpy(&value, at, GRAM);
        return value;
    }

    uint64_t worth(const uint8_t *phrase) const {
        uint64_t sum = 0;
        for (size_t at = 0; at + GRAM <= PHRASE; at += 4) sum += seen.at(gram(phrase + at)) - 1;
        return sum;
    }

    explicit Phrases(const std::vector<Piece> &pieces) {
        size_t total = 0;
        for (const Piece &piece : pieces) total += piece.plain.size();
        size_t skip = total / SAMPLE + 1;
        for (size_t k = 0; k < pieces.size(); k += skip) {
            if (rank_of(pieces[k].about.scene)) continue;
            const Bytes &plain = pieces[k].plain;
            for (size_t at = 0; at + GRAM <= plain.size(); at += 4) ++seen[gram(&plain[at])];
            for (size_t at = 0; at + PHRASE <= plain.size(); at += STEP) all.push_back(&plain[at]);
        }
    }

    Bytes best(size_t room) {
        std::priority_queue<std::pair<uint64_t, size_t>> queue;
        for (size_t number = 0; number < all.size(); ++number) queue.push({worth(all[number]), number});
        std::vector<const uint8_t *> chosen;
        while (!queue.empty() && (chosen.size() + 1) * PHRASE <= room) {
            size_t number = queue.top().second;
            const uint8_t *phrase = all[number];
            queue.pop();
            uint64_t now = worth(phrase);
            if (!queue.empty() && now < queue.top().first) {
                queue.push({now, number});
                continue;
            }
            chosen.push_back(phrase);
            for (size_t at = 0; at + GRAM <= PHRASE; at += 4) seen[gram(phrase + at)] = 1;
        }
        Bytes result;
        for (auto phrase = chosen.rbegin(); phrase != chosen.rend(); ++phrase) result.insert(result.end(), *phrase, *phrase + PHRASE);
        return result;
    }
};

void squeeze(Piece &piece, const Bytes &dictionary, LZ4_streamHC_t *stream) {
    piece.packed.resize((size_t)LZ4_compressBound((int)piece.plain.size()));
    LZ4_resetStreamHC_fast(stream, LZ4HC_CLEVEL_MAX);
    LZ4_loadDictHC(stream, (const char *)dictionary.data(), (int)dictionary.size());
    int size = LZ4_compress_HC_continue(stream, (const char *)piece.plain.data(), (char *)piece.packed.data(), (int)piece.plain.size(), (int)piece.packed.size());
    piece.packed.resize((size_t)size);
}

std::vector<Piece> pieces_of(const std::filesystem::path &folder, uint32_t parts, const Groups &groups, std::vector<Bytes> &bodies) {
    std::vector<std::pair<PackEntry, uint32_t>> entries;
    for (uint32_t part = 0; part < parts; ++part) {
        Bytes data = read(folder / ("part" + std::to_string(part) + ".bin"));
        uint64_t count;
        memcpy(&count, data.data(), 8);
        for (uint64_t k = 0; k < count; ++k) {
            PackEntry entry;
            memcpy(&entry, &data[8 + k * sizeof entry], sizeof entry);
            entries.push_back({entry, part});
        }
        bodies.emplace_back(data.begin() + (std::ptrdiff_t)(8 + count * sizeof(PackEntry)), data.end());
    }
    std::stable_sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) {
        auto order = [](const PackEntry &entry) { return std::tuple(entry.whole, entry.stage, rank_of(entry.scene), entry.variant); };
        return order(a.first) < order(b.first);
    });
    std::vector<Piece> pieces;
    for (size_t k = 0; k < entries.size();) {
        const PackEntry first = entries[k].first;
        Piece &piece = pieces.emplace_back();
        std::vector<uint32_t> from;
        for (; k < entries.size() && entries[k].first.whole == first.whole && entries[k].first.stage == first.stage && entries[k].first.scene == first.scene; ++k) piece.entries.push_back(entries[k].first), from.push_back(entries[k].second);
        fill(piece, bodies, from);
        const Group &group = groups.at({first.whole, first.stage});
        piece.recorded = group.recorded;
        piece.about = {first.hash, first.whole, 0, first.stage, (uint32_t)piece.entries.size(), 0, (uint32_t)piece.plain.size(), group.recorded ? group.levels & ~PACK_RARE : group.levels, first.scene};
    }
    std::sort(pieces.begin(), pieces.end(), [](const Piece &a, const Piece &b) {
        auto order = [](const Piece &piece) { return std::tuple(std::popcount(piece.about.levels), piece.about.levels, rank_of(piece.about.scene), piece.about.whole, piece.about.stage); };
        return order(a) < order(b);
    });
    return pieces;
}

uint32_t kept_with(uint32_t mask, size_t levels) {
    size_t users = (size_t)std::popcount(mask & ~PACK_RARE);
    return users && users * 2 >= levels ? 0 : mask;
}

std::map<std::pair<uint64_t, uint32_t>, const Bytes *> first_scenes(const std::vector<Piece> &pieces) {
    std::map<std::pair<uint64_t, uint32_t>, const Bytes *> found;
    for (const Piece &piece : pieces)
        if (piece.about.scene == scene_sizes[0]) found[{piece.about.whole, piece.about.stage}] = &piece.plain;
    return found;
}

void squeeze_all(std::vector<Piece> &pieces, const Bytes &dictionary, uint32_t parts) {
    const auto first = first_scenes(pieces);
    std::atomic<size_t> next = 0;
    auto turn = [&] {
        LZ4_streamHC_t *stream = LZ4_createStreamHC();
        for (size_t k; (k = next++) < pieces.size();) squeeze(pieces[k], rank_of(pieces[k].about.scene) ? *first.at({pieces[k].about.whole, pieces[k].about.stage}) : dictionary, stream);
        LZ4_freeStreamHC(stream);
    };
    std::vector<std::thread> threads;
    for (uint32_t part = 0; part < parts; ++part) threads.emplace_back(turn);
    for (std::thread &thread : threads) thread.join();
}

void write(const std::filesystem::path &path, std::vector<Piece> &pieces, const Levels &levels, uint32_t parts) {
    PackHead head = {PACK_MARK, sizeof(PackEntry), (uint32_t)pieces.size(), 0, 0, 0, {}, {}, scene_sizes[0], 0};
    Bytes dictionary = Phrases(pieces).best(PACK_DICTIONARY);
    head.dictionary = (uint32_t)dictionary.size();
    snprintf(head.maker, sizeof head.maker, "%s-%08zx", gcn_shader_cache_id(), std::hash<std::string>{}(std::string(uam_version) + wide_version + bare_version + rest_version + shared_version + ordered_version) & 0xFFFFFFFF);
    for (size_t k = 0; k < levels.names.size(); ++k) snprintf(head.levels[k], sizeof head.levels[k], "%s", levels.names[k].c_str());
    uint64_t at = sizeof head + pieces.size() * sizeof(PackProgram) + dictionary.size();
    size_t good = 0;
    squeeze_all(pieces, dictionary, parts);
    for (Piece &piece : pieces) {
        piece.about.at = at;
        piece.about.packed = (uint32_t)piece.packed.size();
        at += piece.packed.size();
        head.variants += piece.entries.size();
        for (const PackEntry &entry : piece.entries) good += entry.code_size > 0;
    }
    head.bytes = at;
    std::ofstream file(path, std::ios::binary);
    file.write((const char *)&head, sizeof head);
    for (const Piece &piece : pieces) {
        PackProgram about = piece.about;
        about.levels = kept_with(about.levels, levels.names.size());
        file.write((const char *)&about, sizeof about);
    }
    file.write((const char *)dictionary.data(), (std::streamsize)dictionary.size());
    for (const Piece &piece : pieces) file.write((const char *)piece.packed.data(), (std::streamsize)piece.packed.size());
    printf("%s: %zu of %llu shaders compiled, %zu programs, %llu KB\n", path.filename().c_str(), good, (unsigned long long)head.variants, pieces.size(), (unsigned long long)(at >> 10));
}

void join(const std::filesystem::path &folder, uint32_t parts, const Groups &groups, const Levels &levels, uint32_t near) {
    std::vector<Bytes> bodies;
    std::vector<Piece> pieces = pieces_of(folder, parts, groups, bodies);
    write(folder / "all.bin", pieces, levels, parts);
    std::erase_if(pieces, [&](const Piece &piece) { return !piece.recorded && piece.about.levels && !(piece.about.levels & near); });
    write(folder / "shaders.bin", pieces, levels, parts);
}

void tell_fresh(const std::filesystem::path &folder, uint32_t parts) {
    constexpr size_t MOST = 20;
    std::map<std::string, uint32_t> shaders;
    uint32_t variants = 0;
    for (uint32_t part = 0; part < parts; ++part) {
        std::ifstream file(folder / ("part" + std::to_string(part) + ".new"));
        for (std::string shader; file >> shader; ++variants) ++shaders[shader];
    }
    printf("%u variants of %zu shaders were made anew", variants, shaders.size());
    for (const auto &[shader, count] : shaders)
        if (shaders.size() <= MOST) printf(" %s:%u", shader.c_str(), count);
    printf("\n");
}

void tell_doubts(const std::filesystem::path &folder, uint32_t parts) {
    Doubts doubts = {};
    for (uint32_t part = 0; part < parts; ++part) doubts.read(folder / ("part" + std::to_string(part) + ".doubts"));
    doubts.write(folder / "doubts.txt");
    for (const auto &[message, shaders] : doubts.said) printf("a doubt in %zu shaders or more, the first is %016llx: %s\n", shaders.size(), (unsigned long long)*shaders.begin(), message.c_str());
}

void forget_texts(const std::filesystem::path &folder, std::filesystem::file_time_type begun) {
    std::vector<std::filesystem::path> old;
    for (const auto &entry : std::filesystem::directory_iterator(folder))
        if (entry.last_write_time() < begun) old.push_back(entry.path());
    for (const auto &path : old) std::filesystem::remove(path);
}

}

int main(int count, char **arguments) {
    constexpr int WHOLE_GAME = 7;
    std::filesystem::path folder = arguments[1];
    uint32_t parts = (uint32_t)atoi(arguments[2]);
    std::filesystem::create_directories(folder / "glsl");
    std::filesystem::create_directories(folder / "cache");
    std::filesystem::create_directories(folder / "dishes");
    const auto begun = std::filesystem::file_time_type::clock::now();
    std::filesystem::path recorded = arguments[3], foreseen = arguments[4];
    Levels levels;
    Groups groups;
    std::set<uint64_t> names;
    levels.read(foreseen / "levels.txt");
    read_own_texts(arguments[6]);
    gather(recorded, levels, true, groups, names);
    gather(foreseen, levels, false, groups, names);
    if (count > WHOLE_GAME) find_lost_texts(names);
    std::vector<Scheduled> order;
    order.reserve(groups.size());
    for (const auto &[program, group] : groups)
        order.push_back({&group, group.files.size() * scenes_of(group.files.front()).size()});
    std::stable_sort(order.begin(), order.end(), [](const Scheduled &a, const Scheduled &b) { return a.cost > b.cost; });
    void *shared = mmap(nullptr, sizeof(uint32_t), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) return perror("mmap"), 1;
    uint32_t *cursor = static_cast<uint32_t *>(shared);
    *cursor = 0;
    std::vector<pid_t> children;
    children.reserve(parts);
    bool failed = false;
    for (uint32_t part = 0; part < parts; ++part) {
        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            failed = true;
            break;
        }
        if (pid == 0) _exit(work(order, folder, part, cursor));
        children.push_back(pid);
    }
    for (pid_t pid : children) {
        int status = 0;
        pid_t done;
        do {
            done = waitpid(pid, &status, 0);
        } while (done < 0 && errno == EINTR);
        if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) failed = true;
    }
    munmap(shared, sizeof(uint32_t));
    if (failed) return fprintf(stderr, "a worker stopped, see the logs\n"), 1;
    forget_texts(folder / "glsl", begun);
    tell_fresh(folder, parts);
    tell_doubts(folder, parts);
    join(folder, parts, groups, levels, levels.mask_of(arguments[5]));
    return 0;
}
