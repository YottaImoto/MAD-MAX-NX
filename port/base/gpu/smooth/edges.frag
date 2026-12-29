#version 460

layout(std140, binding = 5) uniform Sizes {
    vec2 texel;
    vec2 size;
    float most;
    float least;
    float share;
};

layout(binding = 0) uniform sampler2D picture;

layout(location = 0) in vec2 place;
layout(location = 0) out vec2 edges;
layout(location = 1) out vec4 color;

float luma(vec3 value) { return dot(value, vec3(0.2126, 0.7152, 0.0722)); }

float luma_at(float right, float down) { return luma(textureLod(picture, place + vec2(right, down) * texel, 0.0).rgb); }

vec2 seen(vec2 steps, float here) { return step(clamp((here + max(steps, 0.0)) * share, least, most), abs(steps)); }

void main() {
    color = textureLod(picture, place, 0.0);
    float here = luma(color.rgb);
    vec2 slope = vec2(dFdxFine(here), dFdyFine(here));
    bvec2 odd = notEqual(ivec2(gl_FragCoord.xy) & 1, ivec2(0));
    float across = luma_at(odd.x ? 1.0 : -1.0, 0.0), along = luma_at(0.0, odd.y ? 1.0 : -1.0);
    vec2 outside = vec2(across, along) - here;
    vec2 before = mix(outside, -slope, odd), after = mix(slope, outside, odd);
    edges = seen(before, here);
    if (edges.x + edges.y != 0.0) {
        float left = odd.x ? luma_at(-1.0, 0.0) : across, top = odd.y ? luma_at(0.0, -1.0) : along;
        vec2 beyond = abs(vec2(left, top) - vec2(luma_at(-2.0, 0.0), luma_at(0.0, -2.0)));
        vec2 highest = max(max(abs(before), abs(after)), beyond);
        edges *= step(max(highest.x, highest.y), 2.0 * abs(before));
    }
    vec2 near = seen(after, here);
    gl_FragDepth = edges.x + edges.y != 0.0 ? 1.0 : near.x + near.y != 0.0 ? 0.5 : 0.0;
}
