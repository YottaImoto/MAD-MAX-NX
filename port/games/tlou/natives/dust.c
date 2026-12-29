#include "runtime.h"

enum { SOURCES = 0x9A8, SOURCE_TABLE = 0x90, SOURCE_ROW = 40, ALIVE = 0xA80, MOVING = 0xB00, WORDS = 16 };
enum { NUMBER = 0x00, NAME = 0x08, BEGAN = 0x14, STEP = 0x1C, FRACTION_BITS = 4, LONGEST_STEP = 0xFFF, NODE_SOURCE = 0x20, PIECES = 0x2334 };
enum { EVERY = 4, GRACE = 8, SLOTS = WORDS * 64, REPORT_FRAMES = 600 };

typedef struct {
    u64 name;
    u32 began, met, seen, rests;
    u16 owed, skipped;
} Slot;

GuestFn f_08c7180_original, f_0c49c50_original, f_0c4e950_original;

static Slot slots[SLOTS];
static u32 frame = GRACE + 1;
static u64 moved, left_out;

static Slot *slot_of(u64 source) { return &slots[LS32(source + NUMBER) % SLOTS]; }

static void step_choose(u64 source, bool wanted) {
    Slot *slot = slot_of(source);
    u64 name = LS64(source + NAME);
    u32 began = LS32(source + BEGAN);
    if (slot->met != frame - 1 || slot->name != name || slot->began != began) *slot = (Slot){.name = name, .began = began, .seen = frame, .skipped = (u16)(slot - slots) % (EVERY - 1)};
    slot->met = frame;
    u32 step = LS16(source + STEP), owed = slot->owed + (step >> FRACTION_BITS);
    bool rests = wanted && slot->skipped < EVERY - 1 && frame - __atomic_load_n(&slot->seen, __ATOMIC_RELAXED) > GRACE;
    slot->owed = rests ? (u16)owed : 0, slot->skipped = rests ? slot->skipped + 1 : 0, slot->rests = rests ? frame : 0;
    u32 now = rests ? 0 : owed < LONGEST_STEP ? owed : LONGEST_STEP;
    SS16(source + STEP, (u16)(now << FRACTION_BITS | (step & ((1 << FRACTION_BITS) - 1))));
}

static void report(void) {
    if (frame % REPORT_FRAMES || !left_out) return;
    say("late dust: %llu of %llu moves of smoke and sparks left out", __atomic_load_n(&left_out, __ATOMIC_RELAXED), __atomic_load_n(&moved, __ATOMIC_RELAXED));
}

static void steps_choose(u64 manager) {
    static bool active;
    bool wanted = option(SET_LATE_DUST) != 0;
    if (!wanted && !active) return;
    active = wanted;
    u64 table = LS64(LS64(manager + SOURCES) + SOURCE_TABLE);
    for (u32 word = 0; word < WORDS; ++word)
        for (u64 left = LS64(manager + ALIVE + 8 * word) & LS64(manager + MOVING + 8 * word); left; left &= left - 1)
            step_choose(LS64(table + (word * 64 + (u32)__builtin_ctzll(left)) * SOURCE_ROW), wanted);
}

GUEST Ret f_08c7180(u64 manager, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    Ret done = f_08c7180_original(manager, rsi, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    ++frame;
    steps_choose(manager);
    report();
    return done;
}

GUEST Ret f_0c49c50(u64 job, u64 node, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u32 pieces = LS32(job + PIECES);
    Ret done = f_0c49c50_original(job, node, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    if ((u8)done.rax || LS32(job + PIECES) != pieces) __atomic_store_n(&slot_of(LS64(node + NODE_SOURCE))->seen, frame, __ATOMIC_RELAXED);
    return done;
}

GUEST Ret f_0c4e950(u64 job, u64 node, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    __atomic_fetch_add(&moved, 1, __ATOMIC_RELAXED);
    if (slot_of(LS64(node + NODE_SOURCE))->rests == frame) return __atomic_fetch_add(&left_out, 1, __ATOMIC_RELAXED), (Ret){0};
    return f_0c4e950_original(job, node, rdx, rcx, r8, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
}
