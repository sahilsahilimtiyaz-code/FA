#version 450

layout(location = 0) in vec4 inColor;
layout(location = 0) out vec4 outColor;

void main() {
    // High-intensity linear HDR radiance so thin incandescent tracers & orange-yellow muzzle flashes bloom crisply in midday sun
    outColor = vec4(inColor.rgb * 3.4, inColor.a);
}
