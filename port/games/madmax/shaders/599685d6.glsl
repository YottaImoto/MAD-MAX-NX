#version 450

layout(binding = 2, std140) uniform constants
{
    uvec4 data[7];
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

layout(binding = 0) uniform sampler2D _3114;
layout(binding = 1) uniform sampler2D _3116;

layout(location = 0) in vec4 fs_in_attr0;
layout(location = 0) out vec4 frag_color0;

void main()
{
    vec2 uv = fs_in_attr0.xy;
    float z = textureLod(_3114, uv, 0.0).x;
    float zMax = uintBitsToFloat(constants_1.data[1u].z);
    if (z >= zMax)
    {
        frag_color0 = vec4(1.0);
        return;
    }

    float invZMax = 1.0 / zMax;
    float depthFrac = clamp(z * invZMax, 0.0, 1.0);
    float rNear = uintBitsToFloat(constants_1.data[0u].y);
    float rWorld = mix(rNear, uintBitsToFloat(constants_1.data[0u].z), depthFrac);
    float rScreenRaw = (uintBitsToFloat(constants_1.data[0u].x) * rWorld) / z;
    float rScreen = min(rScreenRaw, 0.2);
    float radius = (rScreenRaw > 0.2) ? ((0.2 * rWorld) / rScreenRaw) : rWorld;
    float radius2 = radius * radius;

    vec2 projScale = vec2(uintBitsToFloat(constants_1.data[2u].x), uintBitsToFloat(constants_1.data[2u].y));
    vec2 projOff = vec2(uintBitsToFloat(constants_1.data[2u].z), uintBitsToFloat(constants_1.data[2u].w));
    vec2 cXY = projScale * uv + projOff;

    vec3 nRaw = texture(_3116, uv).xyz * 2.0 - 1.0;
    nRaw = normalize(nRaw + vec3(1e-7));
    vec3 nView;
    nView.x = dot(vec3(uintBitsToFloat(constants_1.data[4u].x), uintBitsToFloat(constants_1.data[5u].x), uintBitsToFloat(constants_1.data[6u].x)), nRaw);
    nView.y = dot(vec3(uintBitsToFloat(constants_1.data[4u].y), uintBitsToFloat(constants_1.data[5u].y), uintBitsToFloat(constants_1.data[6u].y)), nRaw);
    nView.z = dot(vec3(uintBitsToFloat(constants_1.data[4u].z), uintBitsToFloat(constants_1.data[5u].z), uintBitsToFloat(constants_1.data[6u].z)), nRaw);
    vec3 nDot = vec3(-nView.x, nView.y, -nView.z);

    float bias = mix(uintBitsToFloat(constants_1.data[3u].z), uintBitsToFloat(constants_1.data[3u].w), depthFrac);

    uint ix = uint(int(gl_FragCoord.x));
    uint iy = uint(int(gl_FragCoord.y));
    float angleBase = float(int((ix * 3u) ^ (iy + (ix * iy))));

    float sum = 0.0;
    for (int i = 0; i < 20; ++i)
    {
        float alpha = (float(i) + 0.5) * (1.0 / 20.0);
        float angle = alpha * 31.4159265 + angleBase;
        float r = alpha * rScreen;
        vec2 sUV = uv + vec2(cos(angle), sin(angle)) * r;
        float mip = clamp(floor(log2(max(r * 1000.0, 1e-6))) - 3.0, 0.0, 5.0);
        float sz = textureLod(_3114, sUV, mip).x;

        vec3 v;
        v.xy = sz * (projScale * sUV + projOff) - z * cXY;
        v.z = sz - z;
        float vv = dot(v, v);
        float f = max(0.0, radius2 - vv);
        sum += (f * f * f) * max(0.0, (dot(nDot, v) - bias) / (0.01 + vv));
    }

    float fade = clamp(((zMax - z) * invZMax) * 6.0, 0.0, 1.0);
    float intensity = mix(uintBitsToFloat(constants_1.data[1u].x), uintBitsToFloat(constants_1.data[1u].y), depthFrac);
    float r6 = radius2 * radius2 * radius2;
    float occ = (5.0 / 20.0) * sum * fade * (intensity / max(r6, 1e-12));
    float ao = max(0.0, 1.0 - pow(max(occ, 1e-12), uintBitsToFloat(constants_1.data[1u].w)));
    frag_color0 = vec4(ao, ao, ao, 1.0);
}
