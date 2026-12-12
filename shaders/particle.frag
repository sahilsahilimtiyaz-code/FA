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
        // Tactical smoke plume & muzzle gas curl (mode = 0), dynamically lit by Sun + LightBuffer
        float angle = atan(p.y, p.x);
        float tPhase = frame.cameraPos.w * 1.85;
        vec2 swirl = vec2(
            sin(p.y * 4.4 + inWorldPos.x * 7.0 + tPhase) * 0.16,
            cos(p.x * 4.1 - inWorldPos.z * 7.6 - tPhase * 0.85) * 0.16);
        float warpedR = length(p + swirl);
        float wisp = 0.68 + 0.16 * sin(angle * 3.0 + inWorldPos.x * 8.5 + tPhase * 0.7)
                          + 0.10 * cos(angle * 5.0 - inWorldPos.z * 11.0 - tPhase)
                          + 0.06 * sin(angle * 7.0 + inWorldPos.y * 12.5);
        float radial = clamp(1.0 - warpedR / max(wisp, 0.22), 0.0, 1.0);
        float billow = 0.72 + 0.28 * sin(p.x * 6.0 + inWorldPos.z * 9.5) * cos(p.y * 6.0 - inWorldPos.x * 9.5);
        float feather = pow(radial * radial * (3.0 - 2.0 * radial), 1.35) * billow;

        float topScatter = clamp(p.y * 0.5 + 0.55, 0.25, 1.15);
        vec3 skyAmb = mix(frame.shCoeffs[1].rgb, frame.shCoeffs[0].rgb, 0.72) * 0.88;
        vec3 sunLit = frame.sunColor.rgb * (0.62 * topScatter);
        vec3 smokeLit = inColor.rgb * (skyAmb + sunLit);

        // Multi-light volumetric scatter from muzzle flashes & explosions
        uint lightCount = min(frame.lightingFlags.x, 16u);
        for (uint li = 0u; li < lightCount; ++li) {
            PointLight pl = lightBuf.lights[li];
            vec3 dVec = pl.posRadius.xyz - inWorldPos;
            float rad = max(pl.posRadius.w, 0.5);
            float d2 = dot(dVec, dVec);
            if (d2 < rad * rad) {
                float dist = sqrt(max(d2, 0.01));
                float att = clamp(1.0 - dist / rad, 0.0, 1.0);
                att = (att * att) / (1.0 + d2 * 1.4);
                smokeLit += pl.colorIntensity.rgb * (pl.colorIntensity.w * att * 0.42);
            }
        }

        outColor = vec4(smokeLit, clamp(inColor.a * feather * softDepthFade, 0.0, 0.88));
    }
}
