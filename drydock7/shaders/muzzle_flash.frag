#version 300 es
precision mediump float;

in highp vec2 vUv;

uniform float uIntensity; // 1.0 on shot frame -> decays to 0.0 within 1-2 frames
uniform float uTimeSeed;  // Per-shot randomized seed for crisp flame variation
uniform float uIsCone;    // 0.0 = radial muzzle brake star, 1.0 = axial gas cone

out vec4 fragColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() {
    // Radial star/brake flash shape with UV-animated turbulent plasma noise
    vec2 centered = vUv * 2.0 - 1.0;
    float r = length(centered);
    float angle = atan(centered.y, centered.x);

    float n1 = valueNoise(vec2(angle * 3.0 + uTimeSeed * 7.1, r * 6.0 - uTimeSeed * 19.0));
    float n2 = valueNoise(vUv * 9.0 + vec2(uTimeSeed * 13.7, -uTimeSeed * 11.3));
    float noise = n1 * 0.65 + n2 * 0.35;

    // 6-prong radial flash pattern (tactical compensator vents)
    float starProngs = pow(abs(cos(angle * 3.0 + uTimeSeed * 2.1)), 3.0);
    float radialRadius = mix(0.45, 0.96, starProngs) * (0.78 + 0.35 * noise);
    float radialMask = smoothstep(radialRadius, 0.06, r);

    // Axial barrel flame cone (vUv.x = 0 at muzzle -> 1 at tip, vUv.y = 0.5 centerline)
    float coneWidth = mix(0.34, 0.04, vUv.x) * (0.75 + 0.45 * noise);
    float coneMask = smoothstep(coneWidth, 0.0, abs(vUv.y - 0.5)) *
                     smoothstep(1.0, 0.08, vUv.x) * smoothstep(0.0, 0.06, vUv.x);

    float shape = mix(radialMask, coneMask, clamp(uIsCone, 0.0, 1.0));
    float core = pow(clamp(shape, 0.0, 1.0), 2.4);

    // Hot incandescent white-yellow core -> fiery orange outer flame (HDR linear for bloom)
    vec3 outerOrange = vec3(1.0, 0.34, 0.04);
    vec3 midGold     = vec3(1.0, 0.78, 0.22);
    vec3 hotCore     = vec3(1.0, 0.98, 0.88);
    vec3 col = mix(outerOrange, midGold, smoothstep(0.15, 0.65, shape));
    col = mix(col, hotCore, core);

    float alpha = shape * clamp(uIntensity, 0.0, 1.0);
    // Render with GL_ONE, GL_ONE additive blending
    fragColor = vec4(col * (alpha * 4.2), alpha);
}
