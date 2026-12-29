#version 450

layout(local_size_x = 1024, local_size_y = 1, local_size_z = 1) in;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[18];
} constants_1;

layout(binding = 0, std430) readonly buffer ssbo_1
{
    uint data[];
} spans;

layout(binding = 1, std430) readonly buffer ssbo_2_2
{
    float data[];
} points;

layout(binding = 2, std430) readonly buffer ssbo_3_2
{
    float data[];
} normals;

layout(binding = 3, std430) readonly buffer ssbo_4_2
{
    float data[];
} tangents;

layout(binding = 5, std430) readonly buffer ssbo_6
{
    uint data[];
} weights;

layout(binding = 6, std430) readonly buffer ssbo_7
{
    uint data[];
} bones_before;

layout(binding = 7, std430) readonly buffer ssbo_8
{
    uint data[];
} bones;

layout(binding = 8, std430) buffer ssbo_9
{
    uint data[];
} skinned;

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

const uint MOST_BONES = 32u;
const float WEIGHT = 2.3841863594498136080801486968994e-07;

vec4 constant(uint at)
{
    return uintBitsToFloat(constants_1.data[at]);
}

vec4 bone(uint at)
{
    return uintBitsToFloat(uvec4(bones.data[at], bones.data[at + 1u], bones.data[at + 2u], bones.data[at + 3u]));
}

vec4 bone_before(uint at)
{
    return uintBitsToFloat(uvec4(bones_before.data[at], bones_before.data[at + 1u], bones_before.data[at + 2u], bones_before.data[at + 3u]));
}

float across(vec4 row, vec3 v)
{
    return row.z * v.z + (row.y * v.y + row.x * v.x);
}

float moved(vec4 row, vec3 v)
{
    return row.z * v.z + (row.y * v.y + (row.x * v.x + row.w));
}

vec3 unit(vec3 v)
{
    return v * inversesqrt(v.z * v.z + (v.y * v.y + v.x * v.x));
}

void keep(uint at, vec3 v)
{
    skinned.data[at] = floatBitsToUint(v.x);
    skinned.data[at + 1u] = floatBitsToUint(v.y);
    skinned.data[at + 2u] = floatBitsToUint(v.z);
}

void main()
{
    uint vertex = (gl_WorkGroupID.x * 1024u) + gl_LocalInvocationID.x;
    uint to = vertex * 13u;
    if (vertex >= constants_1.data[13u].x || to + 12u >= push_data.buf_sizes[2u].x >> 2u) return;
    uint first = spans.data[vertex * 2u + 1u] >> 2u;
    uint last = first + min(spans.data[vertex * 2u], MOST_BONES);
    vec3 point = vec3(points.data[vertex * 3u], points.data[vertex * 3u + 1u], points.data[vertex * 3u + 2u]);
    uint word = weights.data[min(first, last - 1u)];
    uint row = (word >> 22u) * 12u;
    float weight = first < last ? float(word & 4194303u) * WEIGHT : 0.0;
    vec4 x_bone_before = bone_before(row), y_bone_before = bone_before(row + 4u), z_bone_before = bone_before(row + 8u);
    vec4 x = bone(row) * weight, y = bone(row + 4u) * weight, z = bone(row + 8u) * weight;
    vec4 before = vec4(moved(x_bone_before, point), moved(y_bone_before, point), moved(z_bone_before, point), 1.0) * weight;
    for (uint at = first + 1u; at < last; ++at)
    {
        uint word = weights.data[at];
        uint row = (word >> 22u) * 12u;
        float weight = float(word & 4194303u) * WEIGHT;
        vec4 x_bone_before = bone_before(row), y_bone_before = bone_before(row + 4u), z_bone_before = bone_before(row + 8u);
        vec4 x_bone = bone(row), y_bone = bone(row + 4u), z_bone = bone(row + 8u);
        x = x_bone * weight + x;
        y = y_bone * weight + y;
        z = z_bone * weight + z;
        before = vec4(moved(x_bone_before, point), moved(y_bone_before, point), moved(z_bone_before, point), 1.0) * weight + before;
    }
    vec3 normal = vec3(normals.data[vertex * 3u], normals.data[vertex * 3u + 1u], normals.data[vertex * 3u + 2u]);
    vec4 tangent = vec4(tangents.data[vertex * 4u], tangents.data[vertex * 4u + 1u], tangents.data[vertex * 4u + 2u], tangents.data[vertex * 4u + 3u]);
    vec3 place = vec3(moved(x, point), moved(y, point), moved(z, point));
    keep(to, place);
    vec3 up = unit(vec3(across(x, normal), across(y, normal), across(z, normal)));
    keep(to + 3u, up);
    vec3 side = vec3(across(x, tangent.xyz), across(y, tangent.xyz), across(z, tangent.xyz));
    keep(to + 6u, unit(side - up * (up.z * side.z + (up.y * side.y + up.x * side.x))));
    skinned.data[to + 9u] = floatBitsToUint(tangent.w);
    vec4 column_x = constant(14u), column_y = constant(15u), column_z = constant(16u), shift = constant(17u);
    vec3 here = column_z.xyz * before.z + (column_y.xyz * before.y + (column_x.xyz * before.x + shift.xyz * before.w));
    vec3 way = (place - here) * constant(13u).y;
    keep(to + 10u, up.z * way.z + (up.y * way.y + up.x * way.x) < 0.0 ? way : vec3(0.0));
}
