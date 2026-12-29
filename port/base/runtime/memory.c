#include "../gpu/pm4/render.h"
#include "runtime.h"

#include <string.h>

enum { WHOLE = 1024, PAGE = 0x4000, EXTENTS = 4096, FIXED = 0x10, NO_OVERWRITE = 0x80, KIND_DIRECT = 1, KIND_FLEXIBLE = 2 };

typedef struct {
    u64 start, end, offset;
    i32 kind, type, protection;
} Extent;

typedef struct {
    Extent items[EXTENTS];
    u32 count;
} Extents;

typedef struct {
    u64 start, end;
    i64 offset;
    i32 protection, type;
    u32 flags;
    char name[32];
} QueryResult;

static HostPool *pool;
static u64 direct_size, flexible_size;
static Extents physical, flexible, mapped;
static u32 guard;
static u64 next_free, version, flexible_touched;
static volatile struct {
    u64 start, end;
} whole[WHOLE];
static volatile u32 whole_count;
static u32 published;

static u64 round_up(u64 value, u64 step) { return (value + step - 1) & ~(step - 1); }

static u32 lower(const Extents *list, u64 at) {
    u32 k = 0;
    while (k < list->count && list->items[k].end <= at) ++k;
    return k;
}

static void insert(Extents *list, Extent item) {
    if (list->count == EXTENTS) stop("too many memory extents");
    u32 at = lower(list, item.start);
    memmove(&list->items[at + 1], &list->items[at], (list->count - at) * sizeof item);
    list->items[at] = item;
    ++list->count;
}

static void erase(Extents *list, u64 start, u64 end) {
    for (u32 k = lower(list, start); k < list->count && list->items[k].start < end;) {
        Extent item = list->items[k];
        memmove(&list->items[k], &list->items[k + 1], (list->count - k - 1) * sizeof item);
        --list->count;
        if (item.start < start) {
            Extent left = item;
            left.end = start;
            insert(list, left);
            ++k;
        }
        if (item.end > end) {
            Extent right = item;
            right.offset += end - item.start;
            right.start = end;
            insert(list, right);
            ++k;
        }
    }
}

static bool find_gap(const Extents *list, u64 low, u64 high, u64 size, u64 align, u64 *out) {
    u64 at = round_up(low, align);
    for (u32 k = lower(list, at); at + size <= high; ++k) {
        if (k >= list->count || list->items[k].start >= at + size) return *out = at, true;
        at = round_up(list->items[k].end, align);
    }
    return false;
}

void memory_start(void) {
    direct_size = option(SET_DIRECT_MB) << 20;
    flexible_size = option(SET_FLEXIBLE_MB) << 20;
    pool = host_pool_create(direct_size + flexible_size);
    if (!pool) stop("no memory for the game's pool");
    next_free = host_game_space() + FREE_AREAS;
}

void memory_print(void) {
    u64 direct = 0, soft = 0;
    for (u32 k = 0; k < physical.count; ++k) direct += physical.items[k].end - physical.items[k].start;
    for (u32 k = 0; k < flexible.count; ++k) soft += flexible.items[k].end - flexible.items[k].start;
    char host[256];
    host_memory_describe(host, sizeof host);
    say("memory: direct %llu MB, flexible %llu MB, %u mappings, %s", direct >> 20, soft >> 20, mapped.count, host);
    game_memory_print();
}

static void publish(void) {
    u32 count = 0;
    __atomic_store_n(&published, published + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for (u32 k = 0; k < mapped.count; ++k) {
        if (count && whole[count - 1].end == mapped.items[k].start) {
            whole[count - 1].end = mapped.items[k].end;
            continue;
        }
        if (count == WHOLE) stop("too many separate memory ranges");
        whole[count].start = mapped.items[k].start;
        whole[count++].end = mapped.items[k].end;
    }
    whole_count = count;
    __atomic_store_n(&published, published + 1, __ATOMIC_RELEASE);
}

static bool mapping_look(u64 at, u64 *start, u64 *end, u32 *state) {
    for (;;) {
        u32 seen = *state = __atomic_load_n(&published, __ATOMIC_ACQUIRE);
        bool found = false;
        for (u32 k = 0; k < whole_count && !found; ++k) {
            *start = whole[k].start;
            *end = whole[k].end;
            found = at >= *start && at < *end;
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (!(seen & 1) && seen == __atomic_load_n(&published, __ATOMIC_RELAXED)) return found;
    }
}

bool guest_mapping(u64 at, u64 *start, u64 *end) {
    u32 state;
    return mapping_look(at, start, end, &state);
}

bool guest_mapping_known(GuestMapping *last, u64 at, u64 *start, u64 *end) {
    bool same = last->state == __atomic_load_n(&published, __ATOMIC_ACQUIRE) && at >= last->start && at < last->end;
    if (!same) {
        GuestMapping found;
        if (!mapping_look(at, &found.start, &found.end, &found.state)) return false;
        *last = found;
    }
    *start = last->start;
    *end = last->end;
    return true;
}

u64 guest_mappings_version(void) { return __atomic_load_n(&version, __ATOMIC_ACQUIRE); }

u64 IMPORT(sceKernelGetDirectMemorySize)(void) { return direct_size; }

i32 IMPORT(sceKernelAllocateDirectMemory)(i64 low, i64 high, u64 size, u64 align, i32 type, i64 *out) {
    if (!out || !size || size % PAGE) return SCE_ERROR(GUEST_EINVAL);
    u64 at;
    lock_take(&guard);
    bool found = find_gap(&physical, (u64)low, (u64)high < direct_size ? (u64)high : direct_size, size, align ? align : PAGE, &at);
    if (found) insert(&physical, (Extent){at, at + size, 0, KIND_DIRECT, type, 0});
    lock_give(&guard);
    if (!found) {
        say("direct memory: no room for %llu KB", size >> 10);
        return SCE_ERROR(GUEST_EAGAIN);
    }
    *out = (i64)at;
    return 0;
}

static void unmap(u64 at, u64 size) {
    for (u32 k = lower(&mapped, at); k < mapped.count && mapped.items[k].start < at + size; ++k) {
        Extent item = mapped.items[k];
        if (item.kind != KIND_FLEXIBLE) continue;
        u64 start = item.start > at ? item.start : at, end = item.end < at + size ? item.end : at + size;
        u64 offset = item.offset + start - item.start;
        erase(&flexible, offset, offset + end - start);
    }
    erase(&mapped, at, at + size);
    __atomic_add_fetch(&version, 1, __ATOMIC_RELEASE);
}

i32 IMPORT(sceKernelReleaseDirectMemory)(i64 start, u64 size) {
    lock_take(&guard);
    erase(&physical, (u64)start, (u64)start + size);
    lock_give(&guard);
    return 0;
}

static i32 map(u64 *slot, u64 size, i32 protection, i32 flags, i64 offset, u64 align, i32 kind) {
    if (!size || size % PAGE) return SCE_ERROR(GUEST_EINVAL);
    align = align < PAGE ? PAGE : align;
    u64 at = *slot;
    lock_take(&guard);
    if (kind == KIND_FLEXIBLE) {
        u64 free_at;
        if (!find_gap(&flexible, direct_size, direct_size + flexible_size, size, PAGE, &free_at)) {
            lock_give(&guard);
            return SCE_ERROR(GUEST_ENOMEM);
        }
        offset = (i64)free_at;
    }
    if (!(flags & FIXED) || !at) {
        u64 found;
        if (!find_gap(&mapped, at ? at : next_free, 1ull << 46, size, align, &found)) stop("no address for %llu bytes", size);
        at = found;
    } else if (flags & NO_OVERWRITE) {
        u32 k = lower(&mapped, at);
        if (k < mapped.count && mapped.items[k].start < at + size) {
            lock_give(&guard);
            return SCE_ERROR(GUEST_ENOMEM);
        }
    }
    unmap(at, size);
    if (!host_pool_map(pool, (void *)at, (u64)offset, size)) stop("cannot map %llu KB at %#llx", size >> 10, at);
    i32 type = 0;
    if (kind == KIND_FLEXIBLE) {
        insert(&flexible, (Extent){(u64)offset, (u64)offset + size, 0, kind, 0, 0});
        if ((u64)offset < flexible_touched) memset((void *)at, 0, size);
        if ((u64)offset + size > flexible_touched) flexible_touched = (u64)offset + size;
    } else {
        u32 k = lower(&physical, (u64)offset);
        if (k < physical.count) type = physical.items[k].type;
    }
    insert(&mapped, (Extent){at, at + size, (u64)offset, kind, type, protection});
    publish();
    lock_give(&guard);
    *slot = at;
    if (option(SET_TRACE_MEMORY)) say("map %s %llu KB at %#llx, offset %#llx, protection %#x, flags %#x", kind == KIND_DIRECT ? "direct" : "flexible", size >> 10, at, (u64)offset, protection, flags);
    return 0;
}

i32 IMPORT(sceKernelMapDirectMemory)(u64 *slot, u64 size, i32 protection, i32 flags, i64 offset, u64 align) {
    return map(slot, size, protection, flags, offset, align, KIND_DIRECT);
}
i32 IMPORT(sceKernelMapFlexibleMemory)(u64 *slot, u64 size, i32 protection, i32 flags) { return map(slot, size, protection, flags, 0, PAGE, KIND_FLEXIBLE); }

i32 IMPORT(sceKernelMunmap)(u64 at, u64 size) {
    lock_take(&guard);
    unmap(at, size);
    publish();
    lock_give(&guard);
    return 0;
}
i32 IMPORT(sceKernelReleaseFlexibleMemory)(u64 at, u64 size) { return IMPORT(sceKernelMunmap)(at, size); }
i32 IMPORT(sceKernelSetVirtualRangeName)(u64 at, u64 size, const char *name) { return 0; }

i32 IMPORT(sceKernelVirtualQuery)(u64 at, i32 flags, QueryResult *out, u64 size) {
    if (!out || !size) return SCE_ERROR(GUEST_EINVAL);
    i32 problem = SCE_ERROR(GUEST_EACCES);
    lock_take(&guard);
    u32 k = lower(&mapped, at);
    if (k < mapped.count && (flags & 1 || mapped.items[k].start <= at)) {
        Extent item = mapped.items[k];
        memset(out, 0, size < sizeof *out ? size : sizeof *out);
        out->start = item.start;
        out->end = item.end;
        out->offset = item.kind == KIND_DIRECT ? (i64)item.offset : 0;
        out->protection = item.protection;
        /* Switch unified RAM is all CPU-cached (WB_ONION == 0); Bink2 spins forever if type != 0 */
        out->type = 0;
        out->flags = 2 | 16;
        problem = 0;
    }
    lock_give(&guard);
    if (problem && at >= 0x10000) {
        memset(out, 0, size < sizeof *out ? size : sizeof *out);
        out->start = at & ~0x3FFFull;
        out->end = out->start + 0x4000ull;
        out->protection = 0x33;
        out->type = 0;
        out->flags = 2 | 16;
        problem = 0;
    }
    return problem;
}
