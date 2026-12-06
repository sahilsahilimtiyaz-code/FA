#version 450

layout(location = 0) in vec4 inColor;
layout(location = 0) out vec4 outColor;

void main() {
    // Boost linear HDR radiance on tracers & muzzle flash streaks so HDR Bloom gives crisp glow
    outColor = vec4(inColor.rgb * 2.4, inColor.a);
}
