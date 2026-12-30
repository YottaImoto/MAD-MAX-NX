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

uint _79;
uint _80;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[4];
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

layout(binding = 0) uniform sampler2D _186;
layout(binding = 1) uniform sampler2D _188;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    bool _94 = uintBitsToFloat(constants_1.data[1u].x) > fs_in_attr0.y;
    bool _95 = !_94;
    bool _171;
    float _172;
    float _173;
    uint _174;
    uint _175;
    if (!_94)
    {
        bool _100 = _95 && (!(uintBitsToFloat(constants_1.data[1u].y) < fs_in_attr0.y));
        float _167;
        float _168;
        uint _169;
        uint _170;
        if (_100)
        {
            vec4 _137 = texture(_186, vec2(fs_in_attr0.x, fs_in_attr0.y));
            _167 = uintBitsToFloat(constants_1.data[0u].x) * _137.x;
            _168 = uintBitsToFloat(constants_1.data[0u].y) * _137.y;
            _169 = floatBitsToUint(uintBitsToFloat(constants_1.data[0u].z) * _137.z);
            _170 = floatBitsToUint((uintBitsToFloat(constants_1.data[0u].w) * _137.w) * texture(_188, vec2((uintBitsToFloat(constants_1.data[3u].x) * (uintBitsToFloat(constants_1.data[2u].z) * (gl_FragCoord.x * push_data.xscale))) + (-uintBitsToFloat(constants_1.data[3u].z)), (uintBitsToFloat(constants_1.data[3u].y) * (uintBitsToFloat(constants_1.data[2u].w) * (gl_FragCoord.y * push_data.yscale))) + (-uintBitsToFloat(constants_1.data[3u].w)))).w);
        }
        else
        {
            _167 = gl_FragCoord.x;
            _168 = gl_FragCoord.y;
            _169 = _79;
            _170 = _80;
        }
        _171 = _100;
        _172 = _167;
        _173 = _168;
        _174 = _169;
        _175 = _170;
    }
    else
    {
        _171 = _95;
        _172 = gl_FragCoord.x;
        _173 = gl_FragCoord.y;
        _174 = _79;
        _175 = _80;
    }
    frag_color0.x = uintBitsToFloat(_174);
    frag_color0.y = _173;
    frag_color0.z = _172;
    frag_color0.w = uintBitsToFloat(_175);
    if (!_171)
    {
        discard;
    }
}

