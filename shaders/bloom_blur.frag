#version 450

layout(location = 0) in vec2 inUv;

layout(set = 0, binding = 0) uniform sampler2D srcTex;

layout(push_constant) uniform BloomBlurPush {
    vec4 invSrcSize; // x = 1/bloomW, y = 1/bloomH, z = spreadScale, w = 0
    vec4 blurParams; // x = gain, y = 0, z = 0, w = 0
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    // 9-tap Dual-Kawase / wide tent filter for silky mobile HDR bloom halo in a single pass
    vec2 s = pc.invSrcSize.xy * pc.invSrcSize.z;

    vec3 sum = texture(srcTex, inUv).rgb * 0.22;
    sum += texture(srcTex, clamp(inUv + vec2(-s.x, -s.y), vec2(0.001), vec2(0.999))).rgb * 0.11;
    sum += texture(srcTex, clamp(inUv + vec2( s.x, -s.y), vec2(0.001), vec2(0.999))).rgb * 0.11;
    sum += texture(srcTex, clamp(inUv + vec2(-s.x,  s.y), vec2(0.001), vec2(0.999))).rgb * 0.11;
    sum += texture(srcTex, clamp(inUv + vec2( s.x,  s.y), vec2(0.001), vec2(0.999))).rgb * 0.11;

    vec2 d2 = s * 1.85;
    sum += texture(srcTex, clamp(inUv + vec2(-d2.x, 0.0), vec2(0.001), vec2(0.999))).rgb * 0.085;
    sum += texture(srcTex, clamp(inUv + vec2( d2.x, 0.0), vec2(0.001), vec2(0.999))).rgb * 0.085;
    sum += texture(srcTex, clamp(inUv + vec2(0.0, -d2.y), vec2(0.001), vec2(0.999))).rgb * 0.085;
    sum += texture(srcTex, clamp(inUv + vec2(0.0,  d2.y), vec2(0.001), vec2(0.999))).rgb * 0.085;

    outColor = vec4(sum * pc.blurParams.x, 1.0);
}
