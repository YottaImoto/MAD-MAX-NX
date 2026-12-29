#include "blocks.h"

#include <algorithm>

#include "system.h"

extern "C" {
void lock_take(u32 *word);
void lock_give(u32 *word);
}

namespace {

constexpr u32 GONE = 1024, FORMER_SHOWN = 3;

struct Backing {
    const u8 *cpu;
    u32 size;
};

struct Mapping {
    DkGpuAddr gpu;
    const u8 *cpu;
    u64 size;
    u32 handle;
    MemoryKind kind;
    u64 made, gone;
};

std::vector<std::pair<u32, Backing>> backings;
std::vector<Mapping> mappings;
Mapping former[GONE];
u64 former_count, batch_now;
u32 guard;

const char *name_of(MemoryKind kind) {
    static const char *const names[] = {"game memory", "commands", "upload", "pictures", "shader code", "picture list", "sampler list", "marks, tables and check buffers", "memory of deko3d itself"};
    return names[kind];
}

auto place_of(DkGpuAddr gpu) {
    return std::lower_bound(mappings.begin(), mappings.end(), gpu, [](const Mapping &one, DkGpuAddr at) { return one.gpu < at; });
}

const Mapping *holder_of(DkGpuAddr at) {
    auto next = std::upper_bound(mappings.begin(), mappings.end(), at, [](DkGpuAddr wanted, const Mapping &one) { return wanted < one.gpu; });
    if (next == mappings.begin()) return nullptr;
    const Mapping &one = *(next - 1);
    return at - one.gpu < one.size ? &one : nullptr;
}

template <typename Key>
void neighbours_print(const char *whose, const Mapping &one, Key key) {
    const Mapping *before = nullptr, *after = nullptr;
    for (const Mapping &other : mappings) {
        if (other.handle == one.handle) continue;
        if (key(other) < key(one) && (!before || key(other) > key(*before))) before = &other;
        if (key(other) > key(one) && (!after || key(other) < key(*after))) after = &other;
    }
    if (before) say("    %s before it: %s, %llu KB from %#llx, ends %llu bytes lower", whose, name_of(before->kind), before->size >> 10, key(*before), key(one) - key(*before) - before->size);
    if (after) say("    %s after it: %s, %llu KB from %#llx, begins %llu bytes higher", whose, name_of(after->kind), after->size >> 10, key(*after), key(*after) - key(one) - one.size);
}

void former_print(DkGpuAddr at, const u8 *cpu) {
    u32 shown = 0;
    for (u64 k = former_count; k && former_count - k < GONE && shown < FORMER_SHOWN; --k) {
        const Mapping &one = former[(k - 1) % GONE];
        bool same_gpu = at - one.gpu < one.size, same_cpu = (u64)(cpu - one.cpu) < one.size;
        if (!same_gpu && !same_cpu) continue;
        say("    lay here before, for the %s: %s, %llu KB at %#llx, %p, batches %llu to %llu", same_gpu && same_cpu ? "GPU and the processor" : same_gpu ? "GPU" : "processor", name_of(one.kind), one.size >> 10, one.gpu, (const void *)one.cpu, one.made,
            one.gone);
        ++shown;
    }
}

}

extern "C" void block_known(u32 handle, const void *cpu, u32 size) {
    lock_take(&guard);
    auto at = std::lower_bound(backings.begin(), backings.end(), handle, [](const auto &one, u32 wanted) { return one.first < wanted; });
    if (at != backings.end() && at->first == handle) at->second = {(const u8 *)cpu, size};
    else backings.insert(at, {handle, {(const u8 *)cpu, size}});
    lock_give(&guard);
}

extern "C" void block_forgotten(u32 handle) {
    lock_take(&guard);
    auto at = std::lower_bound(backings.begin(), backings.end(), handle, [](const auto &one, u32 wanted) { return one.first < wanted; });
    if (at != backings.end() && at->first == handle) backings.erase(at);
    lock_give(&guard);
}

extern "C" void block_mapped(u32 handle, u64 gpu) {
    lock_take(&guard);
    auto at = std::lower_bound(backings.begin(), backings.end(), handle, [](const auto &one, u32 wanted) { return one.first < wanted; });
    if (at != backings.end() && at->first == handle) mappings.insert(place_of(gpu), {gpu, at->second.cpu, at->second.size, handle, MEMORY_LIBRARY, batch_now, 0});
    lock_give(&guard);
}

extern "C" void block_unmapped(u64 gpu) {
    lock_take(&guard);
    auto at = place_of(gpu);
    if (at != mappings.end() && at->gpu == gpu) {
        at->gone = batch_now;
        former[former_count++ % GONE] = *at;
        mappings.erase(at);
    }
    lock_give(&guard);
}

void memory_add(DkMemBlock block, u64 size, MemoryKind kind) {
    lock_take(&guard);
    if (const Mapping *known = holder_of(dkMemBlockGetGpuAddr(block)))
        for (Mapping &one : mappings)
            if (one.handle == known->handle) one.kind = kind, one.size = size;
    lock_give(&guard);
}

void blocks_batch(u64 number) {
    lock_take(&guard);
    batch_now = number;
    lock_give(&guard);
}

std::vector<Memory> blocks_now(void) {
    std::vector<Memory> all;
    lock_take(&guard);
    for (const Mapping &one : mappings) all.push_back({one.gpu, one.kind == MEMORY_PICTURES ? nullptr : one.cpu, one.size, one.kind});
    lock_give(&guard);
    return all;
}

void block_print(DkGpuAddr at) {
    lock_take(&guard);
    if (const Mapping *one = holder_of(at)) {
        const u8 *cpu = one->cpu + (at - one->gpu);
        say("    the place: %s, %llu KB at %#llx, %p, made in batch %llu, %llu bytes from its start", name_of(one->kind), one->size >> 10, one->gpu, (const void *)one->cpu, one->made, at - one->gpu);
        neighbours_print("for the GPU,", *one, [](const Mapping &other) { return (u64)other.gpu; });
        neighbours_print("for the processor,", *one, [](const Mapping &other) { return (u64)other.cpu; });
        former_print(at, cpu);
    } else {
        say("    the place: %#llx is in no block", at);
        former_print(at, nullptr);
    }
    lock_give(&guard);
}
