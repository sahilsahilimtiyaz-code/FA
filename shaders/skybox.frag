#version 450

layout(location = 0) in vec3 inWorldDir;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;
    mat4 preTransform;
    mat4 lightViewProj;
    vec4 cameraPos;             // xyz = pos, w = time
    vec4 sunDir;                // xyz = normalized dir toward sun, w = intensity
    vec4 sunColor;              // rgb = sun color, a = ambient strength
    vec4 shCoeffs[4];           // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    vec4 shadowParams;          // x = invShadowRes, y = bias, z = normalBias, w = outputSrgbEncode
    vec4 muzzleLightPosRadius;  // xyz = world pos, w = radius
    vec4 muzzleLightColorInt;   // rgb = color, w = intensity
    mat4 viewmodelViewProj;
    mat4 invViewProj;
} frame;

layout(set = 0, binding = 3) uniform samplerCube envCubemap;

layout(location = 0) out vec4 outColor;

void main() {
    vec3 V = normalize(inWorldDir);
    vec3 sunDir = normalize(frame.sunDir.xyz);

    // Sample real preloaded Poly Haven HDRI skybox (mip 0 = full-res linear HDR)
    vec3 sky = textureLod(envCubemap, V, 0.0).rgb;

    // Reinforce crisp late-afternoon solar disc & golden corona aligned with directional shadows
    float mu = max(dot(V, sunDir), 0.0);
    float corona = pow(mu, 42.0) * 0.65 + pow(mu, 220.0) * 1.45;
    float sunDisc = smoothstep(0.99945, 0.99982, dot(V, sunDir)) * 9.0;
    sky += frame.sunColor.rgb * (corona + sunDisc);

    // Soft atmospheric horizon haze so distant perimeter rooftops sit naturally in the HDR sky
    float horizonBand = exp(-abs(V.y) * 11.0);
    sky = mix(sky, mix(frame.shCoeffs[3].rgb, frame.sunColor.rgb * 0.95, pow(mu, 4.0) * 0.45), horizonBand * 0.22);

    // Output linear HDR directly to R16G16B16A16_SFLOAT offscreen buffer (Bloom + ACES happen in resolve pass)
    outColor = vec4(max(sky, vec3(0.0)), 1.0);
}
