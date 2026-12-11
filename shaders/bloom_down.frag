#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D srcTex;

layout(push_constant) uniform BloomDownPC {
    highp vec4 invSrcSize;      // xy = 1/srcSize, zw = reserved
    mediump vec4 threshParams;  // x = threshold, y = knee, z = clampMax, w = reserved
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

float karisWeight(vec3 c) {
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return 1.0 / (1.0 + l);
}

vec3 prefilter(vec3 c, float thresh, float knee, float clampMax) {
    c = min(c, vec3(clampMax));
    float br = max(c.r, max(c.g, c.b));
    float rq = clamp(br - thresh + knee, 0.0, 2.0 * knee);
    rq = (rq * rq) / max(4.0 * knee, 0.0001);
    float contrib = max(rq, br - thresh) / max(br, 0.0001);
    return c * contrib;
}

void main() {
    highp vec2 d = pc.invSrcSize.xy * 1.5;
    float th = pc.threshParams.x;
    float kn = pc.threshParams.y;
    float cm = max(pc.threshParams.z, 2.0);

    vec3 c0 = prefilter(texture(srcTex, inUv).rgb, th, kn, cm);
    vec3 c1 = prefilter(texture(srcTex, inUv + vec2(-d.x, -d.y)).rgb, th, kn, cm);
    vec3 c2 = prefilter(texture(srcTex, inUv + vec2( d.x, -d.y)).rgb, th, kn, cm);
    vec3 c3 = prefilter(texture(srcTex, inUv + vec2(-d.x,  d.y)).rgb, th, kn, cm);
    vec3 c4 = prefilter(texture(srcTex, inUv + vec2( d.x,  d.y)).rgb, th, kn, cm);

    float w0 = karisWeight(c0) * 0.40;
    float w1 = karisWeight(c1) * 0.15;
    float w2 = karisWeight(c2) * 0.15;
    float w3 = karisWeight(c3) * 0.15;
    float w4 = karisWeight(c4) * 0.15;

    vec3 avg = (c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4) / max(w0 + w1 + w2 + w3 + w4, 0.0001);
    outColor = vec4(avg, 1.0);
}
