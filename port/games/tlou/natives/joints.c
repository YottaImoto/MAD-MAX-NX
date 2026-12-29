#include "runtime.h"

#include <arm_neon.h>

enum { RIG_SKELETON = 0x30, PLACES_FROM = 0x00, JOINTS = 0x0A, TASK_OBJECT = 0x00, TASK_JOINTS = 0x10, TASK_PLACES = 0x18, JOINT_SIZE = 0x40, PLACE_SIZE = 0x20 };
enum { ROWS = 16, REPORT_RUNS = 1 << 14 };

typedef struct {
    float32x4_t x, y, z;
} Axis;

typedef struct {
    float32x4_t row[4];
} Four;

GuestFn f_0a1e290_original;

static struct {
    u64 runs __attribute__((aligned(64))), joints;
} rows[ROWS];

static float32x4_t vector(u64 at) { return vld1q_f32((const float *)at); }

static float32x4_t least(float value) { return vdupq_n_f32(value); }

static Four crossed(Four in) {
    float32x4x2_t low = vtrnq_f32(in.row[0], in.row[1]), high = vtrnq_f32(in.row[2], in.row[3]);
    return (Four){{vcombine_f32(vget_low_f32(low.val[0]), vget_low_f32(high.val[0])), vcombine_f32(vget_low_f32(low.val[1]), vget_low_f32(high.val[1])),
                   vcombine_f32(vget_high_f32(low.val[0]), vget_high_f32(high.val[0])), vcombine_f32(vget_high_f32(low.val[1]), vget_high_f32(high.val[1]))}};
}

static Four across(u64 joint, u32 row) {
    joint += 16 * row;
    return crossed((Four){{vector(joint), vector(joint + JOINT_SIZE), vector(joint + 2 * JOINT_SIZE), vector(joint + 3 * JOINT_SIZE)}});
}

static float32x4_t shortened(float32x4_t square) {
    float32x4_t guess = vrsqrteq_f32(square), root = vmulq_f32(guess, vrsqrtsq_f32(square, vmulq_f32(guess, guess)));
    float32x4_t left = vsubq_f32(least(0), vaddq_f32(vmulq_f32(vmulq_f32(root, root), square), least(-1)));
    return vaddq_f32(root, vmulq_f32(vmulq_f32(root, least(0.5f)), left));
}

static Axis even(Axis axis, u32 number) {
    float32x4_t square = vaddq_f32(vmulq_f32(axis.z, axis.z), vaddq_f32(vmulq_f32(axis.x, axis.x), vmulq_f32(axis.y, axis.y))), scale = shortened(square);
    uint32x4_t good = vcltq_f32(least(1e-30f), square);
    return (Axis){vbslq_f32(good, vmulq_f32(axis.x, scale), least(number == 0)), vbslq_f32(good, vmulq_f32(axis.y, scale), least(number == 1)), vbslq_f32(good, vmulq_f32(axis.z, scale), least(number == 2))};
}

static Four turns_of(const Axis m[3]) {
    float32x4_t two = vaddq_f32(m[0].x, m[1].y), trace = vaddq_f32(two, m[2].z);
    uint32x4_t plain = vcgtq_f32(trace, least(0)), second = vcltq_f32(m[0].x, m[1].y), third = vcltq_f32(vbslq_f32(second, m[1].y, m[0].x), m[2].z);
    float32x4_t first_left = vsubq_f32(m[0].x, vaddq_f32(m[1].y, m[2].z)), second_left = vsubq_f32(m[1].y, vaddq_f32(m[2].z, m[0].x)), third_left = vsubq_f32(m[2].z, two);
    float32x4_t left = vbslq_f32(plain, trace, vbslq_f32(third, third_left, vbslq_f32(second, second_left, first_left)));
    float32x4_t root = vsqrtq_f32(vaddq_f32(left, least(1))), big = vmulq_f32(root, least(0.5f)), rest = vbslq_f32(vceqq_f32(root, least(0)), root, vdivq_f32(least(0.5f), root));
    float32x4_t xy = vmulq_f32(vaddq_f32(m[0].y, m[1].x), rest), xz = vmulq_f32(vaddq_f32(m[0].z, m[2].x), rest), yz = vmulq_f32(vaddq_f32(m[1].z, m[2].y), rest);
    float32x4_t x = vmulq_f32(vsubq_f32(m[1].z, m[2].y), rest), y = vmulq_f32(vsubq_f32(m[2].x, m[0].z), rest), z = vmulq_f32(vsubq_f32(m[0].y, m[1].x), rest);
    return (Four){{vbslq_f32(plain, x, vbslq_f32(third, xz, vbslq_f32(second, xy, big))), vbslq_f32(plain, y, vbslq_f32(third, yz, vbslq_f32(second, big, xy))),
                   vbslq_f32(plain, z, vbslq_f32(third, big, vbslq_f32(second, yz, xz))), vbslq_f32(plain, big, vbslq_f32(third, z, vbslq_f32(second, y, x)))}};
}

static float32x4_t along(float32x4_t a, float32x4_t b, float32x4_t d, const float32x4_t object[4], u32 k) {
    return vaddq_f32(vaddq_f32(vmulq_n_f32(a, object[0][k]), vmulq_n_f32(b, object[1][k])), vmulq_n_f32(d, object[2][k]));
}

static void four_places(u64 joint, const float32x4_t object[4], u64 place) {
    Four rows[3] = {across(joint, 0), across(joint, 1), across(joint, 2)}, scale = across(joint, 3), at = {{[3] = least(1)}};
    Axis axis[3];
    for (u32 k = 0; k < 3; ++k) {
        float32x4_t a = vmulq_f32(scale.row[k], rows[0].row[k]), b = vmulq_f32(scale.row[k], rows[1].row[k]), d = vmulq_f32(scale.row[k], rows[2].row[k]);
        axis[k] = even((Axis){along(a, b, d, object, 0), along(a, b, d, object, 1), along(a, b, d, object, 2)}, k);
        at.row[k] = vaddq_f32(along(rows[0].row[3], rows[1].row[3], rows[2].row[3], object, k), least(object[3][k]));
    }
    Four turns = crossed(turns_of(axis));
    at = crossed(at);
    for (u32 k = 0; k < 4; ++k) vst1q_f32((float *)(place + k * (u64)PLACE_SIZE), at.row[k]), vst1q_f32((float *)(place + k * (u64)PLACE_SIZE + 16), turns.row[k]);
}

static void count(const Thread *c, u32 joints) {
    u32 row = (u64)c >> 8 & (ROWS - 1);
    __atomic_fetch_add(&rows[row].joints, joints, __ATOMIC_RELAXED);
    if (__atomic_add_fetch(&rows[row].runs, 1, __ATOMIC_RELAXED) % REPORT_RUNS) return;
    u64 all = 0;
    for (u32 k = 0; k < ROWS; ++k) all += rows[k].joints;
    say("fast joints: %llu joints turned into places", all);
}

GUEST Ret f_0a1e290(u64 answer, u64 rsi, u64 rdx, u64 rig, u64 task, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2, V x3, V x4, V x5, V x6, V x7) {
    u64 skeleton = LS64(rig + RIG_SKELETON);
    u32 joints = LS16(skeleton + JOINTS);
    if (!option(SET_FAST_JOINTS) || joints < 4) return f_0a1e290_original(answer, rsi, rdx, rig, task, r9, rsp, c, x0, x1, x2, x3, x4, x5, x6, x7);
    u64 from = LS64(task + TASK_OBJECT), joint = LS64(task + TASK_JOINTS), place = LS64(task + TASK_PLACES) + LS16(skeleton + PLACES_FROM) * (u64)PLACE_SIZE;
    const float32x4_t object[4] = {vector(from), vector(from + 16), vector(from + 32), vector(from + 48)};
    for (u32 done = 0; done < joints; done += 4) {
        u64 k = done + 4 < joints ? done : joints - 4;
        four_places(joint + k * JOINT_SIZE, object, place + k * PLACE_SIZE);
    }
    count(c, joints);
    SS32(answer, 0);
    return (Ret){.rax = answer};
}
