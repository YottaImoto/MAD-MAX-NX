#pragma once

#include <arm_neon.h>
#include <stdbool.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef unsigned __int128 u128;
typedef __int128 i128;

typedef float V __attribute__((vector_size(16)));
typedef double VD __attribute__((vector_size(16)));
typedef u8 VB __attribute__((vector_size(16)));
typedef i8 VSB __attribute__((vector_size(16)));
typedef u16 VH __attribute__((vector_size(16)));
typedef i16 VSH __attribute__((vector_size(16)));
typedef u32 VU __attribute__((vector_size(16)));
typedef i32 VI __attribute__((vector_size(16)));
typedef u64 VQ __attribute__((vector_size(16)));
typedef i64 VSQ __attribute__((vector_size(16)));

typedef struct Thread {
    u64 fs;
    u32 mxcsr;
    u32 pauses, idle, seen;
    u64 kept[4];
    void *fiber;
    void *host;
    double fpu[8];
    u32 fpu_top;
} Thread;

typedef struct {
    u64 rax, rdx;
    V x0, x1;
} Ret;

#define GUEST __attribute__((swiftcall))
#define INLINE static inline __attribute__((always_inline))

typedef GUEST Ret GuestFn(u64 rdi, u64 rsi, u64 rdx, u64 rcx, u64 r8, u64 r9, u64 rsp, Thread *c, V x0, V x1, V x2,
                          V x3, V x4, V x5, V x6, V x7);

void guest_int(Thread *c, u64 at, int number);
_Noreturn void guest_trap(Thread *c, u64 at);
_Noreturn void guest_missing(Thread *c, u64 at, const char *what);
void guest_pause(Thread *c);
void guest_idle(Thread *c);
u64 guest_tsc(void);
void guest_set_mxcsr(Thread *c, u32 value);

typedef u16 __attribute__((aligned(1), may_alias)) u16p;
typedef u32 __attribute__((aligned(1), may_alias)) u32p;
typedef u64 __attribute__((aligned(1), may_alias)) u64p;
typedef u8 __attribute__((may_alias)) u8p;
typedef float VP __attribute__((vector_size(16), aligned(1), may_alias));

#define LS8(a) (*(const u8p *)(a))
#define LS16(a) (*(const u16p *)(a))
#define LS32(a) (*(const u32p *)(a))
#define LS64(a) (*(const u64p *)(a))
#define LSV(a) (*(const VP *)(a))
#define SS8(a, v) (*(u8p *)(a) = (u8)(v))
#define SS16(a, v) (*(u16p *)(a) = (u16)(v))
#define SS32(a, v) (*(u32p *)(a) = (u32)(v))
#define SS64(a, v) (*(u64p *)(a) = (v))
#define SSV(a, v) (*(VP *)(a) = (v))

#define GUEST_AWAIT(bits)                                                                                              \
    INLINE u##bits LA##bits(u64 a) {                                                                                   \
        if (__builtin_expect((a & (sizeof(u##bits) - 1)) == 0, 1)) return __atomic_load_n((u##bits *)a, __ATOMIC_ACQUIRE); \
        u##bits v = *(const volatile u##bits##p *)a;                                                                   \
        __atomic_thread_fence(__ATOMIC_ACQUIRE);                                                                       \
        return v;                                                                                                      \
    }                                                                                                                  \
    INLINE u##bits LW##bits(u64 a) { return *(const volatile u##bits##p *)a; }
GUEST_AWAIT(8)
GUEST_AWAIT(16)
GUEST_AWAIT(32)
GUEST_AWAIT(64)

#define GUEST_STORE(bits)                                                                                              \
    INLINE void SO##bits(u64 a, u##bits v) {                                                                           \
        if (__builtin_expect((a & (sizeof(u##bits) - 1)) == 0, 1)) {                                                   \
            __atomic_store_n((u##bits *)a, v, __ATOMIC_RELEASE);                                                       \
            return;                                                                                                    \
        }                                                                                                              \
        __atomic_thread_fence(__ATOMIC_RELEASE);                                                                       \
        SS##bits(a, v);                                                                                                \
    }
GUEST_STORE(8)
GUEST_STORE(16)
GUEST_STORE(32)
GUEST_STORE(64)

#define LC16(a) __atomic_load_n((const u16 *)(a), __ATOMIC_ACQUIRE)
#define LC32(a) __atomic_load_n((const u32 *)(a), __ATOMIC_ACQUIRE)
#define LC64(a) __atomic_load_n((const u64 *)(a), __ATOMIC_ACQUIRE)
#define SC16(a, v) __atomic_store_n((u16 *)(a), (u16)(v), __ATOMIC_RELEASE)
#define SC32(a, v) __atomic_store_n((u32 *)(a), (u32)(v), __ATOMIC_RELEASE)
#define SC64(a, v) __atomic_store_n((u64 *)(a), (u64)(v), __ATOMIC_RELEASE)

#if GUEST_ORDERED
#define L8 LA8
#define L16 LA16
#define L32 LA32
#define L64 LA64
#define LI8 LA8
#define LI16 LA16
#define LI32 LA32
#define LI64 LA64
#define S8 SO8
#define S16 SO16
#define S32 SO32
#define S64 SO64
#else
#define L8 LS8
#define L16 LS16
#define L32 LS32
#define L64 LS64
#define LI8 LW8
#define LI16 LW16
#define LI32 LW32
#define LI64 LW64
#define S8 SS8
#define S16 SS16
#define S32 SS32
#define S64 SS64
#endif
#define LV LSV
#define SV SSV

#if GUEST_JOINED
#define GUEST_NEAR() __asm__ volatile("" : : : "memory")
#else
#define GUEST_NEAR()
#endif
#define GUEST_LFENCE() __atomic_thread_fence(__ATOMIC_ACQUIRE)
#define GUEST_SFENCE() __asm__ volatile("dmb ishst" : : : "memory")
#define PARITY(r) ((~__builtin_popcount((u8)(r))) & 1)
#define SHUFFLE(a, b, ...) __builtin_shufflevector(a, b, __VA_ARGS__)

INLINE float f32(u32 v) {
    float r;
    __builtin_memcpy(&r, &v, 4);
    return r;
}
INLINE u32 b32(float v) {
    u32 r;
    __builtin_memcpy(&r, &v, 4);
    return r;
}
INLINE double f64(u64 v) {
    double r;
    __builtin_memcpy(&r, &v, 8);
    return r;
}
INLINE u64 b64(double v) {
    u64 r;
    __builtin_memcpy(&r, &v, 8);
    return r;
}
INLINE V v_low32(u32 v) { return (V)(VU){v, 0, 0, 0}; }
INLINE V v_low64(u64 v) { return (V)(VQ){v, 0}; }
INLINE V v_f(V upper, float v) {
    upper[0] = v;
    return upper;
}
INLINE V v_d(V upper, double v) {
    VD r = (VD)upper;
    r[0] = v;
    return (V)r;
}
INLINE V v_select(VU mask, V a, V b) { return (V)((mask & (VU)a) | (~mask & (VU)b)); }
INLINE V v_max(V a, V b) { return v_select((VU)(a > b), a, b); }
INLINE V v_min(V a, V b) { return v_select((VU)(a < b), a, b); }
INLINE VD v_maxd(VD a, VD b) { return (VD)v_select((VU)(a > b), (V)a, (V)b); }
INLINE VD v_mind(VD a, VD b) { return (VD)v_select((VU)(a < b), (V)a, (V)b); }
INLINE V v_signs(V mask, V a, V b) { return v_select((VU)((VI)mask >> 31), a, b); }
INLINE V v_signsd(V mask, V a, V b) { return v_select((VU)((VSQ)mask >> 63), a, b); }
INLINE V v_signsb(V mask, V a, V b) { return v_select((VU)((VSB)mask >> 7), a, b); }

INLINE float s_rcp(float a) {
    float e = vrecpes_f32(a);
    return e * vrecpss_f32(a, e);
}
INLINE float s_rsqrt(float a) {
    float e = vrsqrtes_f32(a);
    return e * vrsqrtss_f32(a, e * e);
}
INLINE V v_rcp(V a) {
    float32x4_t e = vrecpeq_f32((float32x4_t)a);
    float32x4_t r = vmulq_f32(e, vrecpsq_f32((float32x4_t)a, e));
    return (V)r;
}
INLINE V v_rsqrt(V a) {
    float32x4_t x = (float32x4_t)a;
    float32x4_t e = vrsqrteq_f32(x);
    return (V)vmulq_f32(e, vrsqrtsq_f32(x, vmulq_f32(e, e)));
}

INLINE u32 cvt_i32(float a) { return a >= -2147483648.0f && a < 2147483648.0f ? (u32)(i32)a : 0x80000000u; }
INLINE u64 cvt_i64(float a) {
    return a >= -9223372036854775808.0f && a < 9223372036854775808.0f ? (u64)(i64)a : 0x8000000000000000ull;
}
INLINE u32 cvtd_i32(double a) { return a > -2147483649.0 && a < 2147483648.0 ? (u32)(i32)a : 0x80000000u; }
INLINE u64 cvtd_i64(double a) {
    return a >= -9223372036854775808.0 && a < 9223372036854775808.0 ? (u64)(i64)a : 0x8000000000000000ull;
}
INLINE V v_cvt_i32(V a) {
    VU good = (VU)(a >= -2147483648.0f) & (VU)(a < 2147483648.0f);
    return v_select(good, (V)vcvtq_s32_f32((float32x4_t)a), (V)(VU){0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u});
}

INLINE double f80_load(u64 a) {
    u64 m = LS64(a);
    u16 se = LS16(a + 8);
    u64 sign = (u64)(se >> 15) << 63;
    int exp = (se & 0x7FFF);
    if (exp == 0) return f64(sign);
    if (exp == 0x7FFF) return f64(sign | (0x7FFull << 52) | ((m & 0x7FFFFFFFFFFFFFFFull) ? 1ull : 0ull));
    int e = exp - 16383 + 1023;
    if (e <= 0) return f64(sign);
    if (e >= 0x7FF) return f64(sign | (0x7FFull << 52));
    return f64(sign | ((u64)e << 52) | ((m >> 11) & 0xFFFFFFFFFFFFFull));
}
INLINE void f80_store(u64 a, double v) {
    u64 bits = b64(v);
    u16 sign = (u16)((bits >> 48) & 0x8000);
    int e = (int)((bits >> 52) & 0x7FF);
    u64 frac = bits & 0xFFFFFFFFFFFFFull;
    if (e == 0) {
        SS64(a, 0);
        SS16(a + 8, sign);
    } else if (e == 0x7FF) {
        SS64(a, 0x8000000000000000ull | (frac << 11));
        SS16(a + 8, sign | 0x7FFF);
    } else {
        SS64(a, 0x8000000000000000ull | (frac << 11));
        SS16(a + 8, sign | (u16)(e - 1023 + 16383));
    }
}
INLINE void fpu_push(Thread *c, double v) { c->fpu_top = (c->fpu_top - 1) & 7; c->fpu[c->fpu_top] = v; }
INLINE void fpu_pop(Thread *c) { c->fpu_top = (c->fpu_top + 1) & 7; }
#define FPU_ST(c, i) ((c)->fpu[((c)->fpu_top + (i)) & 7])

INLINE V v_dot(V a, V b, int mask) {
    V p = a * b;
    V m = {mask & 16 ? p[0] : 0, mask & 32 ? p[1] : 0, mask & 64 ? p[2] : 0, mask & 128 ? p[3] : 0};
    float s = (m[0] + m[1]) + (m[2] + m[3]);
    return (V){mask & 1 ? s : 0, mask & 2 ? s : 0, mask & 4 ? s : 0, mask & 8 ? s : 0};
}
INLINE V v_dotd(V a, V b, int mask) {
    VD p = (VD)a * (VD)b;
    double s = (mask & 16 ? p[0] : 0.0) + (mask & 32 ? p[1] : 0.0);
    return (V)(VD){mask & 1 ? s : 0.0, mask & 2 ? s : 0.0};
}
INLINE V v_cvtd_i32(V a) {
    VD d = (VD)a;
    return (V)(VU){cvtd_i32(d[0]), cvtd_i32(d[1]), 0, 0};
}
INLINE V v_hadd(V a, V b) { return (V)vpaddq_f32((float32x4_t)a, (float32x4_t)b); }
INLINE u32 v_mask32(V a) {
    static const i32 shift[4] = {0, 1, 2, 3};
    return vaddvq_u32(vshlq_u32(vshrq_n_u32((uint32x4_t)a, 31), vld1q_s32(shift)));
}
INLINE u32 v_mask64(V a) { return (u32)(((VQ)a)[0] >> 63 | (((VQ)a)[1] >> 63) << 1); }
INLINE u32 v_mask8(V a) {
    static const i8 shift[16] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7};
    uint8x16_t bits = vshlq_u8(vshrq_n_u8((uint8x16_t)a, 7), vld1q_s8(shift));
    return vaddv_u8(vget_low_u8(bits)) | (u32)vaddv_u8(vget_high_u8(bits)) << 8;
}
INLINE V v_pshufb(V a, V b) {
    return (V)vqtbl1q_u8((uint8x16_t)a, vandq_u8((uint8x16_t)b, vdupq_n_u8(0x8F)));
}
INLINE V v_permil(V a, V control) {
    VU k = (VU)control & 3;
    VU bytes = k * 0x04040404u + 0x03020100u;
    return (V)vqtbl1q_u8((uint8x16_t)a, (uint8x16_t)bytes);
}
INLINE V v_permild(V a, V control) {
    VQ v = (VQ)a, k = (VQ)control;
    return (V)(VQ){v[k[0] >> 1 & 1], v[k[1] >> 1 & 1]};
}
INLINE V v_shl32(V a, u64 n) { return n > 31 ? (V)(VU){0} : (V)((VU)a << (u32)n); }
INLINE V v_shr32(V a, u64 n) { return n > 31 ? (V)(VU){0} : (V)((VU)a >> (u32)n); }
INLINE V v_sar32(V a, u64 n) { return (V)((VI)a >> (i32)(n > 31 ? 31 : n)); }
INLINE V v_shl64(V a, u64 n) { return n > 63 ? (V)(VU){0} : (V)((VQ)a << n); }
INLINE V v_shr64(V a, u64 n) { return n > 63 ? (V)(VU){0} : (V)((VQ)a >> n); }
INLINE V v_shl16(V a, u64 n) { return n > 15 ? (V)(VU){0} : (V)((VH)a << (u16)n); }
INLINE V v_shr16(V a, u64 n) { return n > 15 ? (V)(VU){0} : (V)((VH)a >> (u16)n); }
INLINE V v_sar16(V a, u64 n) { return (V)((VSH)a >> (i16)(n > 15 ? 15 : n)); }
INLINE V v_packuswb(V a, V b) { return (V)vcombine_u8(vqmovun_s16((int16x8_t)a), vqmovun_s16((int16x8_t)b)); }
INLINE V v_packsswb(V a, V b) { return (V)vcombine_s8(vqmovn_s16((int16x8_t)a), vqmovn_s16((int16x8_t)b)); }
INLINE V v_packssdw(V a, V b) { return (V)vcombine_s16(vqmovn_s32((int32x4_t)a), vqmovn_s32((int32x4_t)b)); }
INLINE V v_packusdw(V a, V b) { return (V)vcombine_u16(vqmovun_s32((int32x4_t)a), vqmovun_s32((int32x4_t)b)); }
INLINE V v_madd16(V a, V b) {
    int32x4_t low = vmull_s16(vget_low_s16((int16x8_t)a), vget_low_s16((int16x8_t)b));
    int32x4_t high = vmull_s16(vget_high_s16((int16x8_t)a), vget_high_s16((int16x8_t)b));
    return (V)vpaddq_s32(low, high);
}
INLINE V v_maddubs(V a, V b) {
    int16x8_t low = vmulq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_low_u8((uint8x16_t)a))), vmovl_s8(vget_low_s8((int8x16_t)b)));
    int16x8_t high = vmulq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_high_u8((uint8x16_t)a))), vmovl_s8(vget_high_s8((int8x16_t)b)));
    return (V)vqaddq_s16(vuzp1q_s16(low, high), vuzp2q_s16(low, high));
}
INLINE V v_mulhrs(V a, V b) { return (V)vqrdmulhq_s16((int16x8_t)a, (int16x8_t)b); }
INLINE V v_mulh16(V a, V b) {
    int32x4_t low = vmull_s16(vget_low_s16((int16x8_t)a), vget_low_s16((int16x8_t)b));
    int32x4_t high = vmull_s16(vget_high_s16((int16x8_t)a), vget_high_s16((int16x8_t)b));
    return (V)vuzp2q_s16((int16x8_t)low, (int16x8_t)high);
}
INLINE V v_sad(V a, V b) {
    uint16x8_t s = vpaddlq_u8(vabdq_u8((uint8x16_t)a, (uint8x16_t)b));
    return (V)vpaddlq_u32(vpaddlq_u16(s));
}
INLINE V v_sign16(V a, V b) {
    VSH s = (VSH)b;
    return (V)(((VSH)a & (s > 0)) | (-(VSH)a & (s < 0)));
}
INLINE V v_muleven(V a, V b) { return (V)(((VQ)a & 0xFFFFFFFFull) * ((VQ)b & 0xFFFFFFFFull)); }
INLINE V v_half(V a) { return (V)vcvt_f32_f16((float16x4_t)vget_low_u16((uint16x8_t)a)); }
INLINE bool v_zero(V a) { return (((VQ)a)[0] | ((VQ)a)[1]) == 0; }

INLINE void div64(u64 *rax, u64 *rdx, u64 by) {
    if (__builtin_expect(*rdx == 0, 1)) {
        u64 a = *rax;
        *rax = a / by;
        *rdx = a % by;
        return;
    }
    u128 a = (u128)*rdx << 64 | *rax;
    *rax = (u64)(a / by);
    *rdx = (u64)(a % by);
}
INLINE void idiv64(u64 *rax, u64 *rdx, i64 by) {
    if (__builtin_expect(*rdx == (u64)((i64)*rax >> 63), 1)) {
        i64 a = (i64)*rax;
        *rax = by == -1 ? 0 - (u64)a : (u64)(a / by);
        *rdx = by == -1 ? 0 : (u64)(a % by);
        return;
    }
    i128 a = (i128)((u128)*rdx << 64 | *rax);
    *rax = (u64)(a / by);
    *rdx = (u64)(a % by);
}

INLINE bool cas128(u64 at, u64 *rax, u64 *rdx, u64 rbx, u64 rcx) {
    u128 old = (u128)*rdx << 64 | *rax;
    bool done = __atomic_compare_exchange_n((u128 *)at, &old, (u128)rcx << 64 | rbx, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    *rax = (u64)old;
    *rdx = (u64)(old >> 64);
    return done;
}
