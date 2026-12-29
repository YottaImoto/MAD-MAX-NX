#version 450

layout(binding = 2, std140) uniform constants
{
    uvec4 data[9];
} constants_1;

layout(location = 0) in vec4 fs_in_attr0;

vec4 row(uint at)
{
    return uintBitsToFloat(constants_1.data[at]);
}

float share(vec2 line, float away)
{
    return clamp(line.x * away + line.y, 0.0, 1.0);
}

float grid()
{
    uvec2 at = uvec2(gl_FragCoord.xy) & 3u;
    uint across = at.x ^ at.y;
    return (float((across & 1u) << 3 | (at.y & 1u) << 2 | (across & 2u) | at.y >> 1) + 0.5) / 16.0;
}

void main()
{
    float away = distance(row(8u).xyz, fs_in_attr0.xyz);
    vec4 lines = row(7u);
    if (grid() >= share(lines.zw, away) - share(lines.xy, away)) discard;
}
