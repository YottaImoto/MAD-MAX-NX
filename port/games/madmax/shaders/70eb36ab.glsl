#version 450
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(binding = 2, std140) uniform constants
{
    uvec4 data[2];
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

layout(binding = 0) uniform writeonly image2D cs_img2;
layout(binding = 0) uniform sampler2D _512;
layout(binding = 1) uniform sampler2D _515;

void main()
{
    uint px = gl_WorkGroupID.x * 16u + gl_LocalInvocationID.x;
    uint py = gl_WorkGroupID.y * 16u + gl_LocalInvocationID.y;
    int dx = int(uintBitsToFloat(constants_1.data[0u].x));
    int dy = int(uintBitsToFloat(constants_1.data[0u].y));
    float sx = uintBitsToFloat(constants_1.data[0u].z);
    float sy = uintBitsToFloat(constants_1.data[0u].w);
    float zA = uintBitsToFloat(constants_1.data[1u].x);
    float zB = uintBitsToFloat(constants_1.data[1u].y);
    float zC = uintBitsToFloat(constants_1.data[1u].z);

    int ipx = int(px);
    int ipy = int(py);
    float z0 = 1.0 / (texelFetch(_512, ivec2(ipx, ipy), 0).x * zA + zB);
    float scale = zC / (z0 * 0.05 + 1.0);

    vec4 c0 = texelFetch(_515, ivec2(uint(sx * float(ipx)), uint(sy * float(ipy))), 0);
    vec4 cm2 = texelFetch(_515, ivec2(uint(sx * float(ipx - dx * 2)), uint(sy * float(ipy - dy * 2))), 0);
    vec4 cm1 = texelFetch(_515, ivec2(uint(sx * float(ipx - dx)), uint(sy * float(ipy - dy))), 0);
    vec4 cp1 = texelFetch(_515, ivec2(uint(sx * float(ipx + dx)), uint(sy * float(ipy + dy))), 0);
    vec4 cp2 = texelFetch(_515, ivec2(uint(sx * float(ipx + dx * 2)), uint(sy * float(ipy + dy * 2))), 0);

    float zm2 = 1.0 / (texelFetch(_512, ivec2(ipx - dx * 4, ipy - dy * 4), 0).x * zA + zB);
    float zm1 = 1.0 / (texelFetch(_512, ivec2(ipx - dx * 2, ipy - dy * 2), 0).x * zA + zB);
    float zp1 = 1.0 / (texelFetch(_512, ivec2(ipx + dx * 2, ipy + dy * 2), 0).x * zA + zB);
    float zp2 = 1.0 / (texelFetch(_512, ivec2(ipx + dx * 4, ipy + dy * 4), 0).x * zA + zB);

    float wm2 = 0.145 * clamp(1.0 - scale * abs(zm2 - z0), 0.0, 1.0);
    float wm1 = 0.215 * clamp(1.0 - scale * abs(zm1 - z0), 0.0, 1.0);
    float w0  = 0.280;
    float wp1 = 0.215 * clamp(1.0 - scale * abs(zp1 - z0), 0.0, 1.0);
    float wp2 = 0.145 * clamp(1.0 - scale * abs(zp2 - z0), 0.0, 1.0);

    float invW = 1.0 / (0.0001 + wm2 + wm1 + w0 + wp1 + wp2);
    vec4 res = (cm2 * wm2 + cm1 * wm1 + c0 * w0 + cp1 * wp1 + cp2 * wp2) * invW;
    imageStore(cs_img2, ivec2(px, py), res);
}
