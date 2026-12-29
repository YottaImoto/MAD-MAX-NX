#include "runtime.h"

enum { SCHEDULER = 0x1AA4780, LOCK = 0xAE0, TAKEN = 0xB00, COUNTERS = 0xC00, COUNT = 0xC08 };
enum { WORDS = 32, SIZE = 0x80, PATIENCE = 10000 };

typedef struct {
    u64 file, line, function, made, value;
} Counter;

GuestFn f_0c89cd0, f_0c89cf0;

static u32 next;
static const V none;

static void lock(u64 *word, Thread *c) {
    for (u32 tries = 1;; ++tries) {
        u64 seen = 0;
        if (!__atomic_load_n(word, __ATOMIC_RELAXED) && __atomic_compare_exchange_n(word, &seen, ~0ull, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
        if (tries > PATIENCE) host_sleep(1000000);
        else guest_pause(c);
    }
}

static bool take_in(u64 *taken, u32 from, u32 to, u32 *out) {
    for (u32 at = from; at < to; at = (at | 63) + 1) {
        u64 free = ~__atomic_load_n(&taken[at >> 6], __ATOMIC_RELAXED) >> (at & 63);
        if (!free) continue;
        at += (u32)__builtin_ctzll(free);
        if (at >= to) return false;
        __atomic_store_n(&taken[at >> 6], taken[at >> 6] | 1ull << (at & 63), __ATOMIC_RELAXED);
        return *out = at, true;
    }
    return false;
}

GUEST Ret f_0c6a5e0(u64 file, u64 line, u64 function, u64 value, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u8 *jobs = *(u8 **)(game_image() + SCHEDULER);
    u32 count = *(u32 *)(jobs + COUNT), at;
    Counter *counter = NULL;
    f_0c89cd0(0, 0, 0, 0, 0, 0, rsp - 16, c, none, none, none, none, none, none, none, none);
    lock((u64 *)(jobs + LOCK), c);
    u64 *taken = (u64 *)(jobs + TAKEN);
    if (take_in(taken, next, count, &at) || take_in(taken, 0, next, &at)) {
        next = at + 1;
        counter = (Counter *)(*(u64 *)(jobs + COUNTERS) + (u64)at * SIZE);
        counter->file = file, counter->line = (u32)line, counter->function = function, counter->made = guest_tsc();
        __atomic_store_n(&counter->value, value, __ATOMIC_SEQ_CST);
    }
    __atomic_store_n((u64 *)(jobs + LOCK), 0, __ATOMIC_RELEASE);
    f_0c89cf0(0, 0, 0, 0, 0, 0, rsp - 16, c, none, none, none, none, none, none, none, none);
    return (Ret){.rax = (u64)counter};
}
