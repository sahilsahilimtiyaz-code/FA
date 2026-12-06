#version 450

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inWorldNormal;
layout(location = 2) in vec2 inUv0;
layout(location = 3) in vec4 inWorldTangent;
layout(location = 4) in vec4 inShadowCoord;
layout(location = 5) in vec2 inUv1;
layout(location = 6) flat in uint inFlags; // bit 0 = useLightmap, bit 1 = isViewmodel
layout(location = 7) in vec3 inObjPos;
layout(location = 8) in vec3 inObjNormal;
layout(location = 9) flat in uint inFxPacked;

layout(std140, set = 0, binding = 0) uniform FrameUBO {
    mat4 viewProj;
    mat4 preTransform;
    mat4 lightViewProj;
    vec4 cameraPos;             // xyz = pos, w = time
    vec4 sunDir;                // xyz = normalized dir toward sun, w = intensity
    vec4 sunColor;              // rgb = sun color, a = ambient strength
    vec4 shCoeffs[4];           // 0: skyColor, 1: groundColor, 2: horizonColor, 3: fogColor
    vec4 shadowParams;          // x = invShadowRes, y = bias, z = normalBias, w = outputSrgbEncode
    vec4 muzzleLightPosRadius;  // xyz = world pos, w = radius
    vec4 muzzleLightColorInt;   // rgb = color, w = intensity
    mat4 viewmodelViewProj;
    mat4 invViewProj;
} frame;

layout(set = 0, binding = 2) uniform sampler2DShadow shadowMap;
layout(set = 0, binding = 3) uniform samplerCube envCubemap;

layout(std140, set = 1, binding = 0) uniform MaterialUBO {
    vec4 baseColorFactor;
    vec4 mrEmissive;      // x = metallic, y = roughness, z = emissiveStrength, w = alphaCutoff
    vec4 emissiveFactor;  // rgb = emissive tint, w = occlusionStrength
    vec4 detailParams;    // x = surfaceClass (0=world,1=gunmetal,2=polymer,3=glove/fabric,4=reticle,5=brass), y = detailStrength, z = edgeWear, w = grainScale
} material;

layout(set = 1, binding = 1) uniform sampler2D albedoMap;
layout(set = 1, binding = 2) uniform sampler2D normalMap;
layout(set = 1, binding = 3) uniform sampler2D mrMap;
layout(set = 1, binding = 4) uniform sampler2D occlusionMap;
layout(set = 1, binding = 5) uniform sampler2D emissiveMap;
layout(set = 1, binding = 6) uniform sampler2D lightmapTex;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;
const float MAX_ENV_LOD = 4.0;

// Fast register-resident 2D value noise for mobile TBDR micro-grain (zero extra texture fetches)
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Tri-planar micro-grain height & gradient for gunmetal, brushed steel, stippled polymer, and tactical fabric
void sampleTriplanarMicroGrain(vec3 pos, vec3 objN, float scale, float surfaceClass,
                               out float outGrain, out vec2 outGrad) {
    vec3 w = pow(abs(objN), vec3(4.0));
    w /= max(w.x + w.y + w.z, 1e-4);

    // Anisotropic stretch along barrel axis (Z) for brushed steel/gunmetal
    vec3 sp = pos * scale;
    vec2 uvX = sp.zy;
    vec2 uvY = sp.xz;
    vec2 uvZ = sp.xy;
    if (surfaceClass > 0.5 && surfaceClass < 1.5) {
        // Fine bead-blast + subtle longitudinal brushed grain along Z
        uvX.x *= 0.32;
        uvY.y *= 0.32;
    }

    float nX = valueNoise2D(uvX);
    float nY = valueNoise2D(uvY);
    float nZ = valueNoise2D(uvZ);
    float fine = nX * w.x + nY * w.y + nZ * w.z;

    // Second macro breakup octave for realistic matte anodized variation
    float mX = valueNoise2D(uvX * 0.18 + 11.7);
    float mY = valueNoise2D(uvY * 0.18 + 23.4);
    float mZ = valueNoise2D(uvZ * 0.18 + 37.1);
    float macro = mX * w.x + mY * w.y + mZ * w.z;

    float eps = 0.65;
    float gx = (valueNoise2D(uvX + vec2(eps, 0.0)) - nX) * w.x +
               (valueNoise2D(uvY + vec2(eps, 0.0)) - nY) * w.y +
               (valueNoise2D(uvZ + vec2(eps, 0.0)) - nZ) * w.z;
    float gy = (valueNoise2D(uvX + vec2(0.0, eps)) - nX) * w.x +
               (valueNoise2D(uvY + vec2(0.0, eps)) - nY) * w.y +
               (valueNoise2D(uvZ + vec2(0.0, eps)) - nZ) * w.z;

    if (surfaceClass > 2.5 && surfaceClass < 3.5) {
        // Woven tactical ripstop/leather cross-hatch for gloved hands & sleeves
        float weave = sin(uvX.x * 3.14159) * sin(uvX.y * 3.14159) * w.x +
                      sin(uvY.x * 3.14159) * sin(uvY.y * 3.14159) * w.y +
                      sin(uvZ.x * 3.14159) * sin(uvZ.y * 3.14159) * w.z;
        fine = mix(fine, weave * 0.5 + 0.5, 0.45);
    }

    outGrain = mix(fine, macro, 0.38);
    outGrad = vec2(gx, gy);
}

float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / max(PI * denom * denom, 1e-6);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return GeometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           GeometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Physically-based Lazarov/Karis analytical GGX split-sum BRDF LUT (no milky constant offset)
vec2 EnvBRDFApprox(float roughness, float NdotV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4( 1.0,  0.0425,  1.040, -0.040);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}

// 5-tap rotated tent PCF with slope-scaled bias & smooth shadow-frustum edge fade
float SampleShadowPCF(vec4 shadowCoord, float NdotL) {
    vec3 proj = shadowCoord.xyz / max(shadowCoord.w, 1e-5);
    proj.xy = proj.xy * 0.5 + 0.5;
    if (proj.x <= 0.0 || proj.x >= 1.0 || proj.y <= 0.0 || proj.y >= 1.0 || proj.z <= 0.0 || proj.z >= 1.0) {
        return 1.0;
    }

    float edgeDist = max(abs(proj.x - 0.5), abs(proj.y - 0.5)) * 2.0;
    float frustumFade = smoothstep(0.90, 1.0, edgeDist);

    float texel = frame.shadowParams.x;
    float slopeBias = mix(frame.shadowParams.y * 0.5, frame.shadowParams.y * 1.8, clamp(1.0 - NdotL, 0.0, 1.0));
    float refDepth = clamp(proj.z - slopeBias, 0.0, 1.0);

    float sum = texture(shadowMap, vec3(proj.xy, refDepth)) * 0.28;
    sum += texture(shadowMap, vec3(proj.xy + vec2(-0.85, -0.35) * texel, refDepth)) * 0.18;
    sum += texture(shadowMap, vec3(proj.xy + vec2( 0.85,  0.35) * texel, refDepth)) * 0.18;
    sum += texture(shadowMap, vec3(proj.xy + vec2(-0.35,  0.85) * texel, refDepth)) * 0.18;
    sum += texture(shadowMap, vec3(proj.xy + vec2( 0.35, -0.85) * texel, refDepth)) * 0.18;
    return mix(sum, 1.0, frustumFade);
}

vec3 EvaluateBRDF(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 baseColor, float metallic, float roughness, vec3 F0) {
    vec3 H = normalize(V + L);
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.001);
    vec3 spec = (NDF * G * F) / max(4.0 * NdotV * NdotL, 0.001);
    return (kD * baseColor / PI + spec) * radiance * NdotL;
}

void main() {
    float surfaceClass = material.detailParams.x;

    // Surface class 4: Unlit glowing holographic red-dot reticle (linear HDR so Bloom gives crisp halo)
    if (surfaceClass > 3.5 && surfaceClass < 4.5) {
        vec3 reticleCol = material.emissiveFactor.rgb * (material.mrEmissive.z * 0.45);
        outColor = vec4(reticleCol, 1.0);
        return;
    }

    vec4 albedoTex = texture(albedoMap, inUv0);
    vec4 baseColor = albedoTex * material.baseColorFactor;
    if (baseColor.a < material.mrEmissive.w) {
        discard;
    }

    // glTF 2.0 / Poly Haven ARM spec: R = AO, G = roughness, B = metallic
    vec4 mrSample = texture(mrMap, inUv0);
    float metallic = clamp(mrSample.b * material.mrEmissive.x, 0.0, 1.0);
    float roughness = clamp(mrSample.g * material.mrEmissive.y, 0.045, 1.0);
    float ao = mix(1.0, texture(occlusionMap, inUv0).r, material.emissiveFactor.w);

    bool useLightmap = (inFlags & 1u) != 0u;
    bool isViewmodel = (inFlags & 2u) != 0u;

    vec3 geomN = normalize(inWorldNormal);
    vec3 N = geomN;
    vec3 T = inWorldTangent.xyz;
    vec3 B = vec3(0.0, 1.0, 0.0);
    if (dot(T, T) > 1e-4) {
        T = normalize(T - dot(T, geomN) * geomN);
        B = cross(geomN, T) * inWorldTangent.w;
        vec3 nSample = texture(normalMap, inUv0).xyz * 2.0 - 1.0;
        // Boost normal-map relief on world photoscanned surfaces so raking 22-deg sunlight catches masonry & asphalt grit
        float normalScale = isViewmodel ? 1.05 : 1.48;
        nSample.xy *= normalScale;
        N = normalize(T * nSample.x + B * nSample.y + geomN * max(nSample.z, 0.05));
    } else {
        vec3 upRef = (abs(geomN.y) < 0.99) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        T = normalize(cross(upRef, geomN));
        B = cross(geomN, T);
    }

    // World-space macro weathering & grime breakup (eliminates repeating tile patterns on large walls & streets)
    if (!isViewmodel && surfaceClass < 0.5) {
        vec2 wUv = inWorldPos.xz * 0.16 + vec2(inWorldPos.y * 0.21, -inWorldPos.y * 0.13);
        float macroA = valueNoise2D(wUv);
        float macroB = valueNoise2D(wUv * 2.7 + vec2(17.3, -9.1));
        float macro = macroA * 0.65 + macroB * 0.35;
        float grimeDelta = (macro - 0.5);

        // Subtle patchy weathering variation in albedo & roughness across multi-meter spans
        baseColor.rgb *= (1.0 + grimeDelta * 0.20);
        roughness = clamp(roughness - grimeDelta * 0.14, 0.08, 0.98);

        // Gentle warm limestone & plaster weathering variation on vertical facades
        float verticality = 1.0 - abs(geomN.y);
        float rainStreak = valueNoise2D(vec2((inWorldPos.x + inWorldPos.z) * 0.95, inWorldPos.y * 0.16));
        float streakMask = verticality * smoothstep(0.60, 0.94, rainStreak) * 0.10;
        baseColor.rgb *= (1.0 - streakMask);
    }

    // Procedural tri-planar micro-grain detail normal, roughness breakup & edge wear for weapons/hands
    float detailStrength = material.detailParams.y;
    if (detailStrength > 0.01 && surfaceClass > 0.5) {
        float grain = 0.5;
        vec2 grad = vec2(0.0);
        float gScale = max(material.detailParams.w, 16.0);
        sampleTriplanarMicroGrain(inObjPos, normalize(inObjNormal), gScale, surfaceClass, grain, grad);

        float bumpAmp = (surfaceClass < 1.5) ? 0.16 : ((surfaceClass < 2.5) ? 0.24 : 0.30);
        N = normalize(N + (T * grad.x + B * grad.y) * (bumpAmp * detailStrength));

        float grainDelta = (grain - 0.5);
        bool isAuthoredPbrTextured = (detailStrength < 0.32);
        if (surfaceClass < 1.5) {
            if (isAuthoredPbrTextured) {
                roughness = clamp(roughness + grainDelta * 0.08 * detailStrength, 0.06, 0.96);
                baseColor.rgb *= (1.0 + grainDelta * 0.06 * detailStrength);
            } else {
                roughness = clamp(roughness + grainDelta * 0.18 * detailStrength, 0.32, 0.68);
                baseColor.rgb *= (1.0 + grainDelta * 0.14 * detailStrength);
            }

            float edgeWearAmt = material.detailParams.z;
            if (edgeWearAmt > 0.01) {
                float curv = clamp(length(fwidth(geomN)) * 2.6, 0.0, 1.0);
                float wearMask = smoothstep(0.16, 0.72, curv) * edgeWearAmt * (0.65 + 0.35 * grain);
                baseColor.rgb = mix(baseColor.rgb, vec3(0.48, 0.50, 0.54), wearMask * 0.35);
                roughness = mix(roughness, 0.24, wearMask * 0.45);
                metallic = mix(metallic, 0.95, wearMask * 0.40);
            }
        } else if (surfaceClass < 2.5) {
            if (isAuthoredPbrTextured) {
                roughness = clamp(roughness + grainDelta * 0.08 * detailStrength, 0.08, 0.96);
                baseColor.rgb *= (1.0 + grainDelta * 0.05 * detailStrength);
            } else {
                roughness = clamp(roughness + grainDelta * 0.16 * detailStrength, 0.56, 0.86);
                baseColor.rgb *= (1.0 + grainDelta * 0.10 * detailStrength);
            }
        } else if (surfaceClass < 3.5) {
            roughness = clamp(roughness + grainDelta * 0.14 * detailStrength, 0.68, 0.92);
            baseColor.rgb *= (1.0 + grainDelta * 0.12 * detailStrength);
        } else if (surfaceClass > 4.5) {
            roughness = clamp(roughness + grainDelta * 0.10 * detailStrength, 0.16, 0.36);
        }
    }

    vec3 V = normalize(frame.cameraPos.xyz - inWorldPos);
    vec3 L = normalize(frame.sunDir.xyz);
    vec3 F0 = mix(vec3(0.04), baseColor.rgb, metallic);
    float NdotV = max(dot(N, V), 0.001);
    float NdotL = max(dot(N, L), 0.0);

    // Directional late-afternoon sunlight + 5-tap PCF shadow
    float shadow = SampleShadowPCF(inShadowCoord, NdotL);
    if (isViewmodel) {
        shadow = mix(0.45, 1.0, shadow);
    }
    vec3 sunRadiance = frame.sunColor.rgb * frame.sunDir.w;
    vec3 Lo = EvaluateBRDF(N, V, L, sunRadiance, baseColor.rgb, metallic, roughness, F0) * shadow;

    // Tuned muzzle flash point light
    if (frame.muzzleLightColorInt.w > 0.001) {
        vec3 toLight = frame.muzzleLightPosRadius.xyz - inWorldPos;
        float dist = length(toLight);
        float radius = max(frame.muzzleLightPosRadius.w, 0.01);
        if (dist < radius) {
            float ratio = dist / radius;
            float win = clamp(1.0 - ratio * ratio * ratio * ratio, 0.0, 1.0);
            float att = (win * win) / (1.0 + dist * dist * 2.2);
            vec3 pL = toLight / max(dist, 0.001);
            vec3 pRad = frame.muzzleLightColorInt.rgb * (frame.muzzleLightColorInt.w * att);
            Lo += EvaluateBRDF(N, V, pL, pRad, baseColor.rgb, metallic, roughness, F0);
        }
    }

    // Real HDRI diffuse irradiance (mip 4 of prefiltered Poly Haven sky cubemap) blended with baked lightmap
    vec3 hdrIrradiance = textureLod(envCubemap, N, MAX_ENV_LOD).rgb * (0.58 * frame.sunColor.a);
    vec3 envDiffuse;
    if (useLightmap) {
        vec4 lm = texture(lightmapTex, inUv1);
        envDiffuse = mix(hdrIrradiance, lm.rgb * 0.92 + hdrIrradiance * 0.45, 0.55);
        ao *= lm.a;
    } else {
        envDiffuse = hdrIrradiance * 1.15;
    }

    // True prefiltered HDRI cubemap specular IBL + Karis split-sum BRDF LUT
    vec3 F_diff = FresnelSchlick(NdotV, F0);
    vec3 kD_amb = (vec3(1.0) - F_diff) * (1.0 - metallic);
    vec3 R = reflect(-V, N);
    float mipLod = roughness * MAX_ENV_LOD;
    vec3 prefilteredEnv = textureLod(envCubemap, R, mipLod).rgb;
    vec2 envBrdf = EnvBRDFApprox(roughness, NdotV);

    float specOcc = clamp(pow(NdotV + ao, exp2(-16.0 * roughness - 1.0)) - 1.0 + ao, 0.0, 1.0);
    vec3 envSpec = prefilteredEnv * (F0 * envBrdf.x + envBrdf.y) * specOcc;

    vec3 ambient = kD_amb * baseColor.rgb * envDiffuse * ao + envSpec;

    // Subtle weapon rim-light & fabric cloth sheen so rifles and gloves pop crisply against shadowed cover
    if (isViewmodel) {
        float fresnelRim = pow(clamp(1.0 - NdotV, 0.0, 1.0), 3.4);
        float skyFacing = smoothstep(-0.25, 0.65, N.y);
        if (surfaceClass > 2.5 && surfaceClass < 3.5) {
            ambient += baseColor.rgb * frame.shCoeffs[0].rgb * fresnelRim * 0.35;
        } else {
            vec3 rimCol = mix(frame.shCoeffs[2].rgb, frame.shCoeffs[0].rgb, skyFacing);
            ambient += rimCol * fresnelRim * mix(0.14, 0.32, metallic) * (0.55 + 0.45 * shadow);
        }
    }

    vec3 emissiveTex = texture(emissiveMap, inUv0).rgb;
    vec3 emissive = emissiveTex * material.emissiveFactor.rgb * material.mrEmissive.z;

    vec3 color = ambient + Lo + emissive;

    // Per-instance cosmetic & Blue Tracer Death FX shader overlays (Cryo, 16-Bit Digital, Lightning, Mastercraft)
    uint fxMode = inFxPacked & 0xFFu;
    float fxAmt = float((inFxPacked >> 8u) & 0xFFu) / 255.0;
    if (fxMode != 0u && fxAmt > 0.005) {
        float tNow = frame.cameraPos.w;
        float fresnelFx = pow(clamp(1.0 - NdotV, 0.0, 1.0), 2.4);

        if (fxMode == 1u) {
            // Cryo Dismemberment freeze: crystalline glacial ice coating + icy Fresnel rim + specular sparkle
            float facetA = valueNoise2D(inWorldPos.xz * 14.0 + vec2(inWorldPos.y * 11.0, -inWorldPos.y * 7.5));
            float facetB = valueNoise2D(inWorldPos.xy * 28.0 - vec2(inWorldPos.z * 19.0, tNow * 0.4));
            float frostCrystal = smoothstep(0.32, 0.88, facetA * 0.65 + facetB * 0.35);
            vec3 iceTint = mix(vec3(0.30, 0.78, 1.0), vec3(0.84, 0.98, 1.0), frostCrystal);
            vec3 iceBase = mix(color, iceTint * (0.45 + 0.55 * NdotL) + envSpec * 1.4, fxAmt * 0.78);
            vec3 iceGlow = vec3(0.16, 0.78, 1.0) * (0.55 + 1.95 * fresnelFx + 0.85 * frostCrystal) * fxAmt;
            color = iceBase + iceGlow;
        } else if (fxMode == 2u) {
            // Digital / 16-Bit Death Effect: quantized 3D voxel grid, scrolling cyan scanlines & cyberpunk glitch
            vec3 voxCell = floor(inWorldPos * 16.0);
            float cellHash = hash21(voxCell.xz + vec2(voxCell.y * 13.7, floor(tNow * 18.0) * 0.37));
            float scanline = 0.5 + 0.5 * sin(inWorldPos.y * 48.0 - tNow * 32.0);
            vec3 cellFrac = fract(inWorldPos * 16.0);
            float edgeGrid = step(0.86, max(max(cellFrac.x, cellFrac.y), cellFrac.z));
            float glitchBand = smoothstep(0.62, 0.96, cellHash) * (0.55 + 0.45 * scanline);
            vec3 cyberBlue = mix(vec3(0.05, 0.48, 1.0), vec3(0.36, 0.96, 1.0), scanline);
            color = mix(color * (0.28 + 0.55 * scanline), cyberBlue * (1.2 + 1.4 * glitchBand), fxAmt * 0.82);
            color += vec3(0.18, 0.86, 1.0) * (edgeGrid * 1.45 + fresnelFx * 1.65 + glitchBand * 1.35) * fxAmt;
        } else if (fxMode == 3u) {
            // Lightning / Plasma Death Effect: animated high-voltage cyan electric veins & corona surge
            float arcA = valueNoise2D(vec2(inWorldPos.y * 18.0 - tNow * 24.0, (inWorldPos.x + inWorldPos.z) * 14.0));
            float arcB = valueNoise2D(vec2(inWorldPos.x * 26.0 + tNow * 31.0, inWorldPos.z * 26.0 - inWorldPos.y * 16.0));
            float vein = pow(clamp(1.0 - abs(arcA - 0.5) * 4.5, 0.0, 1.0), 2.5) +
                         pow(clamp(1.0 - abs(arcB - 0.5) * 4.2, 0.0, 1.0), 2.5);
            float strobe = 0.65 + 0.35 * sin(tNow * 58.0 + inWorldPos.y * 12.0);
            color = mix(color, color * vec3(0.38, 0.72, 1.15), fxAmt * 0.55);
            color += vec3(0.28, 0.86, 1.0) * (fresnelFx * 2.1 + vein * 2.4 * strobe) * fxAmt;
            color += vec3(0.85, 0.97, 1.0) * (vein * vein * 1.8 * strobe) * fxAmt;
        } else if (fxMode == 4u) {
            // Mastercraft "Ice Drake" weapon cryo veins & cold plasma rim glow
            float veinWave = valueNoise2D(vec2(inObjPos.z * 16.0 - tNow * 2.6, (inObjPos.x + inObjPos.y) * 18.0));
            float veinRidge = smoothstep(0.64, 0.92, veinWave);
            float pulse = 0.78 + 0.22 * sin(tNow * 5.2 - inObjPos.z * 10.0);
            vec3 drakeCyan = mix(vec3(0.10, 0.66, 1.0), vec3(0.62, 0.95, 1.0), veinRidge);
            color += drakeCyan * (fresnelFx * 0.95 + veinRidge * 0.85) * pulse * fxAmt;
        } else if (fxMode == 5u) {
            // Blue Tracer bullet impact shimmer flash on living enemies
            float sparkNoise = valueNoise2D(inWorldPos.xy * 22.0 + vec2(tNow * 19.0, inWorldPos.z * 15.0));
            vec3 hitBlue = mix(vec3(0.14, 0.72, 1.0), vec3(0.80, 0.97, 1.0), sparkNoise);
            color += hitBlue * (0.42 + 1.55 * fresnelFx + 0.55 * sparkNoise) * fxAmt;
        }
    }

    // Mediterranean island aerial perspective haze (keeps distant Lighthouse, Monastery & Fort crisp across 320m)
    if (!isViewmodel) {
        vec3 toFrag = inWorldPos - frame.cameraPos.xyz;
        float dist = length(toFrag);
        vec3 viewDir = toFrag / max(dist, 1e-4);
        float heightDensity = exp(-max(inWorldPos.y, 0.0) * 0.045);
        float fogDist = max(dist - 48.0, 0.0);
        float fogFactor = (1.0 - exp(-fogDist * (0.0022 + 0.0014 * heightDensity)));
        float sunScatter = pow(max(dot(viewDir, L), 0.0), 6.0);
        vec3 fogColor = mix(frame.shCoeffs[3].rgb, frame.sunColor.rgb * vec3(0.98, 0.82, 0.60), sunScatter * 0.42);
        color = mix(color, fogColor, clamp(fogFactor, 0.0, 0.42));
    }

    // Output linear HDR directly to R16G16B16A16_SFLOAT offscreen buffer (SSAO, Bloom, FXAA & ACES run in resolve)
    outColor = vec4(max(color, vec3(0.0)), 1.0);
}
