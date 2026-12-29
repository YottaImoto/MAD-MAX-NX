#include "memory_switch.h"
#include "areas.h"
#include "host.h"

#include <malloc.h>
#include <reent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

enum { ABORT_READ = 0x24, ABORT_WRITE = 0x25, NOT_MAPPED = 1, NOT_ALLOWED = 3 };
enum { SPACE = 8, HEAP_ROOM = 16 << 20, HEAP_SPARE = 64 << 20, SPARES = 2048, SLOW_TICKS = 40 };

static const uint64_t KERNEL_ROOM = 64ull << 30;

extern char *fake_heap_start, *fake_heap_end;
bool switch_memory_clear(void *at, uint64_t size);
void say(const char *format, ...);
_Noreturn void stop(const char *format, ...);
struct _reent *__getreent(void);

static char *heap_break, *heap_top;
static uint64_t borrowed;
static struct _reent *asker;
static uint32_t heap_lock, chunk_lock, changes, spare_count, last_result, faults, lost, doubted;
static SwitchSpace space;
static uint8_t *states;
static void **sources;
static void *spares[SPARES];
static Areas areas;
static uint32_t chunks_used;
static Handle process;

static void take(uint32_t *lock) {
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(10000);
}
static void give(uint32_t *lock) { __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }

static void heap_begin(void) {
    if (heap_break) return;
    heap_break = fake_heap_start;
    heap_top = (char *)((uintptr_t)fake_heap_end & ~(uintptr_t)(SWITCH_CHUNK - 1));
}

void *__wrap__sbrk_r(struct _reent *state, ptrdiff_t more) {
    if (more > 0 && state == __atomic_load_n(&asker, __ATOMIC_RELAXED)) return (void *)-1;
    take(&heap_lock);
    heap_begin();
    char *old = heap_break;
    bool fits = heap_break + more <= heap_top;
    if (fits) heap_break += more;
    give(&heap_lock);
    if (!fits) stop("out of memory: the heap asks for %lld KB more", (long long)more >> 10);
    return old;
}

bool switch_memory_spare(uint64_t size) {
    take(&heap_lock);
    bool spare = heap_break + size + HEAP_SPARE <= heap_top;
    give(&heap_lock);
    return spare;
}

void *switch_memory_place(uint64_t size, bool grow) {
    struct _reent *state = __getreent();
    __atomic_store_n(&asker, grow ? NULL : state, __ATOMIC_RELAXED);
    void *at = _malloc_r(state, size);
    __atomic_store_n(&asker, NULL, __ATOMIC_RELAXED);
    return at;
}

uint64_t switch_memory_borrow(uint64_t size) {
    take(&heap_lock);
    heap_begin();
    char *start = (char *)(((uintptr_t)heap_break + SWITCH_CHUNK - 1) & ~(uintptr_t)(SWITCH_CHUNK - 1)), *end = start + size;
    bool fits = end + HEAP_ROOM <= heap_top;
    if (fits) borrowed = (uint64_t)(end - heap_break), heap_break = end;
    give(&heap_lock);
    return fits ? (uint64_t)start : 0;
}

void switch_memory_borrowed(uint64_t from, uint64_t size) {
    take(&heap_lock);
    if (!size) heap_break -= borrowed, borrowed = 0;
    for (uint64_t at = (from + SWITCH_CHUNK - 1) & ~(uint64_t)(SWITCH_CHUNK - 1); at + SWITCH_CHUNK <= from + size; at += SWITCH_CHUNK) spares[spare_count++] = (void *)at;
    give(&heap_lock);
}

static uint64_t heap_used(void) { return (uint64_t)(heap_break - fake_heap_start) - borrowed; }
static uint64_t heap_left(void) { return (uint64_t)(heap_top - heap_break) + (uint64_t)spare_count * SWITCH_CHUNK; }

static void *chunk_take(void) {
    void *chunk = NULL;
    take(&heap_lock);
    heap_begin();
    if (spare_count) {
        chunk = spares[--spare_count];
    } else if (heap_top - SWITCH_CHUNK >= heap_break + HEAP_ROOM) {
        heap_top -= SWITCH_CHUNK;
        chunk = heap_top;
    }
    give(&heap_lock);
    return chunk;
}

static bool overlaps(uint64_t start, uint64_t end, InfoType address, InfoType length) {
    uint64_t at = 0, size = 0;
    svcGetInfo(&at, address, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&size, length, CUR_PROCESS_HANDLE, 0);
    return size && start < at + size && end > at;
}

static bool kernel_may_use(uint64_t start, uint64_t end) {
    uint64_t page = (uint64_t)armGetTls();
    return start < page + KERNEL_ROOM && end + KERNEL_ROOM > page;
}

static bool is_free(uint64_t start, uint64_t end) {
    if (kernel_may_use(start, end) || overlaps(start, end, InfoType_AliasRegionAddress, InfoType_AliasRegionSize) || overlaps(start, end, InfoType_HeapRegionAddress, InfoType_HeapRegionSize) ||
        overlaps(start, end, InfoType_StackRegionAddress, InfoType_StackRegionSize))
        return false;
    MemoryInfo about;
    u32 page;
    return R_SUCCEEDED(svcQueryMemory(&about, &page, start)) && about.type == MemType_Unmapped && about.addr + about.size >= end;
}

void switch_memory_start(void) {
    const uint64_t step = 8ull << 30, size = (uint64_t)SPACE << 30;
    uint64_t low = 0, length = 0;
    svcGetInfo(&low, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&length, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    process = envGetOwnProcessHandle();
    virtmemLock();
    for (uint64_t at = (low + step - 1) / step * step; at + size <= low + length && !space.base; at += step)
        if (is_free(at, at + size) && virtmemAddReservation((void *)at, size)) space = (SwitchSpace){at, size};
    virtmemUnlock();
    states = calloc(size / SWITCH_CHUNK, 1);
    sources = calloc(size / SWITCH_CHUNK, sizeof *sources);
}

SwitchSpace switch_game_space(void) { return space; }
bool switch_memory_committed(uint64_t at) { return at - space.base < space.size && __atomic_load_n(&states[(at - space.base) / SWITCH_CHUNK], __ATOMIC_ACQUIRE); }
uint32_t switch_memory_changes(void) { return __atomic_load_n(&changes, __ATOMIC_ACQUIRE); }

static bool wanted(uint64_t start, uint64_t end) {
    for (uint32_t k = 0; k < areas.count; ++k)
        if (start < areas.items[k].end && end > areas.items[k].start) return true;
    return false;
}

static void chunk_describe(const char *name, uint64_t at) {
    MemoryInfo about;
    u32 page;
    for (uint64_t next = at; next < at + SWITCH_CHUNK && R_SUCCEEDED(svcQueryMemory(&about, &page, next)); next = about.addr + about.size)
        say("  %s: %#llx, %llu KB of type %#x, access %u, marks %#x, lent %u times, %u times to devices", name, (unsigned long long)about.addr, (unsigned long long)about.size >> 10, about.type, about.perm, about.attr, about.ipc_refcount, about.device_refcount);
}

static _Noreturn void chunk_refused(const char *call, uint64_t at, const void *source) {
    chunk_describe("the place", at);
    chunk_describe("the memory", (uint64_t)source);
    stop("the system refused memory for the game at %#llx: %#x from %s, the memory at %#llx", (unsigned long long)at, last_result, call, (unsigned long long)source);
}

void switch_memory_thread(void) {
    uint64_t page = (uint64_t)armGetTls();
    if (page - space.base < space.size) say("the kernel put the page of a thread at %#llx, inside the memory of the game", (unsigned long long)page);
}

static void chunk_map(uint64_t at, uint64_t slot) {
    void *source = chunk_take();
    if (!source) stop("out of memory: nothing left for the game at %#llx", (unsigned long long)at);
    lost += !switch_memory_clear(source, SWITCH_CHUNK);
    last_result = svcMapProcessCodeMemory(process, at, (uint64_t)source, SWITCH_CHUNK);
    if (R_FAILED(last_result)) chunk_refused("svcMapProcessCodeMemory", at, source);
    last_result = svcSetProcessMemoryPermission(process, at, SWITCH_CHUNK, Perm_Rw);
    if (R_FAILED(last_result)) chunk_refused("svcSetProcessMemoryPermission", at, source);
    sources[slot] = source;
    __atomic_store_n(&states[slot], 1, __ATOMIC_RELEASE);
    __atomic_add_fetch(&changes, 1, __ATOMIC_RELEASE);
    ++chunks_used;
}

bool switch_memory_commit(uint64_t at) {
    if (at - space.base >= space.size) return false;
    uint64_t slot = (at - space.base) / SWITCH_CHUNK, start = space.base + slot * SWITCH_CHUNK;
    if (__atomic_load_n(&states[slot], __ATOMIC_ACQUIRE)) return true;
    take(&chunk_lock);
    bool ready = states[slot] || wanted(start, start + SWITCH_CHUNK);
    if (ready && !states[slot]) chunk_map(start, slot);
    give(&chunk_lock);
    return ready;
}

int switch_fault(uint32_t kind, const uint64_t *frame, uint64_t ticks) {
    const uint32_t *parts = (const uint32_t *)(frame + 12);
    uint32_t reason = parts[3] >> 26, why = parts[3] >> 2 & 15;
    if (reason != ABORT_READ && reason != ABORT_WRITE) return 0;
    if ((why != NOT_MAPPED && why != NOT_ALLOWED) || !switch_memory_commit(frame[14])) return 0;
    ++faults;
    doubted += ticks > SLOW_TICKS;
    return 1;
}

HostPool *host_pool_create(uint64_t size) { return space.base ? (HostPool *)&space : NULL; }

bool host_pool_map(HostPool *pool, void *at, uint64_t offset, uint64_t size) {
    uint64_t start = (uint64_t)at;
    return start - space.base < space.size && start + size <= space.base + space.size && areas_add(&areas, start, start + size);
}

uint64_t host_game_space(void) { return space.base; }

void host_memory_ready(const void *at, uint64_t size) {
    uint64_t start = (uint64_t)at;
    if (start - space.base >= space.size) return;
    for (uint64_t chunk = start & ~(uint64_t)(SWITCH_CHUNK - 1); chunk < start + size; chunk += SWITCH_CHUNK) switch_memory_commit(chunk);
}

void *host_reserve(uint64_t size, uint64_t align) {
    void *at = memalign(align < 0x1000 ? 0x1000 : align, size);
    if (at) memset(at, 0, size);
    return at;
}
void host_release(void *at, uint64_t size) { free(at); }

void host_memory_describe(char *out, size_t size) {
    uint64_t game = (uint64_t)chunks_used * SWITCH_CHUNK, heap = heap_used();
    snprintf(out, size, "host footprint %llu MB: game %llu MB, heap %llu MB; %llu MB left; %u faults, the system lost the vector registers %u times, maybe %u more", (unsigned long long)(game + heap) >> 20, (unsigned long long)game >> 20, (unsigned long long)heap >> 20,
             (unsigned long long)heap_left() >> 20, faults, lost, doubted);
}

void switch_memory_describe(char *out, size_t size) {
    snprintf(out, size, "game memory %u MB in %u chunks, %u faults; heap %llu MB used, %llu MB free between; space %#llx, page of this thread %#llx; last result %#x, process handle %#x", chunks_used * 2, chunks_used, faults,
             (unsigned long long)heap_used() >> 20, (unsigned long long)heap_left() >> 20, (unsigned long long)space.base, (unsigned long long)armGetTls(), last_result, process);
}
