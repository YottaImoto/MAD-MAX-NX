#pragma once

constexpr char screen_text[] = R"metal(#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct main0_out
{
    float2 place [[user(locn0)]];
    float4 gl_Position [[position]];
};

vertex main0_out main0(uint gl_VertexIndex [[vertex_id]])
{
    main0_out out = {};
    out.place = float2(float((int(gl_VertexIndex) << 1) & 2), float(int(gl_VertexIndex) & 2));
    out.gl_Position = float4((out.place.x * 2.0) - 1.0, 1.0 - (out.place.y * 2.0), 0.0, 1.0);
    return out;
}

)metal";

constexpr char easu_text[] = R"metal(#pragma clang diagnostic ignored "-Wmissing-prototypes"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Sizes
{
    float2 texel;
    float2 ratio;
    float strength;
    float flatness;
};

struct main0_out
{
    float4 color [[color(0)]];
};

struct main0_in
{
    float2 place [[user(locn0)]];
};

static inline __attribute__((always_inline))
float2 halves(thread const uint& value, thread const uint& kind)
{
    float2 _46;
    if (kind == 1u)
    {
        _46 = float2(as_type<float>(value));
    }
    else
    {
        _46 = float2(as_type<half2>(value));
    }
    float2 both = _46;
    float2 _59;
    if (kind == 2u)
    {
        _59 = both.xx;
    }
    else
    {
        float2 _68;
        if (kind == 3u)
        {
            _68 = both.yy;
        }
        else
        {
            _68 = both;
        }
        _59 = _68;
    }
    return _59;
}

static inline __attribute__((always_inline))
uint dk_h2op(thread const uint& way, thread const uint& a, thread const uint& b, thread const uint& c)
{
    if ((way & 32768u) != 0u)
    {
        return as_type<uint>(half2(float2(as_type<float>(a), as_type<float>(b))));
    }
    uint param = a;
    uint param_1 = (way >> uint(2)) & 3u;
    float2 x = halves(param, param_1) * (((way & 64u) != 0u) ? (-1.0) : 1.0);
    uint param_2 = b;
    uint param_3 = (way >> uint(4)) & 3u;
    float2 y = halves(param_2, param_3) * (((way & 128u) != 0u) ? (-1.0) : 1.0);
    float2 _130;
    if ((way & 3u) == 0u)
    {
        _130 = x + y;
    }
    else
    {
        float2 _140;
        if ((way & 3u) == 1u)
        {
            _140 = x * y;
        }
        else
        {
            uint param_4 = c;
            uint param_5 = (way >> uint(10)) & 3u;
            _140 = (x * y) + (halves(param_4, param_5) * (((way & 4096u) != 0u) ? (-1.0) : 1.0));
        }
        _130 = _140;
    }
    float2 result = _130;
    if ((way & 65536u) != 0u)
    {
        result = fast::clamp(result, float2(0.0), float2(1.0));
    }
    uint _182;
    if ((way & 16384u) != 0u)
    {
        _182 = as_type<uint>(result.x);
    }
    else
    {
        _182 = as_type<uint>(half2(result));
    }
    return _182;
}

static inline __attribute__((always_inline))
float h2x(thread const uint& p)
{
    uint param = 16384u;
    uint param_1 = p;
    uint param_2 = 0u;
    uint param_3 = 0u;
    return as_type<float>(dk_h2op(param, param_1, param_2, param_3));
}

static inline __attribute__((always_inline))
float h2y(thread const uint& p)
{
    uint param = 16396u;
    uint param_1 = p;
    uint param_2 = 0u;
    uint param_3 = 0u;
    return as_type<float>(dk_h2op(param, param_1, param_2, param_3));
}

static inline __attribute__((always_inline))
float rcpLo(thread const float& x)
{
    return as_type<float>(2129690299u - as_type<uint>(x));
}

static inline __attribute__((always_inline))
float rsqLo(thread const float& x)
{
    return as_type<float>(1597275508u - (as_type<uint>(x) >> 1u));
}

static inline __attribute__((always_inline))
float h2sum(thread const uint& p)
{
    uint param = 16432u;
    uint param_1 = p;
    uint param_2 = p;
    uint param_3 = 0u;
    return as_type<float>(dk_h2op(param, param_1, param_2, param_3));
}

fragment main0_out main0(main0_in in [[stage_in]], constant Sizes& _254 [[buffer(5)]], texture2d<float> picture [[texture(0)]], sampler pictureSmplr [[sampler(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float4 bilinear = picture.sample(pictureSmplr, in.place, level(0.0));
    float2 rcpIn = _254.texel;
    float2 pp = (gl_FragCoord.xy * _254.ratio) - float2(0.5);
    float2 fp = floor(pp);
    pp -= fp;
    float2 p0 = (fp + float2(1.0, -1.0)) * rcpIn;
    float2 p1 = (fp + float2(0.0, 1.0)) * rcpIn;
    float2 p2 = (fp + float2(2.0, 1.0)) * rcpIn;
    float2 p3 = (fp + float2(1.0, 2.0)) * rcpIn;
    uint ijG = 0u;
    uint feG = 0u;
    float4 q = picture.gather(pictureSmplr, p1, int2(0), component::y);
    uint param = 32768u;
    uint param_1 = as_type<uint>(q.x);
    uint param_2 = as_type<uint>(q.y);
    uint param_3 = 0u;
    ijG = dk_h2op(param, param_1, param_2, param_3);
    uint param_4 = 32768u;
    uint param_5 = as_type<uint>(q.z);
    uint param_6 = as_type<uint>(q.w);
    uint param_7 = 0u;
    feG = dk_h2op(param_4, param_5, param_6, param_7);
    uint klG = 0u;
    uint hgG = 0u;
    float4 q_1 = picture.gather(pictureSmplr, p2, int2(0), component::y);
    uint param_8 = 32768u;
    uint param_9 = as_type<uint>(q_1.x);
    uint param_10 = as_type<uint>(q_1.y);
    uint param_11 = 0u;
    klG = dk_h2op(param_8, param_9, param_10, param_11);
    uint param_12 = 32768u;
    uint param_13 = as_type<uint>(q_1.z);
    uint param_14 = as_type<uint>(q_1.w);
    uint param_15 = 0u;
    hgG = dk_h2op(param_12, param_13, param_14, param_15);
    uint ijR = 0u;
    uint feR = 0u;
    float4 q_2 = picture.gather(pictureSmplr, p1, int2(0), component::x);
    uint param_16 = 32768u;
    uint param_17 = as_type<uint>(q_2.x);
    uint param_18 = as_type<uint>(q_2.y);
    uint param_19 = 0u;
    ijR = dk_h2op(param_16, param_17, param_18, param_19);
    uint param_20 = 32768u;
    uint param_21 = as_type<uint>(q_2.z);
    uint param_22 = as_type<uint>(q_2.w);
    uint param_23 = 0u;
    feR = dk_h2op(param_20, param_21, param_22, param_23);
    uint ijB = 0u;
    uint feB = 0u;
    float4 q_3 = picture.gather(pictureSmplr, p1, int2(0), component::z);
    uint param_24 = 32768u;
    uint param_25 = as_type<uint>(q_3.x);
    uint param_26 = as_type<uint>(q_3.y);
    uint param_27 = 0u;
    ijB = dk_h2op(param_24, param_25, param_26, param_27);
    uint param_28 = 32768u;
    uint param_29 = as_type<uint>(q_3.z);
    uint param_30 = as_type<uint>(q_3.w);
    uint param_31 = 0u;
    feB = dk_h2op(param_28, param_29, param_30, param_31);
    uint klR = 0u;
    uint hgR = 0u;
    float4 q_4 = picture.gather(pictureSmplr, p2, int2(0), component::x);
    uint param_32 = 32768u;
    uint param_33 = as_type<uint>(q_4.x);
    uint param_34 = as_type<uint>(q_4.y);
    uint param_35 = 0u;
    klR = dk_h2op(param_32, param_33, param_34, param_35);
    uint param_36 = 32768u;
    uint param_37 = as_type<uint>(q_4.z);
    uint param_38 = as_type<uint>(q_4.w);
    uint param_39 = 0u;
    hgR = dk_h2op(param_36, param_37, param_38, param_39);
    uint klB = 0u;
    uint hgB = 0u;
    float4 q_5 = picture.gather(pictureSmplr, p2, int2(0), component::z);
    uint param_40 = 32768u;
    uint param_41 = as_type<uint>(q_5.x);
    uint param_42 = as_type<uint>(q_5.y);
    uint param_43 = 0u;
    klB = dk_h2op(param_40, param_41, param_42, param_43);
    uint param_44 = 32768u;
    uint param_45 = as_type<uint>(q_5.z);
    uint param_46 = as_type<uint>(q_5.w);
    uint param_47 = 0u;
    hgB = dk_h2op(param_44, param_45, param_46, param_47);
    uint param_48 = feR;
    uint param_49 = feG;
    uint param_50 = feB;
    float3 f3 = float3(h2x(param_48), h2x(param_49), h2x(param_50));
    uint param_51 = hgR;
    uint param_52 = hgG;
    uint param_53 = hgB;
    float3 g3 = float3(h2y(param_51), h2y(param_52), h2y(param_53));
    uint param_54 = ijR;
    uint param_55 = ijG;
    uint param_56 = ijB;
    float3 j3 = float3(h2y(param_54), h2y(param_55), h2y(param_56));
    uint param_57 = klR;
    uint param_58 = klG;
    uint param_59 = klB;
    float3 k3 = float3(h2x(param_57), h2x(param_58), h2x(param_59));
    float3 min4 = fast::min(fast::min(f3, g3), fast::min(j3, k3));
    float3 max4 = fast::max(fast::max(f3, g3), fast::max(j3, k3));
    float3 range4 = max4 - min4;
    if (fast::max(fast::max(range4.x, range4.y), range4.z) < _254.flatness)
    {
        out.color = bilinear;
        return out;
    }
    uint bcG = 0u;
    float4 q_6 = picture.gather(pictureSmplr, p0, int2(0), component::y);
    uint param_60 = 32768u;
    uint param_61 = as_type<uint>(q_6.x);
    uint param_62 = as_type<uint>(q_6.y);
    uint param_63 = 0u;
    bcG = dk_h2op(param_60, param_61, param_62, param_63);
    uint noG = 0u;
    float4 q_7 = picture.gather(pictureSmplr, p3, int2(0), component::y);
    uint param_64 = 32768u;
    uint param_65 = as_type<uint>(q_7.x);
    uint param_66 = as_type<uint>(q_7.y);
    uint param_67 = 0u;
    noG = dk_h2op(param_64, param_65, param_66, param_67);
    uint bcR = 0u;
    float4 q_8 = picture.gather(pictureSmplr, p0, int2(0), component::x);
    uint param_68 = 32768u;
    uint param_69 = as_type<uint>(q_8.x);
    uint param_70 = as_type<uint>(q_8.y);
    uint param_71 = 0u;
    bcR = dk_h2op(param_68, param_69, param_70, param_71);
    uint bcB = 0u;
    float4 q_9 = picture.gather(pictureSmplr, p0, int2(0), component::z);
    uint param_72 = 32768u;
    uint param_73 = as_type<uint>(q_9.x);
    uint param_74 = as_type<uint>(q_9.y);
    uint param_75 = 0u;
    bcB = dk_h2op(param_72, param_73, param_74, param_75);
    uint noR = 0u;
    float4 q_10 = picture.gather(pictureSmplr, p3, int2(0), component::x);
    uint param_76 = 32768u;
    uint param_77 = as_type<uint>(q_10.x);
    uint param_78 = as_type<uint>(q_10.y);
    uint param_79 = 0u;
    noR = dk_h2op(param_76, param_77, param_78, param_79);
    uint noB = 0u;
    float4 q_11 = picture.gather(pictureSmplr, p3, int2(0), component::z);
    uint param_80 = 32768u;
    uint param_81 = as_type<uint>(q_11.x);
    uint param_82 = as_type<uint>(q_11.y);
    uint param_83 = 0u;
    noB = dk_h2op(param_80, param_81, param_82, param_83);
    uint param_84 = 0u;
    uint param_85 = bcR;
    uint param_86 = bcB;
    uint param_87 = 0u;
    uint param_88 = 18u;
    uint param_89 = dk_h2op(param_84, param_85, param_86, param_87);
    uint param_90 = 1056964608u;
    uint param_91 = bcG;
    uint bcL = dk_h2op(param_88, param_89, param_90, param_91);
    uint param_92 = 0u;
    uint param_93 = ijR;
    uint param_94 = ijB;
    uint param_95 = 0u;
    uint param_96 = 18u;
    uint param_97 = dk_h2op(param_92, param_93, param_94, param_95);
    uint param_98 = 1056964608u;
    uint param_99 = ijG;
    uint ijL = dk_h2op(param_96, param_97, param_98, param_99);
    uint param_100 = 0u;
    uint param_101 = feR;
    uint param_102 = feB;
    uint param_103 = 0u;
    uint param_104 = 18u;
    uint param_105 = dk_h2op(param_100, param_101, param_102, param_103);
    uint param_106 = 1056964608u;
    uint param_107 = feG;
    uint feL = dk_h2op(param_104, param_105, param_106, param_107);
    uint param_108 = 0u;
    uint param_109 = klR;
    uint param_110 = klB;
    uint param_111 = 0u;
    uint param_112 = 18u;
    uint param_113 = dk_h2op(param_108, param_109, param_110, param_111);
    uint param_114 = 1056964608u;
    uint param_115 = klG;
    uint klL = dk_h2op(param_112, param_113, param_114, param_115);
    uint param_116 = 0u;
    uint param_117 = hgR;
    uint param_118 = hgB;
    uint param_119 = 0u;
    uint param_120 = 18u;
    uint param_121 = dk_h2op(param_116, param_117, param_118, param_119);
    uint param_122 = 1056964608u;
    uint param_123 = hgG;
    uint hgL = dk_h2op(param_120, param_121, param_122, param_123);
    uint param_124 = 0u;
    uint param_125 = noR;
    uint param_126 = noB;
    uint param_127 = 0u;
    uint param_128 = 18u;
    uint param_129 = dk_h2op(param_124, param_125, param_126, param_127);
    uint param_130 = 1056964608u;
    uint param_131 = noG;
    uint noL = dk_h2op(param_128, param_129, param_130, param_131);
    uint param_132 = bcL;
    float bL = h2x(param_132);
    uint param_133 = bcL;
    float cL = h2y(param_133);
    uint param_134 = ijL;
    float iL = h2x(param_134);
    uint param_135 = ijL;
    float jL = h2y(param_135);
    uint param_136 = feL;
    float fL = h2x(param_136);
    uint param_137 = feL;
    float eL = h2y(param_137);
    uint param_138 = klL;
    float kL = h2x(param_138);
    uint param_139 = klL;
    float lL = h2y(param_139);
    uint param_140 = hgL;
    float hL = h2x(param_140);
    uint param_141 = hgL;
    float gL = h2y(param_141);
    uint param_142 = noL;
    float nL = h2x(param_142);
    uint param_143 = noL;
    float oL = h2y(param_143);
    float gf = gL - fL;
    float fe = fL - eL;
    float jf = jL - fL;
    float fb = fL - bL;
    float hg = hL - gL;
    float kg = kL - gL;
    float gc = gL - cL;
    float kj = kL - jL;
    float ji = jL - iL;
    float nj = nL - jL;
    float lk = lL - kL;
    float ok = oL - kL;
    float ix = 1.0 - pp.x;
    float iy = 1.0 - pp.y;
    float wS = ix * iy;
    float wT = pp.x * iy;
    float wU = ix * pp.y;
    float wV = pp.x * pp.y;
    float dXS = gL - eL;
    float dYS = jL - bL;
    float param_144 = fast::max(abs(gf), abs(fe));
    float lXS = fast::clamp(abs(dXS) * rcpLo(param_144), 0.0, 1.0);
    float param_145 = fast::max(abs(jf), abs(fb));
    float lYS = fast::clamp(abs(dYS) * rcpLo(param_145), 0.0, 1.0);
    float dXT = hL - fL;
    float dYT = kL - cL;
    float param_146 = fast::max(abs(hg), abs(gf));
    float lXT = fast::clamp(abs(dXT) * rcpLo(param_146), 0.0, 1.0);
    float param_147 = fast::max(abs(kg), abs(gc));
    float lYT = fast::clamp(abs(dYT) * rcpLo(param_147), 0.0, 1.0);
    float dXU = kL - iL;
    float dYU = nL - fL;
    float param_148 = fast::max(abs(kj), abs(ji));
    float lXU = fast::clamp(abs(dXU) * rcpLo(param_148), 0.0, 1.0);
    float param_149 = fast::max(abs(nj), abs(jf));
    float lYU = fast::clamp(abs(dYU) * rcpLo(param_149), 0.0, 1.0);
    float dXV = lL - jL;
    float dYV = oL - gL;
    float param_150 = fast::max(abs(lk), abs(kj));
    float lXV = fast::clamp(abs(dXV) * rcpLo(param_150), 0.0, 1.0);
    float param_151 = fast::max(abs(ok), abs(kg));
    float lYV = fast::clamp(abs(dYV) * rcpLo(param_151), 0.0, 1.0);
    float2 dir = float2((((dXS * wS) + (dXT * wT)) + (dXU * wU)) + (dXV * wV), (((dYS * wS) + (dYT * wT)) + (dYU * wU)) + (dYV * wV));
    float len = (((((lXS * lXS) + (lYS * lYS)) * wS) + (((lXT * lXT) + (lYT * lYT)) * wT)) + (((lXU * lXU) + (lYU * lYU)) * wU)) + (((lXV * lXV) + (lYV * lYV)) * wV);
    float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < 3.0517578125e-05;
    float _1077;
    if (zro)
    {
        _1077 = 1.0;
    }
    else
    {
        float param_152 = dirR;
        _1077 = rsqLo(param_152);
    }
    dirR = _1077;
    float _1086;
    if (zro)
    {
        _1086 = 1.0;
    }
    else
    {
        _1086 = dir.x;
    }
    dir.x = _1086;
    dir *= dirR;
    len *= 0.5;
    len *= len;
    float param_153 = fast::max(abs(dir.x), abs(dir.y));
    float stretch = ((dir.x * dir.x) + (dir.y * dir.y)) * rcpLo(param_153);
    float2 len2 = float2(1.0 + ((stretch - 1.0) * len), 1.0 - (0.5 * len));
    float lob = 0.5 + ((-0.2899999916553497314453125) * len);
    float q_12 = lob * rsqrt(lob);
    float lx = len2.x * q_12;
    float ly = len2.y * q_12;
    float dxX = dir.x * lx;
    float dyX = dir.y * lx;
    float dxY = (-dir.y) * ly;
    float dyY = dir.x * ly;
    float K = 0.5 / lob;
    float X0 = -((pp.x * dxX) + (pp.y * dyX));
    float Y0 = -((pp.x * dxY) + (pp.y * dyY));
    float Xm = X0 - dyX;
    float Ym = Y0 - dyY;
    float Xp = X0 + dyX;
    float Yp = Y0 + dyY;
    float Xpp = Xp + dyX;
    float Ypp = Yp + dyY;
    uint aR = 0u;
    uint aG = 0u;
    uint aB = 0u;
    uint aW = 0u;
    uint param_154 = 1042u;
    uint param_155 = 1006632960u;
    uint param_156 = as_type<uint>(dxX);
    uint param_157 = as_type<uint>(Xm);
    uint vX = dk_h2op(param_154, param_155, param_156, param_157);
    uint param_158 = 1042u;
    uint param_159 = 1006632960u;
    uint param_160 = as_type<uint>(dxY);
    uint param_161 = as_type<uint>(Ym);
    uint vY = dk_h2op(param_158, param_159, param_160, param_161);
    uint param_162 = 1u;
    uint param_163 = vY;
    uint param_164 = vY;
    uint param_165 = 0u;
    uint param_166 = 65538u;
    uint param_167 = vX;
    uint param_168 = vX;
    uint param_169 = dk_h2op(param_162, param_163, param_164, param_165);
    uint s = dk_h2op(param_166, param_167, param_168, param_169);
    uint param_170 = 144u;
    uint param_171 = s;
    uint param_172 = 1065353216u;
    uint param_173 = 0u;
    uint t = dk_h2op(param_170, param_171, param_172, param_173);
    uint param_174 = 1042u;
    uint param_175 = s;
    uint param_176 = as_type<uint>(K);
    uint param_177 = 3214934016u;
    uint u = dk_h2op(param_174, param_175, param_176, param_177);
    uint param_178 = 1026u;
    uint param_179 = u;
    uint param_180 = u;
    uint param_181 = 3205496832u;
    uint wb = dk_h2op(param_178, param_179, param_180, param_181);
    uint param_182 = 1u;
    uint param_183 = wb;
    uint param_184 = t;
    uint param_185 = 0u;
    uint param_186 = 1u;
    uint param_187 = dk_h2op(param_182, param_183, param_184, param_185);
    uint param_188 = t;
    uint param_189 = 0u;
    uint w = dk_h2op(param_186, param_187, param_188, param_189);
    uint param_190 = 2u;
    uint param_191 = bcR;
    uint param_192 = w;
    uint param_193 = aR;
    aR = dk_h2op(param_190, param_191, param_192, param_193);
    uint param_194 = 2u;
    uint param_195 = bcG;
    uint param_196 = w;
    uint param_197 = aG;
    aG = dk_h2op(param_194, param_195, param_196, param_197);
    uint param_198 = 2u;
    uint param_199 = bcB;
    uint param_200 = w;
    uint param_201 = aB;
    aB = dk_h2op(param_198, param_199, param_200, param_201);
    uint param_202 = 0u;
    uint param_203 = w;
    uint param_204 = aW;
    uint param_205 = 0u;
    aW = dk_h2op(param_202, param_203, param_204, param_205);
    uint param_206 = 1042u;
    uint param_207 = 48128u;
    uint param_208 = as_type<uint>(dxX);
    uint param_209 = as_type<uint>(Xp);
    uint vX_1 = dk_h2op(param_206, param_207, param_208, param_209);
    uint param_210 = 1042u;
    uint param_211 = 48128u;
    uint param_212 = as_type<uint>(dxY);
    uint param_213 = as_type<uint>(Yp);
    uint vY_1 = dk_h2op(param_210, param_211, param_212, param_213);
    uint param_214 = 1u;
    uint param_215 = vY_1;
    uint param_216 = vY_1;
    uint param_217 = 0u;
    uint param_218 = 65538u;
    uint param_219 = vX_1;
    uint param_220 = vX_1;
    uint param_221 = dk_h2op(param_214, param_215, param_216, param_217);
    uint s_1 = dk_h2op(param_218, param_219, param_220, param_221);
    uint param_222 = 144u;
    uint param_223 = s_1;
    uint param_224 = 1065353216u;
    uint param_225 = 0u;
    uint t_1 = dk_h2op(param_222, param_223, param_224, param_225);
    uint param_226 = 1042u;
    uint param_227 = s_1;
    uint param_228 = as_type<uint>(K);
    uint param_229 = 3214934016u;
    uint u_1 = dk_h2op(param_226, param_227, param_228, param_229);
    uint param_230 = 1026u;
    uint param_231 = u_1;
    uint param_232 = u_1;
    uint param_233 = 3205496832u;
    uint wb_1 = dk_h2op(param_230, param_231, param_232, param_233);
    uint param_234 = 1u;
    uint param_235 = wb_1;
    uint param_236 = t_1;
    uint param_237 = 0u;
    uint param_238 = 1u;
    uint param_239 = dk_h2op(param_234, param_235, param_236, param_237);
    uint param_240 = t_1;
    uint param_241 = 0u;
    uint w_1 = dk_h2op(param_238, param_239, param_240, param_241);
    uint param_242 = 2u;
    uint param_243 = ijR;
    uint param_244 = w_1;
    uint param_245 = aR;
    aR = dk_h2op(param_242, param_243, param_244, param_245);
    uint param_246 = 2u;
    uint param_247 = ijG;
    uint param_248 = w_1;
    uint param_249 = aG;
    aG = dk_h2op(param_246, param_247, param_248, param_249);
    uint param_250 = 2u;
    uint param_251 = ijB;
    uint param_252 = w_1;
    uint param_253 = aB;
    aB = dk_h2op(param_250, param_251, param_252, param_253);
    uint param_254 = 0u;
    uint param_255 = w_1;
    uint param_256 = aW;
    uint param_257 = 0u;
    aW = dk_h2op(param_254, param_255, param_256, param_257);
    uint param_258 = 1042u;
    uint param_259 = 3154116608u;
    uint param_260 = as_type<uint>(dxX);
    uint param_261 = as_type<uint>(X0);
    uint vX_2 = dk_h2op(param_258, param_259, param_260, param_261);
    uint param_262 = 1042u;
    uint param_263 = 3154116608u;
    uint param_264 = as_type<uint>(dxY);
    uint param_265 = as_type<uint>(Y0);
    uint vY_2 = dk_h2op(param_262, param_263, param_264, param_265);
    uint param_266 = 1u;
    uint param_267 = vY_2;
    uint param_268 = vY_2;
    uint param_269 = 0u;
    uint param_270 = 65538u;
    uint param_271 = vX_2;
    uint param_272 = vX_2;
    uint param_273 = dk_h2op(param_266, param_267, param_268, param_269);
    uint s_2 = dk_h2op(param_270, param_271, param_272, param_273);
    uint param_274 = 144u;
    uint param_275 = s_2;
    uint param_276 = 1065353216u;
    uint param_277 = 0u;
    uint t_2 = dk_h2op(param_274, param_275, param_276, param_277);
    uint param_278 = 1042u;
    uint param_279 = s_2;
    uint param_280 = as_type<uint>(K);
    uint param_281 = 3214934016u;
    uint u_2 = dk_h2op(param_278, param_279, param_280, param_281);
    uint param_282 = 1026u;
    uint param_283 = u_2;
    uint param_284 = u_2;
    uint param_285 = 3205496832u;
    uint wb_2 = dk_h2op(param_282, param_283, param_284, param_285);
    uint param_286 = 1u;
    uint param_287 = wb_2;
    uint param_288 = t_2;
    uint param_289 = 0u;
    uint param_290 = 1u;
    uint param_291 = dk_h2op(param_286, param_287, param_288, param_289);
    uint param_292 = t_2;
    uint param_293 = 0u;
    uint w_2 = dk_h2op(param_290, param_291, param_292, param_293);
    uint param_294 = 2u;
    uint param_295 = feR;
    uint param_296 = w_2;
    uint param_297 = aR;
    aR = dk_h2op(param_294, param_295, param_296, param_297);
    uint param_298 = 2u;
    uint param_299 = feG;
    uint param_300 = w_2;
    uint param_301 = aG;
    aG = dk_h2op(param_298, param_299, param_300, param_301);
    uint param_302 = 2u;
    uint param_303 = feB;
    uint param_304 = w_2;
    uint param_305 = aB;
    aB = dk_h2op(param_302, param_303, param_304, param_305);
    uint param_306 = 0u;
    uint param_307 = w_2;
    uint param_308 = aW;
    uint param_309 = 0u;
    aW = dk_h2op(param_306, param_307, param_308, param_309);
    uint param_310 = 1042u;
    uint param_311 = 1073757184u;
    uint param_312 = as_type<uint>(dxX);
    uint param_313 = as_type<uint>(Xp);
    uint vX_3 = dk_h2op(param_310, param_311, param_312, param_313);
    uint param_314 = 1042u;
    uint param_315 = 1073757184u;
    uint param_316 = as_type<uint>(dxY);
    uint param_317 = as_type<uint>(Yp);
    uint vY_3 = dk_h2op(param_314, param_315, param_316, param_317);
    uint param_318 = 1u;
    uint param_319 = vY_3;
    uint param_320 = vY_3;
    uint param_321 = 0u;
    uint param_322 = 65538u;
    uint param_323 = vX_3;
    uint param_324 = vX_3;
    uint param_325 = dk_h2op(param_318, param_319, param_320, param_321);
    uint s_3 = dk_h2op(param_322, param_323, param_324, param_325);
    uint param_326 = 144u;
    uint param_327 = s_3;
    uint param_328 = 1065353216u;
    uint param_329 = 0u;
    uint t_3 = dk_h2op(param_326, param_327, param_328, param_329);
    uint param_330 = 1042u;
    uint param_331 = s_3;
    uint param_332 = as_type<uint>(K);
    uint param_333 = 3214934016u;
    uint u_3 = dk_h2op(param_330, param_331, param_332, param_333);
    uint param_334 = 1026u;
    uint param_335 = u_3;
    uint param_336 = u_3;
    uint param_337 = 3205496832u;
    uint wb_3 = dk_h2op(param_334, param_335, param_336, param_337);
    uint param_338 = 1u;
    uint param_339 = wb_3;
    uint param_340 = t_3;
    uint param_341 = 0u;
    uint param_342 = 1u;
    uint param_343 = dk_h2op(param_338, param_339, param_340, param_341);
    uint param_344 = t_3;
    uint param_345 = 0u;
    uint w_3 = dk_h2op(param_342, param_343, param_344, param_345);
    uint param_346 = 2u;
    uint param_347 = klR;
    uint param_348 = w_3;
    uint param_349 = aR;
    aR = dk_h2op(param_346, param_347, param_348, param_349);
    uint param_350 = 2u;
    uint param_351 = klG;
    uint param_352 = w_3;
    uint param_353 = aG;
    aG = dk_h2op(param_350, param_351, param_352, param_353);
    uint param_354 = 2u;
    uint param_355 = klB;
    uint param_356 = w_3;
    uint param_357 = aB;
    aB = dk_h2op(param_354, param_355, param_356, param_357);
    uint param_358 = 0u;
    uint param_359 = w_3;
    uint param_360 = aW;
    uint param_361 = 0u;
    aW = dk_h2op(param_358, param_359, param_360, param_361);
    uint param_362 = 1042u;
    uint param_363 = 1006649344u;
    uint param_364 = as_type<uint>(dxX);
    uint param_365 = as_type<uint>(X0);
    uint vX_4 = dk_h2op(param_362, param_363, param_364, param_365);
    uint param_366 = 1042u;
    uint param_367 = 1006649344u;
    uint param_368 = as_type<uint>(dxY);
    uint param_369 = as_type<uint>(Y0);
    uint vY_4 = dk_h2op(param_366, param_367, param_368, param_369);
    uint param_370 = 1u;
    uint param_371 = vY_4;
    uint param_372 = vY_4;
    uint param_373 = 0u;
    uint param_374 = 65538u;
    uint param_375 = vX_4;
    uint param_376 = vX_4;
    uint param_377 = dk_h2op(param_370, param_371, param_372, param_373);
    uint s_4 = dk_h2op(param_374, param_375, param_376, param_377);
    uint param_378 = 144u;
    uint param_379 = s_4;
    uint param_380 = 1065353216u;
    uint param_381 = 0u;
    uint t_4 = dk_h2op(param_378, param_379, param_380, param_381);
    uint param_382 = 1042u;
    uint param_383 = s_4;
    uint param_384 = as_type<uint>(K);
    uint param_385 = 3214934016u;
    uint u_4 = dk_h2op(param_382, param_383, param_384, param_385);
    uint param_386 = 1026u;
    uint param_387 = u_4;
    uint param_388 = u_4;
    uint param_389 = 3205496832u;
    uint wb_4 = dk_h2op(param_386, param_387, param_388, param_389);
    uint param_390 = 1u;
    uint param_391 = wb_4;
    uint param_392 = t_4;
    uint param_393 = 0u;
    uint param_394 = 1u;
    uint param_395 = dk_h2op(param_390, param_391, param_392, param_393);
    uint param_396 = t_4;
    uint param_397 = 0u;
    uint w_4 = dk_h2op(param_394, param_395, param_396, param_397);
    uint param_398 = 2u;
    uint param_399 = hgR;
    uint param_400 = w_4;
    uint param_401 = aR;
    aR = dk_h2op(param_398, param_399, param_400, param_401);
    uint param_402 = 2u;
    uint param_403 = hgG;
    uint param_404 = w_4;
    uint param_405 = aG;
    aG = dk_h2op(param_402, param_403, param_404, param_405);
    uint param_406 = 2u;
    uint param_407 = hgB;
    uint param_408 = w_4;
    uint param_409 = aB;
    aB = dk_h2op(param_406, param_407, param_408, param_409);
    uint param_410 = 0u;
    uint param_411 = w_4;
    uint param_412 = aW;
    uint param_413 = 0u;
    aW = dk_h2op(param_410, param_411, param_412, param_413);
    uint param_414 = 1042u;
    uint param_415 = 1006632960u;
    uint param_416 = as_type<uint>(dxX);
    uint param_417 = as_type<uint>(Xpp);
    uint vX_5 = dk_h2op(param_414, param_415, param_416, param_417);
    uint param_418 = 1042u;
    uint param_419 = 1006632960u;
    uint param_420 = as_type<uint>(dxY);
    uint param_421 = as_type<uint>(Ypp);
    uint vY_5 = dk_h2op(param_418, param_419, param_420, param_421);
    uint param_422 = 1u;
    uint param_423 = vY_5;
    uint param_424 = vY_5;
    uint param_425 = 0u;
    uint param_426 = 65538u;
    uint param_427 = vX_5;
    uint param_428 = vX_5;
    uint param_429 = dk_h2op(param_422, param_423, param_424, param_425);
    uint s_5 = dk_h2op(param_426, param_427, param_428, param_429);
    uint param_430 = 144u;
    uint param_431 = s_5;
    uint param_432 = 1065353216u;
    uint param_433 = 0u;
    uint t_5 = dk_h2op(param_430, param_431, param_432, param_433);
    uint param_434 = 1042u;
    uint param_435 = s_5;
    uint param_436 = as_type<uint>(K);
    uint param_437 = 3214934016u;
    uint u_5 = dk_h2op(param_434, param_435, param_436, param_437);
    uint param_438 = 1026u;
    uint param_439 = u_5;
    uint param_440 = u_5;
    uint param_441 = 3205496832u;
    uint wb_5 = dk_h2op(param_438, param_439, param_440, param_441);
    uint param_442 = 1u;
    uint param_443 = wb_5;
    uint param_444 = t_5;
    uint param_445 = 0u;
    uint param_446 = 1u;
    uint param_447 = dk_h2op(param_442, param_443, param_444, param_445);
    uint param_448 = t_5;
    uint param_449 = 0u;
    uint w_5 = dk_h2op(param_446, param_447, param_448, param_449);
    uint param_450 = 2u;
    uint param_451 = noR;
    uint param_452 = w_5;
    uint param_453 = aR;
    aR = dk_h2op(param_450, param_451, param_452, param_453);
    uint param_454 = 2u;
    uint param_455 = noG;
    uint param_456 = w_5;
    uint param_457 = aG;
    aG = dk_h2op(param_454, param_455, param_456, param_457);
    uint param_458 = 2u;
    uint param_459 = noB;
    uint param_460 = w_5;
    uint param_461 = aB;
    aB = dk_h2op(param_458, param_459, param_460, param_461);
    uint param_462 = 0u;
    uint param_463 = w_5;
    uint param_464 = aW;
    uint param_465 = 0u;
    aW = dk_h2op(param_462, param_463, param_464, param_465);
    uint param_466 = aR;
    uint param_467 = aG;
    uint param_468 = aB;
    float3 aC = float3(h2sum(param_466), h2sum(param_467), h2sum(param_468));
    uint param_469 = aW;
    out.color = float4(fast::min(max4, fast::max(min4, aC * (1.0 / h2sum(param_469)))), bilinear.w);
    return out;
}

)metal";

constexpr char rcas_text[] = R"metal(#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Sizes
{
    float2 texel;
    float2 ratio;
    float strength;
    float flatness;
};

struct main0_out
{
    float4 color [[color(0)]];
};

fragment main0_out main0(constant Sizes& _119 [[buffer(5)]], texture2d<float> picture [[texture(0)]], sampler pictureSmplr [[sampler(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    int2 sp = int2(gl_FragCoord.xy);
    float3 b = picture.read(uint2(int2(sp.x, sp.y - 1)), 0).xyz;
    float3 d = picture.read(uint2(int2(sp.x - 1, sp.y)), 0).xyz;
    float4 ee = picture.read(uint2(sp), 0);
    float3 f = picture.read(uint2(int2(sp.x + 1, sp.y)), 0).xyz;
    float3 h = picture.read(uint2(int2(sp.x, sp.y + 1)), 0).xyz;
    float3 e = ee.xyz;
    float mnG = fast::min(fast::min(b.y, d.y), fast::min(f.y, h.y));
    float mxG = fast::max(fast::max(b.y, d.y), fast::max(f.y, h.y));
    if ((fast::max(mxG, e.y) - fast::min(mnG, e.y)) < _119.flatness)
    {
        out.color = ee;
        return out;
    }
    float3 mn4 = float3(fast::min(fast::min(b.x, d.x), fast::min(f.x, h.x)), mnG, fast::min(fast::min(b.z, d.z), fast::min(f.z, h.z)));
    float3 mx4 = float3(fast::max(fast::max(b.x, d.x), fast::max(f.x, h.x)), mxG, fast::max(fast::max(b.z, d.z), fast::max(f.z, h.z)));
    float3 hitMin = fast::min(mn4, e) * (float3(1.0) / (mx4 * 4.0));
    float3 hitMax = (float3(1.0) - fast::max(mx4, e)) * (float3(1.0) / ((mn4 * 4.0) - float3(4.0)));
    float3 lobe3 = fast::max(-hitMin, hitMax);
    float lobe = fast::max(-0.1875, fast::min(fast::max(fast::max(lobe3.x, lobe3.y), lobe3.z), 0.0)) * _119.strength;
    float l4 = (4.0 * lobe) + 1.0;
    float rcpL = as_type<float>(2129764351u - as_type<uint>(l4));
    rcpL *= (((-rcpL) * l4) + 2.0);
    out.color = float4((((((b + d) + h) + f) * lobe) + e) * rcpL, ee.w);
    return out;
}

)metal";

constexpr char mako_text[] = R"metal(#pragma clang diagnostic ignored "-Wmissing-prototypes"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Sizes
{
    float2 texel;
    float2 ratio;
    float strength;
    float flatness;
};

struct main0_out
{
    float4 color [[color(0)]];
};

struct main0_in
{
    float2 place [[user(locn0)]];
};

static inline __attribute__((always_inline))
float4 makoCubicWeights(thread const float& f)
{
    float f2 = f * f;
    float f3 = f2 * f;
    return float4(0.800000011920928955078125 * (((-f) + (2.0 * f2)) - f3), (1.0 + ((-2.2000000476837158203125) * f2)) + (1.2000000476837158203125 * f3), ((0.800000011920928955078125 * f) + (1.39999997615814208984375 * f2)) + ((-1.2000000476837158203125) * f3), 0.800000011920928955078125 * ((-f2) + f3));
}

static inline __attribute__((always_inline))
float2 halves(thread const uint& value, thread const uint& kind)
{
    float2 _47;
    if (kind == 1u)
    {
        _47 = float2(as_type<float>(value));
    }
    else
    {
        _47 = float2(as_type<half2>(value));
    }
    float2 both = _47;
    float2 _60;
    if (kind == 2u)
    {
        _60 = both.xx;
    }
    else
    {
        float2 _69;
        if (kind == 3u)
        {
            _69 = both.yy;
        }
        else
        {
            _69 = both;
        }
        _60 = _69;
    }
    return _60;
}

static inline __attribute__((always_inline))
uint dk_h2op(thread const uint& way, thread const uint& a, thread const uint& b, thread const uint& c)
{
    if ((way & 32768u) != 0u)
    {
        return as_type<uint>(half2(float2(as_type<float>(a), as_type<float>(b))));
    }
    uint param = a;
    uint param_1 = (way >> uint(2)) & 3u;
    float2 x = halves(param, param_1) * (((way & 64u) != 0u) ? (-1.0) : 1.0);
    uint param_2 = b;
    uint param_3 = (way >> uint(4)) & 3u;
    float2 y = halves(param_2, param_3) * (((way & 128u) != 0u) ? (-1.0) : 1.0);
    float2 _131;
    if ((way & 3u) == 0u)
    {
        _131 = x + y;
    }
    else
    {
        float2 _141;
        if ((way & 3u) == 1u)
        {
            _141 = x * y;
        }
        else
        {
            uint param_4 = c;
            uint param_5 = (way >> uint(10)) & 3u;
            _141 = (x * y) + (halves(param_4, param_5) * (((way & 4096u) != 0u) ? (-1.0) : 1.0));
        }
        _131 = _141;
    }
    float2 result = _131;
    if ((way & 65536u) != 0u)
    {
        result = fast::clamp(result, float2(0.0), float2(1.0));
    }
    uint _183;
    if ((way & 16384u) != 0u)
    {
        _183 = as_type<uint>(result.x);
    }
    else
    {
        _183 = as_type<uint>(half2(result));
    }
    return _183;
}

static inline __attribute__((always_inline))
float h2x(thread const uint& p)
{
    uint param = 16384u;
    uint param_1 = p;
    uint param_2 = 0u;
    uint param_3 = 0u;
    return as_type<float>(dk_h2op(param, param_1, param_2, param_3));
}

static inline __attribute__((always_inline))
float h2y(thread const uint& p)
{
    uint param = 16396u;
    uint param_1 = p;
    uint param_2 = 0u;
    uint param_3 = 0u;
    return as_type<float>(dk_h2op(param, param_1, param_2, param_3));
}

static inline __attribute__((always_inline))
float makoLuma(thread const float3& c)
{
    return dot(c, float3(0.2125999927520751953125, 0.715200006961822509765625, 0.072200000286102294921875));
}

fragment main0_out main0(main0_in in [[stage_in]], constant Sizes& _269 [[buffer(5)]], texture2d<float> picture [[texture(0)]], sampler pictureSmplr [[sampler(0)]])
{
    main0_out out = {};
    float2 sourceSize = _269.ratio;
    float2 inv = _269.texel;
    float2 pos = (in.place * sourceSize) - float2(0.5);
    float2 bf = floor(pos);
    float2 fr = pos - bf;
    int2 b = int2(bf);
    int2 mx = int2(sourceSize) - int2(1);
    int2 c0 = clamp(b, int2(0), mx);
    int2 c1 = clamp(b + int2(1), int2(0), mx);
    float4 t00 = picture.read(uint2(c0), 0);
    float4 t10 = picture.read(uint2(int2(c1.x, c0.y)), 0);
    float4 t01 = picture.read(uint2(int2(c0.x, c1.y)), 0);
    float4 t11 = picture.read(uint2(c1), 0);
    float4 lmin = fast::min(fast::min(t00, t10), fast::min(t01, t11));
    float4 lmax = fast::max(fast::max(t00, t10), fast::max(t01, t11));
    float4 bilinear = mix(mix(t00, t10, float4(fr.x)), mix(t01, t11, float4(fr.x)), float4(fr.y));
    float3 range = lmax.xyz - lmin.xyz;
    if (fast::max(fast::max(range.x, range.y), range.z) < _269.flatness)
    {
        out.color = bilinear;
        return out;
    }
    float param = fr.x;
    float4 wx = makoCubicWeights(param);
    float param_1 = fr.y;
    float4 wy = makoCubicWeights(param_1);
    float hw1 = wx.y + wx.z;
    float vw1 = wy.y + wy.z;
    float tx = wx.z / hw1;
    float ty = wy.z / vw1;
    float4 centre = mix(mix(t00, t10, float4(tx)), mix(t01, t11, float4(tx)), float4(ty));
    float3 hc = (float3(bf.x - 1.0, bf.x + tx, bf.x + 2.0) + float3(0.5)) * inv.x;
    float3 vc = (float3(bf.y - 1.0, bf.y + ty, bf.y + 2.0) + float3(0.5)) * inv.y;
    uint rg = 0u;
    uint ba = 0u;
    float4 s = picture.sample(pictureSmplr, float2(hc.x, vc.x), level(0.0));
    uint param_2 = 32768u;
    uint param_3 = as_type<uint>(s.x);
    uint param_4 = as_type<uint>(s.y);
    uint param_5 = 0u;
    uint prg = dk_h2op(param_2, param_3, param_4, param_5);
    uint param_6 = 32768u;
    uint param_7 = as_type<uint>(s.z);
    uint param_8 = as_type<uint>(s.w);
    uint param_9 = 0u;
    uint pba = dk_h2op(param_6, param_7, param_8, param_9);
    uint param_10 = 17u;
    uint param_11 = prg;
    uint param_12 = as_type<uint>(wx.x * wy.x);
    uint param_13 = 0u;
    rg = dk_h2op(param_10, param_11, param_12, param_13);
    uint param_14 = 17u;
    uint param_15 = pba;
    uint param_16 = as_type<uint>(wx.x * wy.x);
    uint param_17 = 0u;
    ba = dk_h2op(param_14, param_15, param_16, param_17);
    float4 s_1 = picture.sample(pictureSmplr, float2(hc.y, vc.x), level(0.0));
    uint param_18 = 32768u;
    uint param_19 = as_type<uint>(s_1.x);
    uint param_20 = as_type<uint>(s_1.y);
    uint param_21 = 0u;
    uint prg_1 = dk_h2op(param_18, param_19, param_20, param_21);
    uint param_22 = 32768u;
    uint param_23 = as_type<uint>(s_1.z);
    uint param_24 = as_type<uint>(s_1.w);
    uint param_25 = 0u;
    uint pba_1 = dk_h2op(param_22, param_23, param_24, param_25);
    uint param_26 = 18u;
    uint param_27 = prg_1;
    uint param_28 = as_type<uint>(hw1 * wy.x);
    uint param_29 = rg;
    rg = dk_h2op(param_26, param_27, param_28, param_29);
    uint param_30 = 18u;
    uint param_31 = pba_1;
    uint param_32 = as_type<uint>(hw1 * wy.x);
    uint param_33 = ba;
    ba = dk_h2op(param_30, param_31, param_32, param_33);
    float4 s_2 = picture.sample(pictureSmplr, float2(hc.z, vc.x), level(0.0));
    uint param_34 = 32768u;
    uint param_35 = as_type<uint>(s_2.x);
    uint param_36 = as_type<uint>(s_2.y);
    uint param_37 = 0u;
    uint prg_2 = dk_h2op(param_34, param_35, param_36, param_37);
    uint param_38 = 32768u;
    uint param_39 = as_type<uint>(s_2.z);
    uint param_40 = as_type<uint>(s_2.w);
    uint param_41 = 0u;
    uint pba_2 = dk_h2op(param_38, param_39, param_40, param_41);
    uint param_42 = 18u;
    uint param_43 = prg_2;
    uint param_44 = as_type<uint>(wx.w * wy.x);
    uint param_45 = rg;
    rg = dk_h2op(param_42, param_43, param_44, param_45);
    uint param_46 = 18u;
    uint param_47 = pba_2;
    uint param_48 = as_type<uint>(wx.w * wy.x);
    uint param_49 = ba;
    ba = dk_h2op(param_46, param_47, param_48, param_49);
    float4 s_3 = picture.sample(pictureSmplr, float2(hc.x, vc.y), level(0.0));
    uint param_50 = 32768u;
    uint param_51 = as_type<uint>(s_3.x);
    uint param_52 = as_type<uint>(s_3.y);
    uint param_53 = 0u;
    uint prg_3 = dk_h2op(param_50, param_51, param_52, param_53);
    uint param_54 = 32768u;
    uint param_55 = as_type<uint>(s_3.z);
    uint param_56 = as_type<uint>(s_3.w);
    uint param_57 = 0u;
    uint pba_3 = dk_h2op(param_54, param_55, param_56, param_57);
    uint param_58 = 18u;
    uint param_59 = prg_3;
    uint param_60 = as_type<uint>(wx.x * vw1);
    uint param_61 = rg;
    rg = dk_h2op(param_58, param_59, param_60, param_61);
    uint param_62 = 18u;
    uint param_63 = pba_3;
    uint param_64 = as_type<uint>(wx.x * vw1);
    uint param_65 = ba;
    ba = dk_h2op(param_62, param_63, param_64, param_65);
    float4 s_4 = picture.sample(pictureSmplr, float2(hc.z, vc.y), level(0.0));
    uint param_66 = 32768u;
    uint param_67 = as_type<uint>(s_4.x);
    uint param_68 = as_type<uint>(s_4.y);
    uint param_69 = 0u;
    uint prg_4 = dk_h2op(param_66, param_67, param_68, param_69);
    uint param_70 = 32768u;
    uint param_71 = as_type<uint>(s_4.z);
    uint param_72 = as_type<uint>(s_4.w);
    uint param_73 = 0u;
    uint pba_4 = dk_h2op(param_70, param_71, param_72, param_73);
    uint param_74 = 18u;
    uint param_75 = prg_4;
    uint param_76 = as_type<uint>(wx.w * vw1);
    uint param_77 = rg;
    rg = dk_h2op(param_74, param_75, param_76, param_77);
    uint param_78 = 18u;
    uint param_79 = pba_4;
    uint param_80 = as_type<uint>(wx.w * vw1);
    uint param_81 = ba;
    ba = dk_h2op(param_78, param_79, param_80, param_81);
    float4 s_5 = picture.sample(pictureSmplr, float2(hc.x, vc.z), level(0.0));
    uint param_82 = 32768u;
    uint param_83 = as_type<uint>(s_5.x);
    uint param_84 = as_type<uint>(s_5.y);
    uint param_85 = 0u;
    uint prg_5 = dk_h2op(param_82, param_83, param_84, param_85);
    uint param_86 = 32768u;
    uint param_87 = as_type<uint>(s_5.z);
    uint param_88 = as_type<uint>(s_5.w);
    uint param_89 = 0u;
    uint pba_5 = dk_h2op(param_86, param_87, param_88, param_89);
    uint param_90 = 18u;
    uint param_91 = prg_5;
    uint param_92 = as_type<uint>(wx.x * wy.w);
    uint param_93 = rg;
    rg = dk_h2op(param_90, param_91, param_92, param_93);
    uint param_94 = 18u;
    uint param_95 = pba_5;
    uint param_96 = as_type<uint>(wx.x * wy.w);
    uint param_97 = ba;
    ba = dk_h2op(param_94, param_95, param_96, param_97);
    float4 s_6 = picture.sample(pictureSmplr, float2(hc.y, vc.z), level(0.0));
    uint param_98 = 32768u;
    uint param_99 = as_type<uint>(s_6.x);
    uint param_100 = as_type<uint>(s_6.y);
    uint param_101 = 0u;
    uint prg_6 = dk_h2op(param_98, param_99, param_100, param_101);
    uint param_102 = 32768u;
    uint param_103 = as_type<uint>(s_6.z);
    uint param_104 = as_type<uint>(s_6.w);
    uint param_105 = 0u;
    uint pba_6 = dk_h2op(param_102, param_103, param_104, param_105);
    uint param_106 = 18u;
    uint param_107 = prg_6;
    uint param_108 = as_type<uint>(hw1 * wy.w);
    uint param_109 = rg;
    rg = dk_h2op(param_106, param_107, param_108, param_109);
    uint param_110 = 18u;
    uint param_111 = pba_6;
    uint param_112 = as_type<uint>(hw1 * wy.w);
    uint param_113 = ba;
    ba = dk_h2op(param_110, param_111, param_112, param_113);
    float4 s_7 = picture.sample(pictureSmplr, float2(hc.z, vc.z), level(0.0));
    uint param_114 = 32768u;
    uint param_115 = as_type<uint>(s_7.x);
    uint param_116 = as_type<uint>(s_7.y);
    uint param_117 = 0u;
    uint prg_7 = dk_h2op(param_114, param_115, param_116, param_117);
    uint param_118 = 32768u;
    uint param_119 = as_type<uint>(s_7.z);
    uint param_120 = as_type<uint>(s_7.w);
    uint param_121 = 0u;
    uint pba_7 = dk_h2op(param_118, param_119, param_120, param_121);
    uint param_122 = 18u;
    uint param_123 = prg_7;
    uint param_124 = as_type<uint>(wx.w * wy.w);
    uint param_125 = rg;
    rg = dk_h2op(param_122, param_123, param_124, param_125);
    uint param_126 = 18u;
    uint param_127 = pba_7;
    uint param_128 = as_type<uint>(wx.w * wy.w);
    uint param_129 = ba;
    ba = dk_h2op(param_126, param_127, param_128, param_129);
    uint param_130 = rg;
    uint param_131 = rg;
    uint param_132 = ba;
    uint param_133 = ba;
    float4 rec = float4(h2x(param_130), h2y(param_131), h2x(param_132), h2y(param_133)) + (centre * (hw1 * vw1));
    rec = fast::clamp(rec, lmin, lmax);
    float3 param_134 = t00.xyz;
    float l00 = makoLuma(param_134);
    float3 param_135 = t10.xyz;
    float l10 = makoLuma(param_135);
    float3 param_136 = t01.xyz;
    float l01 = makoLuma(param_136);
    float3 param_137 = t11.xyz;
    float l11 = makoLuma(param_137);
    float contrast = fast::max(fast::max(l00, l10), fast::max(l01, l11)) - fast::min(fast::min(l00, l10), fast::min(l01, l11));
    float ringingRisk = smoothstep(0.0599999986588954925537109375, 0.300000011920928955078125, contrast);
    float3 baseColor = mix(rec.xyz, bilinear.xyz, float3(ringingRisk * 0.2199999988079071044921875));
    float3 localAverage = (((t00.xyz + t10.xyz) + t01.xyz) + t11.xyz) * 0.25;
    float horizontalEdge = abs(l10 - l00) + abs(l11 - l01);
    float verticalEdge = abs(l01 - l00) + abs(l11 - l10);
    float confidence = abs(horizontalEdge - verticalEdge) / ((horizontalEdge + verticalEdge) + 9.9999997473787516355514526367188e-05);
    float gain = ((3.0 * _269.strength) * mix(0.180000007152557373046875, 0.319999992847442626953125, confidence)) * mix(1.0, 0.550000011920928955078125, ringingRisk);
    float3 sharpened = baseColor + ((baseColor - localAverage) * gain);
    float envelope = 3.0 * (0.0199999995529651641845703125 + (contrast * 0.07999999821186065673828125));
    sharpened = fast::clamp(sharpened, lmin.xyz - float3(envelope), lmax.xyz + float3(envelope));
    out.color = float4(fast::max(sharpened, float3(0.0)), fast::clamp(rec.w, 0.0, 1.0));
    return out;
}

)metal";

constexpr char signs_text[] = R"metal(#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct main0_out
{
    float4 color [[color(0)]];
};

fragment main0_out main0(texture2d<float> whole [[texture(0)]], texture2d<float> scene [[texture(1)]], sampler wholeSmplr [[sampler(0)]], sampler sceneSmplr [[sampler(1)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    int2 at = int2(gl_FragCoord.xy);
    float4 drawn = whole.read(uint2(at), 0);
    float3 apart = abs(drawn.xyz - scene.read(uint2(at), 0).xyz);
    if (fast::max(apart.x, fast::max(apart.y, apart.z)) < 0.0058823530562222003936767578125)
    {
        discard_fragment();
    }
    out.color = drawn;
    return out;
}

)metal";
