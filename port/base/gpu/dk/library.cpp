#include "library.h"

#include <algorithm>
#include <fcntl.h>
#include <memory>
#include <new>
#include <numeric>
#include <string.h>
#include <unistd.h>
#include <unordered_map>

#include "../../third_party/lz4/lz4.h"
#include "../../runtime/long_frame.h"
#include "../pm4/render.h"
#include "gcn_recompiler.h"
#include "memory_switch.h"

extern "C" {
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void stop(const char *format, ...) __attribute__((format(printf, 1, 2)));
void lock_take(u32 *word);
void lock_give(u32 *word);
}

namespace {

constexpr u32 SHELVES = 2, GAP = 32 << 10, PIECE = 1 << 20, ALWAYS = PACK_LEVELS, NOTHING = PACK_LEVELS + 1;
constexpr u64 OPENING = 1 << 20;

struct Shelf {
    u32 level = NOTHING;
    u64 used = 0, size = 0;
    std::unique_ptr<u8[]> data;
    std::unordered_map<const PackProgram *, u64> places;
};

struct Pack {
    int file = -1;
    PackHead head = {};
};

Pack pack;
std::vector<PackProgram> programs;
std::vector<u8> dictionary;
std::vector<u32> by_whole, by_name;
Shelf always, shelves[SHELVES];
u32 guard, asked, wanted = NOTHING, reading = NOTHING;
bool ready;
u64 reading_asked, late_count, late_bytes, late_time;

u32 scene_now(void) { return __atomic_load_n(&gpu_scene, __ATOMIC_ACQUIRE); }

bool fits(const PackProgram &program, u32 scene) { return !program.scene || program.scene == scene; }

template <u64 PackProgram::*key>
void sort(std::vector<u32> &order) {
    order.resize(programs.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [](u32 a, u32 b) { return programs[a].*key < programs[b].*key; });
}

template <u64 PackProgram::*key>
std::vector<const PackProgram *> matching(const std::vector<u32> &order, u64 wanted, u32 stage) {
    std::vector<const PackProgram *> found;
    auto at = std::lower_bound(order.begin(), order.end(), wanted, [](u32 one, u64 value) { return programs[one].*key < value; });
    for (; at != order.end() && programs[*at].*key == wanted; ++at)
        if (programs[*at].stage == stage && fits(programs[*at], scene_now())) found.push_back(&programs[*at]);
    return found;
}

void read_at(u64 at, void *out, u64 size) {
    if (host_read_at(pack.file, out, size, (int64_t)at) != (int64_t)size) stop("cannot read %llu KB of shaders at %#llx", size >> 10, at);
    beside(BESIDE_READ, size);
}

Pack opened(const char *path) {
    Pack found;
    found.file = open(path, O_RDONLY);
    if (found.file < 0) return found;
    bool good = host_read_at(found.file, &found.head, sizeof found.head, 0) == sizeof found.head && found.head.mark == PACK_MARK && found.head.entry_size == sizeof(PackEntry);
    u64 size = (u64)lseek(found.file, 0, SEEK_END);
    if (good && size == found.head.bytes) return found;
    if (good) say("shaders: %s is cut short, %llu of %llu KB", path, size >> 10, found.head.bytes >> 10);
    else say("shaders: %s has another layout, this program reads entries of " PACK_TEXT(PACK_ENTRY) " bytes", path);
    close(found.file);
    return Pack();
}

void choose_pack(void) {
    const char *inside = switch_shader_file(), *beside = switch_library_file();
    pack = opened(inside);
    if (pack.file < 0) stop("no shaders at %s", inside);
    const char *id = gcn_shader_cache_id();
    if (strncmp(pack.head.maker, id, strlen(id))) stop("%s is from another build", inside);
    Pack whole = opened(beside);
    if (whole.file < 0) return say("shaders: no whole set at %s, taking the small one from the program", beside);
    if (memcmp(whole.head.maker, pack.head.maker, sizeof whole.head.maker)) {
        say("shaders: %s is from another build, taking the small set from the program", beside);
        close(whole.file);
        return;
    }
    close(pack.file);
    pack = whole;
    say("shaders: the whole set from %s", beside);
}

const char *name_of(u32 level) { return level == ALWAYS ? "of every level" : pack.head.levels[level]; }

bool shelf_fill(Shelf &shelf, u32 level, u32 scene) {
    std::vector<const PackProgram *> members;
    for (const PackProgram &program : programs)
        if ((fits(program, scene) || program.scene == pack.head.scene) && (level == ALWAYS ? !program.levels : program.levels >> level & 1)) members.push_back(&program), shelf.size += program.packed;
    shelf.level = level;
    std::unique_ptr<u8[]> piece(new (std::nothrow) u8[PIECE + GAP]);
    shelf.data.reset(new (std::nothrow) u8[shelf.size]);
    if (!piece || !shelf.data) {
        say("shaders: no memory for %llu KB of the level %s, its programs will be read one by one", shelf.size >> 10, name_of(level));
        shelf.data.reset();
        shelf.size = 0;
        return false;
    }
    u64 filled = 0;
    for (size_t first = 0; first < members.size();) {
        u64 from = members[first]->at, end = from + members[first]->packed;
        size_t last = first + 1;
        for (; last < members.size() && members[last]->at - end <= GAP && members[last]->at + members[last]->packed - from <= PIECE; ++last) end = members[last]->at + members[last]->packed;
        read_at(from, piece.get(), end - from);
        for (; first < last; ++first) {
            memcpy(&shelf.data[filled], &piece[members[first]->at - from], members[first]->packed);
            shelf.places[members[first]] = filled;
            filled += members[first]->packed;
        }
    }
    return true;
}

u32 level_take(Shelf **place) {
    lock_take(&guard);
    u32 level = reading = wanted;
    wanted = NOTHING;
    reading_asked = host_now();
    Shelf old;
    if (level != NOTHING) {
        *place = std::min_element(shelves, shelves + SHELVES, [](const Shelf &a, const Shelf &b) { return a.used < b.used; });
        old = std::move(**place);
        **place = Shelf();
    }
    lock_give(&guard);
    return level;
}

void level_read(Shelf *place, u32 level) {
    for (bool placed = false; !placed;) {
        u64 began = host_now();
        u32 scene = scene_now();
        Shelf fresh;
        bool good = shelf_fill(fresh, level, scene);
        if (good) say("shaders: level %s, %zu programs, %llu KB read in %llu ms", name_of(level), fresh.places.size(), fresh.size >> 10, (host_now() - began) / 1000000);
        lock_take(&guard);
        placed = scene == scene_now();
        fresh.used = reading_asked;
        if (placed) *place = std::move(fresh), reading = NOTHING;
        lock_give(&guard);
    }
}

void reader(void *unused) {
    for (;;) {
        u32 seen = __atomic_load_n(&asked, __ATOMIC_ACQUIRE);
        Shelf *place;
        u32 level = level_take(&place);
        if (level == NOTHING) host_wait(&asked, seen, HOST_FOREVER);
        else level_read(place, level);
    }
}

u32 level_of(const char *path) {
    const char *slash = strrchr(path, '/'), *name = slash ? slash + 1 : path;
    for (u32 level = 0; level < PACK_LEVELS && pack.head.levels[level][0]; ++level) {
        size_t length = strlen(pack.head.levels[level]);
        if (!strncmp(name, pack.head.levels[level], length) && (name[length] == '.' || name[length] == '-')) return level;
    }
    return NOTHING;
}

bool on_shelf(const PackProgram *program, u8 *out) {
    for (const Shelf *shelf : {&always, &shelves[0], &shelves[1]}) {
        auto place = shelf->places.find(program);
        if (place == shelf->places.end()) continue;
        memcpy(out, &shelf->data[place->second], program->packed);
        return true;
    }
    return false;
}

}

void library_start(void) {
    choose_pack();
    programs.resize(pack.head.programs);
    dictionary.resize(pack.head.dictionary);
    read_at(sizeof pack.head, programs.data(), programs.size() * sizeof(PackProgram));
    read_at(sizeof pack.head + programs.size() * sizeof(PackProgram), dictionary.data(), dictionary.size());
    sort<&PackProgram::whole>(by_whole);
    sort<&PackProgram::hash>(by_name);
    shelf_fill(always, ALWAYS, scene_now());
    if (!host_thread_start(reader, NULL, 256 << 10, "shader reader", HOST_PRIORITY_WORKER, HOST_ANY_CORE)) stop("cannot start the shader reader");
    say("shaders: %llu variants of %u programs, %zu of them always in memory, %llu KB", pack.head.variants, pack.head.programs, always.places.size(), always.size >> 10);
    __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
}

const PackProgram *library_find(u64 whole, u32 stage) {
    std::vector<const PackProgram *> found = matching<&PackProgram::whole>(by_whole, whole, stage);
    return found.empty() ? nullptr : found[0];
}

std::vector<const PackProgram *> library_similar(u64 hash, u32 stage) { return matching<&PackProgram::hash>(by_name, hash, stage); }

static const PackProgram *first_scene(const PackProgram *program) {
    if (!program->scene || program->scene == pack.head.scene) return nullptr;
    auto at = std::lower_bound(by_whole.begin(), by_whole.end(), program->whole, [](u32 one, u64 value) { return programs[one].whole < value; });
    while (programs[*at].stage != program->stage || programs[*at].scene != pack.head.scene) ++at;
    return &programs[*at];
}

std::vector<u8> library_take(const PackProgram *program) {
    std::vector<u8> packed(program->packed), plain(program->plain);
    lock_take(&guard);
    bool found = on_shelf(program, packed.data());
    lock_give(&guard);
    if (!found) {
        u64 began = host_now();
        read_at(program->at, packed.data(), packed.size());
        late_time += host_now() - began;
        late_bytes += packed.size();
        ++late_count;
    }
    const PackProgram *first = first_scene(program);
    const std::vector<u8> like = first ? library_take(first) : std::vector<u8>();
    const std::vector<u8> &known = first ? like : dictionary;
    int size = LZ4_decompress_safe_usingDict((const char *)packed.data(), (char *)plain.data(), (int)packed.size(), (int)plain.size(), (const char *)known.data(), (int)known.size());
    if (size != (int)plain.size()) stop("shader %016llx is broken in the pack", program->hash);
    return plain;
}

extern "C" void render_archive_read(const char *path, u64 at) {
    if (at < OPENING || !__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) return;
    u32 level = level_of(path);
    if (level == NOTHING) return;
    lock_take(&guard);
    bool known = level == reading || level == wanted;
    if (level == reading) reading_asked = host_now();
    for (Shelf &shelf : shelves)
        if (shelf.level == level) shelf.used = host_now(), known = true;
    if (!known) wanted = level;
    lock_give(&guard);
    if (known) return;
    __atomic_add_fetch(&asked, 1, __ATOMIC_RELEASE);
    host_wake(&asked, false);
}

void library_scene(void) {
    for (Shelf *shelf : {&always, &shelves[0], &shelves[1]}) {
        lock_take(&guard);
        u32 level = shelf->level;
        lock_give(&guard);
        if (level == NOTHING) continue;
        Shelf fresh;
        shelf_fill(fresh, level, scene_now());
        lock_take(&guard);
        if (shelf->level == level) fresh.used = shelf->used, std::swap(*shelf, fresh);
        lock_give(&guard);
    }
}

void library_print(void) { say("shaders: read from the card inside a frame: %llu programs, %llu KB, %llu ms", late_count, late_bytes >> 10, late_time / 1000000); }
