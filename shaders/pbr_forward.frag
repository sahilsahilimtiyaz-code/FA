#version 450

// FP16 (RelaxedPrecision) default for Mali/Adreno TBDR GPUs (~2x ALU throughput, half register pressure).
// World positions, UVs, shadow projection coords, and frame matrices remain explicit highp.
precision mediump float;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    highp mat4 viewProj;
    highp mat4 preTransform;
    highp mat4 lightViewProj;
    highp vec4 cameraPos;             // xyz = pos, w = time
    mediump vec4 sunDir;              // xyz = pre-normalized sun direction, w = sun intensity
    mediump vec4 sunColor;            // rgb = sun tint, w = ambient exposure
    mediump vec4 shCoeffs[4];         // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    highp vec4 shadowParams;          // x = invShadowRes, y = minBias, z = normalBias, w = outputSrgbEncode
    highp vec4 muzzleLightPosRadius;  // xyz = world pos, w = radiusMeters
    mediump vec4 muzzleLightColorInt; // rgb = warm flash color, w = intensity
    highp mat4 viewmodelViewProj;
    highp mat4 invViewProj;
    mediump vec4 inspectParams;       // x = inspectBlend (0..1), y = closeUpDetailBoost, z = 0, w = 0
} frame;

layout(set = 0, binding = 2) uniform highp sampler2DShadow shadowMap;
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

layout(location = 0) out mediump vec4 outColor;

const float PI = 3.14159265;

// Cheap FP16-safe procedural breakup (replaces multi-octave highp valueNoise loops on mobile)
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

// 4-tap rotated PCF shadow filter (26.56-deg rotated kernel — crisp shadows at 4 taps instead of 5-16)
float SampleShadowPCF4(highp vec4 shadowCoord, float NdotL) {
    highp vec3 proj = shadowCoord.xyz / max(shadowCoord.w, 0.0001);
    highp vec2 uv = proj.xy * 0.5 + 0.5;
    if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99 || proj.z > 0.999) {
        return 1.0;
    }

    highp float bias = max(frame.shadowParams.y * (1.5 - float(NdotL)), frame.shadowParams.y * 0.35);
    highp float depthRef = proj.z - bias;
    highp vec2 texel = vec2(frame.shadowParams.x);

    const highp vec2 kOff0 = vec2( 0.894,  0.447);
    const highp vec2 kOff1 = vec2(-0.447,  0.894);
    const highp vec2 kOff2 = vec2(-0.894, -0.447);
    const highp vec2 kOff3 = vec2( 0.447, -0.894);
    float s = 0.0;
    s += texture(shadowMap, vec3(uv + texel * kOff0, depthRef));
    s += texture(shadowMap, vec3(uv + texel * kOff1, depthRef));
    s += texture(shadowMap, vec3(uv + texel * kOff2, depthRef));
    s += texture(shadowMap, vec3(uv + texel * kOff3, depthRef));
    float shadow = s * 0.25;

    // Smoothly fade shadow out near the 45m orthographic cascade edge to avoid a hard border seam
    vec2 edgeDist = min(uv, 1.0 - uv);
    float edgeFade = smoothstep(0.01, 0.09, min(edgeDist.x, edgeDist.y));
    return mix(1.0, shadow, edgeFade);
}

void main() {
    // 1. Primary Albedo Fetch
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

    // 2. Packed ORM Fetch (R = AO, G = Roughness, B = Metallic) — 1 texture fetch instead of 2
    vec3 ormSample = texture(mrMap, inUv0).rgb;
    float aoTex = ormSample.r;
    float occStrength = abs(material.emissiveFactor.w);
    if (material.emissiveFactor.w < -0.001) {
        // Only fetch separate occlusionMap when an asset explicitly uses an unpacked AO texture
        aoTex = texture(occlusionMap, inUv0).r;
    }
    float ao = mix(1.0, aoTex, occStrength);

    float metallic = clamp(ormSample.b * material.mrEmissive.x, 0.0, 1.0);
    float roughness = clamp(ormSample.g * material.mrEmissive.y, 0.06, 1.0);

    // 3. Normal Map Fetch + Tangent-Space Basis (pre-orthogonalized in vertex shader)
    vec3 Ngeom = normalize(inNormal);
    vec3 T = normalize(inTangent.xyz);
    vec3 B = cross(Ngeom, T) * inTangent.w;

    vec3 nSample = texture(normalMap, inUv0).xyz * 2.0 - 1.0;
    vec3 N = normalize(T * nSample.x + B * nSample.y + Ngeom * nSample.z);

    // Compute view direction V and distance from vertex-interpolated view vector in a single sqrt
    highp float distSq = max(dot(inViewVec, inViewVec), 0.0001);
    highp float invDist = inversesqrt(distSq);
    highp float viewDist = distSq * invDist;
    vec3 V = vec3(inViewVec * invDist);
    // Sun direction is already unit-length from CPU UBO
    vec3 L = frame.sunDir.xyz;

    // Lightweight FP16 surface micro-detail (replaces heavy per-pixel noise loops)
    if (surfaceClass < 0.5 && !isViewmodel) {
        float macro = fastBreakup2D(inWorldPos.xz * 0.085 + inWorldPos.y * 0.06);
        float verticalDirt = smoothstep(2.4, 0.0, inWorldPos.y) * (1.0 - abs(Ngeom.y));
        baseColor.rgb *= mix(0.92, 1.05, macro) * (1.0 - verticalDirt * 0.14);
        roughness = clamp(roughness + (macro - 0.5) * 0.10 + verticalDirt * 0.07, 0.08, 0.98);
    } else if (detailStr > 0.001) {
        highp vec2 grainCoord = (inObjPos.xz + vec2(inObjPos.y * 0.73, -inObjPos.y * 0.41)) * grainScale;
        float grain = fastBreakup2D(grainCoord);

        float inspectCloseUp = isViewmodel ? clamp(frame.inspectParams.x, 0.0, 1.0) : 0.0;
        if (surfaceClass < 1.5) {
            // Gunmetal / anodized receiver: crisp brushed sheen + high-res close-up edge scratches
            float edgeMask = pow(1.0 - max(dot(N, V), 0.0), 2.5) * edgeWear * (1.0 + 0.55 * inspectCloseUp);
            float scratch = fastBreakup2D(vec2(grainCoord.x * 2.8, grainCoord.y * 0.45));
            float scratchHighlight = smoothstep(0.76, 0.96, scratch) * (0.28 + 0.45 * inspectCloseUp) * edgeWear;
            baseColor.rgb = mix(baseColor.rgb * (0.94 + 0.10 * grain), vec3(0.46, 0.49, 0.53), clamp(edgeMask * 0.52 + scratchHighlight * 0.42, 0.0, 0.78));
            metallic = clamp(metallic + edgeMask * 0.18 + scratchHighlight * 0.16, 0.0, 1.0);
            roughness = clamp(roughness + (grain - 0.5) * 0.09 - edgeMask * 0.15 - scratchHighlight * 0.14, 0.10, 0.85);
        } else if (surfaceClass < 2.5) {
            // Matte tactical polymer grip with crisp close-up stippling
            float stipple = fastBreakup2D(grainCoord * 2.2);
            float microPore = mix(grain, stipple, 0.45 + 0.35 * inspectCloseUp);
            baseColor.rgb *= (0.91 + 0.16 * microPore);
            roughness = clamp(roughness + (0.5 - microPore) * (0.12 + 0.08 * inspectCloseUp), 0.44, 0.96);
        } else if (surfaceClass < 3.5) {
            // Tactical glove / fabric weave
            float weave = sin(grainCoord.x * 1.4) * sin(grainCoord.y * 1.4);
            baseColor.rgb *= (0.93 + 0.09 * weave);
            roughness = clamp(roughness + 0.06 * weave, 0.62, 0.98);
        } else {
            // Ejected brass casing / exposed magazine brass rounds
            roughness = clamp(roughness + (grain - 0.5) * 0.06, 0.10, 0.38);
        }
    }

    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001);
    float NdotL = max(dot(N, L), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    // Specular anti-aliasing on far grazing surfaces to suppress aliasing shimmer
    vec3 dndu = dFdx(N);
    vec3 dndv = dFdy(N);
    float variance = dot(dndu, dndu) + dot(dndv, dndv);
    float specRoughness = clamp(sqrt(roughness * roughness + min(variance * 0.45, 0.16)), 0.06, 1.0);

    vec3 F0 = mix(vec3(0.04), baseColor.rgb, metallic);

    // Direct directional sunlight (Cook-Torrance GGX)
    float D = DistributionGGX(NdotH, specRoughness);
    float G = GeometrySmith(NdotV, NdotL, specRoughness);
    vec3 F = FresnelSchlickRoughness(HdotV, F0, specRoughness);

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 0.001);

    float shadow = isViewmodel ? 1.0 : SampleShadowPCF4(inShadowCoord, NdotL);
    vec3 directSun = (kD * baseColor.rgb / PI + specular) * frame.sunColor.rgb * frame.sunDir.w * NdotL * shadow;

    // Dynamic Muzzle Flash Point Light (illuminates 1P weapon, hands & nearby walls when firing)
    vec3 muzzleDirect = vec3(0.0);
    if (frame.muzzleLightColorInt.w > 0.01) {
        vec3 toMuzzle = vec3(frame.muzzleLightPosRadius.xyz - inWorldPos);
        float mDistSq = max(dot(toMuzzle, toMuzzle), 0.015);
        float invRadius = 1.0 / max(float(frame.muzzleLightPosRadius.w), 0.5);
        float mDist = sqrt(mDistSq);
        float mAtten = max(1.0 - mDist * invRadius, 0.0);
        mAtten = (mAtten * mAtten) / (1.0 + mDistSq * 2.0);
        if (mAtten > 0.001) {
            vec3 Lm = toMuzzle / mDist;
            float mNdotL = max(dot(N, Lm), 0.0);
            vec3 Hm = normalize(V + Lm);
            float mD = DistributionGGX(max(dot(N, Hm), 0.0), specRoughness);
            vec3 mSpec = (mD * 0.25 * F0);
            muzzleDirect = (kD * baseColor.rgb / PI + mSpec) *
                           frame.muzzleLightColorInt.rgb * frame.muzzleLightColorInt.w * mNdotL * mAtten;
        }
    }

    // Pre-filtered Outdoor HDRI Cubemap IBL for Metal, Optics Glass & Diffuse Bounce
    vec3 F_ibl = FresnelSchlickRoughness(NdotV, F0, specRoughness);
    vec3 kD_ibl = (vec3(1.0) - F_ibl) * (1.0 - metallic);

    // Pre-filtered diffuse sky/ground irradiance from coarsest cubemap mip + hemisphere SH fill
    vec3 hemiIrradiance = mix(frame.shCoeffs[1].rgb, frame.shCoeffs[0].rgb, N.y * 0.5 + 0.5);
    vec3 envDiffuse = textureLod(envCubemap, N, 4.0).rgb * 0.62 + hemiIrradiance * 0.38;

    // Specular environment reflection along reflect(-V, N) — crisp sky & horizon reflections on rifle metal & holo glass
    vec3 R = reflect(-V, N);
    float envMip = specRoughness * 4.0;
    vec3 envSpec = textureLod(envCubemap, R, envMip).rgb;

    float envBrdfScale = (1.0 - specRoughness * 0.55);
    float inspectIblBoost = isViewmodel ? (1.0 + 0.34 * clamp(frame.inspectParams.x, 0.0, 1.0)) : 1.0;
    float specBoost = isViewmodel ? ((1.14 + 0.32 * metallic) * inspectIblBoost) : 0.96;

    // Baked AO lightmap bounce for static structures
    vec3 lightmapBounce = vec3(1.0);
    if (inFlags.x > 0.5 && !isViewmodel) {
        lightmapBounce = texture(lightmapTex, inUv1).rgb;
    }

    // Gritty Warzone shadow depth: slightly deeper ambient in shadow pockets so sunlight pops cleanly
    float shadowAmbientLift = mix(0.84, 1.0, shadow);
    vec3 ambient = (kD_ibl * baseColor.rgb * envDiffuse * lightmapBounce +
                    F_ibl * envSpec * envBrdfScale * specBoost) * ao * shadowAmbientLift * frame.sunColor.w;

    // Conditional Emissive Fetch (skipped on 99% of scene surfaces — saves bandwidth on mobile GPUs)
    vec3 emissive = vec3(0.0);
    if (material.mrEmissive.z > 0.001 && dot(material.emissiveFactor.rgb, material.emissiveFactor.rgb) > 0.0001) {
        emissive = texture(emissiveMap, inUv0).rgb * material.emissiveFactor.rgb * material.mrEmissive.z;
    }

    vec3 color = directSun + muzzleDirect + ambient + emissive;

    // Exponential Distance Fog (zero extra pass cost — Warzone atmospheric depth & horizon blend)
    if (!isViewmodel) {
        float fogDist = max(float(viewDist) - 22.0, 0.0);
        float fogFactor = clamp(1.0 - exp(-fogDist * 0.0044), 0.0, 0.72);
        float sunForward = pow(max(dot(-V, L), 0.0), 5.0);
        vec3 fogColor = mix(frame.shCoeffs[3].rgb, vec3(0.84, 0.77, 0.65), sunForward * 0.42);
        color = mix(color, fogColor, fogFactor);
    }

    // Write pixel-exact viewmodel mask into HDR alpha (1.0 = weapon/hands stay razor-sharp, 0.0 = world blurs in inspect DoF)
    outColor = vec4(color, isViewmodel ? 1.0 : 0.0);
}
