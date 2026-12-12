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
    // Sample base mip of prefiltered HDRI skybox cubemap
    vec3 sky = textureLod(envCubemap, dir, 0.0).rgb;

    // Physical Rayleigh zenith-to-horizon atmospheric depth
    float up = clamp(dir.y, 0.0, 1.0);
    vec3 rayleighGrad = mix(frame.shCoeffs[2].rgb * 1.15, frame.shCoeffs[0].rgb * 0.92, pow(up, 0.55));
    sky = mix(sky, rayleighGrad, 0.20);

    // Dual-lobe Mie solar disc + golden atmospheric corona aligned with directional sun
    vec3 sunDir = frame.sunDir.xyz;
    float sunDot = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.99935, 0.99985, sunDot);
    float sunCorona = pow(sunDot, 160.0) * 0.68 + pow(sunDot, 16.0) * 0.12 + pow(sunDot, 3.0) * 0.04;
    sky += frame.sunColor.rgb * (sunDisc * 14.0 + sunCorona * 1.55);

    // Drifting high-altitude Warzone PC cloud deck (2-octave FBM, zero extra texture fetches)
    if (dir.y > 0.03) {
        highp vec2 cloudUv = dir.xz / (dir.y + 0.18) * 1.35 + vec2(frame.cameraPos.w * 0.012, frame.cameraPos.w * 0.005);
        float c1 = cloudNoise(cloudUv);
        float c2 = cloudNoise(cloudUv * 2.35 + vec2(3.7, 1.9));
        float fbm = c1 * 0.65 + c2 * 0.35;
        float cloudMask = smoothstep(0.52, 0.84, fbm) * smoothstep(0.03, 0.24, dir.y) * 0.52;
        vec3 cloudBase = mix(frame.shCoeffs[2].rgb * 0.85, vec3(0.95, 0.94, 0.92), 0.55);
        vec3 cloudRim = frame.sunColor.rgb * (1.25 + pow(sunDot, 8.0) * 1.65);
        vec3 cloudCol = mix(cloudBase, cloudRim, smoothstep(0.55, 0.90, fbm) * 0.45 + pow(sunDot, 6.0) * 0.45);
        sky = mix(sky, cloudCol, cloudMask);
    }

    // Horizon aerial haze band seamlessly matching pbr_forward.frag distance fog
    float horizon = pow(1.0 - abs(dir.y), 5.5);
    sky = mix(sky, frame.shCoeffs[3].rgb, horizon * 0.34);

    outColor = vec4(sky, 0.0);
}
