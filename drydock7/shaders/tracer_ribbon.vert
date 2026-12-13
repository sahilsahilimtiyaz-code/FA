#version 300 es
precision highp float;

// Unit ribbon strip quad: aCorner.x in [0,1] (tail->head), aCorner.y in [-1,1] (ribbon width)
layout(location = 0) in vec2 aCorner;

// Per-instance tracer data (glVertexAttribDivisor = 1)
layout(location = 1) in vec4 aTailPosWidth; // xyz = tail world pos, w = ribbon half-width
layout(location = 2) in vec4 aHeadPosAlpha; // xyz = head world pos, w = normalized life alpha

uniform mat4 uViewProj;
uniform vec3 uCameraPos;

out vec2 vUv;
out float vAlpha;

void main() {
    vec3 tailPos = aTailPosWidth.xyz;
    vec3 headPos = aHeadPosAlpha.xyz;
    float halfWidth = aTailPosWidth.w;

    vec3 worldPos = mix(tailPos, headPos, aCorner.x);
    vec3 dir = normalize(headPos - tailPos + vec3(0.0, 0.0, 1e-5));
    vec3 toCam = normalize(uCameraPos - worldPos + vec3(0.0, 1e-5, 0.0));
    vec3 side = normalize(cross(dir, toCam) + vec3(1e-5, 0.0, 0.0));

    // Slight taper toward tail for aerodynamic high-velocity bullet streak
    float taper = mix(0.45, 1.0, aCorner.x);
    worldPos += side * (aCorner.y * halfWidth * taper);

    vUv = vec2(aCorner.x, aCorner.y * 0.5 + 0.5);
    vAlpha = aHeadPosAlpha.w;
    gl_Position = uViewProj * vec4(worldPos, 1.0);
}
