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
    highp vec4 invSceneSize; // x = 1/sceneW, y = 1/sceneH, z = exposure, w = vignetteStrength
    mediump vec4 extraParams; // x = inspectDofStrength (0..1), y = reserved, z = reserved, w = reserved
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

// ACES Narkowicz Filmic Tone Mapping (prevents blown-out sunlit walls & muzzle flashes)
vec3 acesFilmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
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

// Gritty Warzone Tactical Color Grade (tight shadow contrast, desaturated dust mids, warm sunlight)
vec3 warzoneColorGrade(vec3 c) {
    float lum = luma(c);
    vec3 shadowTint = vec3(0.95, 0.98, 1.04);
    vec3 midTint = vec3(1.01, 1.00, 0.98);
    vec3 hiTint = vec3(1.03, 1.01, 0.96);
    vec3 grade = mix(shadowTint, midTint, smoothstep(0.04, 0.45, lum));
    grade = mix(grade, hiTint, smoothstep(0.45, 0.92, lum));
    c *= grade;
    c = clamp((c - 0.5) * 1.08 + 0.5, 0.0, 1.0);
    float gLum = luma(c);
    return clamp(mix(vec3(gLum), c, 1.03), 0.0, 1.0);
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
    bool isViewmodelPx = (centerTap.a > 0.5);

    vec3 hdr;
    if (inspectDof > 0.01 && !isViewmodelPx) {
        // Lightweight TBDR cinematic Inspect Depth-of-Field: blur background world pixels while
        // keeping the foreground weapon & operator hands 100% razor-sharp (rejecting viewmodel taps).
        highp vec2 radius = pc.invSceneSize.xy * (3.6 * inspectDof);
        const vec2 kPoisson[8] = vec2[8](
            vec2( 1.000,  0.000), vec2(-1.000,  0.000),
            vec2( 0.000,  1.000), vec2( 0.000, -1.000),
            vec2( 0.707,  0.707), vec2(-0.707,  0.707),
            vec2( 0.707, -0.707), vec2(-0.707, -0.707)
        );
        vec3 acc = centerTap.rgb * 1.4;
        float wSum = 1.4;
        for (int i = 0; i < 8; ++i) {
            vec4 s = texture(sceneTex, inUv + kPoisson[i] * radius);
            float bgWeight = (s.a < 0.5) ? 1.0 : 0.0;
            acc += s.rgb * bgWeight;
            wSum += bgWeight;
        }
        vec3 blurredBg = acc / max(wSum, 0.001);
        hdr = mix(centerTap.rgb, blurredBg, inspectDof);
    } else if (blurAmt > 0.005) {
        // Subtle 3-tap radial recoil blur when firing
        highp vec2 stepUv = delta * (blurAmt * 0.011);
        hdr  = centerTap.rgb * 0.54;
        hdr += texture(sceneTex, inUv - stepUv).rgb * 0.28;
        hdr += texture(sceneTex, inUv - stepUv * 2.0).rgb * 0.18;
    } else if (fxaaOn) {
        hdr = sampleFxaa(inUv, pc.invSceneSize.xy);
    } else {
        hdr = centerTap.rgb;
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

    // Gritty Warzone Exposure (0.90 default) + ACES Filmic Tone Mapping
    float exposure = (pc.invSceneSize.z > 0.05) ? float(pc.invSceneSize.z) : 0.90;
    vec3 col = acesFilmic(hdr * exposure);

    if (gradeOn) {
        col = warzoneColorGrade(col);
    }

    // Tactical subtle edge vignette
    float vig = 1.0 - smoothstep(0.50, 0.98, dist) * float(pc.invSceneSize.w);
    col *= vig;

    // Directional combat hit vignette (crimson pulse on flesh hit)
    float dmg = clamp(float(pc.params.z), 0.0, 1.0);
    if (dmg > 0.005) {
        float edgeMask = smoothstep(0.28, 0.78, dist);
        float pxAngle = atan(float(-delta.y), float(delta.x));
        float dirAlign = 0.5 + 0.5 * cos(pxAngle - float(pc.params.w));
        float redAmt = dmg * edgeMask * (0.38 + 0.62 * pow(dirAlign, 2.0));
        col = mix(col, vec3(0.76, 0.04, 0.03), clamp(redAmt * 0.68, 0.0, 0.72));
    }

    // Gamma correction when swapchain surface is non-sRGB
    if (pc.params.x > 0.5) {
        col = pow(col, vec3(1.0 / 2.2));
    }

    outColor = vec4(col, 1.0);
}
