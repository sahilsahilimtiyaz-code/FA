#version 450

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;
    mat4 preTransform;
    mat4 lightViewProj;
    mat4 lightViewProjFar;
    vec4 cameraPos;             // xyz = pos, w = time
    vec4 sunDir;                // xyz = normalized dir toward sun, w = intensity
    vec4 sunColor;              // rgb = sun color, a = ambient strength
    vec4 shCoeffs[4];           // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    vec4 shadowParams;          // x = invShadowRes, y = bias, z = normalBias, w = cascadeSplitDist
    vec4 muzzleLightPosRadius;  // xyz = world pos, w = radiusMeters
    vec4 muzzleLightColorInt;   // rgb = color, w = intensity
    mat4 viewmodelViewProj;
    mat4 invViewProj;
    vec4 inspectParams;         // x = inspectBlend, y = closeUpDetailBoost, z = flashbangBlind, w = stormIntensity
    uvec4 lightingFlags;        // x = activeLightCount, y = csmCascadeCount, z = hasHistory, w = frameParity
    mat4 prevViewProj;
    mat4 unjitteredInvViewProj;
    vec4 shZH3;                 // xyz = dominant SH axis q, w = k2 strength
    vec4 temporalParams;        // xy = jitterUV, zw = scopeParallaxXY
} frame;

struct InstanceData {
    mat4 model;
    uvec4 materialAndFlags; // x = materialIndex, y = useLightmap, z = isViewmodel, w = boneOffsetPlusOne (0 = rigid)
};

layout(std430, set = 0, binding = 1) readonly buffer InstanceBuffer {
    InstanceData instances[];
} instBuf;

layout(std430, set = 0, binding = 4) readonly buffer BonePaletteBuffer {
    mat4 bones[];
} boneBuf;

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv0;
layout(location = 3) in vec4 inTangent;
layout(location = 4) in vec2 inUv1;
layout(location = 5) in uvec4 inJoints;
layout(location = 6) in vec4 inWeights;

layout(location = 0) out highp vec3 outWorldPos;
layout(location = 1) out mediump vec3 outNormal;
layout(location = 2) out highp vec2 outUv0;
layout(location = 3) out mediump vec4 outTangent;
layout(location = 4) out highp vec2 outUv1;
layout(location = 5) out highp vec4 outShadowCoord;
layout(location = 6) out mediump vec2 outFlags; // x = useLightmap, y = isViewmodel
layout(location = 7) out highp vec3 outObjPos;
layout(location = 8) out highp vec3 outViewVec;
layout(location = 9) out highp vec4 outShadowCoordFar;

void main() {
    InstanceData inst = instBuf.instances[gl_InstanceIndex];
    mat4 model = inst.model;
    bool isViewmodel = (inst.materialAndFlags.z != 0u);
    uint boneFlag = inst.materialAndFlags.w;

    vec3 localPos = inPos;
    vec3 localN = inNormal;
    vec3 localT = inTangent.xyz;

    // 4-bone GPU vertex skinning across arbitrary skinned rigs (1P viewmodel + all AI operators)
    float wSum = inWeights.x + inWeights.y + inWeights.z + inWeights.w;
    if (boneFlag != 0u && wSum > 0.001) {
        uint boneBase = boneFlag - 1u;
        vec4 w = inWeights / wSum;
        uvec4 j = min(inJoints, uvec4(63u));
        mat4 skinMat =
            w.x * boneBuf.bones[boneBase + j.x] +
            w.y * boneBuf.bones[boneBase + j.y] +
            w.z * boneBuf.bones[boneBase + j.z] +
            w.w * boneBuf.bones[boneBase + j.w];
        localPos = (skinMat * vec4(inPos, 1.0)).xyz;
        mat3 skinRot = mat3(skinMat);
        vec3 sn = skinRot * inNormal;
        vec3 st = skinRot * inTangent.xyz;
        localN = (dot(sn, sn) > 1e-8) ? normalize(sn) : inNormal;
        localT = (dot(st, st) > 1e-8) ? normalize(st) : inTangent.xyz;
    }

    vec4 worldPos4 = model * vec4(localPos, 1.0);
    mat3 normalMat = transpose(inverse(mat3(model)));

    vec3 worldN = normalize(normalMat * localN);
    vec3 worldT = normalize(mat3(model) * localT);
    // Gram-Schmidt orthogonalization in vertex shader
    vec3 orthoT = worldT - worldN * dot(worldN, worldT);
    worldT = (dot(orthoT, orthoT) > 1e-6) ? normalize(orthoT) : normalize(worldT);

    outWorldPos = worldPos4.xyz;
    outNormal = worldN;
    outUv0 = inUv0;
    outTangent = vec4(worldT, inTangent.w);
    outUv1 = inUv1;
    outFlags = vec2(inst.materialAndFlags.y != 0u ? 1.0 : 0.0, isViewmodel ? 1.0 : 0.0);
    outObjPos = localPos;
    outViewVec = frame.cameraPos.xyz - worldPos4.xyz;

    if (isViewmodel) {
        outShadowCoord = vec4(0.0, 0.0, 1.0, 1.0);
        outShadowCoordFar = vec4(0.0, 0.0, 1.0, 1.0);
        gl_Position = frame.preTransform * frame.viewmodelViewProj * worldPos4;
    } else {
        vec3 shadowPosNear = worldPos4.xyz + worldN * frame.shadowParams.z;
        vec3 shadowPosFar = worldPos4.xyz + worldN * (frame.shadowParams.z * 2.5);
        outShadowCoord = frame.lightViewProj * vec4(shadowPosNear, 1.0);
        outShadowCoordFar = frame.lightViewProjFar * vec4(shadowPosFar, 1.0);
        gl_Position = frame.preTransform * frame.viewProj * worldPos4;
    }
}
