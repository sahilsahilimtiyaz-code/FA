#version 450

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;

layout(set = 0, binding = 0) uniform sampler2D fontAtlas;

layout(location = 0) out vec4 outColor;

void main() {
    // Encoding in inUv.x (zero extra draw calls / zero extra textures / TBDR-fast):
    //   inUv.x >= 0.0        -> Font atlas glyph lookup
    //   -1.5 < inUv.x < 0.0  -> Standard solid untextured quad
    //   -4.5 <= inUv.x <= -1.5 -> Anti-aliased SDF filled disc (frosted Warzone button body), p = (inUv.x + 3.0, inUv.y)
    //   -8.5 <= inUv.x <= -5.5 -> Anti-aliased SDF crisp glass ring (outer button rim), p = (inUv.x + 7.0, inUv.y)
    //   inUv.x < -8.5          -> Anti-aliased SDF soft radial glow (virtual joystick pad/knob), p = (inUv.x + 11.0, inUv.y)
    if (inUv.x >= 0.0) {
        float glyph = texture(fontAtlas, inUv).r;
        outColor = vec4(inColor.rgb, inColor.a * glyph);
        return;
    }

    if (inUv.x > -1.5) {
        outColor = inColor;
        return;
    }

    if (inUv.x >= -4.5) {
        vec2 p = vec2(inUv.x + 3.0, inUv.y);
        float d = length(p);
        float aa = max(fwidth(d), 0.018);
        float mask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, d);
        // Subtle Warzone Mobile frosted glass radial vignette + top rim sheen
        float sheen = smoothstep(0.60, 0.96, d) * 0.14 + max(0.0, -p.y) * 0.06;
        vec3 rgb = min(inColor.rgb + vec3(sheen), vec3(1.0));
        outColor = vec4(rgb, inColor.a * mask);
        return;
    }

    if (inUv.x >= -8.5) {
        vec2 p = vec2(inUv.x + 7.0, inUv.y);
        float d = length(p);
        float aa = max(fwidth(d), 0.018);
        float outerMask = 1.0 - smoothstep(0.98 - aa, 0.98 + aa, d);
        float innerMask = smoothstep(0.87 - aa, 0.87 + aa, d);
        float ring = outerMask * innerMask;
        outColor = vec4(inColor.rgb, inColor.a * ring);
        return;
    }

    // Soft radial frosted joystick glow
    vec2 p = vec2(inUv.x + 11.0, inUv.y);
    float d = length(p);
    float glow = smoothstep(1.0, 0.0, d);
    glow = glow * glow * (1.25 - 0.25 * glow);
    outColor = vec4(inColor.rgb, inColor.a * clamp(glow, 0.0, 1.0));
}
