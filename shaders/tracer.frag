#version 450

precision mediump float;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in float inMode; // 0=tracer ribbon, 1=muzzle cone, 2=radial muzzle star, 3=spark streak
layout(location = 3) in float inTimeSeed;

layout(location = 0) out mediump vec4 outColor;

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
    // 0: Incandescent DRYDOCK-7 bullet tracer ribbon (white-hot tip + glowing gold-orange tail)
    if (inMode < 0.5) {
        float crossDist = abs(inUv.y * 2.0 - 1.0);
        float beam = smoothstep(1.0, 0.0, crossDist);
        beam *= beam;
        float tailFade = smoothstep(0.0, 0.25, inUv.x) * smoothstep(1.0, 0.72, inUv.x * 0.45);
        float core = pow(beam, 3.0);
        vec3 col = mix(inColor.rgb * 1.4, vec3(1.0, 0.98, 0.88), core * 0.78);
        float alpha = beam * tailFade * inColor.a;
        outColor = vec4(col * 3.8, alpha);
        return;
    }

    // 1 & 2: Orange-yellow turbulent muzzle cone + 6-prong compensator flash star (HDR bloom ready)
    if (inMode < 2.5) {
        vec2 centered = inUv * 2.0 - 1.0;
        float r = length(centered);
        float angle = atan(centered.y, centered.x);

        float n1 = valueNoise(vec2(angle * 3.0 + inTimeSeed * 7.1, r * 6.0 - inTimeSeed * 19.0));
        float n2 = valueNoise(inUv * 9.0 + vec2(inTimeSeed * 13.7, -inTimeSeed * 11.3));
        float noise = n1 * 0.65 + n2 * 0.35;

        float starProngs = pow(abs(cos(angle * 3.0 + inTimeSeed * 2.1)), 3.0);
        float radialRadius = mix(0.45, 0.96, starProngs) * (0.78 + 0.35 * noise);
        float radialMask = smoothstep(radialRadius, 0.06, r);

        float coneWidth = mix(0.34, 0.04, inUv.x) * (0.75 + 0.45 * noise);
        float coneMask = smoothstep(coneWidth, 0.0, abs(inUv.y - 0.5)) *
                         smoothstep(1.0, 0.08, inUv.x) * smoothstep(0.0, 0.06, inUv.x);

        float isStar = step(1.5, inMode);
        float shape = mix(coneMask, radialMask, isStar);
        float core = pow(clamp(shape, 0.0, 1.0), 2.4);

        vec3 outerOrange = vec3(1.0, 0.34, 0.04);
        vec3 midGold     = vec3(1.0, 0.78, 0.22);
        vec3 hotCore     = vec3(1.0, 0.98, 0.88);
        vec3 col = mix(outerOrange, midGold, smoothstep(0.15, 0.65, shape));
        col = mix(col, hotCore, core);

        float alpha = clamp(shape * inColor.a, 0.0, 1.0);
        outColor = vec4(col * 4.4, alpha);
        return;
    }

    // 3: Hot metallic ricochet spark & crisp blood-mist streak
    vec2 p = inUv * 2.0 - 1.0;
    float sparkMask = smoothstep(1.0, 0.0, abs(p.x)) * smoothstep(0.70, 0.0, abs(p.y));
    sparkMask = pow(sparkMask, 1.5);
    outColor = vec4(inColor.rgb * 3.4, sparkMask * inColor.a);
}
