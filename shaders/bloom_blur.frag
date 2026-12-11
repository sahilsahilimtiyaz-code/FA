#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D srcTex;

layout(push_constant) uniform BloomBlurPC {
    highp vec4 invSrcSize;   // xy = 1/bloomSize, z = spread radius
    mediump vec4 blurParams; // x = gain
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

void main() {
    highp float spread = max(pc.invSrcSize.z, 1.0);
    highp vec2 d = pc.invSrcSize.xy * spread;

    vec3 sum = texture(srcTex, inUv).rgb * 0.20;
    sum += texture(srcTex, inUv + vec2(-d.x, -d.y)).rgb * 0.15;
    sum += texture(srcTex, inUv + vec2( d.x, -d.y)).rgb * 0.15;
    sum += texture(srcTex, inUv + vec2(-d.x,  d.y)).rgb * 0.15;
    sum += texture(srcTex, inUv + vec2( d.x,  d.y)).rgb * 0.15;
    sum += texture(srcTex, inUv + vec2(-d.x * 1.8, 0.0)).rgb * 0.05;
    sum += texture(srcTex, inUv + vec2( d.x * 1.8, 0.0)).rgb * 0.05;
    sum += texture(srcTex, inUv + vec2(0.0, -d.y * 1.8)).rgb * 0.05;
    sum += texture(srcTex, inUv + vec2(0.0,  d.y * 1.8)).rgb * 0.05;

    float gain = (pc.blurParams.x > 0.01) ? pc.blurParams.x : 1.0;
    outColor = vec4(sum * gain, 1.0);
}
