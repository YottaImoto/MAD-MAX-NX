#include "stand.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <stdio.h>
#include <string.h>
#include <unordered_map>

namespace {

constexpr u32 LINE = 128, CLEANED = 14, MEMORY_OPERATION = 0xB;
constexpr u32 LOAD_AT = 0x8E3, LOAD_DATA = 0x8E4, SELECTOR = 0x8E0, BIND = 0x900, REGION = 0x582, PICTURES = 0x55D, INDICES = 0x5F2;
constexpr u32 CLEAR_COLOR = 0xE00, CLEAR_DEPTH = 0xE02, DRAW = 0xE06, DRAW_INDEXED = 0xE08, SELECT = 0xE0C, PROGRAM = 0xE0E;
constexpr u32 STAGES = 5, STAGE_ROOM = 416, STAGE_FROM = 16, HANDLES = 40, TEXTURES = 32, BUFFERS = 16;
constexpr u32 COLORS = 0x200, DEPTH = 0x3F8, DEPTH_ON = 0x54E, FINISHED = 0x800;
constexpr u32 MOST_GROUPS = 65535, MOST_SHARED = 48 << 10, MOST_CONSTANTS = 65536, SYNC = 1u << 31;

struct Bound {
    u64 at;
    u32 size, pad;
};

struct Program {
    u32 id, offset, registers;
    bool on;
};

struct Line {
    u64 cleaned;
    u32 words[LINE / 4];
};

u8 driver[STAGE_FROM + STAGES * STAGE_ROOM];
u32 load_at, selected;
bool own_selected;
Program programs[STAGES + 1];
Bound uniforms[STAGES][18];
std::unordered_map<u64, Line> cache;
std::map<const u8 *, u32> written_kinds;
std::mutex kinds_guard;
u64 cleaned, cleaned_at_sync;

const char *stage_name(u32 stage) {
    static const char *const names[] = {"vertex shader", "hull shader", "domain shader", "geometry shader", "pixel shader", "compute shader"};
    return names[stage];
}

void picture_written(u64 at) {
    waits_picture(at, true);
    const u8 *there = cpu_of(at, 1);
    u32 kind = kind_of(at);
    std::lock_guard hold(kinds_guard);
    if (there) written_kinds[there] = kind;
}

void layers_written(u64 at, const u32 *about) {
    constexpr u64 TEXEL = 16, ROWS = 8;
    u64 width = (about[4] & 0xFFFF) + 1, height = (about[5] & 0xFFFF) + 1, layers = (about[5] >> 16 & 0x3FFF) + 1;
    const u8 *from = cpu_of(at, 1);
    if (!from) return;
    u32 kind = kind_of(at);
    std::lock_guard hold(kinds_guard);
    auto one = written_kinds.upper_bound(from), end = written_kinds.lower_bound(from + width * TEXEL * std::max(height, ROWS) * layers);
    while (one != end) one = one->second == kind ? std::next(one) : written_kinds.erase(one);
}

void picture_read(const char *whose, u64 at, u32 width, u32 height, bool loaded = false) {
    waits_picture(at, false, loaded);
    const u8 *there = cpu_of(at, 1);
    u32 kind = kind_of(at);
    std::lock_guard hold(kinds_guard);
    auto written = written_kinds.find(there);
    static u32 told;
    if (written == written_kinds.end() && !strncmp(whose, "copy", 4) && told < 40) ++told, say("STAND: the %s reads the picture %ux%u at %#llx, nobody wrote there", whose, width, height, at);
    if (written != written_kinds.end() && written->second != kind) trouble("kind", "the %s reads the picture %ux%u at %#llx as memory of kind %#x, it was written as kind %#x", whose, width, height, at, kind, written->second);
}

void check_uniform(const char *whose, const Bound &one) {
    if (!one.size) return;
    if (one.at & 255 || one.size > MOST_CONSTANTS) trouble("size", "constants of the %s at %#llx, %u bytes: the address must be a multiple of 256 and the size at most %u", whose, one.at, one.size, MOST_CONSTANTS);
    check_range("constants", one.at, one.size);
    waits_range(one.at, one.size, false, 30, true);
}

void check_picture(const char *whose, u32 handle, bool stored, bool read) {
    const u32 *about = (const u32 *)cpu_of(address_of(TO_3D, PICTURES) + (handle & 0xFFFFF) * 32ull, 32);
    if (!about) return trouble("address", "the %s wants picture %u, which is outside the list", whose, handle & 0xFFFFF);
    u64 at = (u64)(about[2] & 0xFFFF) << 32 | about[1];
    Mapping where;
    if (!mapping_of(at, &where)) trouble("address", "the %s reads picture %u at %#llx, which the GPU was never given", whose, handle & 0xFFFFF, at);
    if (read) picture_read(whose, at, (about[4] & 0xFFFF) + 1, (about[5] & 0xFFFF) + 1, stored);
    if (stored && kind_of(at) != NvKind_Generic_16BX2) trouble("kind", "the %s writes to the picture at %#llx, which lies in compressed memory of kind %#x", whose, at, kind_of(at));
    if (stored) picture_written(at), layers_written(at, about);
}

Found check_program(u32 stage, u64 at, u32 given) {
    Found found = program_at(at);
    if (!found.known) trouble("program", "no known program lies at %#llx for the %s", at, stage_name(stage));
    else if (found.registers != given) trouble("program", "%s %016llx was given %u registers and needs %u", stage_name(stage), found.hash, given, found.registers);
    return found;
}

void check_buffers(u32 stage, const Found &found, const u32 *handles, const Bound *buffers) {
    for (u32 k = 0; k < found.buffers && k < BUFFERS; ++k) {
        const Bound &one = buffers[k];
        if (one.size != ~0u) check_range("a buffer", one.at, one.size);
        if (stage != STAGES && one.size != ~0u) waits_range(one.at, one.size, false, k, true);
        if (found.wide >> k & 1 && one.at & 15) trouble("alignment", "%s %016llx reads buffer %u at %#llx sixteen bytes at a time", stage_name(stage), found.hash, k, one.at);
    }
    char whose[40];
    snprintf(whose, sizeof whose, "%s %016llx", stage_name(stage), found.hash);
    for (u32 k = 0; k < found.textures && k < TEXTURES; ++k) check_picture(whose, handles[k], false, true);
    bool again = found.pictures && stage == STAGES && rereads(found);
    for (u32 k = 0; k < found.pictures && k < HANDLES - TEXTURES; ++k) check_picture(whose, handles[TEXTURES + k], true, again);
}

void check_target(const char *what, u64 at) {
    Mapping where;
    if (!mapping_of(at, &where)) trouble("address", "%s lies at %#llx, which the GPU was never given", what, at);
    picture_written(at);
}

void check_targets(void) {
    for (u32 k = 0; k < 8; ++k)
        if (registers[TO_3D][COLORS + 16 * k + 4]) check_target("a color target", address_of(TO_3D, COLORS + 16 * k));
    if (registers[TO_3D][DEPTH_ON]) check_target("the depth target", address_of(TO_3D, DEPTH));
}

void check_draw(bool indexed, const std::vector<u32> &values) {
    check_targets();
    for (u32 stage = 0; stage < STAGES; ++stage) {
        if (!programs[stage + 1].on) continue;
        Found found = check_program(stage, address_of(TO_3D, REGION) + programs[stage + 1].offset, programs[stage + 1].registers);
        for (const Bound &one : uniforms[stage]) check_uniform(stage_name(stage), one);
        if (!found.known) continue;
        const u8 *data = driver + STAGE_FROM + stage * STAGE_ROOM;
        check_buffers(stage, found, (const u32 *)data, (const Bound *)(data + HANDLES * 4));
    }
    if (!indexed) return;
    u32 width = 1u << registers[TO_3D][INDICES + 4];
    u64 from = address_of(TO_3D, INDICES) + (u64)values[3] * width;
    if (values[1]) check_range("indices", from, (u64)values[1] * width), waits_range(from, (u64)values[1] * width, false, 29, false);
}

}

u64 drawn_program(void) { return program_at(address_of(TO_3D, REGION) + programs[STAGES].offset).whole; }

void memory_left(const u8 *from, u64 size) {
    std::lock_guard hold(kinds_guard);
    written_kinds.erase(written_kinds.lower_bound(from), written_kinds.lower_bound(from + size));
}

void check_range(const char *what, u64 at, u64 size) {
    Mapping where;
    if (!mapping_of(at, &where)) return trouble("address", "%s at %#llx, %llu bytes: the GPU was never given this address", what, at, size);
    if (size && !cpu_of(at, size)) trouble("size", "%s at %#llx, %llu bytes: longer than its memory (%s)", what, at, size, place_name(at));
}

void check_copy(u32 how, u64 from, u64 to, u32 columns, u32 rows) {
    if (!(how >> 7 & 1)) picture_read(how >> 8 & 1 ? "copy into memory" : "copy into a picture", from, columns, rows);
    if (!(how >> 8 & 1)) picture_written(to);
}

void check_words(const Piece &piece) {
    const u32 *now = (const u32 *)cpu_of(piece.at, piece.count * 4ull);
    for (u32 k = 0; k < piece.sent.size(); ++k) {
        if (now[k] == piece.sent[k]) continue;
        trouble("lists", "a command at %#llx was %#x when it was sent and is %#x when the GPU comes to it", piece.at + k * 4ull, piece.sent[k], now[k]);
        break;
    }
    if (piece.flags & SYNC) cleaned_at_sync = cleaned;
    Mapping where;
    if (!mapping_of(piece.at, &where) || !where.cached) return;
    u64 end = piece.at + piece.count * 4ull;
    for (u64 at = piece.at / LINE * LINE; at < end && at >= where.gpu && at + LINE <= where.gpu + where.size; at += LINE) {
        const u32 *words = (const u32 *)(where.cpu + (at - where.gpu));
        auto [line, fresh] = cache.try_emplace(at);
        bool may_hit = !fresh && line->second.cleaned >= cleaned_at_sync;
        for (u32 k = 0; may_hit && k < LINE / 4; ++k) {
            u64 word = at + k * 4;
            if (word < piece.at || word >= end || line->second.words[k] == words[k]) continue;
            trouble("cache", "the GPU may still have the old command at %#llx in its cache", word);
            break;
        }
        line->second.cleaned = cleaned;
        memcpy(line->second.words, words, LINE);
    }
}

void check_method(u32 subchannel, u32 method, u32 value) {
    if (subchannel == TO_CHANNEL && method == MEMORY_OPERATION && value >> 27 == CLEANED) ++cleaned;
    if (subchannel != TO_3D) return;
    if (method == LOAD_AT) load_at = value;
    if (method >= LOAD_DATA && method < LOAD_DATA + 16) {
        if (own_selected && load_at + 4 <= sizeof driver) memcpy(driver + load_at, &value, 4);
        load_at += 4;
    }
    if (method == SELECTOR) selected = value, own_selected = false;
    if (method >= BIND && method < BIND + STAGES * 8 && (method - BIND) % 8 == 4) {
        Bound &one = uniforms[(method - BIND) / 8][(value >> 4 & 31) % 18];
        one = value & 1 && !own_selected ? Bound{address_of(TO_3D, SELECTOR + 1), selected, 0} : Bound{};
    }
    if (method >= FINISHED && method < FINISHED + (STAGES + 1) * 16 && !(method & 15) && !(value & 1)) programs[(method - FINISHED) / 16].on = false;
}

void check_macro(u32 macro, const std::vector<u32> &values) {
    if (macro == SELECT) load_at = values[0] * 4, own_selected = true;
    if (macro == PROGRAM && values.size() >= 4 && values[0] <= STAGES) programs[values[0]] = {values[1], values[2], values[3], true};
    if (macro == CLEAR_COLOR || macro == CLEAR_DEPTH) check_targets();
    if ((macro == DRAW || macro == DRAW_INDEXED) && values.size() >= 5) check_draw(macro == DRAW_INDEXED, values);
}

void check_job(const u8 *job) {
    const u32 *words = (const u32 *)job;
    u32 x = words[12], y = words[13] & 0xFFFF, z = words[13] >> 16, shared = words[17] & 0x3FFFF, given = words[46] >> 24, valid = words[20] & 0xFF;
    if (!x || !y || !z || x > MOST_GROUPS) trouble("size", "a compute call of %ux%ux%u groups", x, y, z);
    if (shared > MOST_SHARED) trouble("size", "a compute call with %u bytes of shared memory, %u at most", shared, MOST_SHARED);
    for (u32 k = 0; k < 8; ++k)
        if (valid >> k & 1) check_uniform("compute shader", {(u64)(words[30 + 2 * k] & 0xFF) << 32 | words[29 + 2 * k], words[30 + 2 * k] >> 15, 0});
    Found found = check_program(STAGES, address_of(TO_COMPUTE, REGION) + words[8], given);
    if (!found.known) return;
    const u8 *data = job + 0x100 + 160;
    check_buffers(STAGES, found, (const u32 *)data, (const Bound *)(data + HANDLES * 4));
}
