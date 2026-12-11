#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform highp sampler2D depthTex;

layout(push_constant) uniform SsaoPC {
    highp mat4 invProj;
    highp vec4 texelParams; // xy = invDepthSize, z = nearZ, w = farZ
    mediump vec4 aoParams;  // x = radiusMeters, y = bias, z = power, w = maxFadeDist
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outAo;

// Reconstruct view-space position from Vulkan depth [0, 1] (remapped from world viewport [0.10, 1.0] when SSAO runs)
highp vec3 viewPosFromDepth(highp vec2 uv, highp float rawDepth) {
    highp float ndcZ = clamp((rawDepth - 0.10) / 0.90, 0.0, 1.0);
    highp vec4 clip = vec4(uv * 2.0 - 1.0, ndcZ, 1.0);
    highp vec4 view = pc.invProj * clip;
    return view.xyz / max(view.w, 0.00001);
}

// Fast screen-space Interleaved Gradient Noise (Jimenez 2014)
float ign(highp vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    highp float centerDepth = texture(depthTex, inUv).r;
    // Skip skybox (depth >= 0.9995) and first-person weapon viewmodel ([0.0, 0.08] depth band)
    if (centerDepth >= 0.9995 || centerDepth < 0.095) {
        outAo = vec4(1.0);
        return;
    }

    highp vec3 P = viewPosFromDepth(inUv, centerDepth);
    highp float viewDist = abs(P.z);
    if (viewDist > float(pc.aoParams.w)) {
        outAo = vec4(1.0);
        return;
    }

    // Reconstruct geometric normal from neighbor depth samples
    highp vec2 dx = vec2(pc.texelParams.x * 2.0, 0.0);
    highp vec2 dy = vec2(0.0, pc.texelParams.y * 2.0);
    highp float dR = texture(depthTex, inUv + dx).r;
    highp float dL = texture(depthTex, inUv - dx).r;
    highp float dU = texture(depthTex, inUv - dy).r;
    highp float dD = texture(depthTex, inUv + dy).r;

    highp vec3 Pr = viewPosFromDepth(inUv + dx, dR);
    highp vec3 Pl = viewPosFromDepth(inUv - dx, dL);
    highp vec3 Pu = viewPosFromDepth(inUv - dy, dU);
    highp vec3 Pd = viewPosFromDepth(inUv + dy, dD);

    highp vec3 dPdx = (abs(dR - centerDepth) < abs(dL - centerDepth)) ? (Pr - P) : (P - Pl);
    highp vec3 dPdy = (abs(dD - centerDepth) < abs(dU - centerDepth)) ? (Pd - P) : (P - Pu);
    vec3 N = normalize(vec3(cross(dPdx, dPdy)));
    if (dot(N, vec3(-P)) < 0.0) {
        N = -N;
    }

    // Project world-space radius to screen-space UV radius
    float radiusMeters = float(pc.aoParams.x);
    highp float screenRad = clamp((radiusMeters * 0.42) / max(viewDist, 0.45), 0.004, 0.055);
    float angle0 = ign(gl_FragCoord.xy) * 6.2831853;
    float c0 = cos(angle0);
    float s0 = sin(angle0);
    mat2 rot = mat2(c0, -s0, s0, c0);

    const vec2 kKernel[8] = vec2[8](
        vec2( 0.25,  0.10),
        vec2(-0.18,  0.34),
        vec2(-0.42, -0.15),
        vec2( 0.12, -0.48),
        vec2( 0.58,  0.28),
        vec2(-0.36,  0.64),
        vec2(-0.74, -0.32),
        vec2( 0.44, -0.78)
    );

    float occ = 0.0;
    float weightSum = 0.001;
    float bias = float(pc.aoParams.y);
    for (int i = 0; i < 8; ++i) {
        highp vec2 dir = rot * kKernel[i];
        highp vec2 suv = clamp(inUv + dir * screenRad, vec2(0.002), vec2(0.998));
        highp float sd = texture(depthTex, suv).r;
        if (sd < 0.095 || sd >= 0.9995) {
            continue;
        }
        highp vec3 S = viewPosFromDepth(suv, sd);
        vec3 v = vec3(S - P);
        float lenSq = dot(v, v);
        float invLen = inversesqrt(max(lenSq, 0.0001));
        float dist = lenSq * invLen;
        float ndotv = dot(N, v * invLen);
        float rangeAtten = clamp(1.0 - (dist / (radiusMeters * 1.45)), 0.0, 1.0);
        occ += max(ndotv - bias, 0.0) * rangeAtten * rangeAtten;
        weightSum += 1.0;
    }

    float rawAo = clamp(1.0 - (occ / weightSum) * 1.95, 0.0, 1.0);
    float distFade = 1.0 - smoothstep(float(pc.aoParams.w) * 0.65, float(pc.aoParams.w), float(viewDist));
    float finalAo = mix(1.0, pow(rawAo, float(pc.aoParams.z)), distFade);
    outAo = vec4(finalAo, finalAo, finalAo, 1.0);
}
