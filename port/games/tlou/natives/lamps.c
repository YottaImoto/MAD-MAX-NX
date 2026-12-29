#include "runtime.h"

#include <string.h>

enum { TREE_SIZE = 0x60, TREE_TURN = 0x10, TREE_BALLS = 0x28, TREE_PLACES = 0x30, TREE_LIGHTS = 0x38, TREE_PROBES = 0x44, TREE_NAME = 0x4C };
enum { SET = 16, PLACE_SIZE = 12, LIGHT_SIZE = 32, SHADE = 31, HITS = 256, LIGHTS = 7, OUTPUTS = 9, NOTHING = 0x1190D60 };
enum { ARGUMENT_WEIGHTS = 0x08, ARGUMENT_COUNT = 0x10 };

static const float LEAST = 0.01f;

typedef struct {
    float32x4_t light[LIGHTS];
    float weight, shade;
    u32 count;
} Sum;

GuestFn f_0c26ef0_original;

static V turn_lanes(V v) { return __builtin_shufflevector(v, v, 1, 2, 0, 0); }

static V cross(V a, V b) { return turn_lanes(a * turn_lanes(b) - turn_lanes(a) * b); }

static V inside_tree(u64 tree, V at) {
    V away = at - LSV(tree), turn = LSV(tree + TREE_TURN), side = cross(away, turn), swing = turn[3] * side + cross(side, turn);
    return away + swing + swing;
}

static float32x4_t apart2(float32x4_t x, float32x4_t y, float32x4_t z, V at) {
    x = vsubq_f32(x, vdupq_n_f32(at[0])), y = vsubq_f32(y, vdupq_n_f32(at[1])), z = vsubq_f32(z, vdupq_n_f32(at[2]));
    return vaddq_f32(vaddq_f32(vmulq_f32(x, x), vmulq_f32(y, y)), vmulq_f32(z, z));
}

static u32 sets_near(u64 tree, V at, float reach, u16 *hits) {
    u32 sets = (LS32(tree + TREE_PROBES) + SET - 1) / SET, found = 0;
    const float *balls = (const float *)LS64(tree + TREE_BALLS);
    for (u32 k = 0; k < sets; k += 4) {
        float last[SET] = {0};
        if (sets - k < 4) memcpy(last, balls + 4 * k, (sets - k) * 16);
        float32x4x4_t four = vld4q_f32(sets - k < 4 ? last : balls + 4 * k);
        float32x4_t most = vaddq_f32(four.val[3], vdupq_n_f32(reach));
        uint32x4_t near = vcltq_f32(apart2(four.val[0], four.val[1], four.val[2], at), vmulq_f32(most, most));
        if (!vmaxvq_u32(near)) continue;
        u32 flags[4];
        vst1q_u32(flags, near);
        for (u32 lane = 0; lane < 4 && k + lane < sets && found < HITS; ++lane)
            if (flags[lane]) hits[found++] = (u16)(k + lane);
    }
    return found;
}

static void add_probe(Sum *sum, const u8 *probe, float weight) {
    int8x16_t low = vld1q_s8((const i8 *)probe), high = vld1q_s8((const i8 *)probe + SET);
    int16x8_t pairs[] = {vmovl_s8(vget_low_s8(low)), vmovl_high_s8(low), vmovl_s8(vget_low_s8(high)), vmovl_high_s8(high)};
    float32x4_t scale = vdupq_n_f32(weight * *(const float *)probe / 127);
    for (u32 k = 0; k < LIGHTS; ++k) {
        int16x8_t pair = pairs[(k + 1) / 2];
        int32x4_t four = k % 2 ? vmovl_s16(vget_low_s16(pair)) : vmovl_high_s16(pair);
        sum->light[k] = vaddq_f32(sum->light[k], vmulq_f32(vcvtq_f32_s32(four), scale));
    }
    sum->weight += weight, sum->shade += weight * ((float)probe[SHADE] / 255), ++sum->count;
}

static void add_set(Sum *sum, u64 tree, u32 set, V at, float reach, float share) {
    const float *places = (const float *)(LS64(tree + TREE_PLACES) + (u64)set * SET * PLACE_SIZE);
    const u8 *probes = (const u8 *)(LS64(tree + TREE_LIGHTS) + (u64)set * SET * LIGHT_SIZE);
    u32 left = LS32(tree + TREE_PROBES) - set * SET, count = left < SET ? left : SET;
    for (u32 k = 0; k < count; k += 4) {
        float32x4x3_t four = vld3q_f32(places + 3 * k);
        float32x4_t apart = vsqrtq_f32(apart2(four.val[0], four.val[1], four.val[2], at)), near = vsubq_f32(vdupq_n_f32(reach), apart);
        if (vmaxvq_f32(near) <= 0) continue;
        float weights[4];
        vst1q_f32(weights, vmulq_n_f32(near, 1 / (reach + LEAST)));
        for (u32 lane = 0; lane < 4 && k + lane < count; ++lane)
            if (weights[lane] > 0) add_probe(sum, probes + (u64)(k + lane) * LIGHT_SIZE, weights[lane] * weights[lane] * share);
    }
}

static float share_of(u32 name, u64 weights, u32 count) {
    for (u32 k = 0; k < count; ++k)
        if (LS32(weights + 16ull * k) == name) return *(const float *)(weights + 16ull * k + 4);
    return 1;
}

static void put(const Sum *sum, u64 lights, u64 shade) {
    if (sum->weight < LEAST) {
        memcpy((void *)lights, game_image() + NOTHING, OUTPUTS * sizeof(V));
        *(float *)shade = 1;
        return;
    }
    float all[LIGHTS * 4], part = 1 / sum->weight;
    for (u32 k = 0; k < LIGHTS; ++k) vst1q_f32(all + 4 * k, vmulq_n_f32(sum->light[k], part));
    for (u32 k = 0; k < OUTPUTS; ++k) SSV(lights + 16ull * k, ((V){all[3 * k], all[3 * k + 1], all[3 * k + 2], 0}));
    *(float *)shade = sum->shade * part;
}

static u32 blend(u64 lights, u64 shade, V at, u32 trees, u64 tree, u64 weights, u32 weights_count, float reach) {
    Sum sum = {0};
    for (u32 k = 0; k < trees; ++k, tree += TREE_SIZE) {
        u16 hits[HITS];
        V inside = inside_tree(tree, at);
        u32 found = sets_near(tree, inside, reach, hits);
        float share = found ? share_of(LS32(tree + TREE_NAME), weights, weights_count) : 0;
        for (u32 hit = 0; hit < found; ++hit) add_set(&sum, tree, hits[hit], inside, reach, share);
    }
    put(&sum, lights, shade);
    return sum.count;
}

static bool wanted(void) {
    static u32 calls;
    static bool fast;
    if (!(__atomic_fetch_add(&calls, 1, __ATOMIC_RELAXED) % 64)) fast = option(SET_FAST_LIGHT) != 0;
    return fast;
}

GUEST Ret f_0c26ef0(u64 lights, u64 shade, u64 at, u64 trees, u64 tree, u64 weights, u64 rsp, Thread *c, V reach, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    if (!wanted()) return f_0c26ef0_original(lights, shade, at, trees, tree, weights, rsp, c, reach, x1, x2, x3, x4, x5, x6, x7);
    SS32(LS64(rsp + ARGUMENT_COUNT), blend(lights, shade, LSV(at), (u32)trees, tree, weights, LS32(rsp + ARGUMENT_WEIGHTS), reach[0]));
    return (Ret){0};
}
