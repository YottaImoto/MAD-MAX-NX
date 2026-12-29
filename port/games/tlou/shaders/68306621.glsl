#version 450

layout(local_size_x = 1024, local_size_y = 1, local_size_z = 1) in;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[12];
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

layout(binding = 4, std430) readonly buffer ssbo_5
{
    uint data[];
} weights;

layout(binding = 5, std430) readonly buffer ssbo_6
{
    uint data[];
} bones;

layout(binding = 6, std430) buffer ssbo_7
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

vec4 bone(uint at)
{
    return uintBitsToFloat(uvec4(bones.data[at], bones.data[at + 1u], bones.data[at + 2u], bones.data[at + 3u]));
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
    uint to = vertex * 10u;
    if (vertex >= constants_1.data[11u].x || to + 9u >= push_data.buf_sizes[1u].z >> 2u) return;
    uint first = spans.data[vertex * 2u + 1u] >> 2u;
    uint last = first + min(spans.data[vertex * 2u], MOST_BONES);
    uint word = weights.data[min(first, last - 1u)];
    uint row = (word >> 22u) * 12u;
    float weight = first < last ? float(word & 4194303u) * WEIGHT : 0.0;
    vec4 x = bone(row) * weight, y = bone(row + 4u) * weight, z = bone(row + 8u) * weight;
    for (uint at = first + 1u; at < last; ++at)
    {
        uint word = weights.data[at];
        uint row = (word >> 22u) * 12u;
        float weight = float(word & 4194303u) * WEIGHT;
        vec4 x_bone = bone(row), y_bone = bone(row + 4u), z_bone = bone(row + 8u);
        x = x_bone * weight + x;
        y = y_bone * weight + y;
        z = z_bone * weight + z;
    }
    vec3 point = vec3(points.data[vertex * 3u], points.data[vertex * 3u + 1u], points.data[vertex * 3u + 2u]);
    vec3 normal = vec3(normals.data[vertex * 3u], normals.data[vertex * 3u + 1u], normals.data[vertex * 3u + 2u]);
    vec4 tangent = vec4(tangents.data[vertex * 4u], tangents.data[vertex * 4u + 1u], tangents.data[vertex * 4u + 2u], tangents.data[vertex * 4u + 3u]);
    vec3 place = vec3(moved(x, point), moved(y, point), moved(z, point));
    keep(to, place);
    vec3 up = unit(vec3(across(x, normal), across(y, normal), across(z, normal)));
    keep(to + 3u, up);
    vec3 side = vec3(across(x, tangent.xyz), across(y, tangent.xyz), across(z, tangent.xyz));
    keep(to + 6u, unit(side - up * (up.z * side.z + (up.y * side.y + up.x * side.x))));
    skinned.data[to + 9u] = floatBitsToUint(tangent.w);
}
