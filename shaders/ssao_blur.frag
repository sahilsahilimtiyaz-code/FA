#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D ssaoTex;
layout(set = 0, binding = 1) uniform highp sampler2D depthTex;

layout(push_constant) uniform SsaoBlurPC {
    highp vec4 texelParams; // xy = invSsaoSize, z = depthSigma, w = reserved
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outAo;

// Depth-aware 13-tap cross-bilateral filter eliminates IGN speckle while keeping razor-sharp silhouettes
void main() {
    vec2 centerAo = texture(ssaoTex, inUv).rg;
    highp float centerD = texture(depthTex, inUv).r;

    if (centerD >= 0.9995) {
        outAo = vec4(1.0, 1.0, 0.0, 1.0);
        return;
    }

    const vec2 kOffsets[12] = vec2[12](
        vec2(-1.0,  0.0), vec2( 1.0,  0.0),
        vec2( 0.0, -1.0), vec2( 0.0,  1.0),
        vec2(-1.0, -1.0), vec2( 1.0, -1.0),
        vec2(-1.0,  1.0), vec2( 1.0,  1.0),
        vec2(-2.0,  0.0), vec2( 2.0,  0.0),
        vec2( 0.0, -2.0), vec2( 0.0,  2.0)
    );

    vec2 sum = centerAo * 1.6;
    float wSum = 1.6;
    highp float edgeScale = max(float(pc.texelParams.z), 120.0);

    for (int i = 0; i < 12; ++i) {
        highp vec2 suv = clamp(inUv + kOffsets[i] * pc.texelParams.xy, vec2(0.002), vec2(0.998));
        highp float sd = texture(depthTex, suv).r;
        if (sd >= 0.9995) {
            continue;
        }
        highp float dDiff = abs(sd - centerD);
        float wDepth = exp(-dDiff * edgeScale);
        float wSpatial = (i < 4) ? 0.90 : ((i < 8) ? 0.65 : 0.40);
        float w = wDepth * wSpatial;
        sum += texture(ssaoTex, suv).rg * w;
        wSum += w;
    }

    vec2 res = clamp(sum / max(wSum, 0.001), vec2(0.0), vec2(1.0));
    outAo = vec4(res.r, res.g, 0.0, 1.0);
}
