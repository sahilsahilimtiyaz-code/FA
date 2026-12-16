#version 450

// FP16 default for mobile resolve pass; UV & texel step coordinates stay explicit highp
precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D sceneTex;
layout(set = 0, binding = 1) uniform mediump sampler2D bloomTex;
layout(set = 0, binding = 2) uniform mediump sampler2D ssaoTex;

layout(push_constant) uniform ResolvePush {
    highp mat4 preTransform;
    highp vec4 params;       // x = encodeSrgb, y = shootBlur, z = damageVignette, w = damageAngleRad
    mediump vec4 postParams; // x = flags (bit0=fxaa, bit1=grade), y = bloomStrength, z = ssaoStrength, w = scopeParallaxX (or rotMotionBlurX when scopeBlend<=0.01)
    highp vec4 invSceneSize; // x = 1/sceneW, y = 1/sceneH, z = autoExposure, w = scopeParallaxY (or adsBlend when scopeBlend<=0.01)
    mediump vec4 extraParams; // x = inspectDofStrength, y = sniperScopeBlend, z = chromaticAbStrength, w = flashbangBlind
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

// Lifted IW9 Filmic ACES/AgX Tone Mapping: rich sunlight punch + preserved shadow readability (NO black crush)
vec3 warzoneFilmicLifted(vec3 x) {
    // Rich filmic gamut inset + grounded toe curve: deep gunmetal contrast without grey haze or black crush
    const mat3 inset = mat3(
        0.915, 0.030, 0.020,
        0.055, 0.925, 0.045,
        0.030, 0.045, 0.935);
    const mat3 outset = mat3(
         1.09568, -0.03448, -0.02178,
        -0.06359,  1.08562, -0.05089,
        -0.03210, -0.05114,  1.07267);
    vec3 v = max(inset * x, vec3(0.0));
    const float a = 2.51;
    const float b = 0.022;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    v = clamp((v * (a * v + b)) / (v * (c * v + d) + e), 0.0, 1.0);
    return clamp(outset * v, 0.0, 1.0);
}

// FidelityFX RCAS / CAS Contrast-Adaptive Sharpening on reconstructed HDR/linear buffer
vec3 applyFidelityRcas(highp vec2 uv, highp vec2 invSize, vec3 centerCol, float sharpness) {
    vec3 top   = texture(sceneTex, uv + vec2( 0.0, -invSize.y)).rgb;
    vec3 bot   = texture(sceneTex, uv + vec2( 0.0,  invSize.y)).rgb;
    vec3 left  = texture(sceneTex, uv + vec2(-invSize.x,  0.0)).rgb;
    vec3 right = texture(sceneTex, uv + vec2( invSize.x,  0.0)).rgb;

    float minG = min(centerCol.g, min(min(top.g, bot.g), min(left.g, right.g)));
    float maxG = max(centerCol.g, max(max(top.g, bot.g), max(left.g, right.g)));
    float dMin = max(minG, 0.001);
    float dMax = max(1.0 - maxG, 0.001);
    float amp  = clamp(min(dMin, dMax) / max(maxG, 0.001), 0.0, 1.0);
    float w    = -sqrt(amp) * mix(0.0, 0.145, clamp(sharpness, 0.0, 1.0));
    return max((centerCol + (top + bot + left + right) * w) / max(1.0 + 4.0 * w, 0.01), vec3(0.0));
}

// Lightweight Mobile FXAA 3.11 edge antialiasing
vec3 sampleFxaa(highp vec2 uv, highp vec2 invSize) {
    vec3 rgbM  = texture(sceneTex, uv).rgb;
    vec3 rgbNW = texture(sceneTex, uv + vec2(-invSize.x, -invSize.y)).rgb;
    vec3 rgbNE = texture(sceneTex, uv + vec2( invSize.x, -invSize.y)).rgb;
    vec3 rgbSW = texture(sceneTex, uv + vec2(-invSize.x,  invSize.y)).rgb;
    vec3 rgbSE = texture(sceneTex, uv + vec2( invSize.x,  invSize.y)).rgb;

    float lumaNW = luma(rgbNW);
    float lumaNE = luma(rgbNE);
    float lumaSW = luma(rgbSW);
    float lumaSE = luma(rgbSE);
    float lumaM  = luma(rgbM);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    float lumaRange = lumaMax - lumaMin;

    if (lumaRange < max(0.055, lumaMax * 0.125)) {
        return rgbM;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 0.0078125);
    highp float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    highp vec2 stepDir = clamp(dir * rcpDirMin, vec2(-5.0), vec2(5.0)) * invSize;

    vec3 rgbA = 0.5 * (
        texture(sceneTex, uv + stepDir * (1.0 / 3.0 - 0.5)).rgb +
        texture(sceneTex, uv + stepDir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(sceneTex, uv + stepDir * -0.5).rgb +
        texture(sceneTex, uv + stepDir *  0.5).rgb);

    float lumaB = luma(rgbB);
    return (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
}

// Perceptual-domain IW9 Split-Tone & Micro-Contrast (smooth S-curve around perceptual gamma, ZERO shadow black crush!)
vec3 warzonePerceptualGrade(vec3 cLin) {
    vec3 p = pow(max(cLin, vec3(0.0)), vec3(1.0 / 2.2));
    float lum = luma(p);
    vec3 shadowTint = vec3(0.93, 0.975, 1.045);
    vec3 midTint    = vec3(1.005, 1.00, 0.99);
    vec3 hiTint     = vec3(1.035, 1.01, 0.96);
    vec3 grade = mix(shadowTint, midTint, smoothstep(0.08, 0.48, lum));
    grade = mix(grade, hiTint, smoothstep(0.48, 0.92, lum));
    p *= grade;
    // Warzone punchy filmic S-curve + rich surface saturation without highlight clipping
    vec3 scurve = p * p * (3.0 - 2.0 * p);
    p = mix(p, scurve, 0.24);
    float gLum = luma(p);
    p = clamp(mix(vec3(gLum), p, 1.16), 0.0, 1.0);
    return pow(p, vec3(2.2));
}

void main() {
    float flagBits = pc.postParams.x;
    bool gradeOn  = (flagBits >= 1.5);
    bool fxaaOn   = ((flagBits - (gradeOn ? 2.0 : 0.0)) >= 0.5);
    float bloomSt = pc.postParams.y;
    float ssaoSt  = pc.postParams.z;

    highp vec2 center = vec2(0.5, 0.5);
    highp vec2 delta = inUv - center;
    float dist = length(delta);
    float blurAmt = pc.params.y;

    float inspectDof = clamp(pc.extraParams.x, 0.0, 1.0);
    float scopeBlend = clamp(pc.extraParams.y, 0.0, 1.0);
    float chromaAmt  = clamp(pc.extraParams.z, 0.0, 1.0);
    float flashBlind = clamp(pc.extraParams.w, 0.0, 1.0);

    // IW9 Fake-PiP Parallax Scope distortion inside optic glass radius (0.39)
    highp vec2 sampleUv = inUv;
    highp float aspect = pc.invSceneSize.y / max(pc.invSceneSize.x, 1e-6);
    highp vec2 aspectDelta = vec2(delta.x * aspect, delta.y);
    float scopeR = length(aspectDelta);
    if (scopeBlend > 0.01 && scopeR < 0.395) {
        float fish = 1.0 - smoothstep(0.0, 0.395, scopeR);
        sampleUv = clamp(inUv - delta * (0.085 * scopeBlend * fish), vec2(0.002), vec2(0.998));
    }

    vec4 centerTap = texture(sceneTex, sampleUv);
    bool isViewmodelPx = (centerTap.a > 0.5);

    vec3 baseHdr = fxaaOn ? sampleFxaa(sampleUv, pc.invSceneSize.xy) : centerTap.rgb;
    if (blurAmt < 0.05 && inspectDof < 0.05) {
        baseHdr = applyFidelityRcas(sampleUv, pc.invSceneSize.xy, baseHdr, 0.52);
    }
    vec3 hdr = baseHdr;

    // Unpack rotational motion blur & ADS vignette cleanly when not inside PiP sniper scope (keeps push constants <= 128B)
    float rotBlurX = (scopeBlend <= 0.01) ? clamp(float(pc.postParams.w), -1.0, 1.0) : 0.0;
    float adsBlend = (scopeBlend <= 0.01) ? clamp(float(pc.invSceneSize.w), 0.0, 1.0) : 0.0;

    if (inspectDof > 0.01 && !isViewmodelPx) {
        highp vec2 radius = pc.invSceneSize.xy * (3.6 * inspectDof);
        const vec2 kPoisson[8] = vec2[8](
            vec2( 1.000,  0.000), vec2(-1.000,  0.000),
            vec2( 0.000,  1.000), vec2( 0.000, -1.000),
            vec2( 0.707,  0.707), vec2(-0.707,  0.707),
            vec2( 0.707, -0.707), vec2(-0.707, -0.707)
        );
        vec3 acc = baseHdr * 1.4;
        float wSum = 1.4;
        for (int i = 0; i < 8; ++i) {
            vec4 s = texture(sceneTex, sampleUv + kPoisson[i] * radius);
            float bgWeight = (s.a < 0.5) ? 1.0 : 0.0;
            acc += s.rgb * bgWeight;
            wSum += bgWeight;
        }
        vec3 blurredBg = acc / max(wSum, 0.001);
        hdr = mix(baseHdr, blurredBg, inspectDof);
    } else if (blurAmt > 0.005) {
        highp vec2 stepUv = delta * (blurAmt * 0.009);
        hdr  = baseHdr * 0.58;
        hdr += texture(sceneTex, sampleUv - stepUv).rgb * 0.26;
        hdr += texture(sceneTex, sampleUv - stepUv * 2.0).rgb * 0.16;
    } else if (abs(rotBlurX) > 0.006 && !isViewmodelPx) {
        // Light rotational motion blur on fast camera turns (viewmodel pixels remain 100% crisp)
        highp vec2 rotStep = vec2(rotBlurX * 0.0085, 0.0);
        vec3 acc = baseHdr * 0.44;
        float wSum = 0.44;
        vec4 s1 = texture(sceneTex, clamp(sampleUv + rotStep, vec2(0.002), vec2(0.998)));
        vec4 s2 = texture(sceneTex, clamp(sampleUv - rotStep, vec2(0.002), vec2(0.998)));
        vec4 s3 = texture(sceneTex, clamp(sampleUv + rotStep * 2.0, vec2(0.002), vec2(0.998)));
        vec4 s4 = texture(sceneTex, clamp(sampleUv - rotStep * 2.0, vec2(0.002), vec2(0.998)));
        if (s1.a < 0.5) { acc += s1.rgb * 0.18; wSum += 0.18; }
        if (s2.a < 0.5) { acc += s2.rgb * 0.18; wSum += 0.18; }
        if (s3.a < 0.5) { acc += s3.rgb * 0.10; wSum += 0.10; }
        if (s4.a < 0.5) { acc += s4.rgb * 0.10; wSum += 0.10; }
        hdr = acc / max(wSum, 0.001);
    }

    // Concussion / flashbang / optic edge chromatic dispersion
    float activeChroma = max(max(chromaAmt * 0.0040, scopeBlend * 0.0032), flashBlind * 0.0095);
    if (activeChroma > 0.0002 && dist > 0.14) {
        highp vec2 caOff = delta * (activeChroma * smoothstep(0.14, 0.65, dist));
        hdr.r = mix(hdr.r, texture(sceneTex, sampleUv + caOff).r, 0.68);
        hdr.b = mix(hdr.b, texture(sceneTex, sampleUv - caOff).b, 0.68);
    }

    // Ambient-Weighted GTAO + Screen-Space Contact Shadows (grounds walls, barriers & props cleanly)
    if (ssaoSt > 0.005) {
        vec2 aoSss = texture(ssaoTex, inUv).rg;
        float hdrLum = luma(hdr);
        float ambientMask = 1.0 - smoothstep(0.55, 2.05, hdrLum);
        hdr *= mix(1.0, aoSss.r, ssaoSt * (0.40 + 0.60 * ambientMask));
        hdr *= mix(1.0, aoSss.g, 0.56);
    }

    // Add 13-Tap Karis-Weighted Kawase HDR Bloom
    if (bloomSt > 0.005) {
        vec3 bloom = texture(bloomTex, inUv).rgb;
        hdr += bloom * bloomSt;
    }

    // Calibrated Daylight Exposure + Lifted IW9 Filmic ACES Tone Mapping
    float exposure = (pc.invSceneSize.z > 0.05) ? float(pc.invSceneSize.z) : 0.96;
    vec3 col = warzoneFilmicLifted(hdr * exposure);

    if (gradeOn) {
        col = warzonePerceptualGrade(col);
    }

    // Subtle edge vignette that deepens smoothly during snappy ADS zoom
    float vigStart = mix(0.55, 0.36, adsBlend);
    float vigStrength = mix(0.13, 0.34, adsBlend);
    float vig = 1.0 - smoothstep(vigStart, 1.04, dist) * vigStrength;
    col *= vig;

    // IW9 Simulated Parallax Scope Shader (dynamic eye-relief shadow ring + emerald lens AR reflection)
    if (scopeBlend > 0.01) {
        highp vec2 eyeOffset = vec2(pc.postParams.w, pc.invSceneSize.w);
        float parallaxR = length(aspectDelta - eyeOffset);
        float eyeReliefShadow = 1.0 - smoothstep(0.24, 0.375, parallaxR) * 0.78;
        float lensEdgeGlint = smoothstep(0.33, 0.382, scopeR) * (1.0 - smoothstep(0.382, 0.398, scopeR));
        float tubeMask = 1.0 - smoothstep(0.382, 0.402, scopeR);
        vec3 scopedCol = col * eyeReliefShadow * vec3(0.97, 1.02, 1.00);
        scopedCol += vec3(0.05, 0.18, 0.14) * lensEdgeGlint;
        scopedCol *= mix(0.02, 1.0, tubeMask);
        col = mix(col, scopedCol, scopeBlend);
    }

    // Directional combat hit vignette (crimson pulse on flesh hit)
    float dmg = clamp(float(pc.params.z), 0.0, 1.0);
    if (dmg > 0.005) {
        float edgeMask = smoothstep(0.28, 0.78, dist);
        float pxAngle = atan(float(-delta.y), float(delta.x));
        float dirAlign = 0.5 + 0.5 * cos(pxAngle - float(pc.params.w));
        float redAmt = dmg * edgeMask * (0.38 + 0.62 * pow(dirAlign, 2.0));
        col = mix(col, vec3(0.76, 0.04, 0.03), clamp(redAmt * 0.68, 0.0, 0.72));
    }

    // Flashbang / stun grenade overexposure blind fade
    if (flashBlind > 0.005) {
        col = mix(col, vec3(0.96, 0.97, 1.0), clamp(flashBlind * 0.92, 0.0, 0.94));
    }

    // Gamma correction when swapchain surface is non-sRGB
    if (pc.params.x > 0.5) {
        col = pow(col, vec3(1.0 / 2.2));
    }

    // Interleaved triangular micro-dither (±0.5/255) kills 8-bit sky/fog gradient banding cleanly
    float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    col = clamp(col + vec3(dither / 255.0), 0.0, 1.0);

    outColor = vec4(col, 1.0);
}
