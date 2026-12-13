#version 300 es
precision highp float;

// Per-vertex static mesh attributes
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoord;
layout(location = 3) in vec4 aTangent; // xyz = tangent, w = bitangent sign

// Per-instance model matrix (glVertexAttribDivisor = 1 for instanced props, or identity/static batch)
layout(location = 4) in vec4 aInstanceCol0;
layout(location = 5) in vec4 aInstanceCol1;
layout(location = 6) in vec4 aInstanceCol2;
layout(location = 7) in vec4 aInstanceCol3;

uniform mat4 uViewProj;
uniform mat4 uLightSpaceMatrix;
uniform vec2 uUvScale;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec3 vWorldTangent;
out float vBitangentSign;
out vec2 vUv;
out vec4 vLightSpacePos;

void main() {
    mat4 model = mat4(aInstanceCol0, aInstanceCol1, aInstanceCol2, aInstanceCol3);
    vec4 worldPos = model * vec4(aPosition, 1.0);
    mat3 normalMat = mat3(model);

    vWorldPos = worldPos.xyz;
    vWorldNormal = normalize(normalMat * aNormal);
    vWorldTangent = normalize(normalMat * aTangent.xyz);
    vBitangentSign = aTangent.w;
    vUv = aTexCoord * uUvScale;
    vLightSpacePos = uLightSpaceMatrix * worldPos;

    gl_Position = uViewProj * worldPos;
}
