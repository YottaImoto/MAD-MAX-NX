#include "areas.h"
#include "stand.h"

#include <algorithm>
#include <atomic>
#include <dirent.h>
#include <dlfcn.h>
#include <map>
#include <pthread.h>
#include <set>
#include <sstream>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/mman.h>
#include <time.h>
#include <vector>

extern "C" {
_Noreturn void stop(const char *format, ...);
bool guest_mapping(u64 at, u64 *start, u64 *end);
bool host_pool_map(HostPool *pool, void *at, uint64_t offset, uint64_t size);
u64 guest_mappings_version(void);
void stand_print(void);
struct dirent *stand_readdir(DIR *folder);
Result __wrap_nvGpuChannelGetErrorNotification(NvGpuChannel *channel, NvNotification *out);
#define SEEN(name, ...) \
    Result __real_##name(__VA_ARGS__); \
    __attribute__((weak_import)) Result __wrap_##name(__VA_ARGS__);
SEEN(nvMapCreate, NvMap *map, void *cpu, u32 size, u32 align, NvKind kind, bool cached)
SEEN(nvAddressSpaceMap, NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t *gpu)
SEEN(nvAddressSpaceMapFixed, NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t gpu)
SEEN(nvAddressSpaceUnmap, NvAddressSpace *space, iova_t gpu)
SEEN(nvGpuChannelAppendEntry, NvGpuChannel *channel, iova_t at, size_t count, u32 flags, u32 threshold)
SEEN(nvioctlChannel_AllocGpfifoEx2, u32 fd, u32 entries, u32 flags, u32 first, u32 second, u32 third, u32 fourth, nvioctl_fence *fence)
SEEN(nvioctlChannel_KickoffPb, u32 fd, nvioctl_gpfifo_entry *entries, u32 count, u32 flags, nvioctl_fence *fence)
#undef SEEN
void __real_nvMapClose(NvMap *map);
__attribute__((weak_import)) void __wrap_nvMapClose(NvMap *map);
}

namespace {

constexpr u64 FIRST_GPU = 0x400000000, BIG_PAGE = 0x10000, SPACE = 6ull << 30, WINDOW_LEAST = 1ull << 32;
bool given[SPACE / SWITCH_CHUNK], touched[SPACE / SWITCH_CHUNK];

struct Kept {
    u64 size;
    u32 kind;
};

struct Backing {
    u8 *cpu;
    u64 size;
};

std::mutex guard, told_guard;
std::map<u64, Mapping> mappings;
std::map<u64, u64> taken;
std::map<u64, Kept> kept;
std::vector<Backing> backings(1);
std::map<std::string, u64> told;
u64 window_from, window_to, trouble_count, kind_page = BIG_PAGE;

u64 room_take(u64 size) {
    size = (size + BIG_PAGE - 1) & ~(BIG_PAGE - 1);
    u64 at = FIRST_GPU;
    for (const auto &[start, length] : taken) {
        if (start >= at + size) break;
        at = start + length;
    }
    taken[at] = size;
    return at;
}

}

u64 frames_shown;

namespace {

constexpr u64 CHANNEL_FULL_NS = 100000000, GRAPHICS_DONE = 0x40, ENTRY_AT = (1ull << 40) - 1;
constexpr u32 ENTRY_FLAGS = GPFIFO_ENTRY_NOT_MAIN | GPFIFO_ENTRY_NO_PREFETCH, ENTRY_WORDS = (1u << 21) - 1, ENTRY_SHIFT = 10, KICK = 1u << 8, RAISE = 1u << 2;
constexpr Result CHANNEL_BUSY = MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Busy), CHANNEL_DEAD = MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_Timeout);

u32 queue_room[CHANNELS], queue_most, kick_most, channels_made;
std::atomic<u64> filled[RINGS], wakes_lost, submitted_places;
const char *victim = getenv("STAND_LOSE_WAKE_OF");
std::mutex sleepers_guard;
std::map<const u32 *, std::string> sleepers;

bool victim_wake(const u32 *at) {
    static const u64 busy = knob("STAND_LOSE_WAKE_JOBS", 500);
    static u64 before;
    static bool lost;
    if (!victim || lost) return false;
    std::lock_guard hold(sleepers_guard);
    auto one = sleepers.find(at);
    if (one == sleepers.end() || one->second != victim) return false;
    u64 more = filled[RING_PLACES] - before;
    before = filled[RING_PLACES];
    if (more < busy) return false;
    lost = true;
    say("STAND: one wake of the thread %s is lost on purpose, %llu jobs were sent since the one before", victim, more);
    return true;
}

}

void ring_filled(Ring ring) { ++filled[ring]; }
u64 ring_fills(Ring ring) { return filled[ring]; }
u64 wakes_gone(void) { return wakes_lost; }

u64 knob(const char *name, u64 usual) {
    const char *text = getenv(name);
    return text ? strtoull(text, nullptr, 0) : usual;
}

void trouble(const char *kind, const char *format, ...) {
    char text[600];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof text, format, list);
    va_end(list);
    std::string key;
    for (const char *at = text; *at; ++at)
        if (*at < '0' || *at > '9') key += *at;
    std::lock_guard hold(told_guard);
    ++trouble_count;
    if (++told[key] <= 3) say("STAND TROUBLE %s: %s", kind, text);
}

u64 troubles(void) {
    std::lock_guard hold(told_guard);
    return trouble_count;
}

bool mapping_of(u64 at, Mapping *out) {
    std::lock_guard hold(guard);
    auto next = mappings.upper_bound(at);
    if (next == mappings.begin()) return false;
    const Mapping &one = std::prev(next)->second;
    *out = one;
    return at - one.gpu < one.size;
}

u8 *cpu_of(u64 at, u64 size) {
    Mapping one;
    if (!mapping_of(at, &one)) return nullptr;
    if (at - one.gpu + size <= one.size) return one.cpu + (at - one.gpu);
    bool game = reserved(at);
    for (u64 reached = one.gpu + one.size; game && reached < at + size; reached = one.gpu + one.size)
        if (!mapping_of(reached, &one)) return nullptr;
    return game ? cpu_of(at, 1) : nullptr;
}

u64 address_of(u32 subchannel, u32 first) { return (u64)(registers[subchannel][first] & 0xFF) << 32 | registers[subchannel][first + 1]; }

bool reserved(u64 at) { return at >= window_from && at < window_to; }

u32 kind_of(u64 at) {
    Mapping one;
    if (!mapping_of(at, &one)) return 0;
    std::lock_guard hold(guard);
    auto next = kept.upper_bound(at);
    if (next == kept.begin() || at - std::prev(next)->first >= std::prev(next)->second.size) return one.kind;
    return std::prev(next)->second.kind;
}

const char *place_name(u64 at) {
    Mapping one;
    if (reserved(at)) return "game memory";
    return mapping_of(at, &one) ? "memory of the renderer" : "nobody's memory";
}

extern "C" {

Result nvInitialize(void) { return 0; }
Result nvGpuInit(void) { return 0; }
Result nvFenceInit(void) { return 0; }
Result nvMapInit(void) { return 0; }
void nvExit(void) {}
void nvGpuExit(void) {}
void nvFenceExit(void) {}
void nvMapExit(void) {}

const nvioctl_gpu_characteristics *nvGpuGetCharacteristics(void) {
    static nvioctl_gpu_characteristics chip;
    chip.num_gpc = 1, chip.num_tpc_per_gpc = 2, chip.sm_arch_warp_count = 128, chip.big_page_size = 0x20000;
    return &chip;
}
const nvioctl_zcull_info *nvGpuGetZcullInfo(void) {
    static const nvioctl_zcull_info info = {32, 32, 1024, 2048, 32, 32, 192, 32, 64, 16};
    return &info;
}
u32 nvGpuGetZcullCtxSize(void) { return 0x10000; }
Result nvGpuGetTimestamp(u64 *time) { return *time = host_now() * 384 / 625, 0; }

Result __real_nvMapCreate(NvMap *map, void *cpu, u32 size, u32 align, NvKind kind, bool cached) {
    std::lock_guard hold(guard);
    *map = {};
    map->handle = (u32)backings.size(), map->id = ~0u, map->size = size, map->cpu_addr = cpu, map->kind = kind, map->has_init = true, map->is_cpu_cacheable = cached;
    backings.push_back({(u8 *)cpu, size});
    return 0;
}
Result nvMapCreate(NvMap *map, void *cpu, u32 size, u32 align, NvKind kind, bool cached) { return (__wrap_nvMapCreate ? __wrap_nvMapCreate : __real_nvMapCreate)(map, cpu, size, align, kind, cached); }
void __real_nvMapClose(NvMap *map) { map->has_init = false; }
void nvMapClose(NvMap *map) { (__wrap_nvMapClose ? __wrap_nvMapClose : __real_nvMapClose)(map); }

Result nvAddressSpaceCreate(NvAddressSpace *space, u32 page) { return kind_page = page, space->has_init = true, 0; }
void nvAddressSpaceClose(NvAddressSpace *space) {}
Result nvAddressSpaceAlloc(NvAddressSpace *space, bool sparse, u64 size, iova_t *gpu) {
    std::lock_guard hold(guard);
    *gpu = room_take(size);
    if (sparse && size > WINDOW_LEAST) window_from = *gpu, window_to = *gpu + size;
    return 0;
}
Result nvAddressSpaceFree(NvAddressSpace *space, iova_t gpu, u64 size) {
    std::lock_guard hold(guard);
    taken.erase(gpu);
    return 0;
}
Result nvAddressSpaceModify(NvAddressSpace *space, iova_t gpu, u64 offset, u64 size, NvKind kind) {
    u64 at = gpu + offset;
    if (!size || (offset | size) % kind_page || !cpu_of(at, size)) trouble("kind", "%llu bytes at %#llx get kind %#x: they must be whole pages of %llu bytes inside one block", size, at, (u32)kind, kind_page);
    std::lock_guard hold(guard);
    for (auto one = kept.lower_bound(at); one != kept.end() && one->first < at + size;) one = kept.erase(one);
    auto next = kept.lower_bound(at);
    if (next != kept.begin() && std::prev(next)->first + std::prev(next)->second.size > at) std::prev(next)->second.size = at - std::prev(next)->first;
    kept[at] = {size, (u32)kind};
    return 0;
}

Result __real_nvAddressSpaceMapFixed(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t gpu) {
    std::lock_guard hold(guard);
    mappings[gpu] = {gpu, backings[handle].cpu, backings[handle].size, cached, true, (u32)kind};
    return 0;
}
Result nvAddressSpaceMapFixed(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t gpu) {
    return (__wrap_nvAddressSpaceMapFixed ? __wrap_nvAddressSpaceMapFixed : __real_nvAddressSpaceMapFixed)(space, handle, cached, kind, gpu);
}
Result __real_nvAddressSpaceMap(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t *gpu) {
    std::lock_guard hold(guard);
    *gpu = room_take(backings[handle].size);
    mappings[*gpu] = {*gpu, backings[handle].cpu, backings[handle].size, cached, false, (u32)kind};
    return 0;
}
Result nvAddressSpaceMap(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t *gpu) { return (__wrap_nvAddressSpaceMap ? __wrap_nvAddressSpaceMap : __real_nvAddressSpaceMap)(space, handle, cached, kind, gpu); }
Result __real_nvAddressSpaceUnmap(NvAddressSpace *space, iova_t gpu) {
    std::lock_guard hold(guard);
    auto one = mappings.find(gpu);
    if (one == mappings.end()) return trouble("address", "memory at %#llx is taken from the GPU, but it was never given", gpu), 0;
    if (!one->second.fixed) taken.erase(gpu);
    kept.erase(kept.lower_bound(gpu), kept.lower_bound(gpu + one->second.size));
    memory_left(one->second.cpu, one->second.size);
    mappings.erase(one);
    return 0;
}
Result nvAddressSpaceUnmap(NvAddressSpace *space, iova_t gpu) { return (__wrap_nvAddressSpaceUnmap ? __wrap_nvAddressSpaceUnmap : __real_nvAddressSpaceUnmap)(space, gpu); }

void mac_wake(uint32_t *at, bool all);
bool mac_wait(uint32_t *at, uint32_t expected, uint64_t ns);

bool host_wait(uint32_t *at, uint32_t expected, uint64_t ns) {
    if (victim) {
        char name[64] = "";
        pthread_getname_np(pthread_self(), name, sizeof name);
        std::lock_guard hold(sleepers_guard);
        sleepers[at] = name;
    }
    return mac_wait(at, expected, ns);
}

void host_wake(uint32_t *at, bool all) {
    static const u64 every = knob("STAND_LOSE_WAKES", 0);
    static std::atomic<u64> asked;
    if (victim_wake(at)) return void(++wakes_lost);
    if (every && ++asked % every == 0) return void(++wakes_lost);
    mac_wake(at, all);
}

void queue_trigger(struct Queue *queue, u64 id, s16 filter, s64 data, const u64 *user);
void stand_trigger(struct Queue *queue, u64 id, s16 filter, s64 data, const u64 *user) {
    static const u64 busy = knob("STAND_LOSE_EVENT", 0);
    static u64 before;
    static bool lost;
    u64 now = jobs_ran(), more = now - before;
    if (id == GRAPHICS_DONE) before = now;
    if (busy && !lost && id == GRAPHICS_DONE && more >= busy) {
        lost = true;
        say("STAND: the event %#llx after %llu jobs is lost on purpose, its mark in memory stays", id, more);
        return;
    }
    queue_trigger(queue, id, filter, data, user);
}

void stand_full(int ring) {
    static const u64 most = knob("STAND_STOP_RECORDER", 0);
    ring_filled((Ring)ring);
    if (!most || ring != RING_PLACES || filled[RING_PLACES] - submitted_places < most) return;
    say("STAND: the thread that sends commands stops for ever on purpose, %llu jobs into a submission", most);
    for (;;) host_sleep(1000000000);
}

void stand_submitted(void) {
    static u64 before[RINGS], batches;
    u64 now[RINGS], more[RINGS];
    for (u32 k = 0; k < RINGS; ++k) now[k] = filled[k], more[k] = now[k] - before[k], before[k] = now[k];
    submitted_places = now[RING_PLACES];
    ++batches;
    if (more[RING_COMMANDS] || more[RING_FENCES] || more[RING_CHANNEL] || more[RING_JOBS] > 1)
        say("STAND: submission %llu of %llu jobs filled the ring of commands %llu times, of fences %llu, the channel %llu, and went round the places of jobs %llu times", batches, more[RING_PLACES], more[RING_COMMANDS], more[RING_FENCES], more[RING_CHANNEL], more[RING_JOBS]);
}


Result nvGpuChannelCreate(NvGpuChannel *channel, NvAddressSpace *space, NvChannelPriority priority) {
    memset(channel, 0, sizeof *channel);
    if (channels_made == CHANNELS) return trouble("queue", "the port makes more than %u GPU queues", CHANNELS), 1;
    channel->base.fd = channels_made;
    channel->fence.id = CHANNEL_POINTS[channels_made++];
    nvioctl_fence fence;
    return (__wrap_nvioctlChannel_AllocGpfifoEx2 ? __wrap_nvioctlChannel_AllocGpfifoEx2 : __real_nvioctlChannel_AllocGpfifoEx2)(channel->base.fd, GPFIFO_QUEUE_SIZE, 1, 0, 0, 0, 0, &fence);
}
void nvGpuChannelClose(NvGpuChannel *channel) {}
Result nvGpuChannelZcullBind(NvGpuChannel *channel, iova_t at) { return 0; }
Result nvGpuChannelKickoff(NvGpuChannel *channel) {
    if (!channel->num_entries) return 0;
    auto send = __wrap_nvioctlChannel_KickoffPb ? __wrap_nvioctlChannel_KickoffPb : __real_nvioctlChannel_KickoffPb;
    Result result;
    do {
        nvioctl_fence fence = {0, channel->fence_incr};
        result = send(channel->base.fd, channel->entries, channel->num_entries, KICK | RAISE, &fence);
        if (result == CHANNEL_BUSY) host_sleep(CHANNEL_FULL_NS);
    } while (result == CHANNEL_BUSY);
    if (R_FAILED(result)) return result;
    channel->fence.value += channel->fence_incr;
    channel->num_entries = 0, channel->fence_incr = 0;
    return 0;
}
Result __real_nvGpuChannelAppendEntry(NvGpuChannel *channel, iova_t at, size_t count, u32 flags, u32 threshold) {
    u32 notice;
    if (channel_stopped(&notice)) return 1;
    if (channel->num_entries >= GPFIFO_QUEUE_SIZE - threshold && nvGpuChannelKickoff(channel)) return 1;
    nvioctl_gpfifo_entry *entry = &channel->entries[channel->num_entries++];
    entry->desc = at;
    entry->desc32[1] |= flags | (u32)count << ENTRY_SHIFT;
    return 0;
}
Result nvGpuChannelAppendEntry(NvGpuChannel *channel, iova_t at, size_t count, u32 flags, u32 threshold) {
    return (__wrap_nvGpuChannelAppendEntry ? __wrap_nvGpuChannelAppendEntry : __real_nvGpuChannelAppendEntry)(channel, at, count, flags, threshold);
}
Result __real_nvioctlChannel_AllocGpfifoEx2(u32 fd, u32 entries, u32 flags, u32 first, u32 second, u32 third, u32 fourth, nvioctl_fence *fence) {
    static const u64 most = knob("STAND_QUEUE_MOST", UINT32_MAX);
    if (entries > most) return MAKERESULT(Module_LibnxNvidia, LibnxNvidiaError_InsufficientMemory);
    queue_room[fd] = entries;
    return 0;
}
Result __real_nvioctlChannel_KickoffPb(u32 fd, nvioctl_gpfifo_entry *entries, u32 count, u32 flags, nvioctl_fence *fence) {
    static bool full;
    u32 notice, waiting = (u32)pieces_left(fd) + count;
    if (channel_stopped(&notice)) return CHANNEL_DEAD;
    queue_most = std::max(queue_most, waiting), kick_most = std::max(kick_most, count);
    if (waiting > queue_room[fd]) {
        if (!full) ring_filled(RING_CHANNEL);
        if (!full && !getenv("STAND_QUEUE_MOST")) trouble("queue", "%u lists of commands wait for the GPU, there is room for %u", waiting, queue_room[fd]);
        full = true;
        return CHANNEL_BUSY;
    }
    full = false;
    for (u32 k = 0; k < count; ++k) piece_send(fd, entries[k].desc & ENTRY_AT, entries[k].desc32[1] >> ENTRY_SHIFT & ENTRY_WORDS, entries[k].desc32[1] & ENTRY_FLAGS);
    return 0;
}
extern "C++" void queue_print(void) { say("STAND: at most %u lists of commands waited for the GPU, there is room for %u, at most %u were sent at once", queue_most, queue_room[0], kick_most); }
Result __real_nvGpuChannelGetErrorNotification(NvGpuChannel *channel, NvNotification *out) {
    u32 notice;
    if (!channel_stopped(&notice)) return 1;
    *out = {host_now(), notice, 0, 0xFFFF};
    return 0;
}
Result nvGpuChannelGetErrorNotification(NvGpuChannel *channel, NvNotification *out) { return __wrap_nvGpuChannelGetErrorNotification(channel, out); }
Result nvGpuChannelGetErrorInfo(NvGpuChannel *channel, NvError *out) { return 1; }

void armDCacheFlush(void *at, size_t size) {}
void armDCacheClean(void *at, size_t size) {}
void mutexLock(Mutex *mutex) {
    while (__atomic_exchange_n(mutex, 1, __ATOMIC_ACQUIRE)) host_yield();
}
void mutexUnlock(Mutex *mutex) { __atomic_store_n(mutex, 0, __ATOMIC_RELEASE); }
void svcSleepThread(s64 ns) { host_sleep((u64)ns); }
Result svcQueryMemory(MemoryInfo *about, u32 *page, u64 at) {
    static const u64 some[2] = {1, 2};
    about->addr = (u64)some, about->size = sizeof some;
    return 0;
}
void stand_over(const void *from, long over) {
    Dl_info about = {};
    dladdr(from, &about);
    trouble("lists", "%s wrote %ld words more than it made room for", about.dli_sname ?: "deko3d", over);
}
void stand_code_start(void) __asm__("__start");
void stand_code_start(void) {}


static std::vector<Setting> settings_named(const char *names) {
    std::vector<Setting> found;
    std::stringstream list(names);
    for (std::string name; std::getline(list, name, ',');) {
        u32 at = 0;
        while (at < SETTING_COUNT && name != setting_name((Setting)at)) ++at;
        if (at < SETTING_COUNT) found.push_back((Setting)at);
        else trouble("stand", "there is no setting %s to change on the way", name.c_str());
    }
    return found;
}

static void settings_flip(const char *names) {
    static const std::vector<Setting> flipped = settings_named(names);
    static const u32 periods[] = {3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    static u64 changes;
    for (size_t k = 0; k < flipped.size(); ++k)
        if (frames_shown % periods[k % std::size(periods)] == 0) setting_try(flipped[k], option(flipped[k]) ? "0" : "1"), ++changes;
    if (frames_shown % 100 == 0) say("STAND: %zu settings were changed %llu times on the way", flipped.size(), changes);
}

struct Change {
    double second;
    Setting setting;
    std::string value;
};

static std::vector<Change> changes_planned(const char *plan) {
    std::vector<Change> changes;
    std::stringstream list(plan);
    for (std::string step; std::getline(list, step, ',');) {
        size_t colon = step.find(':'), equals = step.find('=');
        std::vector<Setting> found = equals == step.npos ? std::vector<Setting>() : settings_named(step.substr(colon + 1, equals - colon - 1).c_str());
        if (!found.empty()) changes.push_back({atof(step.c_str()), found[0], step.substr(equals + 1)});
    }
    return changes;
}

static void settings_change(const char *plan) {
    static const std::vector<Change> changes = changes_planned(plan);
    static const u64 began = host_now();
    static size_t next;
    for (; next < changes.size() && (double)(host_now() - began) / 1e9 >= changes[next].second; ++next) {
        const Change &now = changes[next];
        say("STAND: %s = %s on the way", setting_name(now.setting), now.value.c_str());
        setting_try(now.setting, now.value.c_str());
    }
}

void switch_monitor_frame(uint32_t width, uint32_t height) {
    static const u64 every = knob("STAND_PRINT_EVERY", 50);
    static const char *flips = getenv("STAND_FLIP");
    if (flips) settings_flip(flips);
    static const char *plan = getenv("STAND_SET");
    if (plan) settings_change(plan);
    if (++frames_shown % every == 0) stand_print();
}

static const char *in_folder(const char *name) {
    static char paths[4][1024];
    static u32 turn;
    char *path = paths[turn++ % 4];
    snprintf(path, sizeof paths[0], "%s/%s", getenv("STAND_FOLDER") ?: "out/stand", name);
    return path;
}
const char *switch_shader_file(void) { return getenv("STAND_SHADERS") ?: "out/shaders/shaders.bin"; }
const char *switch_trace_file(void) { return in_folder("gpu-stop.txt"); }
const char *switch_frames_folder(void) { return getenv("STAND_FRAMES") ?: "none"; }
const char *switch_library_file(void) { return getenv("SHADER_LIBRARY") ?: "none"; }
const char *switch_record_file(bool before) { return in_folder(before ? "gpu-stop-before.bin" : "gpu-stop.bin"); }
bool host_pool_map(HostPool *pool, void *at, uint64_t offset, uint64_t size) {
    static Areas areas;
    static std::once_flag watched;
    std::call_once(watched, memory_watch);
    u64 base = host_game_space(), start = (u64)at;
    if (start - base >= SPACE || start + size > base + SPACE || !areas_add(&areas, start, start + size)) return false;
    for (u64 slot = (start - base) / SWITCH_CHUNK; slot <= (start + size - 1 - base) / SWITCH_CHUNK; ++slot) {
        if (given[slot]) continue;
        given[slot] = mmap((void *)(base + slot * SWITCH_CHUNK), SWITCH_CHUNK, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANON | MAP_PRIVATE, -1, 0) != MAP_FAILED;
        if (!given[slot]) return false;
    }
    return true;
}
SwitchSpace switch_game_space(void) { return {host_game_space(), SPACE}; }
bool switch_memory_committed(uint64_t at) {
    u64 start, end;
    return guest_mapping(at, &start, &end);
}
bool switch_memory_commit(uint64_t at) { return switch_memory_committed(at); }
uint32_t switch_memory_changes(void) { return (u32)guest_mappings_version(); }
}

u64 chunks_touched(void) {
    static std::mutex guard;
    static u64 count;
    std::lock_guard hold(guard);
    char pages[SWITCH_CHUNK / 0x4000];
    for (u64 slot = 0; slot < SPACE / SWITCH_CHUNK; ++slot) {
        if (!given[slot] || touched[slot] || mincore((void *)(host_game_space() + slot * SWITCH_CHUNK), SWITCH_CHUNK, pages)) continue;
        touched[slot] = std::any_of(std::begin(pages), std::end(pages), [](char page) { return page & (MINCORE_INCORE | MINCORE_PAGED_OUT); });
        count += touched[slot];
    }
    return count;
}

struct dirent *stand_readdir(DIR *folder) {
    struct dirent *entry = readdir(folder);
    while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))) entry = readdir(folder);
    if (entry) entry->d_ino = 0;
    return entry;
}
