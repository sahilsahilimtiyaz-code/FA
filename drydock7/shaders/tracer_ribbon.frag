#version 300 es
precision mediump float;

in highp vec2 vUv;
in float vAlpha;

out vec4 fragColor;

void main() {
    // Crisp razor-thin incandescent core along ribbon centerline (vUv.y = 0.5)
    float distCenter = abs(vUv.y - 0.5) * 2.0;
    float core = smoothstep(0.42, 0.0, distCenter);
    float halo = smoothstep(1.0, 0.0, distCenter);

    // Bright hot bullet tip fading smoothly along ionized air tail
    float axialFade = smoothstep(0.0, 0.82, vUv.x) * smoothstep(1.0, 0.94, vUv.x);

    vec3 haloColor = vec3(1.0, 0.52, 0.12);
    vec3 coreColor = vec3(1.0, 0.96, 0.80);
    vec3 col = mix(haloColor, coreColor, core);

    float intensity = (halo * 0.55 + core * 1.45) * axialFade * vAlpha;
    // HDR radiance (>1.0) feeds cleanly into ACES bright-pass bloom (GL_ONE, GL_ONE additive)
    fragColor = vec4(col * (intensity * 3.6), intensity);
}
