#version 450

// FP16 default for mobile resolve pass; UV & texel step coordinates stay explicit highp
precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D sceneTex;
layout(set = 0, binding = 1) uniform mediump sampler2D bloomTex;
layout(set = 0, binding = 2) uniform mediump sampler2D ssaoTex;

layout(push_constant) uniform ResolvePush {
    highp mat4 preTransform;
    highp vec4 params;       // x = encodeSrgb, y = shootBlur, z = damageVignette, w = damageAngleRad
    mediump vec4 postParams; // x = fxaaEnabled, y = bloomStrength, z = ssaoStrength, w = colorGradeEnabled
    highp vec4 invSceneSize;  // x = 1/sceneW, y = 1/sceneH, z = exposure, w = vignetteStrength
    mediump vec4 extraParams; // x = inspectDofStrength, y = sniperScopeBlend, z = chromaticAbStrength, w = flashbangBlind
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

// Warzone PC AgX-inspired Filmic Tone Mapping (rich shadow contrast + creamy highlight desaturation)
vec3 warzoneFilmicAgx(vec3 x) {
    // Soft inset matrix prevents oversaturated neon clip on bright muzzle flashes & sunlit sky
    const mat3 inset = mat3(
        0.856, 0.095, 0.049,
        0.048, 0.876, 0.076,
        0.032, 0.078, 0.890);
    const mat3 outset = mat3(
        1.178, -0.123, -0.055,
       -0.061,  1.153, -0.092,
       -0.037, -0.097,  1.134);
    vec3 v = max(inset * x, vec3(0.0));
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    v = clamp((v * (a * v + b)) / (v * (c * v + d) + e), 0.0, 1.0);
    return clamp(outset * v, 0.0, 1.0);
}

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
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
    highp vec2 dirH = dir;
    highp vec2 stepDir = clamp(dirH * rcpDirMin, vec2(-5.0), vec2(5.0)) * invSize;

    vec3 rgbA = 0.5 * (
        texture(sceneTex, uv + stepDir * (1.0 / 3.0 - 0.5)).rgb +
        texture(sceneTex, uv + stepDir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(sceneTex, uv + stepDir * -0.5).rgb +
        texture(sceneTex, uv + stepDir *  0.5).rgb);

    float lumaB = luma(rgbB);
    return (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
}

// Gritty Warzone PC (IW9) Tactical Color Grade (cool steel shadows, crisp contrast, warm desert/urban highlights)
vec3 warzoneColorGrade(vec3 c) {
    float lum = luma(c);
    vec3 shadowTint = vec3(0.93, 0.97, 1.05);
    vec3 midTint    = vec3(1.01, 1.00, 0.98);
    vec3 hiTint     = vec3(1.05, 1.01, 0.95);
    vec3 grade = mix(shadowTint, midTint, smoothstep(0.04, 0.42, lum));
    grade = mix(grade, hiTint, smoothstep(0.42, 0.90, lum));
    c *= grade;
    // Crisp S-curve micro-contrast without crushing shadow readability
    c = clamp((c - 0.5) * 1.10 + 0.5, 0.0, 1.0);
    float gLum = luma(c);
    return clamp(mix(vec3(gLum), c, 1.05), 0.0, 1.0);
}

void main() {
    bool fxaaOn   = (pc.postParams.x > 0.5);
    float bloomSt = pc.postParams.y;
    float ssaoSt  = pc.postParams.z;
    bool gradeOn  = (pc.postParams.w > 0.5);

    highp vec2 center = vec2(0.5, 0.5);
    highp vec2 delta = inUv - center;
    float dist = length(delta);
    float blurAmt = pc.params.y;

    vec4 centerTap = texture(sceneTex, inUv);
    float inspectDof = clamp(pc.extraParams.x, 0.0, 1.0);
    float scopeBlend = clamp(pc.extraParams.y, 0.0, 1.0);
    float chromaAmt  = clamp(pc.extraParams.z, 0.0, 1.0);
    float flashBlind = clamp(pc.extraParams.w, 0.0, 1.0);
    bool isViewmodelPx = (centerTap.a > 0.5);

    // Run FXAA first so world geometry edges stay crisp even during recoil blur / inspect DoF
    vec3 baseHdr = fxaaOn ? sampleFxaa(inUv, pc.invSceneSize.xy) : centerTap.rgb;
    vec3 hdr = baseHdr;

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
            vec4 s = texture(sceneTex, inUv + kPoisson[i] * radius);
            float bgWeight = (s.a < 0.5) ? 1.0 : 0.0;
            acc += s.rgb * bgWeight;
            wSum += bgWeight;
        }
        vec3 blurredBg = acc / max(wSum, 0.001);
        hdr = mix(baseHdr, blurredBg, inspectDof);
    } else if (blurAmt > 0.005) {
        highp vec2 stepUv = delta * (blurAmt * 0.010);
        hdr  = baseHdr * 0.56;
        hdr += texture(sceneTex, inUv - stepUv).rgb * 0.27;
        hdr += texture(sceneTex, inUv - stepUv * 2.0).rgb * 0.17;
    }

    // Concussion / flashbang radial shockwave & chromatic dispersion
    float activeChroma = max(max(chromaAmt * 0.0042, scopeBlend * 0.0028), flashBlind * 0.0095);
    if (activeChroma > 0.0002 && dist > 0.14) {
        highp vec2 caOff = delta * (activeChroma * smoothstep(0.14, 0.65, dist));
        hdr.r = mix(hdr.r, texture(sceneTex, inUv + caOff).r, 0.68);
        hdr.b = mix(hdr.b, texture(sceneTex, inUv - caOff).b, 0.68);
    }

    // Apply Half-Res SSAO (Ultra tier only)
    if (ssaoSt > 0.005) {
        float ao = texture(ssaoTex, inUv).r;
        hdr *= mix(1.0, ao, ssaoSt);
    }

    // Add Quarter-Res Kawase HDR Bloom
    if (bloomSt > 0.005) {
        vec3 bloom = texture(bloomTex, inUv).rgb;
        hdr += bloom * bloomSt;
    }

    // Gritty Warzone PC Exposure + AgX-inspired Filmic Tone Mapping
    float exposure = (pc.invSceneSize.z > 0.05) ? float(pc.invSceneSize.z) : 0.92;
    vec3 col = warzoneFilmicAgx(hdr * exposure);

    if (gradeOn) {
        col = warzoneColorGrade(col);
    }

    // Tactical subtle edge vignette
    float vig = 1.0 - smoothstep(0.48, 0.98, dist) * float(pc.invSceneSize.w);
    col *= vig;

    // Authentic Warzone Sniper Optical Lens Vignette & Eyepiece Mask (KATT-AMR 6x / Kar98k 4x)
    if (scopeBlend > 0.01) {
        highp float aspect = pc.invSceneSize.y / max(pc.invSceneSize.x, 1e-6);
        highp vec2 aspectDelta = vec2(delta.x * aspect, delta.y);
        float scopeR = length(aspectDelta);
        // Subtle green-cyan AR lens coating rim + razor-sharp black optical tube mask outside lens radius 0.39
        float lensEdgeShadow = 1.0 - smoothstep(0.31, 0.395, scopeR) * 0.42;
        float tubeMask = 1.0 - smoothstep(0.382, 0.402, scopeR);
        vec3 scopedCol = col * lensEdgeShadow * vec3(0.96, 1.01, 0.99);
        scopedCol *= mix(0.03, 1.0, tubeMask);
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
