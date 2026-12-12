#version 450

layout(location = 0) in vec3 inPos;
layout(location = 5) in uvec4 inJoints;
layout(location = 6) in vec4 inWeights;

struct InstanceData {
    mat4 model;
    uvec4 materialAndFlags; // w = boneOffsetPlusOne (0 = rigid, >=1 = base bone index + 1)
};

layout(std430, set = 0, binding = 1) readonly buffer InstanceBuffer {
    InstanceData instances[];
} instanceBuf;

layout(std430, set = 0, binding = 4) readonly buffer BonePaletteBuffer {
    mat4 bones[];
} boneBuf;

layout(push_constant) uniform ShadowPush {
    mat4 lightViewProj;
} pc;

void main() {
    InstanceData inst = instanceBuf.instances[gl_InstanceIndex];
    vec3 localPos = inPos;

    uint boneFlag = inst.materialAndFlags.w;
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
    }

    gl_Position = pc.lightViewProj * inst.model * vec4(localPos, 1.0);
}
