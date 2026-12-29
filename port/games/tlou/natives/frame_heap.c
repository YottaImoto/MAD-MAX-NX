#include "runtime.h"

enum { OWNERS = 7, SHARED = 6, PATIENCE = 10000, PAGE_SIZE = 0x28 };

typedef struct {
    u64 base, next, size, asked, used, unused, lock, rest[9];
} Owner;

typedef struct {
    const u64 *functions;
    u64 unknown[6];
    const u64 **listener;
    u64 more[8];
    Owner owners[OWNERS];
    u64 core, limit, most, id, frames, frame;
} FrameHeap;

GuestFn f_0c69540, f_0c67a80, f_0c7b280_original, f_0c7e360;

static const V none;

static void owner_take(Owner *owner, Thread *c) {
    for (u32 tries = 1;; ++tries) {
        u64 seen = 0;
        if (!__atomic_load_n(&owner->lock, __ATOMIC_RELAXED) && __atomic_compare_exchange_n(&owner->lock, &seen, ~0ull, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if (tries > PATIENCE) host_sleep(1000000);
        else guest_pause(c);
    }
}

static void owner_give(Owner *owner) { __atomic_store_n(&owner->lock, 0, __ATOMIC_RELEASE); }

static void owners_take(FrameHeap *heap, Thread *c) {
    for (u32 k = 0; k < OWNERS; ++k) owner_take(&heap->owners[k], c);
}

static void owners_give(FrameHeap *heap) {
    for (u32 k = 0; k < OWNERS; ++k) owner_give(&heap->owners[k]);
}

static u64 owner_give_piece(Owner *owner, u64 page, u64 size, u64 align) {
    u64 at = (owner->next + align - 1) & -align, end = at + size;
    if (size >= page || !owner->next || !at || end > owner->base + owner->size) return 0;
    owner->asked += size;
    owner->used += end - owner->next;
    owner->next = end;
    return at;
}

static void owners_clear(FrameHeap *heap) {
    u64 used = 0;
    for (u32 k = 0; k < OWNERS; ++k) used += heap->owners[k].used;
    if ((i64)used > (i64)heap->most) heap->most = used;
    for (u32 k = 0; k < OWNERS; ++k) {
        Owner *owner = &heap->owners[k];
        owner->base = owner->next = owner->size = owner->asked = owner->used = 0;
    }
}

static void frame_free(const FrameHeap *heap, u64 frame, u64 rsp, Thread *c) {
    f_0c67a80(heap->core, heap->id << 32 | frame, 0, 0, 0, 0, rsp - 16, c, none, none, none, none, none, none, none, none);
}

GUEST Ret f_0c7b120(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    FrameHeap *heap = (FrameHeap *)rdi;
    owners_take(heap, c);
    heap->frame = (heap->frame + 1) % heap->frames;
    frame_free(heap, heap->frame, rsp, c);
    owners_clear(heap);
    owners_give(heap);
    const u64 **listener = heap->listener;
    if (!listener) return (Ret){0};
    return ((GuestFn *)(*listener)[2])((u64)listener, 0, 0, 0, 0, 0, rsp, c, none, none, none, none, none, none, none, none);
}

GUEST Ret f_0c7aec0(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    FrameHeap *heap = (FrameHeap *)rdi;
    Ret done = f_0c7e360(rdi, rsi, rdx, rcx, r8, r9, rsp - 16, c, x0, x1, x2, x3, x4, x5, x6, x7);
    owners_take(heap, c);
    for (u64 frame = 0; frame < heap->frames; ++frame) frame_free(heap, frame, rsp, c);
    owners_clear(heap);
    owners_give(heap);
    return done;
}

GUEST Ret f_0c7b280(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 worker = f_0c69540(0, 0, 0, 0, 0, 0, rsp - 16, c, x0, x1, x2, x3, x4, x5, x6, x7).rax;
    if (worker >= SHARED) return f_0c7b280_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    FrameHeap *heap = (FrameHeap *)rdi;
    Owner *owner = &heap->owners[worker];
    owner_take(owner, c);
    Ret done = {.rax = owner_give_piece(owner, *(const u64 *)(heap->core + PAGE_SIZE), (u32)rsi, (u32)rdx)};
    if (!done.rax) done = f_0c7b280_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    owner_give(owner);
    return done;
}
