#version 450

layout(location = 0) in vec2 inUv;

layout(set = 0, binding = 0) uniform sampler2D sceneColorTex;
layout(set = 0, binding = 1) uniform sampler2D bloomTex;
layout(set = 0, binding = 2) uniform sampler2D ssaoTex;

layout(push_constant) uniform ResolvePush {
    mat4 preTransform;
    // x = encodeSrgb, y = shootBlurIntensity [0..1],
    // z = damageVignetteIntensity [0..1], w = damageAngleRad (0 = front/top, +PI/2 = right, PI = behind)
    vec4 params;
    // x = fxaaEnabled (0/1), y = bloomStrength (0 = off), z = ssaoStrength (0 = off), w = colorGradeEnabled (0/1)
    vec4 postParams;
    // x = 1/sceneW, y = 1/sceneH, z = exposure, w = vignetteStrength
    vec4 invSceneSize;
} pc;

layout(location = 0) out vec4 outColor;

// Fast perceptual tone compression for FXAA luma evaluation on linear HDR targets
float hdrLuma(vec3 c) {
    vec3 mapped = c / (vec3(1.0) + max(c, vec3(0.0)));
    return dot(sqrt(mapped), vec3(0.299, 0.587, 0.114));
}

// ACES Narkowicz filmic tone curve
vec3 ACESFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Single-pass mobile FXAA 3.11 (Quality Preset 12 equivalent, TBDR register-friendly)
vec3 sampleSceneFxaa(vec2 uv) {
    vec3 rgbM = texture(sceneColorTex, uv).rgb;
    if (pc.postParams.x < 0.5) {
        return rgbM;
    }

    vec2 rcp = pc.invSceneSize.xy;
    vec3 rgbNW = texture(sceneColorTex, uv + vec2(-rcp.x, -rcp.y)).rgb;
    vec3 rgbNE = texture(sceneColorTex, uv + vec2( rcp.x, -rcp.y)).rgb;
    vec3 rgbSW = texture(sceneColorTex, uv + vec2(-rcp.x,  rcp.y)).rgb;
    vec3 rgbSE = texture(sceneColorTex, uv + vec2( rcp.x,  rcp.y)).rgb;

    float lumaM  = hdrLuma(rgbM);
    float lumaNW = hdrLuma(rgbNW);
    float lumaNE = hdrLuma(rgbNE);
    float lumaSW = hdrLuma(rgbSW);
    float lumaSE = hdrLuma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    float range = lumaMax - lumaMin;

    // Early out on low-contrast interiors (huge Mali-G68 bandwidth savings)
    if (range < max(0.0416, lumaMax * 0.125)) {
        return rgbM;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * rcp;

    vec3 rgbA = 0.5 * (
        texture(sceneColorTex, clamp(uv + dir * (1.0 / 3.0 - 0.5), vec2(0.001), vec2(0.999))).rgb +
        texture(sceneColorTex, clamp(uv + dir * (2.0 / 3.0 - 0.5), vec2(0.001), vec2(0.999))).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(sceneColorTex, clamp(uv + dir * -0.5, vec2(0.001), vec2(0.999))).rgb +
        texture(sceneColorTex, clamp(uv + dir *  0.5, vec2(0.001), vec2(0.999))).rgb);

    float lumaB = hdrLuma(rgbB);
    if (lumaB < lumaMin || lumaB > lumaMax) {
        return rgbA;
    }
    return rgbB;
}

// 4-tap rotated filter to cleanly denoise half-res SSAO without an extra render pass
float sampleSmoothedSsao(vec2 uv) {
    vec2 s = pc.invSceneSize.xy * 1.65;
    float a0 = texture(ssaoTex, clamp(uv + vec2(-s.x, -s.y * 0.5), vec2(0.001), vec2(0.999))).r;
    float a1 = texture(ssaoTex, clamp(uv + vec2( s.x,  s.y * 0.5), vec2(0.001), vec2(0.999))).r;
    float a2 = texture(ssaoTex, clamp(uv + vec2(-s.x * 0.5,  s.y), vec2(0.001), vec2(0.999))).r;
    float a3 = texture(ssaoTex, clamp(uv + vec2( s.x * 0.5, -s.y), vec2(0.001), vec2(0.999))).r;
    return (a0 + a1 + a2 + a3) * 0.25;
}

// Gritty modern tactical military color grade (warm late-afternoon highlights, cool slate shadows, crisp contrast)
vec3 applyTacticalColorGrade(vec3 ldr) {
    float luma = dot(ldr, vec3(0.2126, 0.7152, 0.0722));

    // Split-toning: cool steel-slate in shadows, warm golden-amber in late-afternoon highlights
    vec3 shadowTint    = vec3(0.90, 0.96, 1.06);
    vec3 highlightTint = vec3(1.06, 1.00, 0.91);
    float hiMask = smoothstep(0.28, 0.88, luma);
    float shMask = 1.0 - smoothstep(0.05, 0.52, luma);
    vec3 graded = ldr * mix(vec3(1.0), shadowTint, shMask * 0.45);
    graded *= mix(vec3(1.0), highlightTint, hiMask * 0.42);

    // Subtle gritty filmic S-curve contrast lift (preserves shadow readability while tightening midtones)
    vec3 sCurve = graded * graded * (3.0 - 2.0 * graded);
    graded = mix(graded, sCurve, 0.22);

    // Restrained tactical saturation (slightly desaturated greens/blues, punchy warm sparks/amber)
    float gLuma = dot(graded, vec3(0.2126, 0.7152, 0.0722));
    graded = mix(vec3(gLuma), graded, 0.93);

    return clamp(graded, 0.0, 1.0);
}

void main() {
    float blur = clamp(pc.params.y, 0.0, 1.0);
    vec3 hdr;

    if (blur > 0.002) {
        vec2 toCenter = vec2(0.5) - inUv;
        float radialDist = length(toCenter);
        float blurSpan = blur * 0.022 * clamp(radialDist * 1.5, 0.15, 1.2);
        vec2 dir = toCenter / max(radialDist, 1e-4);

        vec3 s0 = sampleSceneFxaa(inUv);
        vec3 s1 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 0.35), 0.001, 0.999)).rgb;
        vec3 s2 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 0.70), 0.001, 0.999)).rgb;
        vec3 s3 = texture(sceneColorTex, clamp(inUv + dir * (blurSpan * 1.05), 0.001, 0.999)).rgb;
        hdr = (s0 * 0.36 + s1 * 0.28 + s2 * 0.21 + s3 * 0.15);

        float caOffset = blur * 0.004 * radialDist;
        hdr.r = mix(hdr.r, texture(sceneColorTex, clamp(inUv + dir * caOffset, 0.001, 0.999)).r, 0.42 * blur);
        hdr.b = mix(hdr.b, texture(sceneColorTex, clamp(inUv - dir * caOffset, 0.001, 0.999)).b, 0.42 * blur);
    } else {
        hdr = sampleSceneFxaa(inUv);
    }

    // Apply half-resolution Horizon-Based SSAO (crisp corner & curb contact shadows)
    float ssaoStrength = pc.postParams.z;
    if (ssaoStrength > 0.001) {
        float ao = sampleSmoothedSsao(inUv);
        // Protect super-bright emissives & sunlight highlights from dark AO tinting
        float lum = dot(hdr, vec3(0.2126, 0.7152, 0.0722));
        float emissiveProtect = smoothstep(1.2, 3.2, lum);
        float aoFactor = mix(mix(1.0, ao, ssaoStrength), 1.0, emissiveProtect);
        hdr *= aoFactor;
    }

    // Add quarter-resolution Kawase HDR Bloom (sun glints, muzzle flashes, tracers, red dot, underpass lights)
    float bloomStrength = pc.postParams.y;
    if (bloomStrength > 0.001) {
        vec3 bloom = texture(bloomTex, inUv).rgb;
        hdr += bloom * bloomStrength;
    }

    // Exposure + ACES Filmic Tone Mapping
    vec3 col = ACESFilm(max(hdr * pc.invSceneSize.z, vec3(0.0)));

    // Gritty Military Tactical Color Grade
    if (pc.postParams.w > 0.5) {
        col = applyTacticalColorGrade(col);
    }

    // Gentle cinematic edge vignette + recoil concussive darkening (never affects HUD subpass)
    vec2 centeredUv = inUv - vec2(0.5);
    float rad2 = dot(centeredUv, centeredUv);
    float baseVig = 1.0 - smoothstep(0.16, 0.62, rad2) * pc.invSceneSize.w;
    float shootVig = 1.0 - smoothstep(0.08, 0.58, rad2) * (0.22 * blur);
    col *= baseVig * shootVig;

    // Directional crimson damage vignette (incoming fire indicator + critical low-HP pulse)
    float dmg = clamp(pc.params.z, 0.0, 1.0);
    if (dmg > 0.002) {
        vec2 centered = centeredUv * vec2(1.0, -1.0);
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
