#include "runtime.h"

enum { BLOCK = 0x10, COUNTERS = 0x88, VALUE = 0x20 };
enum { SKIPPED_PASSES = 0x98, DRAWN = 0xD0, SIGNALLED = 1, AT_MOST = 1 };

GuestFn f_0c6b160, f_0b82070_original;

static u64 word(u64 at) { return __atomic_load_n((const u64 *)at, __ATOMIC_ACQUIRE); }

GUEST Ret f_0b82070(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 counters = word(word(rdi + BLOCK) + COUNTERS), skipped = word(counters + SKIPPED_PASSES);
    if (!word(word(counters + DRAWN) + VALUE)) f_0c6b160(skipped, SIGNALLED, AT_MOST, 0, 0, 0, rsp - 16, c, x0, x1, x2, x3, x4, x5, x6, x7);
    return f_0b82070_original(rdi, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
