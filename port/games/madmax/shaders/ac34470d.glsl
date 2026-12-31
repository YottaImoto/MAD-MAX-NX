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

layout(binding = 0) uniform sampler2D _174;
layout(binding = 1) uniform sampler2D _176;
layout(binding = 2) uniform sampler2D _178;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    float _115 = (uintBitsToFloat(constants_1.data[1u].x) * (uintBitsToFloat(constants_1.data[0u].z) * (gl_FragCoord.x * push_data.xscale))) + (-uintBitsToFloat(constants_1.data[1u].z));
    vec4 _125 = texture(_174, vec2(fs_in_attr0.z, fs_in_attr0.w));
    vec4 _131 = texture(_176, vec2(_115, (uintBitsToFloat(constants_1.data[1u].y) * (uintBitsToFloat(constants_1.data[0u].w) * (gl_FragCoord.y * push_data.yscale))) + (-uintBitsToFloat(constants_1.data[1u].w))));
    float _133 = _125.w * _131.w;
    float _135 = 255.0 * _133;
    bool _137 = 4.0 > _135;
    float _163;
    float _164;
    float _165;
    float _166;
    if (!_137)
    {
        vec4 _153 = texture(_178, vec2(fs_in_attr0.x, fs_in_attr0.y));
        _163 = uintBitsToFloat(constants_1.data[2u].x) * _153.x;
        _164 = uintBitsToFloat(constants_1.data[2u].y) * _153.y;
        _165 = uintBitsToFloat(constants_1.data[2u].z) * _153.z;
        _166 = uintBitsToFloat(constants_1.data[2u].w) * _133;
    }
    else
    {
        _163 = fs_in_attr0.y;
        _164 = _135;
        _165 = _115;
        _166 = _133;
    }
    frag_color0.x = _165;
    frag_color0.y = _164;
    frag_color0.z = _163;
    frag_color0.w = _166;
    if (_137)
    {
        discard;
    }
}
