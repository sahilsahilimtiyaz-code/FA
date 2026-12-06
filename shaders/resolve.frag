#version 450

layout(location = 0) in vec2 inUv;

layout(set = 0, binding = 0) uniform sampler2D sceneColorTex;

layout(push_constant) uniform ResolvePush {
    mat4 preTransform;
    // x = encodeSrgb, y = shootBlurIntensity [0..1],
    // z = damageVignetteIntensity [0..1], w = damageAngleRad (0 = front/top, +PI/2 = right, PI = behind)
    vec4 params;
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    float blur = clamp(pc.params.y, 0.0, 1.0);
    vec3 col;

    if (blur > 0.002) {
        vec2 toCenter = vec2(0.5) - inUv;
        float radialDist = length(toCenter);
        float blurSpan = blur * 0.024 * clamp(radialDist * 1.6, 0.15, 1.2);
        vec2 dir = toCenter / max(radialDist, 1e-4);

        // 4-tap TBDR-friendly radial motion blur + subtle edge chromatic kick
        vec3 s0 = texture(sceneColorTex, inUv).rgb;
        vec3 s1 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 0.35), 0.001, 0.999)).rgb;
        vec3 s2 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 0.70), 0.001, 0.999)).rgb;
        vec3 s3 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 1.05), 0.001, 0.999)).rgb;
        col = (s0 * 0.34 + s1 * 0.28 + s2 * 0.22 + s3 * 0.16);

        float caOffset = blur * 0.0045 * radialDist;
        col.r = mix(col.r, texture(sceneColorTex, clamp(inUv + dir * caOffset, 0.001, 0.999)).r, 0.45 * blur);
        col.b = mix(col.b, texture(sceneColorTex, clamp(inUv - dir * caOffset, 0.001, 0.999)).b, 0.45 * blur);

        // Concussive edge vignette punch
        float vig = 1.0 - smoothstep(0.25, 0.85, radialDist) * (0.24 * blur);
        col *= vig;
    } else {
        col = texture(sceneColorTex, inUv).rgb;
    }

    // Directional red damage vignette (incoming fire indicator + critical low-HP edge pulse)
    float dmg = clamp(pc.params.z, 0.0, 1.0);
    if (dmg > 0.002) {
        // Screen-space vector from center (+X right, +Y top/front)
        vec2 centered = (inUv - vec2(0.5)) * vec2(1.0, -1.0);
        float cLen = length(centered);
        vec2 edgeDir = centered / max(cLen, 1e-4);
        vec2 threatDir = vec2(sin(pc.params.w), cos(pc.params.w));
        float dirWeight = smoothstep(-0.20, 0.90, dot(edgeDir, threatDir));
        float edgeDist = length(centered * vec2(1.38, 1.52));
        float edgeMask = smoothstep(0.34, 0.96, edgeDist);
        float tintAmt = clamp(edgeMask * (0.26 + 0.74 * dirWeight) * dmg * 0.88, 0.0, 0.82);
        vec3 crimson = vec3(0.76, 0.04, 0.03);
        col = mix(col, crimson, tintAmt);
    }

    if (pc.params.x > 0.5) {
        col = pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2));
    }
    outColor = vec4(col, 1.0);
}
