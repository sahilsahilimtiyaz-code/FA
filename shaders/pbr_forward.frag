#version 450

// FP16 (RelaxedPrecision) default for Mali/Adreno TBDR GPUs (~2x ALU throughput, half register pressure).
// World positions, UVs, shadow projection coords, and frame matrices remain explicit highp.
precision mediump float;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    highp mat4 viewProj;
    highp mat4 preTransform;
    highp mat4 lightViewProj;
    highp mat4 lightViewProjFar;
    highp vec4 cameraPos;             // xyz = pos, w = time
    mediump vec4 sunDir;              // xyz = pre-normalized sun direction, w = sun intensity
    mediump vec4 sunColor;            // rgb = sun tint, w = ambient exposure
    mediump vec4 shCoeffs[4];         // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    highp vec4 shadowParams;          // x = invShadowRes, y = minBias, z = normalBias, w = cascadeSplitDist
    highp vec4 muzzleLightPosRadius;  // xyz = world pos, w = radiusMeters
    mediump vec4 muzzleLightColorInt; // rgb = warm flash color, w = intensity
    highp mat4 viewmodelViewProj;
    highp mat4 invViewProj;
    mediump vec4 inspectParams;       // x = inspectBlend, y = closeUpDetailBoost, z = flashbangBlind, w = stormIntensity
    uvec4 lightingFlags;              // x = activeLightCount, y = csmCascadeCount, z = hasHistory, w = frameParity
    highp mat4 prevViewProj;
    highp mat4 unjitteredInvViewProj;
    mediump vec4 shZH3;               // xyz = normalized dominant SH axis q, w = k2 strength
    highp vec4 temporalParams;        // xy = jitterUV, zw = scopeParallaxXY
} frame;

struct PointLight {
    highp vec4 posRadius;      // xyz = world pos, w = radius
    mediump vec4 colorIntensity; // rgb = color, w = intensity
    mediump vec4 dirCone;      // xyz = spot dir, w = cosOuterCone (<= -1.5 = omni)
};

layout(std430, set = 0, binding = 5) readonly buffer LightBuffer {
    PointLight lights[];
} lightBuf;

layout(set = 0, binding = 2) uniform highp sampler2DArrayShadow shadowMap;
layout(set = 0, binding = 3) uniform mediump samplerCube envCubemap;

layout(std140, set = 1, binding = 0) uniform MaterialUBO {
    mediump vec4 baseColorFactor;
    mediump vec4 mrEmissive;     // x = metallic, y = roughness, z = emissiveStrength, w = alphaCutoff
    mediump vec4 emissiveFactor; // rgb = emissiveColor, w = occlusionStrength (<0 means separate occlusionMap bound)
    mediump vec4 detailParams;   // x = surfaceClass, y = detailStrength, z = edgeWear, w = grainScale
} material;

layout(set = 1, binding = 1) uniform mediump sampler2D albedoMap;
layout(set = 1, binding = 2) uniform mediump sampler2D normalMap;
layout(set = 1, binding = 3) uniform mediump sampler2D mrMap;        // Packed ORM: R=AO, G=Roughness, B=Metallic
layout(set = 1, binding = 4) uniform mediump sampler2D occlusionMap; // Optional fallback only when unpacked AO exists
layout(set = 1, binding = 5) uniform mediump sampler2D emissiveMap;
layout(set = 1, binding = 6) uniform mediump sampler2D lightmapTex;

layout(location = 0) in highp vec3 inWorldPos;
layout(location = 1) in mediump vec3 inNormal;
layout(location = 2) in highp vec2 inUv0;
layout(location = 3) in mediump vec4 inTangent;
layout(location = 4) in highp vec2 inUv1;
layout(location = 5) in highp vec4 inShadowCoord;
layout(location = 6) in mediump vec2 inFlags; // x = useLightmap, y = isViewmodel
layout(location = 7) in highp vec3 inObjPos;
layout(location = 8) in highp vec3 inViewVec;
layout(location = 9) in highp vec4 inShadowCoordFar;

layout(location = 0) out mediump vec4 outColor;

const float PI = 3.14159265;

float fastBreakup2D(highp vec2 p) {
    highp vec2 q = sin(p * vec2(1.73, 2.19) + vec2(0.41, 1.17));
    return 0.5 + 0.5 * (q.x * q.y);
}

float DistributionGGX(float NdotH, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 0.0005);
}

// IW9 Anisotropic GGX (stretched brushed-steel & lathe-barrel specular highlights)
float DistributionGGXAniso(float NdotH, float TdotH, float BdotH, float aT, float aB) {
    float d = (TdotH * TdotH) / max(aT * aT, 0.0004) +
              (BdotH * BdotH) / max(aB * aB, 0.0004) +
              NdotH * NdotH;
    return 1.0 / max(PI * aT * aB * d * d, 0.0005);
}

// IW9 Hallucinated ZH3 (Quadratic Zonal Harmonics, I3D 2024) from L0/L1 bands along dominant axis q
mediump vec3 evalHallucinatedZH3(mediump vec3 N) {
    mediump vec3 sky = frame.shCoeffs[0].rgb;
    mediump vec3 gnd = frame.shCoeffs[1].rgb;
    mediump vec3 hor = frame.shCoeffs[2].rgb;
    mediump float up = N.y * 0.5 + 0.5;
    mediump vec3 l1 = (up < 0.5)
        ? mix(gnd, hor, clamp(up * 2.0, 0.0, 1.0))
        : mix(hor, sky, clamp((up - 0.5) * 2.0, 0.0, 1.0));
    mediump float qDotN = dot(N, normalize(frame.shZH3.xyz));
    mediump float zh3Lobe = (3.0 * qDotN * qDotN - 1.0) * 0.315392 * frame.shZH3.w;
    mediump vec3 zh3Tint = mix(gnd * 0.68, frame.sunColor.rgb * 0.42 + sky * 0.38, clamp(qDotN * 0.5 + 0.5, 0.0, 1.0));
    return max(l1 + zh3Tint * max(zh3Lobe, -0.22), vec3(0.045));
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(float NdotV, float NdotL, float roughness) {
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

vec3 FresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    float f = 1.0 - clamp(cosTheta, 0.0, 1.0);
    float f2 = f * f;
    float f5 = f2 * f2 * f;
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * f5;
}

float SampleCascadePCF9(highp vec4 shadowCoord, float layer, float NdotL, highp vec2 fragCoord, float biasScale) {
    highp vec3 proj = shadowCoord.xyz / max(shadowCoord.w, 0.0001);
    highp vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99 || proj.z > 0.999) {
        return 1.0;
    }

    highp float baseBias = frame.shadowParams.y * biasScale;
    highp float bias = max(baseBias * (1.45 - float(NdotL)), baseBias * 0.30);
    highp float depthRef = proj.z - bias;
    highp vec2 texel = vec2(frame.shadowParams.x) * 1.40;

    highp float ang = fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    highp float ca = cos(ang);
    highp float sa = sin(ang);
    highp mat2 rot = mat2(ca, -sa, sa, ca);

    const highp vec2 kVogel[9] = vec2[9](
        vec2( 0.000,  0.000),
        vec2( 0.333,  0.000),
        vec2(-0.347,  0.345),
        vec2( 0.056, -0.575),
        vec2( 0.427,  0.511),
        vec2(-0.733, -0.141),
        vec2( 0.625, -0.526),
        vec2(-0.184,  0.862),
        vec2(-0.464, -0.822)
    );

    float s = 0.0;
    for (int i = 0; i < 9; ++i) {
        s += texture(shadowMap, vec4(uv + (rot * kVogel[i]) * texel, layer, depthRef));
    }
    return s * (1.0 / 9.0);
}

float SampleCascadePCF4(highp vec4 shadowCoord, float layer, float NdotL, highp vec2 fragCoord, float biasScale) {
    highp vec3 proj = shadowCoord.xyz / max(shadowCoord.w, 0.0001);
    highp vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99 || proj.z > 0.999) {
        return 1.0;
    }

    highp float baseBias = frame.shadowParams.y * biasScale;
    highp float bias = max(baseBias * (1.50 - float(NdotL)), baseBias * 0.35);
    highp float depthRef = proj.z - bias;
    highp vec2 texel = vec2(frame.shadowParams.x) * 1.25;

    highp float ang = fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    highp float ca = cos(ang);
    highp float sa = sin(ang);
    highp mat2 rot = mat2(ca, -sa, sa, ca);

    const highp vec2 kQuad[4] = vec2[4](
        vec2(-0.45, -0.45),
        vec2( 0.45, -0.45),
        vec2(-0.45,  0.45),
        vec2( 0.45,  0.45)
    );

    float s = 0.0;
    for (int i = 0; i < 4; ++i) {
        s += texture(shadowMap, vec4(uv + (rot * kQuad[i]) * texel, layer, depthRef));
    }
    vec2 edgeDist = min(uv, 1.0 - uv);
    float edgeFade = smoothstep(0.01, 0.08, min(edgeDist.x, edgeDist.y));
    return mix(1.0, s * 0.25, edgeFade);
}

// 2-Cascade CSM shadow sampler with smooth blend band between near (0..split) and far (split..85m)
float SampleShadowCSM(highp float viewDist, float NdotL, highp vec2 fragCoord) {
    highp float splitDist = max(float(frame.shadowParams.w), 12.0);
    if (frame.lightingFlags.y < 2u || viewDist < (splitDist - 3.0)) {
        return SampleCascadePCF9(inShadowCoord, 0.0, NdotL, fragCoord, 1.0);
    }
    float farS = SampleCascadePCF4(inShadowCoordFar, 1.0, NdotL, fragCoord, 2.2);
    if (viewDist < splitDist) {
        float nearS = SampleCascadePCF9(inShadowCoord, 0.0, NdotL, fragCoord, 1.0);
        float blend = smoothstep(splitDist - 3.0, splitDist, float(viewDist));
        return mix(nearS, farS, blend);
    }
    return farS;
}

void main() {
    vec4 albedoTex = texture(albedoMap, inUv0);
    vec4 baseColor = albedoTex * material.baseColorFactor;
    if (baseColor.a < material.mrEmissive.w && material.mrEmissive.w > 0.01) {
        discard;
    }

    float surfaceClass = material.detailParams.x;
    float detailStr = material.detailParams.y;
    float edgeWear = material.detailParams.z;
    float grainScale = max(material.detailParams.w, 12.0);
    bool isViewmodel = (inFlags.y > 0.5);

    // Fast path for unlit holographic reticle / luminous optics (surfaceClass == 4)
    if (surfaceClass > 3.5 && surfaceClass < 4.5) {
        vec3 reticleGlow = baseColor.rgb * material.mrEmissive.z;
        outColor = vec4(reticleGlow, 1.0);
        return;
    }

    // Reflective Animated Coastal Ocean Water (surfaceClass == 6): zero extra texture fetches
    if (surfaceClass > 5.5 && surfaceClass < 6.5 && !isViewmodel) {
        highp float distSqW = max(dot(inViewVec, inViewVec), 0.0001);
        highp float invDistW = inversesqrt(distSqW);
        highp float viewDistW = distSqW * invDistW;
        vec3 Vw = vec3(inViewVec * invDistW);
        vec3 Lw = frame.sunDir.xyz;
        highp float t = frame.cameraPos.w;

        // Multi-band analytical coastal swell + capillary ripple normals
        highp vec2 wp = inWorldPos.xz;
        float w1 = sin(wp.x * 0.42 + wp.y * 0.28 + t * 1.85);
        float w2 = cos(wp.x * 0.78 - wp.y * 0.64 + t * 2.40);
        float w3 = sin(wp.x * 1.95 + wp.y * 1.55 - t * 3.10) * 0.45;
        float w4 = cos(wp.x * 3.60 - wp.y * 2.90 + t * 3.90) * 0.25;
        float distDamp = clamp(1.0 - float(viewDistW) / 280.0, 0.20, 1.0);
        vec3 Nw = normalize(vec3((w1 * 0.055 + w3 * 0.040 + w4 * 0.025) * distDamp,
                                 1.0,
                                 (w2 * 0.055 - w3 * 0.035 + w4 * 0.025) * distDamp));

        float NdotVw = max(dot(Nw, Vw), 0.02);
        float NdotLw = max(dot(Nw, Lw), 0.0);
        vec3 Rw = reflect(-Vw, Nw);
        Rw.y = max(Rw.y, 0.03);
        vec3 skyRefl = textureLod(envCubemap, Rw, 0.65).rgb;

        // Schlick Fresnel (water F0 = 0.025) blending coastal turquoise depth with crisp azure sky reflection
        float fresnel = 0.025 + 0.975 * pow(1.0 - NdotVw, 4.5);
        vec3 deepOcean = vec3(0.018, 0.145, 0.245);
        vec3 coastalShallow = vec3(0.045, 0.340, 0.420);
        float sunScatter = pow(max(dot(-Vw, Lw), 0.0), 4.0) * 0.35 + (0.5 + 0.5 * w1) * 0.18;
        vec3 waterBody = mix(deepOcean, coastalShallow, clamp(0.32 + sunScatter + (1.0 - NdotVw) * 0.25, 0.0, 1.0)) *
                         (0.45 + 0.55 * NdotLw) * frame.sunColor.w;

        // Glittering midday coastal sun specular highlights on wave crests
        vec3 Hw = normalize(Vw + Lw);
        float NdotHw = max(dot(Nw, Hw), 0.0);
        float glintTight = pow(NdotHw, 260.0) * 5.2;
        float glintBroad = pow(NdotHw, 36.0) * 0.42;
        vec3 sunSparkle = frame.sunColor.rgb * frame.sunDir.w * (glintTight + glintBroad);

        vec3 waterCol = mix(waterBody, skyRefl * 1.12, clamp(fresnel * 1.05, 0.08, 0.94)) + sunSparkle;

        // Subtle coastal distance sea haze seamlessly merging water into azure horizon
        float seaFogDist = max(float(viewDistW) - 24.0, 0.0);
        float seaFog = clamp(1.0 - exp(-seaFogDist * 0.0034), 0.0, 0.72);
        vec3 seaHazeCol = mix(frame.shCoeffs[3].rgb, vec3(0.56, 0.76, 0.92), 0.40);
        waterCol = mix(waterCol, seaHazeCol, seaFog);

        outColor = vec4(waterCol, 0.0);
        return;
    }

    vec3 ormSample = texture(mrMap, inUv0).rgb;
    float aoTex = ormSample.r;
    float occStrength = abs(material.emissiveFactor.w);
    if (material.emissiveFactor.w < -0.001) {
        aoTex = texture(occlusionMap, inUv0).r;
    }
    float ao = mix(1.0, aoTex, occStrength);

    float metallic = clamp(ormSample.b * material.mrEmissive.x, 0.0, 1.0);
    float roughness = clamp(ormSample.g * material.mrEmissive.y, 0.06, 1.0);

    vec3 Ngeom = normalize(inNormal);
    vec3 T = normalize(inTangent.xyz);
    vec3 B = cross(Ngeom, T) * inTangent.w;

    vec3 nSample = texture(normalMap, inUv0).xyz * 2.0 - 1.0;
    vec3 N = normalize(T * nSample.x + B * nSample.y + Ngeom * nSample.z);

    // Coastal Reflective Ocean Vista (surfaceClass == 6): scrolling dual-layer ripples + sharp sun glitter
    if (surfaceClass > 5.5 && surfaceClass < 6.5 && !isViewmodel) {
        highp vec2 wuv1 = inWorldPos.xz * 0.075 + vec2(frame.cameraPos.w * 0.045, frame.cameraPos.w * 0.028);
        highp vec2 wuv2 = inWorldPos.xz * 0.135 - vec2(frame.cameraPos.w * 0.032, frame.cameraPos.w * 0.052);
        vec3 wn1 = texture(normalMap, wuv1).xyz * 2.0 - 1.0;
        vec3 wn2 = texture(normalMap, wuv2).xyz * 2.0 - 1.0;
        vec3 wN = normalize(vec3((wn1.x + wn2.x) * 0.75, 1.0, (wn1.y + wn2.y) * 0.75));
        N = normalize(mix(Ngeom, wN, 0.85));
        roughness = 0.075;
        metallic = 0.04;
    }

    highp float distSq = max(dot(inViewVec, inViewVec), 0.0001);
    highp float invDist = inversesqrt(distSq);
    highp float viewDist = distSq * invDist;
    vec3 V = vec3(inViewVec * invDist);
    vec3 L = frame.sunDir.xyz;

    // Micro-surface detail, multi-scale tiling breakup & coastal damp puddle speculars
    if (surfaceClass < 0.5 && !isViewmodel) {
        float macroLow = fastBreakup2D(inWorldPos.xz * 0.072 + inWorldPos.y * 0.045);
        float macroMid = fastBreakup2D(inWorldPos.xz * 0.23 - inWorldPos.y * 0.11);
        float verticalDirt = smoothstep(1.9, -1.6, inWorldPos.y) * (1.0 - abs(Ngeom.y));
        float baseSeamGrime = (1.0 - smoothstep(0.0, 0.42, max(inWorldPos.y, 0.0))) * (1.0 - abs(Ngeom.y));
        baseColor.rgb *= mix(0.84, 1.08, macroLow) * mix(0.93, 1.04, macroMid) *
                         (1.0 - verticalDirt * 0.16) * (1.0 - baseSeamGrime * 0.14);
        roughness = clamp(roughness + (macroLow - 0.5) * 0.14 + (macroMid - 0.5) * 0.08 + verticalDirt * 0.06, 0.08, 0.98);
        // Subtle damp tarmac / courtyard rain-puddle specular catchlights on flat decks (Ngeom.y > 0.85)
        if (Ngeom.y > 0.85 && inWorldPos.y > -0.2) {
            float puddleNoise = fastBreakup2D(inWorldPos.xz * 0.14 + vec2(3.1, 7.4));
            float puddleMask = smoothstep(0.68, 0.84, puddleNoise);
            roughness = mix(roughness, 0.16, puddleMask * 0.88);
            baseColor.rgb *= mix(1.0, 0.74, puddleMask);
        }
    } else if (!isViewmodel && surfaceClass > 0.5 && surfaceClass < 1.5) {
        // Subtle world-scale grime & weather streaks on metal containers, steel beams & facades
        float macroMetal = fastBreakup2D(inWorldPos.xz * 0.12 + vec2(inWorldPos.y * 0.09, -inWorldPos.y * 0.06));
        baseColor.rgb *= mix(0.86, 1.05, macroMetal);
        roughness = clamp(roughness + (0.5 - macroMetal) * 0.12, 0.07, 0.94);
    } else if (detailStr > 0.001) {
        highp vec2 grainCoord = (inObjPos.xz + vec2(inObjPos.y * 0.73, -inObjPos.y * 0.41)) * grainScale;
        float grain = fastBreakup2D(grainCoord);

        float inspectCloseUp = isViewmodel ? clamp(frame.inspectParams.x, 0.0, 1.0) : 0.0;
        if (surfaceClass < 1.5) {
            // Subtle machined wear tint (no chalk-grey diffuse wash on gunmetals)
            float nDotV = max(dot(N, V), 0.04);
            float geoOpacity = clamp((1.0 - nDotV) / (nDotV + 0.35), 0.0, 1.0);
            float edgeMask = pow(geoOpacity, 1.85) * edgeWear * (1.0 + 0.45 * inspectCloseUp);
            float scratch = fastBreakup2D(vec2(grainCoord.x * 2.8, grainCoord.y * 0.45));
            float scratchHighlight = smoothstep(0.80, 0.97, scratch) * (0.24 + 0.36 * inspectCloseUp) * edgeWear;
            baseColor.rgb = mix(baseColor.rgb * (0.95 + 0.08 * grain),
                                baseColor.rgb * 1.28 + vec3(0.045),
                                clamp(edgeMask * 0.24 + scratchHighlight * 0.28, 0.0, 0.36));
            metallic = clamp(metallic + edgeMask * 0.10 + scratchHighlight * 0.12, 0.0, 1.0);
            roughness = clamp(roughness + (grain - 0.5) * 0.08 - edgeMask * 0.14 - scratchHighlight * 0.14, 0.09, 0.85);
        } else if (surfaceClass < 2.5) {
            float stipple = fastBreakup2D(grainCoord * 2.2);
            float microPore = mix(grain, stipple, 0.45 + 0.35 * inspectCloseUp);
            baseColor.rgb *= (0.91 + 0.16 * microPore);
            roughness = clamp(roughness + (0.5 - microPore) * (0.12 + 0.08 * inspectCloseUp), 0.44, 0.96);
        } else if (surfaceClass < 3.5) {
            float weave = sin(grainCoord.x * 1.4) * sin(grainCoord.y * 1.4);
            baseColor.rgb *= (0.93 + 0.09 * weave);
            roughness = clamp(roughness + 0.06 * weave, 0.62, 0.98);
        } else {
            roughness = clamp(roughness + (grain - 0.5) * 0.06, 0.10, 0.38);
        }
    }

    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001);
    float NdotL = max(dot(N, L), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    // Specular anti-aliasing
    vec3 dndu = dFdx(N);
    vec3 dndv = dFdy(N);
    float variance = dot(dndu, dndu) + dot(dndv, dndv);
    float specRoughness = clamp(sqrt(roughness * roughness + min(variance * 0.45, 0.16)), 0.06, 1.0);

    vec3 F0 = mix(vec3(0.04), baseColor.rgb, metallic);
    float dfgApprox = clamp(1.0 - specRoughness * 0.48 * (1.0 - NdotV * 0.5), 0.38, 1.0);
    vec3 energyComp = 1.0 + F0 * (1.0 / dfgApprox - 1.0);

    float D = (isViewmodel && surfaceClass > 0.5 && surfaceClass < 1.5)
        ? DistributionGGXAniso(NdotH, dot(T, H), dot(B, H), max(specRoughness * 1.42, 0.04), max(specRoughness * 0.66, 0.04))
        : DistributionGGX(NdotH, specRoughness);
    float G = GeometrySmith(NdotV, NdotL, specRoughness);
    vec3 F = FresnelSchlickRoughness(HdotV, F0, specRoughness);

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 specular = ((D * G * F) / max(4.0 * NdotV * NdotL, 0.001)) * energyComp;

    if (isViewmodel && surfaceClass > 0.5 && surfaceClass < 1.5 && metallic > 0.25) {
        // IW9 Beer-Lambert oiled lacquer clearcoat gated smoothly by glossiness (matte surfaces stay deep & non-ashy)
        float coatWeight = (1.0 - smoothstep(0.28, 0.68, specRoughness)) * clamp(metallic, 0.25, 1.0);
        float Dcc = DistributionGGX(NdotH, 0.12);
        float Fcc = 0.04 + 0.96 * pow(1.0 - HdotV, 5.0);
        vec3 coatTrans = exp(-vec3(0.03, 0.035, 0.045) * (0.22 / max(NdotV, 0.14) + 0.22 / max(NdotL, 0.14)));
        vec3 irid = 0.5 + 0.5 * cos(6.28318 * (vec3(0.0, 0.33, 0.67) + NdotV * 0.90));
        specular = specular * mix(vec3(1.0), coatTrans, coatWeight) +
                   vec3(Dcc * Fcc * 0.075 * coatWeight) * mix(vec3(1.0), irid, 0.14 * edgeWear);
    }

    float shadow = isViewmodel ? 1.0 : SampleShadowCSM(viewDist, NdotL, gl_FragCoord.xy);
    float contactAo = isViewmodel ? 1.0 : mix(0.92, 1.0, smoothstep(0.0, 0.45, inWorldPos.y));

    float wrapNdotL = NdotL;
    vec3 warmHandTint = vec3(1.0);
    if (isViewmodel && (surfaceClass < 0.5 || (surfaceClass > 2.5 && surfaceClass < 3.5))) {
        wrapNdotL = max((dot(N, L) + 0.22) / 1.22, 0.0);
        // Slightly warm-shaded tactical hands/sleeves under midday coastal sun
        warmHandTint = vec3(1.06, 0.99, 0.93);
    }
    vec3 directSun = (kD * baseColor.rgb * warmHandTint / PI * wrapNdotL + specular * NdotL) *
                     frame.sunColor.rgb * frame.sunDir.w * shadow;

    // Multi-Light Dynamic Lighting Pass (muzzle flashes, explosions, bot gunfire, POI beacons, tactical lights)
    vec3 dynamicLights = vec3(0.0);
    uint lightCount = min(frame.lightingFlags.x, 64u);
    vec3 diffuseAlbedo = kD * baseColor.rgb / PI;
    for (uint li = 0u; li < lightCount; ++li) {
        PointLight pl = lightBuf.lights[li];
        highp vec3 toL = pl.posRadius.xyz - inWorldPos;
        highp float r = max(float(pl.posRadius.w), 0.25);
        highp float d2 = dot(toL, toL);
        if (d2 >= r * r) {
            continue;
        }
        highp float dist = sqrt(max(d2, 0.002));
        vec3 Ll = vec3(toL / dist);
        float lNdotL = max(dot(N, Ll), 0.0);
        if (lNdotL <= 0.001) {
            continue;
        }

        float atten = clamp(1.0 - float(dist / r), 0.0, 1.0);
        atten = (atten * atten) / (1.0 + float(d2) * 0.45);

        // Optional spotlight cone factor
        if (pl.dirCone.w > -1.2) {
            float spotCos = dot(-Ll, pl.dirCone.xyz);
            float cone = smoothstep(pl.dirCone.w, min(pl.dirCone.w + 0.18, 0.999), spotCos);
            atten *= cone;
        }
        if (atten <= 0.001) {
            continue;
        }

        vec3 Hl = normalize(V + Ll);
        float lD = DistributionGGX(max(dot(N, Hl), 0.0), specRoughness);
        vec3 lF = FresnelSchlickRoughness(max(dot(Hl, V), 0.0), F0, specRoughness);
        vec3 lSpec = (lD * 0.28 * lF) * energyComp;
        dynamicLights += (diffuseAlbedo + lSpec) * pl.colorIntensity.rgb * pl.colorIntensity.w * lNdotL * atten;
    }

    // IBL Diffuse & Specular with IW9 Hallucinated ZH3 directional bounce
    vec3 F_ibl = FresnelSchlickRoughness(NdotV, F0, specRoughness);
    vec3 kD_ibl = (vec3(1.0) - F_ibl) * (1.0 - metallic);

    vec3 zh3Irradiance = evalHallucinatedZH3(N);
    vec3 envDiffuse = mix(textureLod(envCubemap, N, 4.0).rgb, zh3Irradiance, 0.55) * 0.68;

    vec3 R = reflect(-V, N);
    float envMip = specRoughness * 4.0;
    vec3 envSpec = textureLod(envCubemap, R, envMip).rgb * energyComp;

    float roughGrazingDamp = isViewmodel ? mix(1.0, 0.42 + 0.58 * NdotV, smoothstep(0.28, 0.78, specRoughness)) : 1.0;
    float envBrdfScale = (1.0 - specRoughness * 0.52);
    float inspectIblBoost = isViewmodel ? (1.0 + 0.26 * clamp(frame.inspectParams.x, 0.0, 1.0)) : 1.0;
    float specBoost = isViewmodel ? ((0.88 + 0.26 * metallic) * roughGrazingDamp * inspectIblBoost) : 0.96;

    vec3 lightmapBounce = vec3(1.0);
    if (inFlags.x > 0.5 && !isViewmodel) {
        lightmapBounce = texture(lightmapTex, inUv1).rgb;
    }

    // Calibrated directional relief (warm coastal sun vs cool shaded interior ambient fill)
    float vmCavity = isViewmodel ? mix(0.72, 1.0, clamp(N.y * 0.5 + 0.5, 0.0, 1.0)) : 1.0;
    float shadowAmbientLift = isViewmodel ? 1.0 : mix(0.80, 1.0, shadow);
    vec3 shadowCoolTint = mix(vec3(0.74, 0.86, 1.08), vec3(1.0), shadow);
    float specularOcclusion = clamp(pow(NdotV + ao, exp2(-16.0 * specRoughness - 1.0)) - 1.0 + ao, 0.18, 1.0);
    // Crisp viewmodel grazing edge rim so dark black gunmetal receivers (Uzi, M5K) show sleek beveled silhouettes
    vec3 vmEdgeLift = isViewmodel ? (vec3(0.18, 0.24, 0.34) * pow(1.0 - NdotV, 3.2) * (0.35 + 0.65 * clamp(N.y * 0.5 + 0.5, 0.0, 1.0))) : vec3(0.0);
    vec3 wetSkyBoost = (!isViewmodel && specRoughness < 0.32) ? envSpec * 0.25 : vec3(0.0);
    vec3 ambient = (kD_ibl * baseColor.rgb * envDiffuse * lightmapBounce * shadowCoolTint * ao +
                    F_ibl * (envSpec + wetSkyBoost) * envBrdfScale * specBoost * specularOcclusion + vmEdgeLift) *
                   contactAo * shadowAmbientLift * vmCavity * frame.sunColor.w;

    vec3 emissive = vec3(0.0);
    if (material.mrEmissive.z > 0.001 && dot(material.emissiveFactor.rgb, material.emissiveFactor.rgb) > 0.0001) {
        emissive = texture(emissiveMap, inUv0).rgb * material.emissiveFactor.rgb * material.mrEmissive.z;
    }

    vec3 color = directSun + dynamicLights + ambient + emissive;

    // Height-Attenuated Coastal Distance Haze (clear near/mid combat readability, azure haze over far structures/water)
    if (!isViewmodel) {
        float fogDist = max(float(viewDist) - 26.0, 0.0);
        float heightFalloff = exp(-max(inWorldPos.y, 0.0) * 0.060);
        float baseDensity = (frame.shCoeffs[3].w > 0.0005 && frame.shCoeffs[3].w < 0.1)
            ? float(frame.shCoeffs[3].w) * 0.36
            : 0.0022;
        float fogDensity = baseDensity + 0.0016 * heightFalloff;
        float fogFactor = clamp(1.0 - exp(-fogDist * fogDensity), 0.0, 0.68);
        float sunForward = pow(max(dot(-V, L), 0.0), 6.0);
        float sunHaloWide = pow(max(dot(-V, L), 0.0), 2.0);
        vec3 aerialBlue = mix(frame.shCoeffs[3].rgb, vec3(0.54, 0.75, 0.93), 0.28);
        vec3 fogColor = mix(aerialBlue, vec3(1.00, 0.94, 0.82), sunForward * 0.40 + sunHaloWide * 0.12);
        color = mix(color, fogColor, fogFactor);
    }

    outColor = vec4(color, isViewmodel ? 1.0 : 0.0);
}
