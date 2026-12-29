#version 450

layout(local_size_x = 512, local_size_y = 1, local_size_z = 1) in;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[29];
} constants_1;

layout(binding = 0) uniform writeonly image2D cs_img0;

const float HALF_TURN = 3.14159274;
const float CLOSE = 0.01;

vec3 first_side, wall, slope;
vec4 spread;
vec4 first_corner, last_corner;
bool any_corner;
vec3 corners[4];
int count;

vec4 row(uint at)
{
    return uintBitsToFloat(constants_1.data[at]);
}

vec3 unit(vec3 v)
{
    return v * inversesqrt(dot(v, v));
}

float angle_of(float cosine)
{
    float cosine_kept = min(max(cosine, -1.0), 1.0);
    float u = cosine_kept > 0.0 ? 1.0 - cosine_kept : 1.0 + cosine_kept;
    float square = u * u;
    float high = -0.00789181702 - 0.00268540974 * u - 0.000383445527 * (u * square) + square * (-0.000988719054 - 0.000154291178 * square);
    float bend = -1.41421354 - 0.117851131 * u - 0.0265165046 * square + high * (u * square);
    return cosine_kept > 0.0 ? -sqrt(u) * bend : sqrt(u) * bend + HALF_TURN;
}

vec2 along(vec3 plane, vec3 normal)
{
    return vec2(plane.z * normal.y - plane.y * normal.z, plane.x * normal.z - plane.z * normal.x) / (plane.y * normal.x - plane.x * normal.y);
}

vec3 facing(vec3 v, float side)
{
    return side < 0.0 ? -v : v;
}

void widen(vec3 point)
{
    float along_slope = dot(point, slope);
    spread.xy = vec2(min(spread.x, along_slope), max(spread.y, along_slope));
    float depth = sqrt(dot(point, point));
    if (depth > CLOSE)
    {
        float cosine = dot(point, first_side) / depth;
        spread.zw = vec2(min(spread.z, cosine), max(spread.w, cosine));
    }
}

void widen_edge(vec4 from, vec4 to)
{
    if (from.w * to.w < 0.0) widen(from.xyz - from.w * (to.xyz - from.xyz) / (to.w - from.w));
}

void add_corner(vec3 point)
{
    vec4 corner = vec4(point, dot(point, wall));
    if (corner.w > 0.0) widen(point);
    if (any_corner) widen_edge(last_corner, corner);
    else first_corner = corner;
    last_corner = corner;
    any_corner = true;
}

void add_edge(vec4 from, vec4 to)
{
    if (from.w > 0.0) add_corner(from.xyz);
    if (from.w * to.w < 0.0) add_corner(from.xyz - from.w * (to.xyz - from.xyz) / (to.w - from.w));
}

void add_side(int from, vec3 across)
{
    int to = from == 3 ? 0 : from + 1;
    vec3 start = row(14u + uint(from)).xyz, end = row(14u + uint(to)).xyz;
    float before = dot(across, start), after = dot(across, end);
    if (before * after >= 0.0) return;
    float part = -before / (after - before);
    vec3 top_start = row(18u + uint(from)).xyz, top_end = row(18u + uint(to)).xyz;
    if (count == 0)
    {
        corners[0] = start + part * (end - start);
        corners[1] = top_start + part * (top_end - top_start);
    }
    else if (count == 2)
    {
        corners[3] = start + part * (end - start);
        corners[2] = top_start + part * (top_end - top_start);
    }
    count += 2;
}

void main()
{
    uint line = (gl_WorkGroupID.x * 512u) + gl_LocalInvocationID.x;
    if (line >= constants_1.data[8u].x) return;
    vec3 light = row(3u).xyz;
    float angle = row(6u).x * (float(line) + 0.5);
    vec3 edge = unit(cos(angle) * row(5u).xyz + sin(angle) * row(4u).xyz);
    vec3 across = unit(cross(light, edge));
    count = 0;
    add_side(0, across);
    add_side(1, across);
    add_side(2, across);
    add_side(3, across);

    vec2 left = along(row(22u).xyz, across), right = along(row(23u).xyz, across), top = along(row(24u).xyz, across), bottom = along(row(25u).xyz, across);
    vec2 high = left.y < right.y ? right : left, low = left.y < right.y ? left : right;
    vec2 one = high.y > top.y && low.y < top.y ? top : high;
    vec2 two = one.y > bottom.y && low.y < bottom.y ? bottom : low;
    float kind = row(8u).w;
    if (kind > 0.0 && dot(edge, vec3(one, 1.0)) > 0.0)
    {
        vec2 kept = one;
        one = two;
        two = kept;
    }
    first_side = unit(vec3(one, 1.0));
    vec3 second_side = unit(vec3(two, 1.0));
    vec3 normal = unit(cross(first_side, second_side));
    vec3 tangent = unit(cross(normal, first_side));
    if (kind == 0.0 && (dot(edge, tangent) < 0.0 || dot(edge, first_side) < dot(first_side, second_side)))
        edge = dot(edge, first_side) > dot(edge, second_side) ? first_side : second_side;

    spread = vec4(0.0, 0.0, 0.0, 0.0);
    if (count == 4)
    {
        spread = vec4(100000.0, -100000.0, 1.0, -1.0);
        vec3 between = first_side + second_side;
        vec3 inner = cross(first_side, across), outer = cross(second_side, across);
        inner = unit(facing(inner, dot(inner, between)));
        wall = unit(facing(outer, dot(outer, between)));
        vec3 fall = unit(cross(unit(cross(light, edge)), light));
        slope = fall / dot(edge, fall);
        any_corner = false;
        vec4 clipped[4];
        for (int k = 0; k < 4; ++k) clipped[k] = vec4(corners[k], dot(corners[k], inner));
        add_edge(clipped[0], clipped[1]);
        add_edge(clipped[1], clipped[2]);
        add_edge(clipped[2], clipped[3]);
        add_edge(clipped[3], clipped[0]);
        if (any_corner) widen_edge(last_corner, first_corner);
    }

    vec3 start = unit(spread.w * first_side + sqrt(min(max(1.0 - spread.w * spread.w, 0.0), 1.0)) * tangent);
    float span = 0.015625 * (spread.y - spread.x);
    imageStore(cs_img0, ivec2(line, 0), vec4(edge, abs(dot(edge, vec3(one, 1.0)))));
    imageStore(cs_img0, ivec2(line, 1), vec4(spread.x, span, span == 0.0 ? 0.0 : 1.0 / span, spread.y));
    imageStore(cs_img0, ivec2(line, 2), vec4(start, 0.001953125 * (angle_of(spread.z) - angle_of(spread.w))));
    imageStore(cs_img0, ivec2(line, 3), vec4(unit(cross(normal, start)), abs(dot(edge, vec3(two, 1.0)))));
}
