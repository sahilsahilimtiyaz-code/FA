#version 450

precision mediump float;

layout(set = 0, binding = 0) uniform mediump sampler2D currColorTex;
layout(set = 0, binding = 1) uniform highp sampler2D depthTex;
layout(set = 0, binding = 2) uniform mediump sampler2D historyTex;
layout(set = 0, binding = 3) uniform mediump sampler2D quarterSmokeTex;

layout(push_constant) uniform TemporalPC {
    highp mat4 currToPrev;     // 64B: prevViewProj * unjitteredInvViewProj
    highp vec4 invCurrSize;    // 16B: xy = 1/currW,1/currH, zw = jitterUV
    highp vec4 params;         // 16B: x = hasHistory, y = minWorldDepth (0.10 or 0.0), z = invHistW, w = invHistH
} pc;

layout(location = 0) in highp vec2 inUv;
layout(location = 0) out mediump vec4 outColor;

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

// Reinhard-weighted color for Lottes variance clamping without HDR firefly inflation
vec3 toneWeight(vec3 c) {
    return c / (1.0 + luma(c));
}

vec3 toneUnweight(vec3 c) {
    return c / max(1.0 - luma(c), 0.04);
}

// IW9 5-Tap Catmull-Rom Bicubic History Filter (omits 4 outer corners to slash TBDR bandwidth)
vec3 sampleHistoryCatmullRom5(highp vec2 uv, highp vec2 texSize, highp vec2 invSize) {
    highp vec2 pos = uv * texSize;
    highp vec2 tc = floor(pos - 0.5) + 0.5;
    highp vec2 f = pos - tc;
    highp vec2 f2 = f * f;
    highp vec2 f3 = f2 * f;

    highp vec2 w0 = f2 - 0.5 * (f3 + f);
    highp vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
    highp vec2 w3 = 0.5 * (f3 - f2);
    highp vec2 w2 = 1.0 - w0 - w1 - w3;

    highp vec2 w12 = w1 + w2;
    highp vec2 offset12 = w2 / max(w12, vec2(0.0001));

    highp vec2 uv0  = clamp((tc - 1.0) * invSize, vec2(0.001), vec2(0.999));
    highp vec2 uv3  = clamp((tc + 2.0) * invSize, vec2(0.001), vec2(0.999));
    highp vec2 uv12 = clamp((tc + offset12) * invSize, vec2(0.001), vec2(0.999));

    vec3 res = vec3(0.0);
    float wSum = 0.0;
    float wc  = w12.x * w12.y;
    float wl  = w0.x  * w12.y;
    float wr  = w3.x  * w12.y;
    float wt  = w12.x * w0.y;
    float wb  = w12.x * w3.y;

    res  = texture(historyTex, uv12).rgb * wc;
    res += texture(historyTex, vec2(uv0.x, uv12.y)).rgb * wl;
    res += texture(historyTex, vec2(uv3.x, uv12.y)).rgb * wr;
    res += texture(historyTex, vec2(uv12.x, uv0.y)).rgb * wt;
    res += texture(historyTex, vec2(uv12.x, uv3.y)).rgb * wb;
    wSum = max(wc + wl + wr + wt + wb, 0.001);
    return max(res / wSum, vec3(0.0));
}

void main() {
    highp vec2 invCurr = pc.invCurrSize.xy;
    highp vec2 unjitterUv = clamp(inUv - pc.invCurrSize.zw, vec2(0.001), vec2(0.999));
    vec4 centerTap = texture(currColorTex, unjitterUv);
    vec3 curr = centerTap.rgb;
    bool isViewmodel = (centerTap.a > 0.5);

    // 3x3 neighborhood mean + variance clamp (Lottes/Karis)
    vec3 n1 = toneWeight(texture(currColorTex, unjitterUv + vec2(-invCurr.x, 0.0)).rgb);
    vec3 n2 = toneWeight(texture(currColorTex, unjitterUv + vec2( invCurr.x, 0.0)).rgb);
    vec3 n3 = toneWeight(texture(currColorTex, unjitterUv + vec2(0.0, -invCurr.y)).rgb);
    vec3 n4 = toneWeight(texture(currColorTex, unjitterUv + vec2(0.0,  invCurr.y)).rgb);
    vec3 n5 = toneWeight(texture(currColorTex, unjitterUv + vec2(-invCurr.x, -invCurr.y)).rgb);
    vec3 n6 = toneWeight(texture(currColorTex, unjitterUv + vec2( invCurr.x, -invCurr.y)).rgb);
    vec3 n7 = toneWeight(texture(currColorTex, unjitterUv + vec2(-invCurr.x,  invCurr.y)).rgb);
    vec3 n8 = toneWeight(texture(currColorTex, unjitterUv + vec2( invCurr.x,  invCurr.y)).rgb);
    vec3 cW = toneWeight(curr);

    vec3 m1 = cW + n1 + n2 + n3 + n4 + n5 + n6 + n7 + n8;
    vec3 m2 = cW*cW + n1*n1 + n2*n2 + n3*n3 + n4*n4 + n5*n5 + n6*n6 + n7*n7 + n8*n8;
    vec3 mean = m1 * (1.0 / 9.0);
    vec3 sigma = sqrt(max(m2 * (1.0 / 9.0) - mean * mean, vec3(0.0)));
    vec3 boxMin = mean - sigma * 1.15;
    vec3 boxMax = mean + sigma * 1.15;

    vec3 accum = curr;
    if (pc.params.x > 0.5 && !isViewmodel) {
        highp float rawD = texture(depthTex, inUv).r;
        highp float minD = pc.params.y;
        highp float spanD = max(1.0 - minD, 0.1);
        highp float ndcZ = (rawD >= 0.9995) ? 1.0 : clamp((rawD - minD) / spanD, 0.0, 1.0);
        highp vec4 clipCurr = vec4(inUv * 2.0 - 1.0, ndcZ, 1.0);
        highp vec4 clipPrev = pc.currToPrev * clipCurr;
        if (clipPrev.w > 0.0001) {
            highp vec2 prevUv = (clipPrev.xy / clipPrev.w) * 0.5 + 0.5;
            if (prevUv.x > 0.002 && prevUv.x < 0.998 && prevUv.y > 0.002 && prevUv.y < 0.998) {
                highp vec2 invHist = pc.params.zw;
                highp vec2 histSize = 1.0 / max(invHist, vec2(1e-5));
                vec3 hist = sampleHistoryCatmullRom5(prevUv, histSize, invHist);
                vec3 clampedHist = toneUnweight(clamp(toneWeight(hist), boxMin, boxMax));

                highp float velPx = length((prevUv - inUv) * histSize);
                float blendWeight = mix(0.84, 0.58, clamp(velPx * 0.04, 0.0, 1.0));
                accum = mix(curr, clampedHist, blendWeight);
            }
        }
    }

    // Quarter-Res Volumetric Smoke & Explosion Fireball Bilateral Composite + Reactive Mask
    vec4 smokeSample = texture(quarterSmokeTex, inUv);
    if (smokeSample.a > 0.002) {
        accum = accum * (1.0 - smokeSample.a) + smokeSample.rgb;
    }

    outColor = vec4(max(accum, vec3(0.0)), isViewmodel ? 1.0 : 0.0);
}
