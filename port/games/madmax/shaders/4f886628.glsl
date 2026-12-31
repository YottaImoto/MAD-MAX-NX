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

layout(binding = 0) uniform sampler2D _181;
layout(binding = 1) uniform sampler2D _183;
layout(binding = 2) uniform sampler2D _185;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    vec4 _125 = texture(_181, vec2(fs_in_attr0.z, fs_in_attr0.w));
    vec4 _131 = texture(_183, vec2((uintBitsToFloat(constants_1.data[1u].x) * (uintBitsToFloat(constants_1.data[0u].z) * (gl_FragCoord.x * push_data.xscale))) + (-uintBitsToFloat(constants_1.data[1u].z)), (uintBitsToFloat(constants_1.data[1u].y) * (uintBitsToFloat(constants_1.data[0u].w) * (gl_FragCoord.y * push_data.yscale))) + (-uintBitsToFloat(constants_1.data[1u].w))));
    float _133 = _125.w * _131.w;
    float _135 = 255.0 * _133;
    bool _137 = 4.0 > _135;
    float _171;
    float _172;
    float _173;
    if (!_137)
    {
        float _148 = uintBitsToFloat(constants_1.data[2u].w) * _133;
        vec4 _153 = texture(_185, vec2(fs_in_attr0.x, fs_in_attr0.y));
        _171 = fma(_148, (_153.x * uintBitsToFloat(constants_1.data[2u].x)) + (-1.0), 1.0);
        _172 = fma(_148, (_153.y * uintBitsToFloat(constants_1.data[2u].y)) + (-1.0), 1.0);
        _173 = fma(_148, (_153.z * uintBitsToFloat(constants_1.data[2u].z)) + (-1.0), 1.0);
    }
    else
    {
        _171 = fs_in_attr0.y;
        _172 = _135;
        _173 = _133;
    }
    frag_color0.x = _173;
    frag_color0.y = _172;
    frag_color0.z = _171;
    frag_color0.w = 1.0;
    if (_137)
    {
        discard;
    }
}
