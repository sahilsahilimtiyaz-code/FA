#version 450

layout(location = 0) in vec2 inUv;

layout(set = 0, binding = 0) uniform sampler2D srcTex;

layout(push_constant) uniform BloomDownPush {
    vec4 invSrcSize;   // x = 1/srcW, y = 1/srcH, z = 0, w = 0
    vec4 threshParams; // x = threshold, y = softKnee, z = clampMax, w = 0
} pc;

layout(location = 0) out vec4 outColor;

float luma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 karisSample(vec2 uv) {
    vec3 c = min(texture(srcTex, clamp(uv, vec2(0.001), vec2(0.999))).rgb, vec3(pc.threshParams.z));
    return c;
}

void main() {
    vec2 d = pc.invSrcSize.xy * 1.5;

    // 5-tap Karis-weighted bilinear downsample eliminates specular shimmer/fireflies
    vec3 c0 = karisSample(inUv);
    vec3 c1 = karisSample(inUv + vec2(-d.x, -d.y));
    vec3 c2 = karisSample(inUv + vec2( d.x, -d.y));
    vec3 c3 = karisSample(inUv + vec2(-d.x,  d.y));
    vec3 c4 = karisSample(inUv + vec2( d.x,  d.y));

    float w0 = 0.25 / (1.0 + luma(c0));
    float w1 = 0.1875 / (1.0 + luma(c1));
    float w2 = 0.1875 / (1.0 + luma(c2));
    float w3 = 0.1875 / (1.0 + luma(c3));
    float w4 = 0.1875 / (1.0 + luma(c4));

    vec3 avg = (c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3 + c4 * w4) / max(w0 + w1 + w2 + w3 + w4, 1e-5);

    // Quadratic soft-knee HDR bloom prefilter
    float threshold = pc.threshParams.x;
    float knee = max(pc.threshParams.y, 1e-4);
    float br = max(avg.r, max(avg.g, avg.b));
    float soft = clamp(br - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float contrib = max(soft, br - threshold) / max(br, 1e-5);

    outColor = vec4(avg * max(contrib, 0.0), 1.0);
}
