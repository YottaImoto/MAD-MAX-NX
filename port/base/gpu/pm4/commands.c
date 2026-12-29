#include "pm4.h"

#include <string.h>

enum { INIT_WORDS = 0x100, FAILED = -1 };
enum { STAGE_COMPUTE, STAGE_PIXEL, STAGE_VERTEX, STAGE_GEOMETRY, STAGE_EXPORT, STAGE_HULL, STAGE_LOCAL, STAGES };

static const u32 user_data_base[STAGES] = {0, 0, 0x4C, 0, 0xCC, 0, 0x14C};

static u32 *packet(u32 *at, u32 operation, bool compute, u32 predicate, u32 count, const u32 *body) {
    *at++ = pm4_header(operation, count, compute) | predicate;
    memcpy(at, body, count * 4);
    return at + count;
}
#define PACKET(at, operation, compute, predicate, ...)                                                                 \
    packet(at, operation, compute, predicate, sizeof((u32[]){__VA_ARGS__}) / 4, (u32[]){__VA_ARGS__})
#define SHADER(at, first, ...) PACKET(at, OP_SET_SHADER, false, 0, first, __VA_ARGS__)
#define CONTEXT(at, first, ...) PACKET(at, OP_SET_CONTEXT, false, 0, first, __VA_ARGS__)

static void fill(u32 *at, const u32 *end) {
    u32 count = (u32)(end - at);
    if (!count) return;
    *at++ = count == 1 ? 0x80000000u : pm4_header(OP_NOP, count - 1, false);
    if (count > 1) memset(at, 0, (count - 1) * 4);
}

static u32 slot(u32 stage, u32 register_number) { return register_number ? (register_number & 0xFFFF) + user_data_base[stage] : 0; }

i32 IMPORT(sceGnmDispatchDirect)(u32 *at, u32 size, u32 x, u32 y, u32 z, u32 flags) {
    if (!at || size != 9 || (i32)(x | y | z) < 0) return FAILED;
    fill(PACKET(at, OP_DISPATCH_DIRECT, true, flags & 1, x, y, z, (flags & 0x18) + 1), at + size);
    return 0;
}
i32 IMPORT(sceGnmDispatchIndirect)(u32 *at, u32 size, u32 offset, u32 flags) {
    if (!at || size != 7) return FAILED;
    fill(PACKET(at, OP_DISPATCH_INDIRECT, true, flags & 1, offset, (flags & 0x18) + 1), at + size);
    return 0;
}
i32 IMPORT(sceGnmDispatchIndirectOnMec)(u32 *at, u32 size, u64 arguments, u32 modifier) {
    if (!at || size != 8 || !arguments || arguments & 3) return FAILED;
    fill(PACKET(at, OP_DISPATCH_INDIRECT, true, modifier & 1, (u32)arguments, (u32)(arguments >> 32), (modifier & 0x18) | 1), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndex)(u32 *at, u32 size, u32 count, u64 indices, u32 flags, u32 type) {
    if (!at || size != 10 || !indices || indices & 1 || flags & 0x1FFFFFFE) return FAILED;
    fill(PACKET(at, OP_DRAW_INDEX_2, false, 0, count, (u32)indices, (u32)(indices >> 32), count, 0), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndexAuto)(u32 *at, u32 size, u32 count, u32 flags) {
    if (!at || size != 7 || flags & 0x1FFFFFFE) return FAILED;
    fill(PACKET(at, OP_DRAW_INDEX_AUTO, false, 0, count, 2), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndexIndirect)(u32 *at, u32 size, u32 offset, u32 stage, u32 vertex, u32 instance, u64 rsp) {
    if (!at || size != 9 || stage >= STAGES || vertex >= 16 || instance >= 16) return FAILED;
    fill(PACKET(at, OP_DRAW_INDEX_INDIRECT, false, *(u32 *)(rsp + 8) & 1, offset, slot(stage, vertex), slot(stage, instance), 0), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndirect)(u32 *at, u32 size, u32 offset, u32 stage, u32 vertex, u32 instance, u64 rsp) {
    if (!at || size != 9 || stage >= STAGES || vertex >= 16 || instance >= 16) return FAILED;
    fill(PACKET(at, OP_DRAW_INDIRECT, false, *(u32 *)(rsp + 8) & 1, offset, slot(stage, vertex), slot(stage, instance), 2), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndexIndirectCountMulti)(u32 *at, u32 size, u32 offset, u32 most, u64 count, u32 stage, u64 rsp) {
    const u32 *rest = (const u32 *)(rsp + 8);
    u32 vertex = rest[0], instance = rest[2], flags = rest[4];
    if (!at || size != 16 || vertex >= 16 || instance >= 16) return FAILED;
    u32 *end = at + size;
    at = PACKET(at, OP_NOP, false, 0, 0, 0);
    fill(PACKET(at, OP_DRAW_INDEX_INDIRECT_MULTI, false, flags & 1, offset, slot(stage, vertex), slot(stage, instance), (count ? 1u : 0) << 30, most,
                (u32)count, (u32)(count >> 32), 20, 0), end);
    return 0;
}
i32 IMPORT(sceGnmDrawIndexIndirectMulti)(u32 *at, u32 size, u32 offset, u32 most, u32 stage, u32 vertex, u64 rsp) {
    const u32 *rest = (const u32 *)(rsp + 8);
    if (!at || size != 11 || vertex >= 16 || rest[0] >= 16) return FAILED;
    fill(PACKET(at, OP_DRAW_INDEX_INDIRECT_MULTI, false, rest[2] & 1, offset, slot(stage, vertex), slot(stage, rest[0]), most, 20, 0), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndirectMulti)(u32 *at, u32 size, u32 offset, u32 most, u32 stage, u32 vertex, u64 rsp) {
    const u32 *rest = (const u32 *)(rsp + 8);
    if (!at || size != 11 || vertex >= 16 || rest[0] >= 16) return FAILED;
    fill(PACKET(at, OP_DRAW_INDIRECT_MULTI, false, rest[2] & 1, offset, slot(stage, vertex), slot(stage, rest[0]), most, 16, 2), at + size);
    return 0;
}
i32 IMPORT(sceGnmDrawIndexOffset)(u32 *at, u32 size, u32 offset, u32 count, u32 flags) {
    if (!at || size != 9) return FAILED;
    fill(PACKET(at, OP_DRAW_INDEX_OFFSET_2, false, flags & 1, count, offset, count, 0), at + size);
    return 0;
}

static const u32 draw_state[] = {
    0xC0017600, 0x216, 0xFFFFFFFF, 0xC0017600, 0x217, 0xFFFFFFFF, 0xC0017600, 0x215, 0, 0xC0016900, 0x2F9, 0x2D, 0xC0016900, 0x282, 8,
    0xC0016900, 0x280, 0x80008, 0xC0016900, 0x281, 0xFFFF0000, 0xC0016900, 0x204, 0, 0xC0016900, 0x206, 0x43F, 0xC0016900, 0x83, 0xFFFF,
    0xC0026900, 0x0C, 0x00000000, 0x3FFF3FFF, 0xC0026900, 0x81, 0x80000000, 0x3FFF3FFF, 0xC0016900, 0x8E, 0xFFFFFFFF, 0xC0026900, 0x90, 0x80000000, 0x3FFF3FFF,
    0xC0016900, 0x317, 0x10, 0xC0016900, 0x2FA, 0x3F800000, 0xC0016900, 0x2FC, 0x3F800000, 0xC0016900, 0x2FB, 0x3F800000,
    0xC0016900, 0x2FD, 0x3F800000, 0xC0016900, 0x202, 0xCC0010, 0xC0016900, 0x30E, 0xFFFFFFFF, 0xC0016900, 0x30F, 0xFFFFFFFF, 0xC0002F00, 1,
    0xC0017600, 7, 0x1701FF, 0xC0017600, 0x46, 0x1701FD, 0xC0017600, 0x87, 0x1701FF, 0xC0017600, 0xC7, 0x1701FD, 0xC0017600, 0x107, 0x17,
    0xC0017600, 0x147, 0x1701FD, 0xC0017600, 0x47, 0x1C, 0xC0016900, 0x1B1, 2, 0xC0016900, 0x101, 0, 0xC0016900, 0x100, 0xFFFFFFFF,
    0xC0016900, 0x103, 0, 0xC0016900, 0x284, 0, 0xC0016900, 0x290, 0, 0xC0016900, 0x2AE, 0, 0xC0016900, 0x102, 0, 0xC0016900, 0x292, 0,
    0xC0016900, 0x293, 0x6020000, 0xC0016900, 0x2F8, 0, 0xC0016900, 0x2DE, 0x1E9, 0xC0036900, 0x295, 0x100, 0x100, 4,
    0xC0017900, 0x200, 0xE0000000, 0xC0016900, 0x2AA, 0xFF,
};
static const u32 context_state[] = {
    0xC0012800, 0x80000000, 0x80000000, 0xC0001200, 0, 0xC0016900, 0x2F9, 0x2D, 0xC0016900, 0x282, 8, 0xC0016900, 0x280, 0x80008,
    0xC0016900, 0x281, 0xFFFF0000, 0xC0016900, 0x204, 0, 0xC0016900, 0x206, 0x43F, 0xC0016900, 0x83, 0xFFFF,
    0xC0026900, 0x0C, 0x00000000, 0x3FFF3FFF, 0xC0026900, 0x81, 0x80000000, 0x3FFF3FFF, 0xC0016900, 0x8E, 0xFFFFFFFF, 0xC0026900, 0x90, 0x80000000, 0x3FFF3FFF,
    0xC0016900, 0x317, 0x10,
    0xC0016900, 0x2FA, 0x3F800000, 0xC0016900, 0x2FC, 0x3F800000, 0xC0016900, 0x2FB, 0x3F800000, 0xC0016900, 0x2FD, 0x3F800000,
    0xC0016900, 0x202, 0xCC0010, 0xC0016900, 0x30E, 0xFFFFFFFF, 0xC0016900, 0x30F, 0xFFFFFFFF, 0xC0002F00, 1, 0xC0016900, 0x1B1, 2,
    0xC0016900, 0x101, 0, 0xC0016900, 0x100, 0xFFFFFFFF, 0xC0016900, 0x103, 0, 0xC0016900, 0x284, 0, 0xC0016900, 0x290, 0, 0xC0016900, 0x2AE, 0,
    0xC0016900, 0x102, 0, 0xC0016900, 0x292, 0, 0xC0016900, 0x293, 0x6020000, 0xC0016900, 0x2F8, 0, 0xC0016900, 0x2DE, 0x1E9,
    0xC0036900, 0x295, 0x100, 0x100, 4, 0xC0016900, 0x2AA, 0xFF,
};

u32 IMPORT(sceGnmDrawInitDefaultHardwareState350)(u32 *at, u32 size) {
    if (size < INIT_WORDS) return 0;
    u32 *end = at + INIT_WORDS;
    at = PACKET(at, OP_CONTEXT_CONTROL, false, 0, 0x80000000, 0x80000000);
    at = PACKET(at, OP_CLEAR_STATE, false, 0, 0);
    memcpy(at, draw_state, sizeof draw_state);
    fill(at + sizeof draw_state / 4, end);
    return INIT_WORDS;
}
u32 IMPORT(sceGnmDrawInitDefaultHardwareState200)(u32 *at, u32 size) { return IMPORT(sceGnmDrawInitDefaultHardwareState350)(at, size); }
u32 IMPORT(sceGnmDrawInitToDefaultContextState400)(u32 *at, u32 size) {
    if (size != INIT_WORDS) return 0;
    memcpy(at, context_state, sizeof context_state);
    fill(at + sizeof context_state / 4, at + INIT_WORDS);
    return INIT_WORDS;
}
u32 IMPORT(sceGnmDispatchInitDefaultHardwareState)(u32 *at, u32 size) {
    if (size < INIT_WORDS) return 0;
    u32 *end = at + INIT_WORDS;
    at = PACKET(at, OP_SET_SHADER, true, 0, 0x216, 0xFFFFFFFF);
    at = PACKET(at, OP_SET_SHADER, true, 0, 0x217, 0xFFFFFFFF);
    at = PACKET(at, OP_SET_SHADER, true, 0, 0x215, 0x170);
    fill(PACKET(at, OP_ACQUIRE_MEM, false, 0, 0x28000000, 0, 0, 0, 0, 10), end);
    return INIT_WORDS;
}

i32 IMPORT(sceGnmSetCsShaderWithModifier)(u32 *at, u32 size, const u32 *r, u32 modifier) {
    if (!at || size <= 0x18 || !r || r[1]) return FAILED;
    u32 *end = at + size;
    at = PACKET(at, OP_SET_SHADER, true, 0, 0x20C, r[0], 0);
    at = PACKET(at, OP_SET_SHADER, true, 0, 0x212, modifier ? (r[2] & 0xFFFFFC3F) | modifier : r[2], r[3]);
    fill(PACKET(at, OP_SET_SHADER, true, 0, 0x207, r[4], r[5], r[6]), end);
    return 0;
}
i32 IMPORT(sceGnmSetCsShader)(u32 *at, u32 size, const u32 *r) { return IMPORT(sceGnmSetCsShaderWithModifier)(at, size, r, 0); }
static void set_pixel(u32 *at, const u32 *end, const u32 *r, u32 high) {
    at = SHADER(at, 8, r[0], high);
    at = SHADER(at, 10, r[2], r[3]);
    at = CONTEXT(at, 0x1C4, r[4], r[5]);
    at = CONTEXT(at, 0x1B3, r[6], r[7]);
    at = CONTEXT(at, 0x1B6, r[8]);
    at = CONTEXT(at, 0x1B8, r[9]);
    at = CONTEXT(at, 0x203, r[10]);
    fill(CONTEXT(at, 0x8F, r[11]), end);
}
static i32 pixel_shader(u32 *at, u32 size, const u32 *r) {
    if (!at || size <= 0x27) return FAILED;
    if (r) {
        if (r[1]) return FAILED;
        set_pixel(at, at + size, r, 0);
        return 0;
    }
    u32 *end = at + size;
    at = SHADER(at, 8, 0, 0);
    at = CONTEXT(at, 0x203, 0);
    fill(CONTEXT(at, 0x8F, 15), end);
    return 0;
}
i32 IMPORT(sceGnmSetPsShader350)(u32 *at, u32 size, const u32 *r) { return pixel_shader(at, size, r); }
i32 IMPORT(sceGnmUpdatePsShader350)(u32 *at, u32 size, const u32 *r) { return pixel_shader(at, size, r); }
i32 IMPORT(sceGnmSetPsShader)(u32 *at, u32 size, const u32 *r) { return pixel_shader(at, size, r); }
i32 IMPORT(sceGnmUpdatePsShader)(u32 *at, u32 size, const u32 *r) { return pixel_shader(at, size, r); }

static void set_vertex(u32 *at, const u32 *end, const u32 *r, u32 high, u32 modifier) {
    at = SHADER(at, 0x48, r[0], high);
    at = SHADER(at, 0x4A, modifier ? (r[2] & 0xFCFFFC3F) | modifier : r[2], r[3]);
    at = CONTEXT(at, 0x207, r[6]);
    at = CONTEXT(at, 0x1B1, r[4]);
    fill(CONTEXT(at, 0x1C3, r[5]), end);
}
static i32 vertex_shader(u32 *at, u32 size, const u32 *r, u32 modifier) {
    if (!at || size <= 0x1C || !r || r[1] || modifier & 0xFCFFFC3F) return FAILED;
    set_vertex(at, at + size, r, 0, modifier);
    return 0;
}
i32 IMPORT(sceGnmSetVsShader)(u32 *at, u32 size, const u32 *r, u32 modifier) { return vertex_shader(at, size, r, modifier); }
i32 IMPORT(sceGnmUpdateVsShader)(u32 *at, u32 size, const u32 *r, u32 modifier) { return vertex_shader(at, size, r, modifier); }
i32 IMPORT(sceGnmSetEsShader)(u32 *at, u32 size, const u32 *r, u32 modifier) {
    if (!at || size < 0x14 || !r || r[1] || modifier & 0xFCFFFC3F) return FAILED;
    u32 *end = at + size;
    at = SHADER(at, 0xC8, r[0], 0);
    fill(SHADER(at, 0xCA, modifier ? (r[2] & 0xFCFFFC3F) | modifier : r[2], r[3]), end);
    return 0;
}
static i32 geometry_shader(u32 *at, u32 size, const u32 *r) {
    if (!at || size < 0x1D || !r || r[1]) return FAILED;
    u32 *end = at + size;
    at = SHADER(at, 0x88, r[0], 0);
    at = SHADER(at, 0x8A, r[2], r[3]);
    at = CONTEXT(at, 0x2E5, r[4]);
    at = CONTEXT(at, 0x29B, r[5]);
    fill(CONTEXT(at, 0x2E4, r[6]), end);
    return 0;
}
i32 IMPORT(sceGnmSetGsShader)(u32 *at, u32 size, const u32 *r) { return geometry_shader(at, size, r); }
i32 IMPORT(sceGnmUpdateGsShader)(u32 *at, u32 size, const u32 *r) { return geometry_shader(at, size, r); }
static i32 hull_shader(u32 *at, u32 size, const u32 *r, u32 patches) {
    if (!at || size < 0x1E || !r || r[1]) return FAILED;
    u32 *end = at + size;
    at = SHADER(at, 0x108, r[0], 0);
    at = SHADER(at, 0x10A, r[2], r[3]);
    at = CONTEXT(at, 0x286, r[5], r[6]);
    at = CONTEXT(at, 0x2DB, r[4]);
    fill(CONTEXT(at, 0x2D6, patches), end);
    return 0;
}
i32 IMPORT(sceGnmSetHsShader)(u32 *at, u32 size, const u32 *r, u32 patches) { return hull_shader(at, size, r, patches); }
i32 IMPORT(sceGnmUpdateHsShader)(u32 *at, u32 size, const u32 *r, u32 patches) { return hull_shader(at, size, r, patches); }
i32 IMPORT(sceGnmSetLsShader)(u32 *at, u32 size, const u32 *r, u32 modifier) {
    if (!at || size < 0x17 || !r || r[1]) return FAILED;
    u32 mask = modifier & 0xFFFFFC3F ? 0xFCFFFC3F : 0xFFFFFC3F, *end = at + size;
    at = SHADER(at, 0x148, r[0], 0);
    at = SHADER(at, 0x14B, r[3]);
    fill(SHADER(at, 0x14A, modifier ? (r[2] & mask) | modifier : r[2], r[3]), end);
    return 0;
}

static const u32 clear_pixel[] __attribute__((aligned(256))) = {
    0xBEEB03FF, 3, 0x7E000280, 0x5E000100, 0xBF800000, 0xF8001C0F, 0, 0xBF810000, 0x5362724F, 0x07726468, 0x2043, 0, 0xB0A45B2B, 0x1D39766D, 0x72044B7B, 15,
};
static const u32 dummy_pixel[] __attribute__((aligned(256))) = {
    0xBEEB03FF, 3, 0x7E040280, 0xF8001803, 0x02020202, 0xBF810000, 0x5362724F, 0x07726468, 0x1841, 0x04080002, 0x98B9CB94, 0, 0x6F130734, 15,
};
static const u32 screen_vertex[] __attribute__((aligned(256))) = {
    0xBEEB03FF, 7, 0x36020081, 0x34020281, 0x360000C2, 0x4A0202C1, 0x4A0000C1, 0x7E020B01, 0x7E000B00, 0x7E040280, 0x7E0602F2,
    0xF80008CF, 0x03020001, 0xF800020F, 0x03030303, 0xBF810000, 0x5362724F, 0x07726468, 0x4047, 0, 0x47F8C29F, 0x9B2DA5CF, 0xFF7C5B7D, 0x17,
};
i32 IMPORT(sceGnmSetEmbeddedPsShader)(u32 *at, u32 size, u32 id, u32 modifier) {
    if (!at || size <= 0x27 || id > 1) return FAILED;
    u64 code = (u64)(id ? dummy_pixel : clear_pixel);
    const u32 clear[] = {(u32)(code >> 8), 0, 0xC0000, 4, 0, 4, 2, 2, 0, 0, 0x10, 15}, dummy[] = {(u32)(code >> 8), 0, 0x2000, 0, 0, 2, 2, 2, 0, 0, 0x10, 3};
    set_pixel(at, at + size, id ? dummy : clear, (u32)(code >> 40));
    return 0;
}
i32 IMPORT(sceGnmSetEmbeddedVsShader)(u32 *at, u32 size, u32 id, u32 modifier) {
    if (!at || size <= 0x1C || id) return FAILED;
    u64 code = (u64)screen_vertex;
    const u32 registers[] = {(u32)(code >> 8), 0, 0xC0000, 4, 0, 4, 0, 7};
    set_vertex(at, at + size, registers, (u32)(code >> 40), modifier);
    return 0;
}

i32 IMPORT(sceGnmResetVgtControl)(u32 *at, u32 size) { return at && size == 3 ? (CONTEXT(at, 0x2AA, 0xFF), 0) : FAILED; }
i32 IMPORT(sceGnmSetVgtControl)(u32 *at, u32 size, u32 group, u32 partial, u32 end_only) {
    if (!at || size != 3 || group >= 0x100 || (end_only | partial) >= 2) return FAILED;
    CONTEXT(at, 0x2AA, (partial & 1) << 16 | group);
    return 0;
}
i32 IMPORT(sceGnmInsertWaitFlipDone)(u32 *at, u32 size, i32 handle, u32 index) {
    if (!at || size != 7) return FAILED;
    u64 label = (u64)&video_labels()[index];
    PACKET(at, OP_WAIT_REG_MEM, false, 0, 0x13, (u32)label, (u32)(label >> 32), 0, 0xFFFFFFFF, 10);
    return 0;
}

static i32 marker(u32 *at, u32 size) {
    if (!at || !size) return FAILED;
    fill(at, at + size);
    return 0;
}
i32 IMPORT(sceGnmInsertPushMarker)(u32 *at, u32 size, const char *text) { return marker(at, size); }
i32 IMPORT(sceGnmInsertPushColorMarker)(u32 *at, u32 size, const char *text, u32 colour) { return marker(at, size); }
i32 IMPORT(sceGnmInsertPopMarker)(u32 *at, u32 size) { return marker(at, size); }
i32 IMPORT(sceGnmInsertSetMarker)(u32 *at, u32 size, const char *text) { return marker(at, size); }
i32 IMPORT(sceGnmInsertSetColorMarker)(u32 *at, u32 size, const char *text, u32 colour) { return marker(at, size); }
i32 IMPORT(sceGnmInsertThreadTraceMarker)(u32 *at, u32 size) { return marker(at, size); }
i32 IMPORT(sceGnmInsertDingDongMarker)(u32 *at, u32 size) { return marker(at, size); }
