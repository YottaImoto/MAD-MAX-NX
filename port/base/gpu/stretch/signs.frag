#version 460

layout(binding = 0) uniform sampler2D whole;
layout(binding = 1) uniform sampler2D scene;

layout(location = 0) in vec2 place;
layout(location = 0) out vec4 color;

void main()
{
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 drawn = texelFetch(whole, at, 0);
    vec3 apart = abs(drawn.rgb - texelFetch(scene, at, 0).rgb);
    if (max(apart.r, max(apart.g, apart.b)) < 1.5 / 255.0) discard;
    color = drawn;
}
