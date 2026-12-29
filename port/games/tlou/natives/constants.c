#include "runtime.h"

#include <string.h>

enum { COUNT = 0x00, BUFFERS = 0x08, READERS = 0x20, CHANGED = 0x30 };
enum { BUFFER_SIZE = 0x38, BUFFER_KIND = 0x00, BUFFER_PLACE = 0x08, BUFFER_LAYOUT = 0x10, BUFFER_USERS = 0x24, BUFFER_CHANGED = 0x2C };
enum { LAYOUT_BYTES = 0x0C, LAYOUT_COUNT = 0x10, LAYOUT_FIELDS = 0x20 };
enum { FIELD_SIZE = 0x30, FIELD_USUAL = 0x10, FIELD_AT = 0x1C, FIELD_BYTES = 0x20, FIELD_SOURCE = 0x28 };
enum { SOURCE_SLOT = 0x0C, SOURCE_FROM = 0x10, SOURCE_BYTES = 0x14, SOURCE_TABLE = 0x1C };
enum { OPEN = 0xE888, SHORT = 64, FRAME = 16 };
#define WRITER (1ull << 63)

GuestFn f_0b436b0, f_0b437d0, f_0b63030_original;

static const V none;

static void reader_enter(u64 *readers, Thread *c) {
    u64 seen = __atomic_load_n(readers, __ATOMIC_RELAXED) & ~WRITER;
    while (!__atomic_compare_exchange_n(readers, &seen, seen + 1, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
        if (seen & WRITER) guest_pause(c);
        seen &= ~WRITER;
    }
}

static void copy(u64 to, u64 from, i32 bytes) {
    if (bytes > SHORT) {
        memcpy((void *)to, (const void *)from, (u64)bytes);
        return;
    }
    i32 at = 0, whole = bytes & ~3;
    for (; at + 16 <= whole; at += 16) SSV(to + (u64)at, LSV(from + (u64)at));
    for (; at < whole; at += 4) SS32(to + (u64)at, LS32(from + (u64)at));
}

static u64 value_of(u64 source, const u64 tables[2]) {
    u32 table = source ? LS32(source + SOURCE_TABLE) : 2;
    if (table > 1 || !tables[table]) return 0;
    return LS64(tables[table] + 8ull * LS32(source + SOURCE_SLOT));
}

static void field_fill(u64 field, u64 memory, const u64 tables[2]) {
    u64 source = LS64(field + FIELD_SOURCE), value = value_of(source, tables), usual = LS64(field + FIELD_USUAL);
    u64 to = memory + (u64)(i64)(i32)LS32(field + FIELD_AT);
    u32 bytes = LS32(field + FIELD_BYTES);
    if (value) {
        u32 most = LS32(source + SOURCE_BYTES);
        copy(to, value + LS32(source + SOURCE_FROM), (i32)(bytes < most ? bytes : most));
    } else if (usual) {
        copy(to, usual, (i32)bytes);
    }
}

static void buffer_send(u64 buffer, u64 context, const u64 tables[2], u64 rsp, Thread *c) {
    u64 kind = LS64(buffer + BUFFER_KIND), layout = LS64(buffer + BUFFER_LAYOUT);
    u32 bytes = LS32(layout + LAYOUT_BYTES);
    u64 memory = f_0b436b0((u64)&kind, bytes, buffer + BUFFER_PLACE, 0, 0, 0, rsp - FRAME, c, none, none, none, none, none, none, none, none).rax;
    SS8(buffer + BUFFER_CHANGED, 0);
    for (u32 k = 0; k < LS32(layout + LAYOUT_COUNT); ++k) field_fill(LS64(layout + LAYOUT_FIELDS) + (u64)k * FIELD_SIZE, memory, tables);
    f_0b437d0((u64)&kind, context, memory, bytes, 0, 0, rsp - FRAME, c, none, none, none, none, none, none, none, none);
}

GUEST Ret f_0b63030(u64 manager, u64 context, u64 values, u64 others, u64 only_changed, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!option(SET_FAST_CONSTANTS)) return f_0b63030_original(manager, context, values, others, only_changed, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    bool all = !(u8)only_changed, closed = context && !LS8(context + OPEN), opened = false;
    const u64 tables[] = {values, others};
    if (!all && !LA8(manager + CHANGED)) return (Ret){0};
    reader_enter((u64 *)(manager + READERS), c);
    for (u32 k = 0; k < LS32(manager + COUNT); ++k) {
        u64 buffer = LS64(manager + BUFFERS) + (u64)k * BUFFER_SIZE;
        if (!LS32(buffer + BUFFER_USERS) || (!all && !LA8(buffer + BUFFER_CHANGED))) continue;
        if (closed && !opened) SS8(context + OPEN, 1), opened = true;
        buffer_send(buffer, context, tables, rsp, c);
    }
    if (opened) SS8(context + OPEN, 0);
    __atomic_store_n((u8 *)(manager + CHANGED), 0, __ATOMIC_RELEASE);
    __atomic_fetch_sub((u64 *)(manager + READERS), 1, __ATOMIC_SEQ_CST);
    return (Ret){0};
}
