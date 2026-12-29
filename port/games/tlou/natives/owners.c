#include "runtime.h"

enum { PROCESSES = 0x1771580, OTHERS = 0x17715E0, READY = 0x40 };
enum { WORLD = 0x1769BB0, WORLD_POINTER = 0x1513020, DEFAULT = 0x1B8, EVENTS = 0x1769A10 };
enum { IN_TABLE = 1, FRAME = 16 };
#define NO_JOB (~0ull)

typedef struct {
    u64 job, process;
} Owner;

_Static_assert(sizeof(Owner[2]) == sizeof((Thread){0}.kept), "a thread keeps an owner for each table");

GuestFn f_0c68c90, f_0a76640, f_0a7d160_original, f_0a7d230_original, f_0a7d330_original, f_0a7e280_original;

static bool crowded;
static const V none;

static u64 at(u64 offset) { return (u64)game_image() + offset; }
static u64 word(u64 address) { return __atomic_load_n((const u64 *)address, __ATOMIC_ACQUIRE); }
static u64 job_now(u64 rsp, Thread *c) { return f_0c68c90(0, 0, 0, 0, 0, 0, rsp - FRAME, c, none, none, none, none, none, none, none, none).rax; }
static Owner *owner_in(Thread *c, u64 table) { return (Owner *)c->kept + (table == at(OTHERS)); }

static u64 process_in_table(GuestFn *ask, u64 rsp, Thread *c) {
    return ask(0, 0, 0, 0, 0, 0, rsp - FRAME, c, none, none, none, none, none, none, none, none).rax;
}

static u64 process_of(u64 job, u64 table, GuestFn *ask, u64 rsp, Thread *c) {
    const Owner *owner = owner_in(c, table);
    bool mine = owner->job == job;
    if (!__atomic_load_n((const u8 *)(table + READY), __ATOMIC_ACQUIRE)) return 0;
    if (mine && owner->process > IN_TABLE) return owner->process;
    if (job == NO_JOB || (mine ? owner->process == IN_TABLE : crowded)) return process_in_table(ask, rsp, c);
    return word(word(at(WORLD_POINTER)) + DEFAULT);
}

static bool owner_kept(u64 table, u64 job, u64 process, Thread *c) {
    Owner *owner = owner_in(c, table);
    if (job == NO_JOB) return false;
    if (owner->process && owner->job != job) return crowded = true, false;
    bool table_has = owner->job == job && owner->process == IN_TABLE, keep = option(SET_KEEP_OWNERS) && !table_has && !crowded;
    if (process == word(at(WORLD + DEFAULT))) process = 0;
    *owner = (Owner){job, keep || !process ? process : IN_TABLE};
    return keep;
}

GUEST Ret f_0a7d160(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return (Ret){.rax = process_of(job_now(rsp, c), at(PROCESSES), f_0a7d160_original, rsp, c)};
}

GUEST Ret f_0a7d230(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    return (Ret){.rax = process_of(job_now(rsp, c), at(OTHERS), f_0a7d230_original, rsp, c)};
}

GUEST Ret f_0a7d330(u64 table, u64 job, u64 process, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (owner_kept(table, job, process, c)) return (Ret){0};
    return f_0a7d330_original(table, job, process, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}

GUEST Ret f_0a7e280(u64 to, u64 kind, u64 data, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 job = job_now(rsp, c), process = process_of(job, at(PROCESSES), f_0a7d160_original, rsp, c);
    f_0a76640(at(EVENTS), process, to, (u32)kind, data, 0, rsp - FRAME, c, x0, x1, none, none, none, none, none, none);
    return f_0a7d330(at(PROCESSES), job, 0, 0, 0, 0, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
