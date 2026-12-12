#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform highp sampler2D depthTex;

layout(push_constant) uniform SsaoPC {
    highp mat4 invProj;
    highp vec4 texelParams; // xy = invDepthSize, z = worldMinDepth (0.10 or 0.0), w = worldMaxDepth (1.0)
    mediump vec4 aoParams;  // x = radiusMeters, y = falloffDist, z = power, w = contactShadowRange
    mediump vec4 sunView;   // xyz = view-space sun direction, w = contactShadowStrength
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outAo;

const float PI = 3.14159265;

highp vec3 viewPosFromDepth(highp vec2 uv, highp float rawDepth) {
    highp float minD = pc.texelParams.z;
    highp float spanD = max(1.0 - minD, 0.1);
    highp float ndcZ = clamp((rawDepth - minD) / spanD, 0.0, 1.0);
    highp vec4 clip = vec4(uv * 2.0 - 1.0, ndcZ, 1.0);
    highp vec4 view = pc.invProj * clip;
    return view.xyz / max(view.w, 0.00001);
}

float ign(highp vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// Analytical cosine-weighted horizon integral (Jimenez et al. 2016 GTAO)
float integrateArc(float h1, float h2, float n) {
    float cosN = cos(n);
    float sinN = sin(n);
    float a = -cos(2.0 * h1 - n) + cosN + 2.0 * h1 * sinN;
    float b = -cos(2.0 * h2 - n) + cosN + 2.0 * h2 * sinN;
    return 0.25 * (a + b);
}

// Jimenez 3-bounce multi-bounce albedo polynomial G(A, rho) so shaded corners stay grounded, not black
float multiBounceGtao(float visibility, float albedoLuma) {
    float a = 2.0404 * albedoLuma - 0.3324;
    float b = -4.7951 * albedoLuma + 0.6417;
    float c = 2.7552 * albedoLuma + 0.6903;
    float v = clamp(visibility, 0.0, 1.0);
    return clamp(max(v, ((v * a + b) * v + c) * v), 0.32, 1.0);
}

void main() {
    highp float minWorldD = pc.texelParams.z;
    highp float vmCutoff = minWorldD > 0.05 ? (minWorldD - 0.005) : -1.0;
    highp float centerDepth = texture(depthTex, inUv).r;
    if (centerDepth >= 0.9995 || centerDepth < vmCutoff) {
        outAo = vec4(1.0, 1.0, 0.0, 1.0);
        return;
    }

    highp vec3 P = viewPosFromDepth(inUv, centerDepth);
    highp float viewDist = abs(P.z);
    float maxDist = float(pc.aoParams.y);
    if (viewDist > maxDist) {
        outAo = vec4(1.0, 1.0, 0.0, 1.0);
        return;
    }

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
    vec3 V = normalize(vec3(-P));
    if (dot(N, V) < 0.0) {
        N = -N;
    }

    // 2 slices x 4 horizon steps per direction = 16 taps in mediump (Mali-G68 TBDR sweet spot)
    float radiusMeters = float(pc.aoParams.x);
    highp float screenRad = clamp((radiusMeters * 0.45) / max(viewDist, 0.50), 0.006, 0.065);
    float phiBase = ign(gl_FragCoord.xy) * PI;
    float jitterStep = fract(phiBase * 1.6180339);

    float visibilitySum = 0.0;
    for (int s = 0; s < 2; ++s) {
        float phi = phiBase + float(s) * (PI * 0.5);
        vec2 omega = vec2(cos(phi), sin(phi));
        vec3 dirVec = vec3(omega.x, omega.y, 0.0);
        vec3 orthoDir = dirVec - V * dot(dirVec, V);
        vec3 axisVec = cross(dirVec, V);
        vec3 projN = N - axisVec * dot(N, axisVec);
        float projNLen = max(length(projN), 0.001);
        float sgn = sign(dot(orthoDir, projN));
        float cosN = clamp(dot(projN, V) / projNLen, -1.0, 1.0);
        float n = sgn * acos(cosN);

        float maxCos1 = cos(clamp(n - PI * 0.5, -PI * 0.5, PI * 0.5));
        float maxCos2 = cos(clamp(n + PI * 0.5, -PI * 0.5, PI * 0.5));

        for (int step = 0; step < 3; ++step) {
            float tFrac = (float(step) + 0.35 + 0.5 * jitterStep) / 3.0;
            highp vec2 offset = vec2(omega) * (tFrac * screenRad);

            highp vec2 uvPos = clamp(inUv + offset, vec2(0.002), vec2(0.998));
            highp float dPos = texture(depthTex, uvPos).r;
            if (dPos < 0.9995 && dPos >= vmCutoff) {
                vec3 delta = vec3(viewPosFromDepth(uvPos, dPos) - P);
                float len = max(length(delta), 0.001);
                float falloff = clamp(1.0 - (len / (radiusMeters * 1.6)), 0.0, 1.0);
                float cosH = dot(delta / len, V);
                maxCos1 = max(maxCos1, mix(-1.0, cosH, falloff));
            }

            highp vec2 uvNeg = clamp(inUv - offset, vec2(0.002), vec2(0.998));
            highp float dNeg = texture(depthTex, uvNeg).r;
            if (dNeg < 0.9995 && dNeg >= vmCutoff) {
                vec3 delta = vec3(viewPosFromDepth(uvNeg, dNeg) - P);
                float len = max(length(delta), 0.001);
                float falloff = clamp(1.0 - (len / (radiusMeters * 1.6)), 0.0, 1.0);
                float cosH = dot(delta / len, V);
                maxCos2 = max(maxCos2, mix(-1.0, cosH, falloff));
            }
        }

        float h1 = n + max(-acos(clamp(maxCos1, -1.0, 1.0)) - n, -PI * 0.5);
        float h2 = n + min( acos(clamp(maxCos2, -1.0, 1.0)) - n,  PI * 0.5);
        visibilitySum += integrateArc(h1, h2, n) * projNLen;
    }

    float gtaoRaw = clamp(visibilitySum * 0.5, 0.0, 1.0);
    float gtaoMulti = multiBounceGtao(gtaoRaw, 0.42);
    float distFade = 1.0 - smoothstep(maxDist * 0.65, maxDist, float(viewDist));
    float finalAo = mix(1.0, pow(gtaoMulti, float(pc.aoParams.z)), distFade);

    // 4-step Screen-Space Contact Shadow (SSS) ray-march toward primary sun direction
    float contactVis = 1.0;
    float sssRange = float(pc.aoParams.w);
    if (viewDist < 38.0 && pc.sunView.w > 0.01) {
        highp vec3 sunStep = vec3(pc.sunView.xyz) * (sssRange * 0.25);
        highp vec3 rayPos = P + vec3(N) * 0.025;
        float sssFade = 1.0 - smoothstep(22.0, 38.0, float(viewDist));
        for (int k = 1; k <= 4; ++k) {
            rayPos += sunStep;
            // Approximate screen-space step using perspective ratios from invProj[0][0], [1][1]
            highp float invW = 1.0 / max(-rayPos.z, 0.05);
            highp vec2 rUv = vec2(
                0.5 + 0.5 * (rayPos.x * invW / max(abs(pc.invProj[0][0]), 0.1)),
                0.5 + 0.5 * (-rayPos.y * invW / max(abs(pc.invProj[1][1]), 0.1)));
            if (rUv.x < 0.01 || rUv.x > 0.99 || rUv.y < 0.01 || rUv.y > 0.99) {
                break;
            }
            highp float sDepth = texture(depthTex, rUv).r;
            if (sDepth < 0.9995 && sDepth >= vmCutoff) {
                highp vec3 sView = viewPosFromDepth(rUv, sDepth);
                highp float depthDiff = rayPos.z - sView.z;
                if (depthDiff < -0.015 && depthDiff > -0.26) {
                    contactVis = min(contactVis, mix(1.0, 0.35, pc.sunView.w * sssFade));
                }
            }
        }
    }

    outAo = vec4(finalAo, contactVis, 0.0, 1.0);
}
