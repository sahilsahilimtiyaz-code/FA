#version 450

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in float inMode;
layout(location = 3) in vec3 inWorldPos;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;
    mat4 preTransform;
    mat4 lightViewProj;
    mat4 lightViewProjFar;
    vec4 cameraPos;
    vec4 sunDir;
    vec4 sunColor;
    vec4 shCoeffs[4];
    vec4 shadowParams;
    vec4 muzzleLightPosRadius;
    vec4 muzzleLightColorInt;
    mat4 viewmodelViewProj;
    mat4 invViewProj;
    vec4 inspectParams;
    uvec4 lightingFlags;
    mat4 prevViewProj;
    mat4 unjitteredInvViewProj;
    vec4 shZH3;
    vec4 temporalParams;
} frame;

struct PointLight {
    vec4 posRadius;
    vec4 colorIntensity;
    vec4 dirCone;
};

layout(std430, set = 0, binding = 5) readonly buffer LightBuffer {
    PointLight lights[];
} lightBuf;

layout(set = 1, binding = 0) uniform highp sampler2D worldDepthTex;

layout(location = 0) out vec4 outColor;

float hash21p(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float noise2p(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21p(i), hash21p(i + vec2(1.0, 0.0)), u.x),
               mix(hash21p(i + vec2(0.0, 1.0)), hash21p(i + vec2(1.0, 1.0)), u.x), u.y);
}

float smokeFbm(vec2 p) {
    float v = 0.0;
    float a = 0.54;
    const mat2 r = mat2(0.8, -0.6, 0.6, 0.8);
    for (int i = 0; i < 4; ++i) {
        v += a * noise2p(p);
        p = r * (p * 2.12) + vec2(5.2, 9.1);
        a *= 0.50;
    }
    return v;
}

void main() {
    vec2 p = inUv * 2.0 - 1.0;
    float r = length(p);
    if (r > 1.0) {
        discard;
    }

    // Soft depth occlusion against stored world depth when rendering quarter-res smoke/fireballs
    float softDepthFade = 1.0;
    if (inMode < 0.5 || inMode > 1.5) {
        vec4 clipPos = frame.viewProj * vec4(inWorldPos, 1.0);
        if (clipPos.w > 0.01) {
            vec2 screenUv = (clipPos.xy / clipPos.w) * 0.5 + 0.5;
            float fragNdcZ = clamp(clipPos.z / clipPos.w, 0.0, 1.0);
            float rawSceneD = texture(worldDepthTex, clamp(screenUv, vec2(0.002), vec2(0.998))).r;
            if (rawSceneD < 0.999) {
                float sceneNdcZ = clamp((rawSceneD - 0.10) / 0.90, 0.0, 1.0);
                softDepthFade = clamp((sceneNdcZ - fragNdcZ) * 48.0 + 0.35, 0.0, 1.0);
                if (fragNdcZ > sceneNdcZ + 0.006 && rawSceneD >= 0.095) {
                    discard;
                }
            }
        }
    }

    if (inMode > 1.5) {
        // Explosion fireball / plasma core (mode = 2): hot turbulent emissive blast
        float ang = atan(p.y, p.x);
        float t = frame.cameraPos.w * 7.5;
        float turb = 0.80 + 0.14 * sin(ang * 4.0 + t + inWorldPos.x * 3.0)
                          + 0.08 * cos(ang * 7.0 - t * 1.3 + inWorldPos.z * 3.0);
        float radial = clamp(1.0 - r / max(turb, 0.25), 0.0, 1.0);
        float core = pow(radial, 2.2);
        vec3 fireCol = mix(vec3(1.15, 0.28, 0.04), vec3(2.8, 1.85, 0.65), core);
        outColor = vec4(fireCol * inColor.rgb, clamp(radial * inColor.a * softDepthFade, 0.0, 0.96));
        return;
    }

    if (inMode > 0.5) {
        // Bullet-hole crater or scorch decal (mode = 1)
        float ang = atan(p.y, p.x);
        float jag = 0.08 * sin(ang * 5.0) + 0.05 * cos(ang * 9.0 + 1.2);
        float jr = r + jag;

        float core = 1.0 - smoothstep(0.18, 0.38, jr);
        float chipRing = smoothstep(0.24, 0.42, jr) * (1.0 - smoothstep(0.46, 0.72, jr));
        float scorch = (1.0 - smoothstep(0.38, 0.96, r)) * 0.45;

        float alpha = clamp(max(core * 0.96, max(chipRing * 0.72, scorch)), 0.0, 1.0) * inColor.a;
        vec3 dustCol = inColor.rgb * 1.85 + vec3(0.08, 0.075, 0.068);
        vec3 scorchCol = inColor.rgb * 0.35;
        vec3 coreCol = vec3(0.008, 0.008, 0.010);
        vec3 col = mix(scorchCol, dustCol, chipRing);
        col = mix(col, coreCol, core);
        outColor = vec4(col, alpha);
    } else {
        // Warzone-PC realistic volumetric gunsmoke curl & propellant plume (mode = 0)
        float seed = fract(sin(dot(floor(inWorldPos.xy * 13.0), vec2(12.9898, 78.233))) * 43758.5453) * 6.28318;
        float cR = cos(seed), sR = sin(seed);
        vec2 pr = vec2(cR * p.x - sR * p.y, sR * p.x + cR * p.y);
        float tPhase = frame.cameraPos.w * 1.45;

        // Domain-warped 4-octave FBM curl breakup for wispy organic smoke tendrils
        vec2 nUv = pr * 1.75 + vec2(seed * 0.7, -tPhase * 0.35);
        vec2 curl = vec2(smokeFbm(nUv + vec2(1.4, 3.2)) - 0.5,
                         smokeFbm(nUv + vec2(6.8, 1.9)) - 0.5) * 0.48;
        float billowN = smokeFbm(nUv * 1.65 + curl);
        float fineWisp = smokeFbm(nUv * 3.6 - curl * 1.2);

        float edgeWarp = clamp(1.0 - length(p + curl * 0.55) / (0.64 + billowN * 0.44), 0.0, 1.0);
        float density = pow(edgeWarp, 1.35) * mix(0.45, 1.25, billowN) * mix(0.70, 1.18, fineWisp);
        // Hollow wispy ring structure so smoke never looks like a solid opaque blob
        density = clamp(density * 1.28, 0.0, 1.0);

        float topScatter = clamp(p.y * 0.45 + 0.58, 0.24, 1.15);
        vec3 skyAmb = mix(frame.shCoeffs[1].rgb, frame.shCoeffs[0].rgb, 0.72) * 0.85;
        vec3 sunLit = frame.sunColor.rgb * (0.68 * topScatter);
        // Sunlit warm top rim scatter through thin vapor edges
        vec3 smokeLit = inColor.rgb * (skyAmb + sunLit + vec3(0.08, 0.09, 0.11) * (1.0 - edgeWarp));

        // Hot muzzle-flash scatter illuminating early cordite smoke near barrel tip
        if (frame.muzzleLightColorInt.w > 0.01) {
            float mDist = length(inWorldPos - frame.muzzleLightPosRadius.xyz);
            float mRad = max(frame.muzzleLightPosRadius.w * 0.55, 0.35);
            float mAtt = clamp(1.0 - mDist / mRad, 0.0, 1.0);
            smokeLit += frame.muzzleLightColorInt.rgb * (mAtt * mAtt * frame.muzzleLightColorInt.w * 0.52);
        }

        uint lightCount = min(frame.lightingFlags.x, 16u);
        for (uint li = 0u; li < lightCount; ++li) {
            vec3 lPos = lightBuf.lights[li].posRadius.xyz;
            float lRad = max(lightBuf.lights[li].posRadius.w, 0.05);
            float lDist = length(lPos - inWorldPos);
            if (lDist < lRad) {
                float u = 1.0 - (lDist / lRad);
                float atten = (u * u) / (1.0 + lDist * lDist * 0.35);
                smokeLit += inColor.rgb * lightBuf.lights[li].colorIntensity.rgb * (atten * lightBuf.lights[li].colorIntensity.w * 0.65);
            }
        }

        float finalAlpha = clamp(density * inColor.a * softDepthFade, 0.0, 0.62);
        outColor = vec4(smokeLit, finalAlpha);
    }
}
