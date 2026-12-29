#version 460

layout(early_fragment_tests) in;

layout(std140, binding = 5) uniform Sizes {
    vec2 texel;
    vec2 size;
};

layout(binding = 0) uniform sampler2D edges;
layout(binding = 1) uniform sampler2D areas;
layout(binding = 2) uniform sampler2D lengths;

layout(location = 0) in vec2 place;
layout(location = 0) out vec4 weights;

#define SMAA_RT_METRICS vec4(texel, size)
#define SMAA_GLSL_4
#define SMAA_PRESET_MEDIUM
#include "SMAA.hlsl"

void main() {
    vec2 pixel;
    vec4 offsets[3];
    SMAABlendingWeightCalculationVS(place, pixel, offsets);
    weights = SMAABlendingWeightCalculationPS(place, pixel, offsets, edges, areas, lengths, vec4(0.0));
}
