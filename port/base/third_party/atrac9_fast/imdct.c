#include "names.h"
#include <arm_neon.h>
#include <math.h>
#include <string.h>
#include "imdct.h"
#include "tables.h"

static float Sin[9][256] __attribute__((aligned(16)));
static float Cos[9][256] __attribute__((aligned(16)));
static float Window[3][256] __attribute__((aligned(16)));
static unsigned short Shuffle[3][256];

static inline float32x4_t Reversed(const float* at)
{
	const float32x4_t half = vrev64q_f32(vld1q_f32(at));
	return vextq_f32(half, half, 2);
}

void InitImdct(int frameBits)
{
	const int size = 1 << frameBits, set = frameBits - 6;
	for (int bits = 0; bits < 9; bits++)
	{
		for (int i = 0; i < 1 << bits; i++)
		{
			Sin[bits][i] = (float)SinTables[bits][i];
			Cos[bits][i] = (float)CosTables[bits][i];
		}
	}
	for (int i = 0; i < size; i++)
	{
		const int from = ShuffleTables[frameBits][i];
		Window[set][i] = (float)ImdctWindow[set][i];
		Shuffle[set][i] = (unsigned short)(from & 1 ? size / 2 + (from >> 1) : from >> 1);
	}
}

static void Rotate(int bits, const float* input, float* re, float* im)
{
	const int half = 1 << (bits - 1), last = 2 * half - 1;
	for (int k = 0; k < half; k += 4)
	{
		const float32x4_t c = vld1q_f32(Cos[bits] + k), s = vld1q_f32(Sin[bits] + k);
		const float32x4_t a = vld2q_f32(input + 2 * k).val[0], odd = vld2q_f32(input + last - 2 * k - 7).val[1];
		const float32x4_t turned = vrev64q_f32(odd), b = vextq_f32(turned, turned, 2);
		vst1q_f32(re + k, vfmaq_f32(vmulq_f32(a, c), b, s));
		vst1q_f32(im + k, vfmsq_f32(vmulq_f32(a, s), b, c));
	}
}

typedef struct {
	float32x4_t re, im;
} Pair;

static inline Pair Load(const float* re, const float* im, int at) { return (Pair){vld1q_f32(re + at), vld1q_f32(im + at)}; }
static inline void Store(float* re, float* im, int at, Pair value) { vst1q_f32(re + at, value.re), vst1q_f32(im + at, value.im); }
static inline Pair Sum(Pair a, Pair b) { return (Pair){vaddq_f32(a.re, b.re), vaddq_f32(a.im, b.im)}; }
static inline Pair Turn(Pair x, Pair y, float32x4_t s, float32x4_t c)
{
	const float32x4_t a = vsubq_f32(x.re, y.re), b = vsubq_f32(x.im, y.im);
	return (Pair){vfmaq_f32(vmulq_f32(a, c), b, s), vfmsq_f32(vmulq_f32(a, s), b, c)};
}

static void TwoStages(float* re, float* im, int count, int bits)
{
	const int quarter = 1 << (bits - 1);
	const float *s = Sin[bits], *c = Cos[bits], *nextS = Sin[bits - 1], *nextC = Cos[bits - 1];
	for (int block = 0; block < count; block += 4 * quarter, re += 4 * quarter, im += 4 * quarter)
	{
		for (int i = 0; i < quarter; i += 4)
		{
			const Pair x0 = Load(re, im, i), x1 = Load(re, im, i + quarter), x2 = Load(re, im, i + 2 * quarter), x3 = Load(re, im, i + 3 * quarter);
			const float32x4_t s2 = vld1q_f32(nextS + i), c2 = vld1q_f32(nextC + i);
			const Pair y0 = Sum(x0, x2), y1 = Sum(x1, x3);
			const Pair y2 = Turn(x0, x2, vld1q_f32(s + i), vld1q_f32(c + i)), y3 = Turn(x1, x3, vld1q_f32(s + i + quarter), vld1q_f32(c + i + quarter));
			Store(re, im, i, Sum(y0, y1));
			Store(re, im, i + quarter, Turn(y0, y1, s2, c2));
			Store(re, im, i + 2 * quarter, Sum(y2, y3));
			Store(re, im, i + 3 * quarter, Turn(y2, y3, s2, c2));
		}
	}
}

static void StageOfFour(float* re, float* im, int count)
{
	const float32x4_t s = vld1q_f32(Sin[2]), c = vld1q_f32(Cos[2]);
	for (int i = 0; i < count; i += 8)
	{
		const Pair x = Load(re, im, i), y = Load(re, im, i + 4);
		Store(re, im, i, Sum(x, y));
		Store(re, im, i + 4, Turn(x, y, s, c));
	}
}

static void LastStages(float* re, float* im, int count)
{
	const float32x4_t s0 = vdupq_n_f32(Sin[1][0]), c0 = vdupq_n_f32(Cos[1][0]), s1 = vdupq_n_f32(Sin[1][1]), c1 = vdupq_n_f32(Cos[1][1]), s = vdupq_n_f32(Sin[0][0]), c = vdupq_n_f32(Cos[0][0]);
	for (int i = 0; i < count; i += 16)
	{
		float32x4x4_t r = vld4q_f32(re + i), m = vld4q_f32(im + i);
		const Pair x0 = {r.val[0], m.val[0]}, x1 = {r.val[1], m.val[1]}, x2 = {r.val[2], m.val[2]}, x3 = {r.val[3], m.val[3]};
		const Pair y0 = Sum(x0, x2), y1 = Sum(x1, x3), y2 = Turn(x0, x2, s0, c0), y3 = Turn(x1, x3, s1, c1);
		const Pair z0 = Sum(y0, y1), z1 = Turn(y0, y1, s, c), z2 = Sum(y2, y3), z3 = Turn(y2, y3, s, c);
		r.val[0] = z0.re, r.val[1] = z1.re, r.val[2] = z2.re, r.val[3] = z3.re;
		m.val[0] = z0.im, m.val[1] = z1.im, m.val[2] = z2.im, m.val[3] = z3.im;
		vst4q_f32(re + i, r);
		vst4q_f32(im + i, m);
	}
}

static void Dct4(int bits, const float* input, float* output)
{
	const int size = 1 << bits, half = size / 2;
	float parts[MAX_FRAME_SAMPLES] __attribute__((aligned(16)));
	float *re = parts, *im = parts + half;
	Rotate(bits, input, re, im);
	int stage = bits - 2;
	for (; stage > 2; stage -= 2) TwoStages(re, im, half, stage);
	if (stage == 2) StageOfFour(re, im, half);
	LastStages(re, im, half);
	const unsigned short* shuffle = Shuffle[bits - 6];
	for (int i = 0; i < size; i++) output[i] = parts[shuffle[i]];
}

static inline int16x4_t Sample(float32x4_t value) { return vqmovn_s32(vcvtaq_s32_f32(value)); }

void RunImdct(Mdct* mdct, const float* input, short* output)
{
	const int bits = mdct->Bits, size = 1 << bits, half = size / 2;
	const float* window = Window[bits - 6];
	float* previous = mdct->Previous;
	float turned[MAX_FRAME_SAMPLES] __attribute__((aligned(16)));
	Dct4(bits, input, turned);
	for (int i = 0; i < half; i += 4)
	{
		const float32x4_t first = vfmaq_f32(vld1q_f32(previous + i), vld1q_f32(window + i), vld1q_f32(turned + i + half));
		const float32x4_t second = vfmaq_f32(vld1q_f32(previous + i + half), vld1q_f32(window + i + half), Reversed(turned + size - 4 - i));
		vst1_s16(output + i, Sample(first));
		vst1_s16(output + i + half, Sample(vnegq_f32(second)));
	}
	for (int i = 0; i < half; i += 4)
	{
		vst1q_f32(previous + i, vmulq_f32(Reversed(window + size - 4 - i), vnegq_f32(Reversed(turned + half - 4 - i))));
		vst1q_f32(previous + i + half, vmulq_f32(Reversed(window + half - 4 - i), vld1q_f32(turned + i)));
	}
}
