#version 300 es
precision mediump float;

in highp vec2 vUv;

uniform sampler2D uSceneHdr;    // GL_RGBA16F half-float HDR scene buffer
uniform vec2 uInvResolution;    // 1.0 / vec2(width, height)
uniform float uExposure;        // Smooth auto-exposure scalar (~1.05 outdoor, ~1.35 shaded)
uniform float uBloomThreshold;  // e.g. 1.25 (isolates bright sky, muzzle flash, red-dot optics)
uniform float uBloomIntensity;  // e.g. 0.22 (subtle, clean coastal bloom)
uniform float uAdsVignette;     // 0.0 hip-fire -> 1.0 snappy ADS peripheral edge vignette

out vec4 fragColor;

// Soft-knee bright pass extractor (branchless)
vec3 extractBright(vec3 c, float threshold) {
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float soft = clamp((luma - threshold + 0.35) / 0.70, 0.0, 1.0);
    float contrib = max(luma - threshold, 0.0) + soft * soft * 0.175;
    return c * (contrib / max(luma, 0.0001));
}

// Narkowicz ACES Filmic Tone Mapping Curve (mobile ALU friendly)
vec3 acesFilmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 hdr = texture(uSceneHdr, vUv).rgb;

    // 5-tap cross bright-pass bloom (single-pass mobile fallback; pair with 1/4-res blur for max softness)
    vec2 off = uInvResolution * 2.5;
    vec3 bloom = extractBright(hdr, uBloomThreshold) * 0.28;
    bloom += extractBright(texture(uSceneHdr, vUv + vec2( off.x,  off.y)).rgb, uBloomThreshold) * 0.18;
    bloom += extractBright(texture(uSceneHdr, vUv + vec2(-off.x,  off.y)).rgb, uBloomThreshold) * 0.18;
    bloom += extractBright(texture(uSceneHdr, vUv + vec2( off.x, -off.y)).rgb, uBloomThreshold) * 0.18;
    bloom += extractBright(texture(uSceneHdr, vUv + vec2(-off.x, -off.y)).rgb, uBloomThreshold) * 0.18;

    vec3 color = (hdr + bloom * uBloomIntensity) * uExposure;

    // ACES Filmic tone mapping
    color = acesFilmic(color);

    // Subtle crisp ADS peripheral vignette (0.08 base framing -> 0.42 ADS focus)
    vec2 centered = vUv * 2.0 - 1.0;
    float r2 = dot(centered, centered);
    float vigStrength = mix(0.08, 0.42, clamp(uAdsVignette, 0.0, 1.0));
    float vig = 1.0 - smoothstep(0.48 - 0.14 * uAdsVignette, 1.35, r2) * vigStrength;
    color *= vig;

    // sRGB Gamma encoding (2.2)
    color = pow(max(color, vec3(0.0)), vec3(1.0 / 2.2));
    fragColor = vec4(color, 1.0);
}
