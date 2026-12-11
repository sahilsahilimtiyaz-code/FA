#version 450

precision mediump float;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    highp mat4 viewProj;
    highp mat4 preTransform;
    highp mat4 lightViewProj;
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
} frame;

layout(set = 0, binding = 3) uniform mediump samplerCube envCubemap;

layout(location = 0) in highp vec3 inWorldDir;
layout(location = 0) out mediump vec4 outColor;

void main() {
    vec3 dir = normalize(vec3(inWorldDir));
    // Sample base mip of prefiltered HDRI skybox cubemap
    vec3 sky = textureLod(envCubemap, dir, 0.0).rgb;

    // Subtle crisp atmospheric sun disc + Mie forward halo aligned with directional light
    vec3 sunDir = frame.sunDir.xyz;
    float sunDot = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.99935, 0.99985, sunDot);
    float sunHalo = pow(sunDot, 128.0) * 0.55 + pow(sunDot, 14.0) * 0.08;
    sky += frame.sunColor.rgb * (sunDisc * 12.0 + sunHalo * 1.45);

    // Horizon haze band matching PBR exponential distance fog (frame.shCoeffs[3])
    float horizon = pow(1.0 - abs(dir.y), 6.0);
    sky = mix(sky, frame.shCoeffs[3].rgb, horizon * 0.24);

    outColor = vec4(sky, 0.0);
}
