#version 460

layout(early_fragment_tests) in;

layout(std140, binding = 5) uniform Sizes {
    vec2 texel;
    vec2 size;
};

layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2D weights;

layout(location = 0) in vec2 place;
layout(location = 0) out vec4 color;

#define SMAA_RT_METRICS vec4(texel, size)
#define SMAA_GLSL_4
#define SMAA_PRESET_MEDIUM
#include "SMAA.hlsl"

void main() {
    vec4 offset;
    SMAANeighborhoodBlendingVS(place, offset);
    color = SMAANeighborhoodBlendingPS(place, offset, picture, weights);
}
