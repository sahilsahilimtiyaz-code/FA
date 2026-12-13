#version 300 es
precision highp float;

// Unit billboard quad vertices: [-0.5, +0.5]
layout(location = 0) in vec2 aQuadPos;

// Per-instance particle attributes (glVertexAttribDivisor = 1)
layout(location = 1) in vec4 aWorldPosSize;  // xyz = center, w = billboard radius
layout(location = 2) in vec4 aColorAlpha;    // rgb = linear tint, a = alpha
layout(location = 3) in vec4 aAnimParams;    // x = rotationRad, y = kind (0=dust/smoke, 1=spark), z = softFadeMeters, w = stretch

uniform mat4 uViewProj;
uniform vec3 uCamRight;
uniform vec3 uCamUp;

out vec2 vUv;
out vec4 vColor;
out float vKind;
out float vSoftFade;
out float vLinearDepth;

void main() {
    float c = cos(aAnimParams.x);
    float s = sin(aAnimParams.x);
    vec2 scaled = vec2(aQuadPos.x * (1.0 + aAnimParams.w), aQuadPos.y);
    vec2 rot = vec2(scaled.x * c - scaled.y * s, scaled.x * s + scaled.y * c);

    vec3 worldPos = aWorldPosSize.xyz + (uCamRight * rot.x + uCamUp * rot.y) * aWorldPosSize.w;
    vec4 clipPos = uViewProj * vec4(worldPos, 1.0);

    vUv = aQuadPos + 0.5;
    vColor = aColorAlpha;
    vKind = aAnimParams.y;
    vSoftFade = max(aAnimParams.z, 0.05);
    vLinearDepth = clipPos.w;

    gl_Position = clipPos;
}
