#include "runtime.h"

enum { OWNER = 0x10, INSIDE = 0x20, FRAME = 16, ROWS = 16, REPORT_ASKED = 1 << 17 };

GuestFn f_0c68c90, f_0c6d4b0_original, f_0c6d220_original, f_0c6d1b0_original;

static struct {
    u64 asked __attribute__((aligned(64)));
} rows[ROWS];
static u64 waited;

static u64 job_now(u64 rsp, Thread *c) {
    static const V none;
    return f_0c68c90(0, 0, 0, 0, 0, 0, rsp - FRAME, c, none, none, none, none, none, none, none, none).rax;
}

static void count(const Thread *c) {
    if (__atomic_add_fetch(&rows[(u64)c >> 8 & (ROWS - 1)].asked, 1, __ATOMIC_RELAXED) % REPORT_ASKED) return;
    u64 asked = 0;
    for (u32 k = 0; k < ROWS; ++k) asked += __atomic_load_n(&rows[k].asked, __ATOMIC_RELAXED);
    say("lock of the processes: %llu questions answered without taking it, %llu waits while it was busy", asked, __atomic_load_n(&waited, __ATOMIC_RELAXED));
}

static void wait_empty(u64 lock, Thread *c) {
    const u64 *inside = (const u64 *)(lock + INSIDE);
    if (!option(SET_LIGHT_GATE) || !__atomic_load_n(inside, __ATOMIC_RELAXED)) return;
    __atomic_fetch_add(&waited, 1, __ATOMIC_RELAXED);
    while (__atomic_load_n(inside, __ATOMIC_RELAXED)) guest_pause(c);
}

GUEST Ret f_0c6d4b0(u64 lock, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 job = option(SET_LIGHT_GATE) ? job_now(rsp, c) : ~0ull;
    if ((i64)job < 0) return f_0c6d4b0_original(lock, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    count(c);
    return (Ret){.rax = __atomic_load_n((const u64 *)(lock + OWNER), __ATOMIC_ACQUIRE) == job};
}

GUEST Ret f_0c6d220(u64 lock, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    wait_empty(lock, c);
    return f_0c6d220_original(lock, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0c6d1b0(u64 lock, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    wait_empty(lock, c);
    return f_0c6d1b0_original(lock, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
