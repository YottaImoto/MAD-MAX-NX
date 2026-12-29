#pragma once

constexpr char edges_text[] = R"metal(#pragma clang diagnostic ignored "-Wmissing-prototypes"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Sizes
{
    float2 texel;
    float2 size;
    float most;
    float least;
    float share;
};

struct main0_out
{
    float2 edges [[color(0)]];
    float4 color [[color(1)]];
    float gl_FragDepth [[depth(any)]];
};

struct main0_in
{
    float2 place [[user(locn0)]];
};

static inline __attribute__((always_inline))
float luma(thread const float3& value)
{
    return dot(value, float3(0.2125999927520751953125, 0.715200006961822509765625, 0.072200000286102294921875));
}

static inline __attribute__((always_inline))
float luma_at(thread const float& right, thread const float& down, texture2d<float> picture, sampler pictureSmplr, thread float2& place, constant Sizes& _47)
{
    float3 param = picture.sample(pictureSmplr, (place + (float2(right, down) * _47.texel)), level(0.0)).xyz;
    return luma(param);
}

static inline __attribute__((always_inline))
float2 seen(thread const float2& steps, thread const float& here, constant Sizes& _47)
{
    return step(fast::clamp((float2(here) + fast::max(steps, float2(0.0))) * _47.share, float2(_47.least), float2(_47.most)), abs(steps));
}

fragment main0_out main0(main0_in in [[stage_in]], constant Sizes& _47 [[buffer(5)]], texture2d<float> picture [[texture(0)]], sampler pictureSmplr [[sampler(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    out.color = picture.sample(pictureSmplr, in.place, level(0.0));
    float3 param = out.color.xyz;
    float here = luma(param);
    float2 slope = float2(dfdx(here), dfdy(here));
    bool2 odd = (int2(gl_FragCoord.xy) & int2(1)) != int2(0);
    float param_1 = odd.x ? 1.0 : (-1.0);
    float param_2 = 0.0;
    float across = luma_at(param_1, param_2, picture, pictureSmplr, in.place, _47);
    float param_3 = 0.0;
    float param_4 = odd.y ? 1.0 : (-1.0);
    float along = luma_at(param_3, param_4, picture, pictureSmplr, in.place, _47);
    float2 outside = float2(across, along) - float2(here);
    float2 before = select(outside, -slope, odd);
    float2 after = select(slope, outside, odd);
    float2 param_5 = before;
    float param_6 = here;
    out.edges = seen(param_5, param_6, _47);
    if ((out.edges.x + out.edges.y) != 0.0)
    {
        float _176;
        if (odd.x)
        {
            float param_7 = -1.0;
            float param_8 = 0.0;
            _176 = luma_at(param_7, param_8, picture, pictureSmplr, in.place, _47);
        }
        else
        {
            _176 = across;
        }
        float left = _176;
        float _188;
        if (odd.y)
        {
            float param_9 = 0.0;
            float param_10 = -1.0;
            _188 = luma_at(param_9, param_10, picture, pictureSmplr, in.place, _47);
        }
        else
        {
            _188 = along;
        }
        float top = _188;
        float param_11 = -2.0;
        float param_12 = 0.0;
        float param_13 = 0.0;
        float param_14 = -2.0;
        float2 beyond = abs(float2(left, top) - float2(luma_at(param_11, param_12, picture, pictureSmplr, in.place, _47), luma_at(param_13, param_14, picture, pictureSmplr, in.place, _47)));
        float2 highest = fast::max(fast::max(abs(before), abs(after)), beyond);
        out.edges *= step(float2(fast::max(highest.x, highest.y)), abs(before) * 2.0);
    }
    float2 param_15 = after;
    float param_16 = here;
    float2 near = seen(param_15, param_16, _47);
    float _245;
    if ((out.edges.x + out.edges.y) != 0.0)
    {
        _245 = 1.0;
    }
    else
    {
        _245 = ((near.x + near.y) != 0.0) ? 0.5 : 0.0;
    }
    out.gl_FragDepth = _245;
    return out;
}

)metal";

constexpr char weights_text[] = R"metal(#pragma clang diagnostic ignored "-Wmissing-prototypes"
#pragma clang diagnostic ignored "-Wmissing-braces"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

template<typename T, size_t Num>
struct spvUnsafeArray
{
    T elements[Num ? Num : 1];
    
    thread T& operator [] (size_t pos) thread
    {
        return elements[pos];
    }
    constexpr const thread T& operator [] (size_t pos) const thread
    {
        return elements[pos];
    }
    
    device T& operator [] (size_t pos) device
    {
        return elements[pos];
    }
    constexpr const device T& operator [] (size_t pos) const device
    {
        return elements[pos];
    }
    
    constexpr const constant T& operator [] (size_t pos) const constant
    {
        return elements[pos];
    }
    
    threadgroup T& operator [] (size_t pos) threadgroup
    {
        return elements[pos];
    }
    constexpr const threadgroup T& operator [] (size_t pos) const threadgroup
    {
        return elements[pos];
    }
};

struct Sizes
{
    float2 texel;
    float2 size;
};

struct main0_out
{
    float4 weights [[color(0)]];
};

struct main0_in
{
    float2 place [[user(locn0)]];
};

static inline __attribute__((always_inline))
void SMAABlendingWeightCalculationVS(thread const float2& texcoord, thread float2& pixcoord, thread spvUnsafeArray<float4, 3>& offset, constant Sizes& _90)
{
    pixcoord = texcoord * float4(_90.texel, _90.size).zw;
    offset[0] = fma(float4(_90.texel, _90.size).xyxy, float4(-0.25, -0.125, 1.25, -0.125), texcoord.xyxy);
    offset[1] = fma(float4(_90.texel, _90.size).xyxy, float4(-0.125, -0.25, -0.125, 1.25), texcoord.xyxy);
    offset[2] = fma(float4(_90.texel, _90.size).xxyy, float4(-16.0, 16.0, -16.0, 16.0), float4(offset[0].xz, offset[1].yw));
}

static inline __attribute__((always_inline))
float SMAASearchLength(texture2d<float> searchTex, sampler searchTexSmplr, thread const float2& e, thread const float& offset)
{
    float2 scale = float2(33.0, -33.0);
    float2 bias0 = float2(66.0, 33.0) * float2(offset, 1.0);
    scale += float2(-1.0, 1.0);
    bias0 += float2(0.5, -0.5);
    scale *= float2(0.015625, 0.0625);
    bias0 *= float2(0.015625, 0.0625);
    return searchTex.sample(searchTexSmplr, fma(scale, e, bias0), level(0.0)).x;
}

static inline __attribute__((always_inline))
float SMAASearchXLeft(texture2d<float> edgesTex, sampler edgesTexSmplr, texture2d<float> searchTex, sampler searchTexSmplr, thread float2& texcoord, thread const float& end, constant Sizes& _90)
{
    float2 e = float2(0.0, 1.0);
    for (;;)
    {
        bool _215 = texcoord.x > end;
        bool _223;
        if (_215)
        {
            _223 = e.y > 0.828100025653839111328125;
        }
        else
        {
            _223 = _215;
        }
        bool _229;
        if (_223)
        {
            _229 = e.x == 0.0;
        }
        else
        {
            _229 = _223;
        }
        if (_229)
        {
            e = edgesTex.sample(edgesTexSmplr, texcoord, level(0.0)).xy;
            texcoord = fma(float2(-2.0, -0.0), float4(_90.texel, _90.size).xy, texcoord);
            continue;
        }
        else
        {
            break;
        }
    }
    float2 param = e;
    float param_1 = 0.0;
    float offset = fma(-2.007874011993408203125, SMAASearchLength(searchTex, searchTexSmplr, param, param_1), 3.25);
    return fma(float4(_90.texel, _90.size).x, offset, texcoord.x);
}

static inline __attribute__((always_inline))
float SMAASearchXRight(texture2d<float> edgesTex, sampler edgesTexSmplr, texture2d<float> searchTex, sampler searchTexSmplr, thread float2& texcoord, thread const float& end, constant Sizes& _90)
{
    float2 e = float2(0.0, 1.0);
    for (;;)
    {
        bool _282 = texcoord.x < end;
        bool _288;
        if (_282)
        {
            _288 = e.y > 0.828100025653839111328125;
        }
        else
        {
            _288 = _282;
        }
        bool _294;
        if (_288)
        {
            _294 = e.x == 0.0;
        }
        else
        {
            _294 = _288;
        }
        if (_294)
        {
            e = edgesTex.sample(edgesTexSmplr, texcoord, level(0.0)).xy;
            texcoord = fma(float2(2.0, 0.0), float4(_90.texel, _90.size).xy, texcoord);
            continue;
        }
        else
        {
            break;
        }
    }
    float2 param = e;
    float param_1 = 0.5;
    float offset = fma(-2.007874011993408203125, SMAASearchLength(searchTex, searchTexSmplr, param, param_1), 3.25);
    return fma(-float4(_90.texel, _90.size).x, offset, texcoord.x);
}

static inline __attribute__((always_inline))
float2 SMAAArea(texture2d<float> areaTex, sampler areaTexSmplr, thread const float2& dist, thread const float& e1, thread const float& e2, thread const float& offset)
{
    float2 texcoord = fma(float2(16.0), round(float2(e1, e2) * 4.0), dist);
    texcoord = fma(float2(0.0062500000931322574615478515625, 0.001785714295692741870880126953125), texcoord, float2(0.00312500004656612873077392578125, 0.0008928571478463709354400634765625));
    texcoord.y = fma(0.14285714924335479736328125, offset, texcoord.y);
    return areaTex.sample(areaTexSmplr, texcoord, level(0.0)).xy;
}

static inline __attribute__((always_inline))
void SMAADetectHorizontalCornerPattern(texture2d<float> edgesTex, sampler edgesTexSmplr, thread const float2& weights, thread const float4& texcoord, thread const float2& d)
{
}

static inline __attribute__((always_inline))
float SMAASearchYUp(texture2d<float> edgesTex, sampler edgesTexSmplr, texture2d<float> searchTex, sampler searchTexSmplr, thread float2& texcoord, thread const float& end, constant Sizes& _90)
{
    float2 e = float2(1.0, 0.0);
    for (;;)
    {
        bool _346 = texcoord.y > end;
        bool _352;
        if (_346)
        {
            _352 = e.x > 0.828100025653839111328125;
        }
        else
        {
            _352 = _346;
        }
        bool _358;
        if (_352)
        {
            _358 = e.y == 0.0;
        }
        else
        {
            _358 = _352;
        }
        if (_358)
        {
            e = edgesTex.sample(edgesTexSmplr, texcoord, level(0.0)).xy;
            texcoord = fma(float2(-0.0, -2.0), float4(_90.texel, _90.size).xy, texcoord);
            continue;
        }
        else
        {
            break;
        }
    }
    float2 param = e.yx;
    float param_1 = 0.0;
    float offset = fma(-2.007874011993408203125, SMAASearchLength(searchTex, searchTexSmplr, param, param_1), 3.25);
    return fma(float4(_90.texel, _90.size).y, offset, texcoord.y);
}

static inline __attribute__((always_inline))
float SMAASearchYDown(texture2d<float> edgesTex, sampler edgesTexSmplr, texture2d<float> searchTex, sampler searchTexSmplr, thread float2& texcoord, thread const float& end, constant Sizes& _90)
{
    float2 e = float2(1.0, 0.0);
    for (;;)
    {
        bool _408 = texcoord.y < end;
        bool _414;
        if (_408)
        {
            _414 = e.x > 0.828100025653839111328125;
        }
        else
        {
            _414 = _408;
        }
        bool _420;
        if (_414)
        {
            _420 = e.y == 0.0;
        }
        else
        {
            _420 = _414;
        }
        if (_420)
        {
            e = edgesTex.sample(edgesTexSmplr, texcoord, level(0.0)).xy;
            texcoord = fma(float2(0.0, 2.0), float4(_90.texel, _90.size).xy, texcoord);
            continue;
        }
        else
        {
            break;
        }
    }
    float2 param = e.yx;
    float param_1 = 0.5;
    float offset = fma(-2.007874011993408203125, SMAASearchLength(searchTex, searchTexSmplr, param, param_1), 3.25);
    return fma(-float4(_90.texel, _90.size).y, offset, texcoord.y);
}

static inline __attribute__((always_inline))
void SMAADetectVerticalCornerPattern(texture2d<float> edgesTex, sampler edgesTexSmplr, thread const float2& weights, thread const float4& texcoord, thread const float2& d)
{
}

static inline __attribute__((always_inline))
float4 SMAABlendingWeightCalculationPS(thread const float2& texcoord, thread const float2& pixcoord, thread const spvUnsafeArray<float4, 3>& offset, texture2d<float> edgesTex, sampler edgesTexSmplr, texture2d<float> areaTex, sampler areaTexSmplr, texture2d<float> searchTex, sampler searchTexSmplr, thread const float4& subsampleIndices, constant Sizes& _90)
{
    float4 weights = float4(0.0);
    float2 e = edgesTex.sample(edgesTexSmplr, texcoord).xy;
    if (e.y > 0.0)
    {
        float2 param = offset[0].xy;
        float param_1 = offset[2].x;
        float _514 = SMAASearchXLeft(edgesTex, edgesTexSmplr, searchTex, searchTexSmplr, param, param_1, _90);
        float3 coords;
        coords.x = _514;
        coords.y = offset[1].y;
        float2 d;
        d.x = coords.x;
        float e1 = edgesTex.sample(edgesTexSmplr, coords.xy, level(0.0)).x;
        float2 param_2 = offset[0].zw;
        float param_3 = offset[2].y;
        float _536 = SMAASearchXRight(edgesTex, edgesTexSmplr, searchTex, searchTexSmplr, param_2, param_3, _90);
        coords.z = _536;
        d.y = coords.z;
        d = abs(round(fma(float4(_90.texel, _90.size).zz, d, -pixcoord.xx)));
        float2 sqrt_d = sqrt(d);
        float e2 = edgesTex.sample(edgesTexSmplr, coords.zy, level(0.0), int2(1, 0)).x;
        float2 param_4 = sqrt_d;
        float param_5 = e1;
        float param_6 = e2;
        float param_7 = subsampleIndices.y;
        float2 _579 = SMAAArea(areaTex, areaTexSmplr, param_4, param_5, param_6, param_7);
        weights.x = _579.x;
        weights.y = _579.y;
        coords.y = texcoord.y;
        float2 param_8 = weights.xy;
        float4 param_9 = coords.xyzy;
        float2 param_10 = d;
        SMAADetectHorizontalCornerPattern(edgesTex, edgesTexSmplr, param_8, param_9, param_10);
        weights.x = param_8.x;
        weights.y = param_8.y;
    }
    if (e.x > 0.0)
    {
        float2 param_11 = offset[1].xy;
        float param_12 = offset[2].z;
        float _614 = SMAASearchYUp(edgesTex, edgesTexSmplr, searchTex, searchTexSmplr, param_11, param_12, _90);
        float3 coords_1;
        coords_1.y = _614;
        coords_1.x = offset[0].x;
        float2 d_1;
        d_1.x = coords_1.y;
        float e1_1 = edgesTex.sample(edgesTexSmplr, coords_1.xy, level(0.0)).y;
        float2 param_13 = offset[1].zw;
        float param_14 = offset[2].w;
        float _636 = SMAASearchYDown(edgesTex, edgesTexSmplr, searchTex, searchTexSmplr, param_13, param_14, _90);
        coords_1.z = _636;
        d_1.y = coords_1.z;
        d_1 = abs(round(fma(float4(_90.texel, _90.size).ww, d_1, -pixcoord.yy)));
        float2 sqrt_d_1 = sqrt(d_1);
        float e2_1 = edgesTex.sample(edgesTexSmplr, coords_1.xz, level(0.0), int2(0, 1)).y;
        float2 param_15 = sqrt_d_1;
        float param_16 = e1_1;
        float param_17 = e2_1;
        float param_18 = subsampleIndices.x;
        float2 _677 = SMAAArea(areaTex, areaTexSmplr, param_15, param_16, param_17, param_18);
        weights.z = _677.x;
        weights.w = _677.y;
        coords_1.x = texcoord.x;
        float2 param_19 = weights.zw;
        float4 param_20 = coords_1.xyxz;
        float2 param_21 = d_1;
        SMAADetectVerticalCornerPattern(edgesTex, edgesTexSmplr, param_19, param_20, param_21);
        weights.z = param_19.x;
        weights.w = param_19.y;
    }
    return weights;
}

[[ early_fragment_tests ]] fragment main0_out main0(main0_in in [[stage_in]], constant Sizes& _90 [[buffer(5)]], texture2d<float> edges [[texture(0)]], texture2d<float> areas [[texture(1)]], texture2d<float> lengths [[texture(2)]], sampler edgesSmplr [[sampler(0)]], sampler areasSmplr [[sampler(1)]], sampler lengthsSmplr [[sampler(2)]])
{
    main0_out out = {};
    float2 param = in.place;
    float2 param_1;
    spvUnsafeArray<float4, 3> param_2;
    SMAABlendingWeightCalculationVS(param, param_1, param_2, _90);
    float2 pixel = param_1;
    spvUnsafeArray<float4, 3> offsets = param_2;
    float2 param_3 = in.place;
    float2 param_4 = pixel;
    spvUnsafeArray<float4, 3> param_5 = offsets;
    float4 param_6 = float4(0.0);
    out.weights = SMAABlendingWeightCalculationPS(param_3, param_4, param_5, edges, edgesSmplr, areas, areasSmplr, lengths, lengthsSmplr, param_6, _90);
    return out;
}

)metal";

constexpr char blend_text[] = R"metal(#pragma clang diagnostic ignored "-Wmissing-prototypes"

#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Sizes
{
    float2 texel;
    float2 size;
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
void SMAANeighborhoodBlendingVS(thread const float2& texcoord, thread float4& offset, constant Sizes& _96)
{
    offset = fma(float4(_96.texel, _96.size).xyxy, float4(1.0, 0.0, 0.0, 1.0), texcoord.xyxy);
}

static inline __attribute__((always_inline))
void SMAAMovc(thread const bool2& cond, thread float2& variable, thread const float2& value)
{
    if (cond.x)
    {
        variable.x = value.x;
    }
    if (cond.y)
    {
        variable.y = value.y;
    }
}

static inline __attribute__((always_inline))
void SMAAMovc(thread const bool4& cond, thread float4& variable, thread const float4& value)
{
    bool2 param = cond.xy;
    float2 param_1 = variable.xy;
    float2 param_2 = value.xy;
    SMAAMovc(param, param_1, param_2);
    variable.x = param_1.x;
    variable.y = param_1.y;
    bool2 param_3 = cond.zw;
    float2 param_4 = variable.zw;
    float2 param_5 = value.zw;
    SMAAMovc(param_3, param_4, param_5);
    variable.z = param_4.x;
    variable.w = param_4.y;
}

static inline __attribute__((always_inline))
float4 SMAANeighborhoodBlendingPS(thread const float2& texcoord, thread const float4& offset, texture2d<float> colorTex, sampler colorTexSmplr, texture2d<float> blendTex, sampler blendTexSmplr, constant Sizes& _96)
{
    float4 a;
    a.x = blendTex.sample(blendTexSmplr, offset.xy).w;
    a.y = blendTex.sample(blendTexSmplr, offset.zw).y;
    float2 _133 = blendTex.sample(blendTexSmplr, texcoord).xz;
    a.w = _133.x;
    a.z = _133.y;
    if (dot(a, float4(1.0)) < 9.9999997473787516355514526367188e-06)
    {
        float4 color = colorTex.sample(colorTexSmplr, texcoord, level(0.0));
        return color;
    }
    else
    {
        bool h = fast::max(a.x, a.z) > fast::max(a.y, a.w);
        float4 blendingOffset = float4(0.0, a.y, 0.0, a.w);
        float2 blendingWeight = a.yw;
        bool4 param = bool4(h);
        float4 param_1 = blendingOffset;
        float4 param_2 = float4(a.x, 0.0, a.z, 0.0);
        SMAAMovc(param, param_1, param_2);
        blendingOffset = param_1;
        bool2 param_3 = bool2(h);
        float2 param_4 = blendingWeight;
        float2 param_5 = a.xz;
        SMAAMovc(param_3, param_4, param_5);
        blendingWeight = param_4;
        blendingWeight /= float2(dot(blendingWeight, float2(1.0)));
        float4 blendingCoord = fma(blendingOffset, float4(float4(_96.texel, _96.size).xy, -float4(_96.texel, _96.size).xy), texcoord.xyxy);
        float4 color_1 = colorTex.sample(colorTexSmplr, blendingCoord.xy, level(0.0)) * blendingWeight.x;
        color_1 += (colorTex.sample(colorTexSmplr, blendingCoord.zw, level(0.0)) * blendingWeight.y);
        return color_1;
    }
}

[[ early_fragment_tests ]] fragment main0_out main0(main0_in in [[stage_in]], constant Sizes& _96 [[buffer(5)]], texture2d<float> picture [[texture(0)]], texture2d<float> weights [[texture(1)]], sampler pictureSmplr [[sampler(0)]], sampler weightsSmplr [[sampler(1)]])
{
    main0_out out = {};
    float2 param = in.place;
    float4 param_1;
    SMAANeighborhoodBlendingVS(param, param_1, _96);
    float4 offset = param_1;
    float2 param_2 = in.place;
    float4 param_3 = offset;
    out.color = SMAANeighborhoodBlendingPS(param_2, param_3, picture, pictureSmplr, weights, weightsSmplr, _96);
    return out;
}

)metal";
