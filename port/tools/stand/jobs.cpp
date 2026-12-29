#include "stand.h"

#include <dlfcn.h>
#include <deque>
#include <map>
#include <stdio.h>
#include <string>
#include <string.h>

#include "shader.h"

namespace {

constexpr u32 SLOT_MOST = 64 << 20, UNIFORM_MOST = 64 << 10;
constexpr u32 REGION = 0x582, SLOTS = 32, REST = 1, BOUND = 16, STORAGE = 0x100 + 160 + 160, UNIFORMS = 0x100 + 32;

struct Tally {
    u64 runs, groups, time;
};

std::map<u64, Tally> tallies;
const ShaderCode *const *codes;
u32 code_count;

bool codes_open(void) {
    void *library = dlopen(getenv("STAND_CODE") ?: "out/stand/code/shaders.dylib", RTLD_NOW);
    if (!library) return trouble("stand", "no code of the compute shaders: %s", dlerror()), false;
    codes = (const ShaderCode *const *)dlsym(library, "shader_codes");
    code_count = *(const u32 *)dlsym(library, "shader_count");
    return true;
}

const ShaderCode *code_for(const Found &found) {
    static const bool ready = codes_open();
    const ShaderCode *plain = nullptr;
    for (u32 k = 0; ready && k < code_count; ++k) {
        if (codes[k]->hash != found.whole || codes[k]->variant != found.variant) continue;
        if (codes[k]->fast == found.fast) return codes[k];
        if (!codes[k]->fast) plain = codes[k];
    }
    return plain;
}

}

bool rereads(const Found &found) {
    if (found.own) return false;
    const ShaderCode *code = code_for(found);
    return code && code->rereads;
}

namespace {

void slots_fill(const u8 *job, u32 count, Job &out) {
    const u64 *rest = count > BOUND ? (const u64 *)cpu_of(((const u64 *)(job + UNIFORMS))[REST], (count - BOUND) * 16ull) : nullptr;
    for (u32 k = 0; k < count && k < SLOTS; ++k) {
        u64 at = 0, size = 0;
        if (k < BOUND) memcpy(&at, job + STORAGE + 16 * k, 8), memcpy(&size, job + STORAGE + 16 * k + 8, 4);
        else if (rest) at = rest[2 * (k - BOUND)], size = rest[2 * (k - BOUND) + 1];
        out.slots[k] = {cpu_of(at, size), at, (u32)size};
    }
    for (u32 k = 0; k < 16; ++k) out.uniforms[k] = cpu_of(((const u64 *)(job + UNIFORMS))[k], 256);
}

Landing landing_of(u64 at) {
    Mapping where;
    return mapping_of(at, &where) ? LANDING_TAKEN : reserved(at) ? LANDING_EMPTY : LANDING_NOBODY;
}

void troubles_tell(u64 hash, const Job &job) {
    for (u32 k = 0; k < SLOTS; ++k) {
        const Trouble &one = job.troubles[k];
        const Slot &slot = job.slots[k];
        if (one.writes)
            trouble("writes", "compute shader %016llx writes past buffer %u: it has %u bytes at %#llx, %llu words went to bytes %llu to %llu, into %s", hash, k, slot.size, slot.gpu, one.writes, one.first_write, one.last_write, place_name(slot.gpu + one.first_write));
        if (one.lost) trouble("address", "compute shader %016llx touches buffer %u at %#llx, which the GPU was never given", hash, k, one.lost_at);
    }
}

}

namespace {

struct Kept {
    std::string name, about, bytes;
    u64 frame;
};

struct Dump {
    const char *folder = getenv("STAND_DUMP");
    u64 busy = knob("STAND_DUMP_BUSY", 150), frames = knob("STAND_DUMP_FRAMES", 3), room = knob("STAND_DUMP_MB", 12000) << 20;
    std::deque<Kept> waiting;
    u64 frame = 0, held = 0, order = 0, begun = 0, written = 0;
    FILE *list = nullptr;
} dump;

void put(std::string &to, const void *from, size_t size) { to.append((const char *)from, size); }

Kept job_keep(const Found &found, const Job &job, const u8 *raw) {
    Kept kept;
    char text[256];
    snprintf(text, sizeof text, "%06llu_%016llx_%u_%s_%u.job", dump.order++, found.whole, found.variant, found.fast ? "fast" : "plain", found.split);
    kept.name = text;
    put(kept.bytes, job.groups, 12);
    for (const Slot &slot : job.slots) {
        u32 size = slot.cpu && slot.size <= SLOT_MOST ? slot.size : 0;
        put(kept.bytes, &size, 4), put(kept.bytes, slot.cpu, size);
    }
    for (u32 k = 0; k < 16; ++k) {
        u32 size = UNIFORM_MOST;
        const u8 *from = nullptr;
        while (size >= 256 && !(from = cpu_of(((const u64 *)(raw + UNIFORMS))[k], size))) size /= 2;
        if (!from) size = 0;
        put(kept.bytes, &size, 4), put(kept.bytes, from, size);
    }
    for (const Slot &slot : job.slots) put(kept.bytes, &slot.gpu, 8);
    snprintf(text, sizeof text, "%s frame %llu groups %u %u %u buffers %u bytes %zu\n", kept.name.c_str(), frames_shown, job.groups[0], job.groups[1], job.groups[2], found.buffers, kept.bytes.size());
    kept.about = text, kept.frame = frames_shown;
    return kept;
}

void kept_write(const Kept &kept) {
    FILE *to = fopen((std::string(dump.folder) + "/" + kept.name).c_str(), "wb");
    if (!to || fwrite(kept.bytes.data(), 1, kept.bytes.size(), to) != kept.bytes.size()) return trouble("stand", "%s was not written", kept.name.c_str());
    fclose(to);
    fputs(kept.about.c_str(), dump.list);
    dump.written += kept.bytes.size();
}

void dump_begin(void) {
    dump.begun = frames_shown;
    dump.list = fopen((std::string(dump.folder) + "/jobs.txt").c_str(), "w");
    say("STAND: the jobs are written from frame %llu, %zu of them came before it was known", frames_shown, dump.waiting.size());
    for (const Kept &kept : dump.waiting) kept_write(kept);
    dump.waiting.clear();
}

void dump_end(void) {
    fclose(dump.list);
    say("STAND: %llu jobs are written, %llu MB", dump.order, dump.written >> 20);
    dump.folder = nullptr;
}

void job_dump(const Found &found, const Job &job, const u8 *raw) {
    if (!dump.folder) return;
    if (dump.begun && (frames_shown - dump.begun >= dump.frames || dump.written >= dump.room)) return dump_end();
    if (!dump.begun && dump.frame != frames_shown) dump.frame = frames_shown, dump.held = 0;
    while (!dump.waiting.empty() && dump.waiting.front().frame + 1 < frames_shown) dump.waiting.pop_front();
    ++dump.held;
    Kept kept = job_keep(found, job, raw);
    if (dump.begun) return kept_write(kept);
    dump.waiting.push_back(std::move(kept));
    if (dump.held >= dump.busy) dump_begin();
}

void job_read(const Found &found, const u8 *raw, Job &job) {
    const u32 *words = (const u32 *)raw;
    job.groups[0] = words[12] / found.split, job.groups[1] = words[13] & 0xFFFF, job.groups[2] = words[13] >> 16;
    job.memory = cpu_of;
    job.landing = landing_of;
    job.touch = waits_watched() ? waits_touch : nullptr;
    job.keep = true;
    slots_fill(raw, found.buffers, job);
}

}

namespace {

std::mutex time_guard;
u64 time_before, time_began;

void time_start(void) {
    std::lock_guard hold(time_guard);
    time_began = host_now();
}

u64 time_stop(void) {
    std::lock_guard hold(time_guard);
    u64 spent = host_now() - time_began;
    time_before += spent, time_began = 0;
    return spent;
}

}

u64 time_computed(void) {
    std::lock_guard hold(time_guard);
    return time_before + (time_began ? host_now() - time_began : 0);
}

void job_run(const u8 *raw) {
    const u32 *words = (const u32 *)raw;
    const Found found = program_at(address_of(TO_COMPUTE, REGION) + words[8]);
    if (!found.known || found.own) return;
    Job job = {};
    job_read(found, raw, job);
    job_dump(found, job, raw);
    const ShaderCode *code = code_for(found);
    for (u32 k = 0; k < found.buffers && k < SLOTS && !(code && code->run); ++k)
        if (job.slots[k].size != ~0u) waits_range(job.slots[k].gpu, job.slots[k].size, false, k, true);
    if (!code) return trouble("stand", "there is no text of compute shader %016llx variant %u, its writes are not checked", found.hash, found.variant);
    if (!code->run) return;
    time_start();
    for (u32 z = 0; z < job.groups[2]; ++z)
        for (u32 y = 0; y < job.groups[1]; ++y)
            for (u32 x = 0; x < job.groups[0]; ++x) {
                u32 group[3] = {x, y, z};
                code->run(job, group);
            }
    Tally &tally = tallies[found.hash];
    ++tally.runs, tally.groups += (u64)job.groups[0] * job.groups[1] * job.groups[2], tally.time += time_stop();
    troubles_tell(found.hash, job);
}

void jobs_print(void) {
    for (const auto &[hash, tally] : tallies) say("STAND JOB %016llx: %llu runs, %llu groups, %.2f ms each", hash, tally.runs, tally.groups, (double)tally.time / 1e6 / (double)tally.runs);
}
