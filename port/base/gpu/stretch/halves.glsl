#define gl_VertexID gl_VertexIndex

vec2 halves(uint value, uint kind) {
    vec2 both = kind == 1u ? vec2(uintBitsToFloat(value)) : unpackHalf2x16(value);
    return kind == 2u ? both.xx : kind == 3u ? both.yy : both;
}

uint dk_h2op(uint way, uint a, uint b, uint c) {
    if ((way & 32768u) != 0u) return packHalf2x16(vec2(uintBitsToFloat(a), uintBitsToFloat(b)));
    vec2 x = halves(a, way >> 2 & 3u) * ((way & 64u) != 0u ? -1.0 : 1.0), y = halves(b, way >> 4 & 3u) * ((way & 128u) != 0u ? -1.0 : 1.0);
    vec2 result = (way & 3u) == 0u ? x + y : (way & 3u) == 1u ? x * y : x * y + halves(c, way >> 10 & 3u) * ((way & 4096u) != 0u ? -1.0 : 1.0);
    if ((way & 65536u) != 0u) result = clamp(result, 0.0, 1.0);
    return (way & 16384u) != 0u ? floatBitsToUint(result.x) : packHalf2x16(result);
}
