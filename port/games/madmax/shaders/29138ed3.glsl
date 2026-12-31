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
    uvec4 data[1];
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

layout(binding = 0) uniform sampler2D _499;

layout(location = 1) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    vec4 _112 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(0, -1));
    float _113 = _112.x;
    float _114 = _112.y;
    vec4 _122 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(-1, 0));
    float _123 = _122.x;
    float _124 = _122.y;
    vec4 _130 = textureLod(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0);
    float _131 = _130.x;
    float _132 = _130.y;
    float _133 = _130.z;
    vec4 _141 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(1, 0));
    float _142 = _141.x;
    float _143 = _141.y;
    vec4 _151 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(0, 1));
    float _152 = _151.x;
    float _153 = _151.y;
    float _157 = (_114 * 1.9632108211517333984375) + _113;
    float _159 = (_124 * 1.9632108211517333984375) + _123;
    float _161 = (_132 * 1.9632108211517333984375) + _131;
    float _163 = (_143 * 1.9632108211517333984375) + _142;
    float _165 = (_153 * 1.9632108211517333984375) + _152;
    float _171 = max(_165, max(_163, max(_161, max(_157, _159))));
    float _175 = _171 - min(_165, min(_163, min(_161, min(_157, _159))));
    float _179 = max(0.0833, 0.166 * _171);
    bool _181 = !(_179 > _175);
    uint _182;
    if (_181)
    {
        _182 = 0u;
    }
    else
    {
        _182 = floatBitsToUint(_179);
    }
    float _491;
    float _492;
    float _493;
    if (_181)
    {
        float _183 = uintBitsToFloat(constants_1.data[0u].z);
        float _187 = clamp(max(_183, _183) * 4.0, 0.0, 1.0);
        float _188 = uintBitsToFloat(constants_1.data[0u].w);
        float _191 = clamp(max(_188, _188) * 4.0, 0.0, 1.0);
        float _225 = min(0.75, 1.33333337306976318359375 * max(0.0, (abs(((_165 + (_163 + (_157 + _159))) * 0.25) + (-_161)) * (1.0 / _175)) + (-0.25)));
        vec4 _232 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(-1));
        float _233 = _232.x;
        float _234 = _232.y;
        vec4 _242 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(1, -1));
        float _243 = _242.x;
        float _244 = _242.y;
        vec4 _252 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(-1, 1));
        float _253 = _252.x;
        float _254 = _252.y;
        vec4 _262 = textureLodOffset(_499, vec2(fs_in_attr0.x, fs_in_attr0.y), 0.0, ivec2(1));
        float _263 = _262.x;
        float _264 = _262.y;
        float _283 = (_234 * 1.9632108211517333984375) + _233;
        float _285 = (_244 * 1.9632108211517333984375) + _243;
        float _287 = (_254 * 1.9632108211517333984375) + _253;
        float _289 = (_264 * 1.9632108211517333984375) + _263;
        bool _319 = ((abs((_159 * (-0.5)) + (0.25 * (_283 + _287))) + abs(((_157 + _165) * 0.5) - _161)) + abs((_163 * (-0.5)) + (0.25 * (_285 + _289)))) >= ((abs((_157 * (-0.5)) + (0.25 * (_283 + _285))) + abs(((_159 + _163) * 0.5) - _161)) + abs((_165 * (-0.5)) + (0.25 * (_287 + _289))));
        float _322 = _319 ? (-_191) : (-_187);
        float _323 = _319 ? _157 : _159;
        float _326 = _319 ? _165 : _163;
        float _329 = _323 - _161;
        float _330 = _326 - _161;
        bool _333 = abs(_329) >= abs(_330);
        float _335 = _333 ? _322 : (-_322);
        float _339 = _333 ? ((_161 + _323) * 0.5) : ((_161 + _326) * 0.5);
        float _341 = max(_335, _335) * 0.5;
        float _343 = fs_in_attr0.x + (_319 ? 0.0 : _341);
        float _345 = fs_in_attr0.y + (_319 ? _341 : 0.0);
        float _346 = 0.25 * (_333 ? abs(_329) : abs(_330));
        float _347 = _319 ? _187 : 0.0;
        float _348 = _319 ? 0.0 : _191;
        float _357;
        float _358;
        float _361;
        float _362;
        _357 = _343 - _347;
        _358 = _345 - _348;
        _361 = _343 + _347;
        _362 = _345 + _348;
        uint _411;
        uint _417;
        bool _429;
        float _433;
        float _434;
        float _438;
        float _439;
        uint _440;
        float _389;
        float _404;
        float _421;
        float _425;
        float _426;
        bool _427;
        float _428;
        float _441;
        float _442;
        uint _353 = 0u;
        bool _354 = _181;
        bool _355 = _181;
        uint _356 = _182;
        float _359 = _330;
        float _360 = _339;
        float _363 = _339;
        uint _364 = 0u;
        float _365 = _330;
        for (;;)
        {
            bool _371 = _355 && (!(_354 && (!(int(_353) < int(3u)))));
            if (!_371)
            {
                _441 = _360;
                _442 = _363;
                break;
            }
            else
            {
                bool _373 = _354 && _371;
                bool _375 = _373 && (0u == _356);
                float _385;
                float _386;
                if (_375)
                {
                    vec4 _380 = textureLod(_499, vec2(_357, _358), 0.0);
                    float _382 = _380.y;
                    _385 = (_382 * 1.9632108211517333984375) + _380.x;
                    _386 = _382;
                }
                else
                {
                    _385 = _359;
                    _386 = _365;
                }
                if (_373 && (!_375))
                {
                    _389 = _360;
                }
                else
                {
                    _389 = _385;
                }
                bool _391 = _373 && (0u == _364);
                float _401;
                if (_391)
                {
                    vec4 _396 = textureLod(_499, vec2(_361, _362), 0.0);
                    _401 = (_396.y * 1.9632108211517333984375) + _396.x;
                }
                else
                {
                    _401 = _386;
                }
                if (_373 && (!_391))
                {
                    _404 = _363;
                }
                else
                {
                    _404 = _401;
                }
                _411 = _356 | ((abs(_389 - _339) >= _346) ? 1u : 0u);
                _417 = _364 | ((abs(_404 - _339) >= _346) ? 1u : 0u);
                bool _420 = _373 && (0u != (_411 & _417));
                if (_420)
                {
                    _421 = _404;
                }
                else
                {
                    _421 = _363;
                }
                if (_420)
                {
                    bool _423 = _371 && (!_420);
                    if (!_423)
                    {
                        _441 = _389;
                        _442 = _421;
                        break;
                    }
                    else
                    {
                        _425 = _389;
                        _426 = _421;
                        _427 = _423;
                        _428 = _389;
                    }
                }
                else
                {
                    _425 = _360;
                    _426 = _363;
                    _427 = _371;
                    _428 = _360;
                }
                _429 = _373 && _427;
                bool _430 = 0u == _411;
                _433 = _430 ? (_358 - _348) : _358;
                _434 = _430 ? (_357 - _347) : _357;
                bool _435 = 0u == _417;
                _438 = _435 ? (_348 + _362) : _362;
                _439 = _435 ? (_347 + _361) : _361;
                _440 = _353 + 1u;
                if (true)
                {
                    _353 = _440;
                    _354 = _429;
                    _355 = _427;
                    _356 = _411;
                    _357 = _434;
                    _358 = _433;
                    _359 = _421;
                    _360 = _389;
                    _361 = _439;
                    _362 = _438;
                    _363 = _404;
                    _364 = _417;
                    _365 = _428;
                    continue;
                }
                else
                {
                    _441 = _425;
                    _442 = _426;
                    break;
                }
            }
        }
        float _447 = _319 ? (fs_in_attr0.x - _357) : (fs_in_attr0.y - _358);
        float _448 = _319 ? (_361 - fs_in_attr0.x) : (_362 - fs_in_attr0.y);
        bool _449 = _448 > _447;
        float _463 = ((!(((_161 - _339) < 0.0) != (((_449 ? _441 : _442) - _339) < 0.0))) ? 0.0 : _335) * fma(_449 ? _447 : _448, 1.0 / (-(_447 + _448)), 0.5);
        vec4 _472 = textureLod(_499, vec2(fs_in_attr0.x + (_319 ? 0.0 : _463), fs_in_attr0.y + (_319 ? _463 : 0.0)), 0.0);
        float _473 = _472.x;
        float _474 = _472.y;
        float _475 = _472.z;
        _491 = (_225 * (0.111111111938953399658203125 * (_263 + (_253 + (_243 + ((_152 + (_142 + (_131 + (_113 + _123)))) + _233)))))) + ((_473 * (-_225)) + _473);
        _492 = (_225 * (0.111111111938953399658203125 * (_264 + (_254 + (_244 + ((_153 + (_143 + (_132 + (_114 + _124)))) + _234)))))) + ((_474 * (-_225)) + _474);
        _493 = (_225 * (0.111111111938953399658203125 * (_262.z + (_252.z + (_242.z + ((_151.z + (_141.z + (_133 + (_112.z + _122.z)))) + _232.z)))))) + ((_475 * (-_225)) + _475);
    }
    else
    {
        _491 = _131;
        _492 = _132;
        _493 = _133;
    }
    frag_color0.x = _493;
    frag_color0.y = _492;
    frag_color0.z = _491;
    frag_color0.w = 0.0;
}

