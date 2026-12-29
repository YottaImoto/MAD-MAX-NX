#include "stand.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <errno.h>
#include <malloc/malloc.h>
#include <new>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <thread>

extern "C" {
void *mac_reserve(u64 size, u64 align);
void mac_release(void *at, u64 size);
_Noreturn void stop(const char *format, ...);
}

namespace {

constexpr u64 MB = 1 << 20, CONSOLE = 3093, LARGE = 256 << 10, GREAT = 32 * MB, NEAR = 512 * MB, HEAP_ROOM = 16 * MB, HEAP_SPARE = 64 * MB;
std::atomic<s64> taken, most;
std::atomic<u64> game;
std::atomic<bool> over;

u64 limit(void) {
    static const u64 bytes = knob("STAND_MEMORY_MB", CONSOLE) * MB;
    return bytes;
}

u64 used(void) { return game + (u64)std::max<s64>(taken, 0); }

void most_raise(s64 now) {
    s64 before = most;
    while (now > before && !most.compare_exchange_weak(before, now)) {
    }
}

bool fits(u64 size) {
    if (used() + size + NEAR <= limit()) return true;
    game = chunks_touched() * SWITCH_CHUNK;
    return used() + size <= limit();
}

void ask(u64 size) {
    if (size < LARGE || over) return;
    most_raise(taken + (s64)size);
    if (size >= GREAT) say("STAND: the heap of %llu MB is asked for %llu MB more", (u64)taken / MB, size / MB);
    if (fits(size) || over.exchange(true)) return;
    stop("out of memory: the heap asks for %lld KB more", (long long)size >> 10);
}

void *give(void *at) {
    if (at) taken += (s64)malloc_size(at);
    return at;
}

void back(void *at) { taken -= (s64)malloc_size(at); }

malloc_zone_t *zone(void) { return malloc_default_zone(); }

void watch(void) {
    pthread_setname_np("stand memory");
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        u64 now = chunks_touched() * SWITCH_CHUNK, before = game.exchange(now);
        most_raise(taken);
        if (now > before && used() + HEAP_ROOM > limit() && !over.exchange(true)) stop("out of memory: nothing left for the game");
    }
}

}

extern "C" {
void *malloc(size_t size) {
    ask(size);
    return give(malloc_zone_malloc(zone(), size));
}
void *calloc(size_t count, size_t size) {
    ask(count * size);
    return give(malloc_zone_calloc(zone(), count, size));
}
void free(void *at) {
    if (!at) return;
    back(at);
    malloc_zone_free(malloc_zone_from_ptr(at), at);
}
void *realloc(void *at, size_t size) {
    ask(size);
    if (at) back(at);
    return give(malloc_zone_realloc(at ? malloc_zone_from_ptr(at) : zone(), at, size));
}
void *aligned_alloc(size_t align, size_t size) {
    ask(size);
    return give(malloc_zone_memalign(zone(), std::max<size_t>(align, sizeof(void *)), size));
}
int posix_memalign(void **out, size_t align, size_t size) {
    *out = aligned_alloc(align, size);
    return *out ? 0 : ENOMEM;
}

void *host_reserve(u64 size, u64 align) {
    ask(size);
    taken += (s64)size;
    return mac_reserve(size, align);
}
void host_release(void *at, u64 size) {
    taken -= (s64)size;
    mac_release(at, size);
}

void host_memory_describe(char *out, size_t size) {
    snprintf(out, size, "host footprint %llu MB: game %llu MB, heap %llu MB, %llu MB at most; %llu MB left", used() / MB, game / MB, (u64)taken / MB, (u64)most / MB, limit() > used() ? (limit() - used()) / MB : 0);
}

bool switch_memory_spare(u64 size) {
    static const u64 spare = knob("STAND_SPARE_MB", HEAP_SPARE / MB) * MB;
    return fits(size + spare);
}
void *switch_memory_place(u64 size, bool grow) { return grow ? malloc(size) : nullptr; }
}

void memory_watch(void) { std::thread(watch).detach(); }

void *operator new(size_t size) { return malloc(size); }
void *operator new(size_t size, std::align_val_t align) { return aligned_alloc((size_t)align, size); }
void operator delete(void *at) noexcept { free(at); }
void operator delete(void *at, size_t) noexcept { free(at); }
void operator delete(void *at, std::align_val_t) noexcept { free(at); }
void operator delete(void *at, size_t, std::align_val_t) noexcept { free(at); }
