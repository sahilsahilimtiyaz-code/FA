#version 450

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;
    mat4 preTransform;
    mat4 lightViewProj;
    vec4 cameraPos;             // xyz = pos, w = time
    vec4 sunDir;                // xyz = normalized dir toward sun, w = intensity
    vec4 sunColor;              // rgb = sun color, a = ambient strength
    vec4 shCoeffs[4];           // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    vec4 shadowParams;          // x = invShadowRes, y = bias, z = normalBias, w = outputSrgbEncode
    vec4 muzzleLightPosRadius;  // xyz = world pos, w = radiusMeters
    vec4 muzzleLightColorInt;   // rgb = color, w = intensity
    mat4 viewmodelViewProj;
    mat4 invViewProj;
} frame;

struct InstanceData {
    mat4 model;
    uvec4 materialAndFlags; // x = materialIndex, y = useLightmap, z = isViewmodel, w = 0
};

layout(std430, set = 0, binding = 1) readonly buffer InstanceBuffer {
    InstanceData instances[];
} instBuf;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv0;
layout(location = 3) in vec4 inTangent;
layout(location = 4) in vec2 inUv1;

layout(location = 0) out highp vec3 outWorldPos;
layout(location = 1) out mediump vec3 outNormal;
layout(location = 2) out highp vec2 outUv0;
layout(location = 3) out mediump vec4 outTangent;
layout(location = 4) out highp vec2 outUv1;
layout(location = 5) out highp vec4 outShadowCoord;
layout(location = 6) out mediump vec2 outFlags; // x = useLightmap, y = isViewmodel
layout(location = 7) out highp vec3 outObjPos;
layout(location = 8) out highp vec3 outViewVec;

void main() {
    InstanceData inst = instBuf.instances[gl_InstanceIndex];
    mat4 model = inst.model;
    bool isViewmodel = (inst.materialAndFlags.z != 0u);

    vec4 worldPos4 = model * vec4(inPos, 1.0);
    mat3 normalMat = transpose(inverse(mat3(model)));

    vec3 worldN = normalize(normalMat * inNormal);
    vec3 worldT = normalize(mat3(model) * inTangent.xyz);
    // Gram-Schmidt orthogonalization in vertex shader so fragment shader skips per-pixel re-orthogonalization
    worldT = normalize(worldT - worldN * dot(worldN, worldT));

    outWorldPos = worldPos4.xyz;
    outNormal = worldN;
    outUv0 = inUv0;
    outTangent = vec4(worldT, inTangent.w);
    outUv1 = inUv1;
    outFlags = vec2(inst.materialAndFlags.y != 0u ? 1.0 : 0.0, isViewmodel ? 1.0 : 0.0);
    outObjPos = inPos;
    outViewVec = frame.cameraPos.xyz - worldPos4.xyz;

    if (isViewmodel) {
        outShadowCoord = vec4(0.0, 0.0, 1.0, 1.0);
        gl_Position = frame.preTransform * frame.viewmodelViewProj * worldPos4;
    } else {
        vec3 shadowPos = worldPos4.xyz + worldN * frame.shadowParams.z;
        outShadowCoord = frame.lightViewProj * vec4(shadowPos, 1.0);
        gl_Position = frame.preTransform * frame.viewProj * worldPos4;
    }
}
