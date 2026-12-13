#version 450

precision mediump float;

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

float hash21(highp vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float cloudNoise(highp vec2 p) {
    highp vec2 i = floor(p);
    highp vec2 f = fract(p);
    highp vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
        mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x),
        u.y);
}

void main() {
    vec3 dir = normalize(vec3(inWorldDir));
    // Sample base mip of prefiltered coastal HDRI skybox cubemap
    vec3 sky = textureLod(envCubemap, dir, 0.0).rgb;

    // Vibrant coastal midday Rayleigh zenith-to-horizon gradient (Rebirth Island azure clarity)
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 coastalZenith = mix(frame.shCoeffs[0].rgb, vec3(0.06, 0.32, 0.82), 0.38);
    vec3 coastalMidSky = mix(frame.shCoeffs[2].rgb, vec3(0.32, 0.64, 0.94), 0.42);
    vec3 rayleighGrad = mix(coastalMidSky * 1.12, coastalZenith * 1.04, pow(up, 0.52));
    sky = mix(sky, rayleighGrad, 0.36);

    // Bright midday solar disc + warm coastal atmospheric corona
    vec3 sunDir = frame.sunDir.xyz;
    float sunDot = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.99930, 0.99985, sunDot);
    float sunCorona = pow(sunDot, 140.0) * 0.78 + pow(sunDot, 18.0) * 0.16 + pow(sunDot, 3.5) * 0.05;
    sky += frame.sunColor.rgb * (sunDisc * 15.0 + sunCorona * 1.45);

    // Soft coastal cumulus clouds (3-octave FBM with sunlit tops & cool azure undersides, zero extra texture fetches)
    if (dir.y > 0.025) {
        highp vec2 drift = vec2(frame.cameraPos.w * 0.011, frame.cameraPos.w * 0.004);
        highp vec2 cloudUv = dir.xz / (dir.y + 0.22) * 1.28 + drift;
        float c1 = cloudNoise(cloudUv);
        float c2 = cloudNoise(cloudUv * 2.15 + vec2(3.7, 1.9));
        float c3 = cloudNoise(cloudUv * 4.40 + vec2(7.1, 4.3));
        float fbm = c1 * 0.56 + c2 * 0.30 + c3 * 0.14;

        // Cheap sunward density step for crisp cumulus self-shadowing (warm top, cool blue base)
        highp vec2 sunOff = normalize(sunDir.xz + vec2(0.0001)) * 0.22;
        float cSun = cloudNoise(cloudUv + sunOff) * 0.65 + cloudNoise((cloudUv + sunOff) * 2.15 + vec2(3.7, 1.9)) * 0.35;
        float litFactor = clamp((fbm - cSun) * 2.8 + 0.62, 0.0, 1.0);

        float cloudMask = smoothstep(0.49, 0.80, fbm) * smoothstep(0.025, 0.22, dir.y) * 0.76;
        vec3 cloudUnder = mix(vec3(0.46, 0.59, 0.76), frame.shCoeffs[2].rgb * 0.95, 0.45);
        vec3 cloudLit = mix(vec3(0.98, 0.98, 0.97), frame.sunColor.rgb * 1.28, 0.42) +
                        frame.sunColor.rgb * pow(sunDot, 10.0) * 0.95;
        vec3 cloudCol = mix(cloudUnder, cloudLit, litFactor);
        sky = mix(sky, cloudCol, cloudMask);
    }

    // Subtle coastal sea-mist horizon band seamlessly matching pbr_forward.frag distance haze
    float horizon = pow(1.0 - abs(dir.y), 5.0);
    vec3 coastalHaze = mix(frame.shCoeffs[3].rgb, vec3(0.60, 0.78, 0.92), 0.35);
    sky = mix(sky, coastalHaze, horizon * 0.46);

    outColor = vec4(sky, 0.0);
}
