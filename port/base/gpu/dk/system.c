#include "system.h"

#include "host.h"

#include <deko3d.h>
#include <stdio.h>
#include <switch.h>

enum { BIG_PAGE = 0x10000, ENTRIES_MORE = 4 };

_Static_assert(sizeof(NvMap) <= sizeof(SystemMap), "SystemMap is too small");

static NvAddressSpace *address_space(void *device) { return (NvAddressSpace *)((char *)device + sizeof(DkDeviceMaker)); }

Result __real_nvMapCreate(NvMap *map, void *cpu, u32 size, u32 align, NvKind kind, bool cached);
Result __wrap_nvMapCreate(NvMap *map, void *cpu, u32 size, u32 align, NvKind kind, bool cached) {
    Result result = __real_nvMapCreate(map, cpu, size, align, kind, cached);
    if (R_SUCCEEDED(result)) block_known(nvMapGetHandle(map), cpu, size);
    return result;
}

void __real_nvMapClose(NvMap *map);
void __wrap_nvMapClose(NvMap *map) {
    block_forgotten(nvMapGetHandle(map));
    __real_nvMapClose(map);
}

Result __real_nvAddressSpaceMap(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t *gpu);
Result __wrap_nvAddressSpaceMap(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t *gpu) {
    Result result = __real_nvAddressSpaceMap(space, handle, cached, kind, gpu);
    if (R_SUCCEEDED(result)) block_mapped(handle, *gpu);
    return result;
}

Result __real_nvAddressSpaceMapFixed(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t gpu);
Result __wrap_nvAddressSpaceMapFixed(NvAddressSpace *space, u32 handle, bool cached, NvKind kind, iova_t gpu) {
    Result result = __real_nvAddressSpaceMapFixed(space, handle, cached, kind, gpu);
    if (R_SUCCEEDED(result)) block_mapped(handle, gpu);
    return result;
}

Result __real_nvAddressSpaceUnmap(NvAddressSpace *space, iova_t gpu);
Result __wrap_nvAddressSpaceUnmap(NvAddressSpace *space, iova_t gpu) {
    block_unmapped(gpu);
    return __real_nvAddressSpaceUnmap(space, gpu);
}

uint32_t system_window_reserve(void *device, uint64_t size, uint64_t *gpu) { return nvAddressSpaceAlloc(address_space(device), true, size, gpu); }

uint32_t system_chunk_map(void *device, SystemMap *map, void *cpu, uint32_t size, uint64_t gpu) {
    Result result = __real_nvMapCreate((NvMap *)map, cpu, size, BIG_PAGE, NvKind_Pitch, true);
    if (R_FAILED(result)) return result;
    return __real_nvAddressSpaceMapFixed(address_space(device), nvMapGetHandle((NvMap *)map), true, NvKind_Pitch, gpu);
}

void system_cache_flush(const void *at, uint64_t size) { armDCacheFlush((void *)at, size); }
void system_cache_clean(const void *at, uint64_t size) { armDCacheClean((void *)at, size); }

void *system_window(void) { return nwindowGetDefault(); }

static NvNotification notice;
static NvError problem;
static Result problem_result;
static bool problem_known;

Result __real_nvGpuChannelGetErrorNotification(NvGpuChannel *channel, NvNotification *out);
Result __wrap_nvGpuChannelGetErrorNotification(NvGpuChannel *channel, NvNotification *out) {
    Result result = __real_nvGpuChannelGetErrorNotification(channel, out);
    if (R_FAILED(result) || !out->status || problem_known) return result;
    notice = *out;
    for (u32 k = 0; k < 20; ++k) {
        problem_result = nvGpuChannelGetErrorInfo(channel, &problem);
        if (R_SUCCEEDED(problem_result) && problem.type) break;
        svcSleepThread(5000000);
    }
    __atomic_store_n(&problem_known, true, __ATOMIC_RELEASE);
    return result;
}

Result __real_nvGpuChannelAppendEntry(NvGpuChannel *channel, iova_t at, size_t count, u32 flags, u32 threshold);
Result __wrap_nvGpuChannelAppendEntry(NvGpuChannel *channel, iova_t at, size_t count, u32 flags, u32 threshold) {
    static const NvGpuChannel *main_queue;
    if (!main_queue) main_queue = channel;
    if (channel == main_queue) commands_sent(at, (uint32_t)count, flags);
    return __real_nvGpuChannelAppendEntry(channel, at, count, flags, threshold);
}

void say(const char *format, ...);

static const u64 FULL_MOST = 2000000000;
static u32 full_waits;

Result __real_nvioctlChannel_AllocGpfifoEx2(u32 fd, u32 entries, u32 flags, u32 first, u32 second, u32 third, u32 fourth, nvioctl_fence *fence);
Result __wrap_nvioctlChannel_AllocGpfifoEx2(u32 fd, u32 entries, u32 flags, u32 first, u32 second, u32 third, u32 fourth, nvioctl_fence *fence) {
    Result result = __real_nvioctlChannel_AllocGpfifoEx2(fd, entries * ENTRIES_MORE, flags, first, second, third, fourth, fence);
    if (R_SUCCEEDED(result)) return result;
    say("GPU queue: the system refused %u places with %#x, taking %u", entries * ENTRIES_MORE, result, entries);
    return __real_nvioctlChannel_AllocGpfifoEx2(fd, entries, flags, first, second, third, fourth, fence);
}

Result __real_nvioctlChannel_KickoffPb(u32 fd, nvioctl_gpfifo_entry *entries, u32 count, u32 flags, nvioctl_fence *fence);
Result __wrap_nvioctlChannel_KickoffPb(u32 fd, nvioctl_gpfifo_entry *entries, u32 count, u32 flags, nvioctl_fence *fence) {
    const nvioctl_fence asked = *fence;
    Result result = __real_nvioctlChannel_KickoffPb(fd, entries, count, flags, fence);
    if (R_SUCCEEDED(result)) return result;
    if (!full_waits) say("GPU queue: %u pieces of commands were refused with %#x, asking again", count, result);
    for (u64 last = host_now() + FULL_MOST; R_FAILED(result) && host_now() < last;) {
        __atomic_fetch_add(&full_waits, 1, __ATOMIC_RELAXED);
        svcSleepThread(1000000);
        *fence = asked;
        result = __real_nvioctlChannel_KickoffPb(fd, entries, count, flags, fence);
    }
    return result;
}

uint32_t system_full_waits(void) { return __atomic_load_n(&full_waits, __ATOMIC_RELAXED); }

void *system_queue_commands(void *queue, uint32_t size) {
    struct Head {
        void *device;
        u32 id, flags, state;
        NvGpuChannel channel;
    };
    DkMemBlock block = (DkMemBlock)((char *)queue + sizeof(struct Head));
    return dkMemBlockGetSize(block) == size ? block : NULL;
}

uint32_t system_gpu_notice(void) { return __atomic_load_n(&problem_known, __ATOMIC_ACQUIRE) ? notice.info32 : 0; }

static const char *notice_name(uint32_t number) {
    switch (number) {
    case NvNotificationType_FifoErrorIdleTimeout: return "it hung";
    case NvNotificationType_GrErrorSwNotify: return "error inside the graphics unit, not a hang and not a bad address";
    case NvNotificationType_GrSemaphoreTimeout: return "a semaphore was not released in time";
    case NvNotificationType_GrIllegalNotify: return "illegal notify";
    case NvNotificationType_FifoErrorMmuErrFlt: return "bad address";
    case NvNotificationType_PbdmaError: return "broken command words";
    case NvNotificationType_ResetChannelVerifError: return "the channel was reset";
    default: return "unknown notice";
    }
}

bool system_gpu_problem(char *text, size_t size) {
    static const char *const names[] = {"no details", "page fault", "wrong command", "command list refused", "timeout"};
    if (!__atomic_load_n(&problem_known, __ATOMIC_ACQUIRE)) return (void)snprintf(text, size, "nothing from the GPU"), false;
    const u32 *more = problem.info;
    int length = snprintf(text, size, "%s (notice %u)", notice_name(notice.info32), notice.info32);
    text += length, size -= (size_t)length;
    if (R_FAILED(problem_result)) snprintf(text, size, ", the system gives no details: %#x", problem_result);
    else if (problem.type == 1) snprintf(text, size, ", page fault: %s at %#x%08x, info %#x", more[3] == 2 ? "write" : "read", more[1], more[2], more[0]);
    else if (problem.type == 2) snprintf(text, size, ", wrong command: class %#x method %#x data %#x %#x, interrupt %#x", more[4], more[1] & 0xFFFF, more[3], more[2], more[0]);
    else snprintf(text, size, ", %s, type %u: %#x %#x %#x %#x %#x", problem.type < sizeof names / sizeof *names ? names[problem.type] : "unknown", problem.type, more[0], more[1], more[2], more[3], more[4]);
    return true;
}

uint64_t system_build(void) {
    extern const char _start[];
    MemoryInfo about;
    u32 page;
    uint64_t hash = 0xCBF29CE484222325;
    if (R_FAILED(svcQueryMemory(&about, &page, (u64)_start))) return 0;
    for (const uint64_t *at = (const uint64_t *)about.addr, *end = at + about.size / 8; at < end; ++at) hash = (hash ^ *at) * 0x100000001B3;
    return hash;
}
