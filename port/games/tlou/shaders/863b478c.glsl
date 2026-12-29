#version 450

layout(local_size_x = 512, local_size_y = 1, local_size_z = 1) in;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[16];
} constants_1;

layout(binding = 0) uniform writeonly image2D cs_img0;

const float HALF_TURN = 3.14159274;
const float CLOSE = 0.01;

vec3 place, main_side, other_side, wall;
vec4 spread;
vec4 first_corner, last_corner;
bool any_corner;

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
    vec3 away = point - place;
    float reach = sqrt(dot(away, away));
    if (reach > CLOSE)
    {
        float cosine = dot(away, main_side) / reach;
        spread.xy = vec2(max(spread.x, cosine), min(spread.y, cosine));
    }
    float depth = sqrt(dot(point, point));
    if (depth > CLOSE)
    {
        float cosine = dot(point, other_side) / depth;
        spread.zw = vec2(max(spread.z, cosine), min(spread.w, cosine));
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

void main()
{
    uint line = (gl_WorkGroupID.x * 512u) + gl_LocalInvocationID.x;
    if (line >= constants_1.data[6u].y) return;
    place = row(0u).xyz;
    float range = row(0u).w;
    vec3 axis = row(1u).xyz;
    vec4 turn = row(4u);
    float angle = turn.x * (float(line) + 0.5) + turn.y;
    vec3 edge = unit(cos(angle) * row(3u).xyz + sin(angle) * row(2u).xyz);
    vec3 back = -unit(place);
    vec3 across = unit(cross(back, edge));

    vec2 left = along(row(12u).xyz, across), right = along(row(13u).xyz, across), top = along(row(14u).xyz, across), bottom = along(row(15u).xyz, across);
    vec2 high = left.y < right.y ? right : left, low = left.y < right.y ? left : right;
    vec2 upper = high.y > top.y && low.y < top.y ? top : high;
    vec2 lower = upper.y > bottom.y && low.y < bottom.y ? bottom : low;
    vec3 up = unit(vec3(upper, 1.0)), down = unit(vec3(lower, 1.0));
    float up_angle = angle_of(dot(back, up)), down_angle = angle_of(dot(back, down));
    if (dot(edge, up) < 0.0) up_angle = -up_angle;
    if (dot(edge, down) < 0.0) down_angle = -down_angle;
    bool swapped = abs(up_angle - down_angle) > HALF_TURN ? up_angle < down_angle : up_angle > down_angle;
    vec3 far_side = swapped ? up : down;
    other_side = swapped ? down : up;

    float side = dot(axis, edge), ahead = dot(axis, back);
    vec2 one = vec2(0.0, 0.0), two = one;
    if (abs(side) < 0.00005)
    {
        one.x = turn.w / ahead;
        one.y = sqrt(min(max(1.0 - one.x * one.x, 0.0), 1.0));
        two = vec2(one.x, -one.y);
    }
    else
    {
        float whole = ahead * ahead + side * side, room = whole - turn.z;
        if (room > -0.000001)
        {
            float root = side * sqrt(max(room, 0.0));
            one.x = (turn.w * ahead + root) / whole;
            two.x = (turn.w * ahead - root) / whole;
            one.y = (turn.w - one.x * ahead) / side;
            two.y = (turn.w - two.x * ahead) / side;
        }
    }
    vec3 near_ray = unit(one.x * back + one.y * edge), far_ray = unit(two.x * back + two.y * edge);
    near_ray = facing(near_ray, dot(axis, near_ray));
    far_ray = facing(far_ray, dot(axis, far_ray));
    main_side = near_ray;

    vec3 middle = unit(near_ray + far_ray), near_middle = unit(middle + near_ray), far_middle = unit(middle + far_ray);
    vec3 between = far_side + other_side;
    vec3 inner = cross(other_side, across), outer = cross(far_side, across);
    inner = unit(facing(inner, dot(inner, between)));
    wall = unit(facing(outer, dot(outer, between)));

    vec4 corners[7];
    corners[0].xyz = place;
    corners[1].xyz = place + range * near_ray;
    corners[2].xyz = place + range / dot(near_ray, near_middle) * near_middle;
    corners[3].xyz = place + range * middle;
    corners[4].xyz = place + range / dot(far_ray, far_middle) * far_middle;
    corners[5].xyz = place + range * far_ray;
    corners[6].xyz = place;
    for (int k = 0; k < 7; ++k) corners[k].w = dot(corners[k].xyz, inner);
    spread = vec4(-1.0, 1.0, -1.0, 1.0);
    any_corner = false;
    add_edge(corners[0], corners[1]);
    add_edge(corners[1], corners[2]);
    add_edge(corners[2], corners[3]);
    add_edge(corners[3], corners[4]);
    add_edge(corners[4], corners[5]);
    add_edge(corners[5], corners[6]);
    if (any_corner) widen_edge(last_corner, first_corner);

    vec3 near_normal = unit(cross(near_ray, far_ray)), far_normal = unit(cross(other_side, far_side));
    vec3 near_start = unit(spread.x * near_ray + sqrt(min(max(1.0 - spread.x * spread.x, 0.0), 1.0)) * cross(near_normal, near_ray));
    vec3 far_start = unit(spread.z * other_side + sqrt(min(max(1.0 - spread.z * spread.z, 0.0), 1.0)) * cross(far_normal, other_side));
    imageStore(cs_img0, ivec2(line, 0), vec4(near_start, row(6u).w * (angle_of(spread.y) - angle_of(spread.x))));
    imageStore(cs_img0, ivec2(line, 1), vec4(unit(cross(near_normal, near_start)), 0.0));
    imageStore(cs_img0, ivec2(line, 2), vec4(far_start, 0.001953125 * (angle_of(spread.w) - angle_of(spread.z))));
    imageStore(cs_img0, ivec2(line, 3), vec4(unit(cross(far_normal, far_start)), 0.0));
}
