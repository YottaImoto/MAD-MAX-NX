#include "stand.h"

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>

namespace {

constexpr u32 PAGE = 12, WORDS = 1u << (PAGE - 2), SLOT_BITS = 5, SHOWN = 60, SAMPLES = 6, REACH = 2;
constexpr u64 COARSE_MOST = 4 << 20, QUIET_FRAMES = 8, READS_MOST = 16 << 20;

struct Call {
    CallEngine engine;
    u64 hash, number;
    u32 waits, wholes, last_wait, frame, data, pictures;
};

struct Seen {
    u32 writer, reader, other;
};

struct Wait {
    bool whole;
    u64 guards;
    std::string sample;
};

struct Pair {
    u64 words, times, apart[REACH + 1], by_light;
    u32 last, near;
    bool light;
    std::vector<std::string> samples;
};

struct Read {
    const u32 *at;
    u32 value, call;
};

struct Changed {
    u64 words, times;
    u32 last;
    std::vector<std::string> samples;
};

typedef std::tuple<u32, u32, u64, u32, u64, bool> PairName;
enum Kind { READ_OF_WRITTEN, WRITE_OF_WRITTEN, WRITE_OF_READ, COMMANDS_OF_WRITTEN };

const u64 frames = knob("STAND_WAITS", 0), busy = knob("STAND_DUMP_BUSY", 150), deaf = knob("STAND_SKIP_AFTER", 0), sticky = knob("STAND_KEEP_AFTER", 0);
std::unordered_map<u64, std::unique_ptr<std::array<Seen, WORDS>>> memory;
std::unordered_map<const u8 *, Seen> pictures;
std::vector<Call> calls;
std::vector<Wait> waits;
std::map<PairName, Pair> pairs;
std::vector<Read> reads;
std::map<u64, Changed> changes;
u64 reads_lost, reads_checked;
u64 frame, forgotten, held, begun, lights, coarse_calls, old_reads, data_dropped, pictures_dropped;
u32 passed, wholes, last_wait, slot, dropped_data, dropped_pictures;
bool over = !frames, coarse, exact;

const char *engine_name(u32 engine) {
    static const char *const names[] = {"compute", "draw", "copy", "upload", "clear", "commands"};
    return names[engine];
}

const char *kind_name(u32 kind) {
    static const char *const names[] = {"reads what was written", "writes over what was written", "writes over what was read", "is told by what was written"};
    return names[kind];
}

std::string call_name(const Call &call) {
    char text[80];
    snprintf(text, sizeof text, "%s %016llx #%llu", engine_name(call.engine), call.hash, call.number);
    return text;
}

void forget(void) {
    memory.clear(), pictures.clear(), pairs.clear(), reads.clear(), changes.clear();
    reads_lost = reads_checked = 0;
    calls.assign(1, {}), waits.assign(1, {});
    passed = wholes = last_wait = dropped_data = dropped_pictures = 0, lights = coarse_calls = old_reads = data_dropped = pictures_dropped = 0;
}

void old_read(const Call &first, const Call &second, bool picture, const void *at) {
    bool shader = second.engine == CALL_COMPUTE_JOB || second.engine == CALL_DRAWING;
    if (!shader || first.waits == second.waits || (picture ? first.pictures != second.pictures : first.data != second.data)) return;
    static u32 last;
    if (old_reads++ && last == (u32)calls.size()) return;
    last = (u32)calls.size();
    trouble("old", "%s reads %s at %p, %s wrote it, and no wait between them dropped the cache", call_name(second).c_str(), picture ? "a picture" : "memory", at, call_name(first).c_str());
}

void meet(Kind kind, u32 past, u32 now, const void *at, bool picture) {
    u32 index = past >> SLOT_BITS, me = now >> SLOT_BITS;
    if (!past || index == me) return;
    const Call &first = calls[index], &second = calls[me];
    if (kind == READ_OF_WRITTEN && begun) old_read(first, second, picture, at);
    u32 between = kind == COMMANDS_OF_WRITTEN ? second.wholes - first.wholes : second.waits - first.waits;
    if (between > REACH) return;
    Pair &pair = pairs[{kind, first.engine, first.hash, second.engine, second.hash, coarse}];
    ++pair.words;
    bool light = between == 1 && kind != COMMANDS_OF_WRITTEN && !waits[second.last_wait].whole;
    if (pair.last == me && between >= pair.near) return;
    if (pair.last == me) --pair.times, --pair.apart[pair.near], pair.by_light -= pair.light;
    pair.last = me, pair.near = between, pair.light = light;
    ++pair.times;
    ++pair.apart[between];
    pair.by_light += light;
    char text[300];
    snprintf(text, sizeof text, "%s, buffer %u, then %s, buffer %u, frame %u, at %p, %s", call_name(first).c_str(), past & 31, call_name(second).c_str(), now & 31, second.frame, at, between ? light ? "one light wait" : between == 1 ? "one whole wait" : "two waits" : "NO WAIT");
    if (!between ? pair.samples.size() < SAMPLES : pair.samples.empty()) pair.samples.push_back(text);
    if (between != 1 || kind == COMMANDS_OF_WRITTEN) return;
    Wait &wait = waits[second.last_wait];
    if (!wait.guards++) wait.sample = text;
}

void touch(Seen &seen, bool write, bool commands, const void *at, bool picture = false) {
    u32 now = (u32)(calls.size() - 1) << SLOT_BITS | (slot & 31);
    if (!write) {
        meet(commands ? COMMANDS_OF_WRITTEN : READ_OF_WRITTEN, seen.writer, now, at, picture);
        if (exact && seen.reader >> SLOT_BITS != now >> SLOT_BITS && seen.writer >> SLOT_BITS != now >> SLOT_BITS) reads.size() < READS_MOST ? reads.push_back({(const u32 *)at, *(const u32 *)at, now}) : (void)++reads_lost;
        if (seen.reader >> SLOT_BITS != now >> SLOT_BITS) seen.other = seen.reader;
        seen.reader = now;
        return;
    }
    meet(WRITE_OF_WRITTEN, seen.writer, now, at, picture);
    meet(WRITE_OF_READ, seen.reader >> SLOT_BITS == now >> SLOT_BITS ? seen.other : seen.reader, now, at, picture);
    seen.writer = now;
}

void touch_bytes(const u8 *at, u64 size, bool write, bool commands) {
    static u64 last = ~0ull;
    static std::array<Seen, WORDS> *page;
    static size_t pages;
    for (u64 word = (u64)at & ~3ull, end = (u64)at + size; word < end; word += 4) {
        if (word >> PAGE != last || pages != memory.size()) {
            auto &found = memory[word >> PAGE];
            if (!found) found = std::make_unique<std::array<Seen, WORDS>>();
            page = found.get(), last = word >> PAGE, pages = memory.size();
        }
        touch((*page)[word >> 2 & (WORDS - 1)], write, commands, (const void *)word);
    }
}

std::string list_path(void) { return std::string(getenv("STAND_FOLDER") ?: "out/stand") + "/waits.txt"; }

std::string pair_text(const PairName &name, const Pair &pair) {
    const auto &[kind, first, first_hash, second, second_hash, rough] = name;
    char text[300];
    snprintf(text, sizeof text, "STAND PAIR %s %016llx then %s %016llx %s%s: %llu times, no wait %llu, one wait %llu, of them light %llu, two %llu\n", engine_name(first), first_hash, engine_name(second), second_hash, kind_name(kind), rough ? " (by size)" : "", pair.times, pair.apart[0], pair.apart[1], pair.by_light, pair.apart[2]);
    std::string all = text;
    for (const std::string &sample : pair.samples) all += "    " + sample + "\n";
    return all;
}

void pairs_print(void) {
    std::vector<const std::pair<const PairName, Pair> *> list;
    for (const auto &one : pairs) list.push_back(&one);
    std::sort(list.begin(), list.end(), [](auto a, auto b) { return std::tuple(a->second.apart[0], a->second.by_light) > std::tuple(b->second.apart[0], b->second.by_light); });
    FILE *file = fopen(list_path().c_str(), "w");
    u64 rough = 0, sure = 0;
    for (const auto *one : list) {
        std::string text = pair_text(one->first, one->second);
        fputs(text.c_str(), file);
        if (!one->second.apart[0]) continue;
        std::get<5>(one->first) ? ++rough : ++sure;
        if (rough + sure <= SHOWN) host_log(text.data(), text.size());
    }
    for (size_t k = 1; k < waits.size(); ++k)
        if (waits[k].guards) fprintf(file, "WAIT %zu, %s, holds %llu meetings apart: %s\n", k, waits[k].whole ? "whole" : "light", waits[k].guards, waits[k].sample.c_str());
    fclose(file);
    say("STAND WAITS: %zu pairs of shaders meet in memory, %llu of them somewhere without a wait, %llu more only by the size of a buffer, not by what is read; all are in %s", pairs.size(), sure, rough, list_path().c_str());
}

void finish(void) {
    over = true;
    u64 needed = 0, needed_light = 0;
    for (const Wait &wait : waits) needed += wait.guards != 0, needed_light += wait.guards && !wait.whole;
    say("STAND WAITS: frames %llu to %llu, %zu calls, %zu waits, %llu of them light; %llu waits are the only thing between two calls that meet, %llu of those light; %llu ranges were taken by the size of a buffer", begun, frames_shown, calls.size() - 1, waits.size() - 1, lights, needed, needed_light, coarse_calls);
    say("STAND CACHES: the data was dropped %llu times, the pictures %llu times; %llu words read from a cache with the old bytes", data_dropped, pictures_dropped, old_reads);
    pairs_print();
    say("STAND READS: %llu words read by compute were looked at again when their batch was over, %llu were left out; %zu shaders had their memory changed by the processor meanwhile", reads_checked, reads_lost, changes.size());
    for (const auto &[hash, changed] : changes) {
        say("STAND CHANGED %016llx: %llu times, %llu words", hash, changed.times, changed.words);
        for (const std::string &sample : changed.samples) say("    %s", sample.c_str());
    }
    forget();
}

}

bool waits_watched(void) { return !over; }

void waits_call(CallEngine engine, u64 hash, u64 number) {
    if (over) return;
    if (calls.empty()) forget();
    if (begun && frames_shown - begun >= frames) return finish();
    if (!begun && frame != frames_shown) {
        if (held < busy / 4 && frames_shown - forgotten >= QUIET_FRAMES) forgotten = frames_shown, forget();
        frame = frames_shown, held = 0;
    }
    held += engine == CALL_COMPUTE_JOB;
    if (!begun && held >= busy) begun = frames_shown, say("STAND WAITS: reads and writes are followed from frame %llu", begun);
    calls.push_back({engine, hash, number, passed, wholes, last_wait, (u32)(frames_shown - (begun ? begun : frames_shown)), dropped_data, dropped_pictures});
    slot = 31, coarse = false;
}

void waits_wait(bool whole) {
    if (over || calls.empty()) return;
    waits.push_back({whole, 0, {}});
    if (deaf && calls.back().hash == deaf) return;
    last_wait = (u32)waits.size() - 1;
    ++passed, wholes += whole, lights += !whole;
}

void waits_drop(bool data, bool pictures) {
    if (over || calls.empty() || (sticky && calls.back().hash == sticky)) return;
    dropped_data += data, dropped_pictures += pictures;
    data_dropped += data, pictures_dropped += pictures;
}

void waits_touch(const u8 *at, u32 size, bool write, u32 buffer) {
    slot = buffer, exact = !write;
    touch_bytes(at, size, write, false);
    exact = false;
}

void waits_fence(void) {
    if (over || calls.empty()) return;
    for (const Read &read : reads) {
        if (*(const volatile u32 *)read.at == read.value) continue;
        u64 word = (u64)read.at;
        if ((*memory[word >> PAGE])[word >> 2 & (WORDS - 1)].writer > read.call) continue;
        const Call &call = calls[read.call >> SLOT_BITS];
        Changed &changed = changes[call.hash];
        ++changed.words;
        if (changed.last == read.call >> SLOT_BITS) continue;
        changed.last = read.call >> SLOT_BITS, ++changed.times;
        char text[200];
        snprintf(text, sizeof text, "%s read buffer %u, %p, as %#x, and it was %#x before the batch was over, frame %u", call_name(call).c_str(), read.call & 31, read.at, read.value, *read.at, call.frame);
        if (changed.samples.size() < SAMPLES) changed.samples.push_back(text);
    }
    reads_checked += reads.size();
    reads.clear();
}

void waits_range(u64 at, u64 size, bool write, u32 buffer, bool rough) {
    if (over || !size) return;
    slot = buffer, coarse = rough;
    coarse_calls += rough;
    size = std::min(size, COARSE_MOST);
    if (const u8 *cpu = cpu_of(at, size)) touch_bytes(cpu, size, write, calls.back().engine == CALL_COMMANDS);
    coarse = false;
}

void waits_picture(u64 at, bool write, bool loaded) {
    if (over) return;
    slot = 31;
    if (const u8 *cpu = cpu_of(at, 1)) touch(pictures[cpu], write, false, cpu, !loaded);
}
