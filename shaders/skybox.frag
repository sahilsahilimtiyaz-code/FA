#version 450

precision highp float;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    highp mat4 viewProj;
    highp mat4 preTransform;
    highp mat4 lightViewProj;
    highp mat4 lightViewProjFar;
    highp vec4 cameraPos;             // xyz = pos, w = time
    mediump vec4 sunDir;              // xyz = normalized dir toward sun, w = intensity
    mediump vec4 sunColor;            // rgb = sun color, a = ambient strength
    mediump vec4 shCoeffs[4];         // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    highp vec4 shadowParams;
    highp vec4 muzzleLightPosRadius;
    mediump vec4 muzzleLightColorInt;
    highp mat4 viewmodelViewProj;
    highp mat4 invViewProj;
    mediump vec4 inspectParams;
    uvec4 lightingFlags;
    highp mat4 prevViewProj;
    highp mat4 unjitteredInvViewProj;
    mediump vec4 shZH3;
    highp vec4 temporalParams;
} frame;

layout(set = 0, binding = 3) uniform mediump samplerCube envCubemap;

layout(location = 0) in highp vec3 inWorldDir;
layout(location = 0) out mediump vec4 outColor;

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// 5-octave billowy FBM with subtle domain rotation between octaves for crisp cumulus detail
float fbmCumulus(vec2 p) {
    float val = 0.0;
    float amp = 0.52;
    const mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 5; ++i) {
        val += amp * valueNoise(p);
        p = rot * (p * 2.07) + vec2(13.7, 7.3);
        amp *= 0.50;
    }
    return val;
}

// Ridged puff density helper for sculpted cauliflower cumulus shapes
float evalCloudDensity(vec2 uv, float coverage) {
    vec2 warp = vec2(fbmCumulus(uv * 0.45 + vec2(1.9, 4.1)),
                     fbmCumulus(uv * 0.45 + vec2(8.3, 2.7))) * 0.65;
    float base = fbmCumulus(uv + warp * 0.38);
    float billow = 1.0 - abs(valueNoise(uv * 2.1 + warp) * 2.0 - 1.0);
    float d = mix(base, base * 0.65 + billow * 0.35, 0.42);
    return smoothstep(coverage, coverage + 0.28, d);
}

void main() {
    vec3 dir = normalize(inWorldDir);
    vec3 envSky = textureLod(envCubemap, dir, 0.0).rgb;

    // Rich deep azure-sapphire zenith -> crisp cerulean mid-sky -> bright Rayleigh horizon
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 deepZenith   = vec3(0.014, 0.115, 0.565);
    vec3 azureMidSky  = vec3(0.092, 0.395, 0.875);
    vec3 horizonBlue  = vec3(0.410, 0.695, 0.955);

    vec3 richSky = mix(horizonBlue, azureMidSky, smoothstep(0.00, 0.24, up));
    richSky = mix(richSky, deepZenith, pow(up, 0.52));

    // Preserve upper HDRI specular/sun highlights while anchoring sky chromaticity in rich deep blue
    vec3 sunDir = normalize(frame.sunDir.xyz);
    float sunDot = max(dot(dir, sunDir), 0.0);
    vec3 sky = mix(envSky, richSky, 0.80);
    // Warm forward Mie atmospheric glow near solar azimuth
    sky += vec3(0.32, 0.42, 0.60) * pow(sunDot, 4.0) * (1.0 - smoothstep(0.15, 0.85, up)) * 0.28;

    // Bright midday solar disc + crisp atmospheric corona
    float sunDisc = smoothstep(0.99935, 0.99988, sunDot);
    float sunCorona = pow(sunDot, 150.0) * 0.85 + pow(sunDot, 22.0) * 0.18 + pow(sunDot, 4.0) * 0.05;
    sky += frame.sunColor.rgb * (sunDisc * 16.0 + sunCorona * 1.40);

    // High-resolution procedural dual-layer clouds (cumulus deck + wispy upper cirrus streaks)
    if (dir.y > 0.015) {
        // Curved atmospheric projection prevents flat UV stretching near horizon
        float domeT = 1.0 / (dir.y + 0.14);
        vec2 drift = vec2(frame.cameraPos.w * 0.0085, frame.cameraPos.w * 0.0032);
        vec2 cloudUv = dir.xz * domeT * 0.78 + drift;

        // 1. High-altitude wispy cirrus veil
        vec2 cirrusUv = dir.xz * domeT * 1.45 + drift * 0.55;
        float cirrusFbm = fbmCumulus(vec2(cirrusUv.x * 0.55 + cirrusUv.y * 0.25, cirrusUv.y * 2.2));
        float cirrusMask = smoothstep(0.56, 0.82, cirrusFbm) * smoothstep(0.03, 0.24, dir.y) * 0.34;
        vec3 cirrusCol = mix(vec3(0.86, 0.92, 0.99), vec3(1.0, 0.97, 0.92), pow(sunDot, 5.0));
        sky = mix(sky, cirrusCol, cirrusMask);

        // 2. Main sculpted cumulus deck with 3-tap sunward ray shadow & Beer-Powder silver lining
        float dens = evalCloudDensity(cloudUv, 0.49);
        if (dens > 0.002) {
            vec2 sunStep = normalize(sunDir.xz + vec2(1e-4)) * 0.14;
            float s1 = evalCloudDensity(cloudUv + sunStep, 0.49);
            float s2 = evalCloudDensity(cloudUv + sunStep * 2.4, 0.49);
            float opticalDepth = s1 * 0.60 + s2 * 0.40;

            float transmittance = exp(-opticalDepth * 2.15);
            float powder = 1.0 - exp(-dens * 3.8);
            float lightEnergy = mix(0.28, 1.0, transmittance * mix(0.65, 1.35, powder));

            // Henyey-Greenstein solar forward scattering (crisp bright silver rim near sun)
            float hg = 0.09 / pow(max(0.06, 1.49 - 1.40 * sunDot), 1.5);
            float rimScatter = clamp(hg * (1.0 - dens * 0.55), 0.0, 2.2);

            vec3 cloudShadowCol = mix(vec3(0.32, 0.46, 0.68), richSky * 1.15, 0.32);
            vec3 cloudSunCol = mix(vec3(0.99, 0.99, 1.00), frame.sunColor.rgb * 1.18, 0.28);
            vec3 cloudFinal = mix(cloudShadowCol, cloudSunCol, clamp(lightEnergy, 0.0, 1.0));
            cloudFinal += frame.sunColor.rgb * rimScatter * 0.52;

            float edgeSoft = smoothstep(0.0, 0.18, dens);
            float horizonFade = smoothstep(0.015, 0.18, dir.y);
            float alpha = clamp(edgeSoft * horizonFade * 0.92, 0.0, 0.92);
            sky = mix(sky, cloudFinal, alpha);
        }
    }

    // Crisp coastal horizon blend matching atmospheric distance haze
    float horizon = pow(1.0 - abs(dir.y), 6.0);
    vec3 coastalHaze = mix(frame.shCoeffs[3].rgb, vec3(0.46, 0.72, 0.94), 0.58);
    sky = mix(sky, coastalHaze, horizon * 0.48);

    outColor = vec4(sky, 0.0);
}
