#version 450

struct full_result_i32x2
{
    int _m0;
    int _m1;
};

struct full_result_u32x2
{
    uint _m0;
    uint _m1;
};

struct frexp_result_f32
{
    float _m0;
    int _m1;
};

layout(binding = 2, std140) uniform constants
{
    uvec4 data[10];
} constants_1;

layout(binding = 0, std140) uniform AuxData
{
    float xoffset;
    float yoffset;
    float xscale;
    float yscale;
    uvec4 buf_offsets0;
    uvec4 buf_offsets1;
    uvec2 buf_offsets2;
    uvec4 buf_sizes[14];
    float point_size;
    uint object_id;
} push_data;

layout(binding = 0) uniform sampler2D _273;
layout(binding = 1) uniform sampler2D _275;
layout(binding = 2) uniform sampler2D _277;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    vec4 _129 = texture(_273, vec2(fs_in_attr0.x, fs_in_attr0.y));
    float _130 = _129.x;
    vec4 _151 = texture(_275, vec2(fs_in_attr0.z, fs_in_attr0.w));
    float _152 = _151.y;
    vec4 _165 = texture(_277, vec2((uintBitsToFloat(constants_1.data[9u].x) * (uintBitsToFloat(constants_1.data[8u].z) * (gl_FragCoord.x * push_data.xscale))) + (-uintBitsToFloat(constants_1.data[9u].z)), (uintBitsToFloat(constants_1.data[9u].y) * (uintBitsToFloat(constants_1.data[8u].w) * (gl_FragCoord.y * push_data.yscale))) + (-uintBitsToFloat(constants_1.data[9u].w))));
    float _166 = _165.w;
    float _170 = uintBitsToFloat(constants_1.data[1u].x);
    float _172 = 0.5 - _170;
    float _175 = uintBitsToFloat(constants_1.data[1u].y);
    float _177 = uintBitsToFloat(constants_1.data[2u].x);
    float _178 = 0.5 - _177;
    float _190 = clamp((_130 - _172) * (1.0 / ((_170 + 0.5) - _172)), 0.0, 1.0);
    float _192 = clamp((_130 - _175) * (1.0 / (0.5 - _175)), 0.0, 1.0);
    float _195 = _190 * _190;
    float _196 = _192 * _192;
    float _198 = clamp((texture(_273, vec2(fs_in_attr0.x, fs_in_attr0.y - uintBitsToFloat(constants_1.data[1u].w))).x - _178) * (1.0 / ((_177 + 0.5) - _178)), 0.0, 1.0);
    float _206 = _198 * _198;
    float _209 = (_195 * 3.0) + (-((_190 * _195) * 2.0));
    float _218 = uintBitsToFloat(constants_1.data[7u].w) * clamp(((3.0 * _196) + (-((_192 * _196) * 2.0))) * 2.0, 0.0, 1.0);
    float _232 = (_209 * ((uintBitsToFloat(constants_1.data[0u].w) * (_152 * _209)) + (-_218))) + _218;
    float _233 = 1.0 + ((_152 * _209) + (-_209));
    float _234 = _166 * (uintBitsToFloat(constants_1.data[1u].z) * ((_206 * 3.0) + (-((_198 * _206) * 2.0))));
    float _237 = _232 * _166;
    float _240 = uintBitsToFloat(constants_1.data[0u].x) * _209;
    float _242 = (uintBitsToFloat(constants_1.data[0u].y) * _209) * _237;
    float _244 = uintBitsToFloat(constants_1.data[0u].z) * _209;
    float _250 = ((-_232) * _166) + 1.0;
    float _255 = ((-((_233 * _234) + (-(_209 * (_233 * _234))))) * _250) + _250;
    float _259 = 1.0 + (((_244 * _237) + ((_240 * _237) + _242)) - _255);
    bool _260 = 0.0 >= _259;
    float _264;
    float _265;
    if (!_260)
    {
        _264 = _240 * _237;
        _265 = _244 * _237;
    }
    else
    {
        _264 = _259;
        _265 = _244;
    }
    frag_color0.x = _265;
    frag_color0.y = _242;
    frag_color0.z = _264;
    frag_color0.w = _255;
    if (_260)
    {
        discard;
    }
}
