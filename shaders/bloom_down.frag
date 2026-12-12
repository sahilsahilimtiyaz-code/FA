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
    return 1.0 / (1.0 + l * 0.25);
}

vec3 prefilter(vec3 c, float thresh, float knee, float clampMax) {
    c = min(c, vec3(clampMax));
    float br = max(c.r, max(c.g, c.b));
    float rq = clamp(br - thresh + knee, 0.0, 2.0 * knee);
    rq = (rq * rq) / max(4.0 * knee, 0.0001);
    float contrib = max(rq, br - thresh) / max(br, 0.0001);
    return c * contrib;
}

vec3 karisBox4(vec3 a, vec3 b, vec3 c, vec3 d) {
    float wa = karisWeight(a);
    float wb = karisWeight(b);
    float wc = karisWeight(c);
    float wd = karisWeight(d);
    return (a * wa + b * wb + c * wc + d * wd) / max(wa + wb + wc + wd, 0.0001);
}

// Activision / CoD 13-Tap Karis-Average HDR Downsample Filter (Jimenez SIGGRAPH 2014)
void main() {
    highp vec2 t = pc.invSrcSize.xy;
    float th = pc.threshParams.x;
    float kn = pc.threshParams.y;
    float cm = max(pc.threshParams.z, 2.0);

    vec3 A = prefilter(texture(srcTex, inUv + vec2(-2.0, -2.0) * t).rgb, th, kn, cm);
    vec3 B = prefilter(texture(srcTex, inUv + vec2( 0.0, -2.0) * t).rgb, th, kn, cm);
    vec3 C = prefilter(texture(srcTex, inUv + vec2( 2.0, -2.0) * t).rgb, th, kn, cm);
    vec3 D = prefilter(texture(srcTex, inUv + vec2(-1.0, -1.0) * t).rgb, th, kn, cm);
    vec3 E = prefilter(texture(srcTex, inUv + vec2( 1.0, -1.0) * t).rgb, th, kn, cm);
    vec3 F = prefilter(texture(srcTex, inUv + vec2(-2.0,  0.0) * t).rgb, th, kn, cm);
    vec3 G = prefilter(texture(srcTex, inUv).rgb,                         th, kn, cm);
    vec3 H = prefilter(texture(srcTex, inUv + vec2( 2.0,  0.0) * t).rgb, th, kn, cm);
    vec3 I = prefilter(texture(srcTex, inUv + vec2(-1.0,  1.0) * t).rgb, th, kn, cm);
    vec3 J = prefilter(texture(srcTex, inUv + vec2( 1.0,  1.0) * t).rgb, th, kn, cm);
    vec3 K = prefilter(texture(srcTex, inUv + vec2(-2.0,  2.0) * t).rgb, th, kn, cm);
    vec3 L = prefilter(texture(srcTex, inUv + vec2( 0.0,  2.0) * t).rgb, th, kn, cm);
    vec3 M = prefilter(texture(srcTex, inUv + vec2( 2.0,  2.0) * t).rgb, th, kn, cm);

    vec3 g0 = karisBox4(D, E, I, J) * 0.500;
    vec3 g1 = karisBox4(A, B, G, F) * 0.125;
    vec3 g2 = karisBox4(B, C, H, G) * 0.125;
    vec3 g3 = karisBox4(F, G, L, K) * 0.125;
    vec3 g4 = karisBox4(G, H, M, L) * 0.125;

    outColor = vec4(g0 + g1 + g2 + g3 + g4, 1.0);
}
