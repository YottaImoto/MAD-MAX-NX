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
    uvec4 data[3];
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

layout(binding = 0) uniform sampler2D _180;
layout(binding = 1) uniform sampler2D _182;
layout(binding = 2) uniform sampler2D _184;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    vec4 _125 = texture(_180, vec2(fs_in_attr0.z, fs_in_attr0.w));
    vec4 _131 = texture(_182, vec2((uintBitsToFloat(constants_1.data[1u].x) * (uintBitsToFloat(constants_1.data[0u].z) * (gl_FragCoord.x * push_data.xscale))) + (-uintBitsToFloat(constants_1.data[1u].z)), (uintBitsToFloat(constants_1.data[1u].y) * (uintBitsToFloat(constants_1.data[0u].w) * (gl_FragCoord.y * push_data.yscale))) + (-uintBitsToFloat(constants_1.data[1u].w))));
    float _133 = _125.w * _131.w;
    float _135 = 255.0 * _133;
    bool _137 = 4.0 > _135;
    float _169;
    float _170;
    float _171;
    float _172;
    if (!_137)
    {
        vec4 _153 = texture(_184, vec2(fs_in_attr0.x, fs_in_attr0.y));
        float _162 = (_153.z * 0.3333333432674407958984375) + ((_153.y * 0.3333333432674407958984375) + (0.3333333432674407958984375 * _153.x));
        _169 = uintBitsToFloat(constants_1.data[2u].x) * _162;
        _170 = uintBitsToFloat(constants_1.data[2u].y) * _162;
        _171 = uintBitsToFloat(constants_1.data[2u].z) * _162;
        _172 = uintBitsToFloat(constants_1.data[2u].w) * _133;
    }
    else
    {
        _169 = _135;
        _170 = fs_in_attr0.x;
        _171 = fs_in_attr0.y;
        _172 = _133;
    }
    frag_color0.x = _171;
    frag_color0.y = _170;
    frag_color0.z = _169;
    frag_color0.w = _172;
    if (_137)
    {
        discard;
    }
}
