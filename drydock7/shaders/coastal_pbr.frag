#version 300 es
precision mediump float;
precision highp sampler2DShadow;

in highp vec3 vWorldPos;
in vec3 vWorldNormal;
in vec3 vWorldTangent;
in float vBitangentSign;
in highp vec2 vUv;
in highp vec4 vLightSpacePos;

// Packed PBR textures: Albedo (RGB), ORM (R=AO, G=Roughness, B=Metallic), Tangent-Space Normal
uniform sampler2D uAlbedoMap;
uniform sampler2D uOrmMap;
uniform sampler2D uNormalMap;
uniform sampler2DShadow uShadowMap;

// Material multipliers (allows untextured fallback by binding 1x1 white/flat-normal textures)
uniform vec3 uBaseColor;
uniform vec3 uOrmFactor; // x=aoStrength, y=roughness, z=metallic
uniform float uNormalStrength;

// Coastal midday sun & sky hemisphere lighting
uniform highp vec3 uCameraPos;
uniform vec3 uSunDir;            // Normalized vector pointing TOWARD sun
uniform vec3 uSunColor;          // Linear RGB * intensity (e.g. warm coastal midday)
uniform vec3 uSkyHemisphere;     // Cool azure sky zenith ambient
uniform vec3 uGroundHemisphere;  // Sunlit concrete/sand bounce ambient
uniform float uAmbientIntensity;

// 1-2 frame dynamic muzzle flash point light (worldPos.xyz, invRadius.w)
uniform highp vec4 uMuzzleLightPosInvRadius;
uniform vec3 uMuzzleLightColor;  // Linear RGB * intensity (0 when inactive)

// Coastal height + distance sea haze
uniform vec3 uFogColor;
uniform vec3 uFogParams; // x=density, y=heightFalloff, z=baseHeight
uniform vec2 uShadowTexelSize;

out vec4 fragColor;

const float PI = 3.14159265;

// Branchless 4-tap rotated Poisson PCF shadow filter using hardware depth comparison
float sampleCoastalShadow(highp vec4 lightPos, float ndotl) {
    highp vec3 proj = lightPos.xyz / lightPos.w;
    proj = proj * 0.5 + 0.5;
    float inBounds = step(0.0, proj.x) * step(proj.x, 1.0) *
                     step(0.0, proj.y) * step(proj.y, 1.0) *
                     step(proj.z, 1.0);

    highp float bias = max(0.0008, 0.0028 * (1.0 - ndotl));
    highp float z = proj.z - bias;

    vec2 o0 = vec2(-0.5, -0.5) * uShadowTexelSize;
    vec2 o1 = vec2( 0.5, -0.5) * uShadowTexelSize;
    vec2 o2 = vec2(-0.5,  0.5) * uShadowTexelSize;
    vec2 o3 = vec2( 0.5,  0.5) * uShadowTexelSize;

    float s = 0.25 * (
        texture(uShadowMap, vec3(proj.xy + o0, z)) +
        texture(uShadowMap, vec3(proj.xy + o1, z)) +
        texture(uShadowMap, vec3(proj.xy + o2, z)) +
        texture(uShadowMap, vec3(proj.xy + o3, z))
    );
    return mix(1.0, s, inBounds);
}

// Fast mobile GGX specular BRDF (Karis approximation, low register pressure)
vec3 evalPbrLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0) {
    vec3 H = normalize(V + L);
    float NoL = max(dot(N, L), 0.0);
    float NoV = max(dot(N, V), 0.001);
    float NoH = max(dot(N, H), 0.0);
    float VoH = max(dot(V, H), 0.0);

    float a = roughness * roughness;
    float a2 = a * a;
    float dDenom = NoH * NoH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * dDenom * dDenom + 1e-5);

    float k = (roughness + 1.0);
    k = (k * k) * 0.125;
    float gV = NoV / (NoV * (1.0 - k) + k);
    float gL = NoL / (NoL * (1.0 - k) + k);
    float G = gV * gL;

    float fresnelPow = pow(clamp(1.0 - VoH, 0.0, 1.0), 5.0);
    vec3 F = F0 + (1.0 - F0) * fresnelPow;

    vec3 spec = (D * G * F) / (4.0 * NoV * NoL + 0.001);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + spec) * radiance * NoL;
}

// Analytic Rebirth-Island coastal sky reflection for metallic steel/containers/water
vec3 sampleCoastalSkyIBL(vec3 R, float roughness) {
    float up = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 horizon = uFogColor;
    vec3 skyCol = mix(horizon, uSkyHemisphere * 1.25, pow(clamp(R.y, 0.0, 1.0), 0.65));
    vec3 groundCol = mix(uGroundHemisphere * 0.72, horizon, smoothstep(-0.35, 0.05, R.y));
    vec3 env = mix(groundCol, skyCol, smoothstep(-0.08, 0.12, R.y));
    // Soft coastal sun specular lobe blurred by roughness
    float sunSpec = pow(max(dot(R, uSunDir), 0.0), mix(48.0, 4.0, roughness));
    env += uSunColor * (sunSpec * 0.18 * (1.0 - roughness * 0.65));
    return mix(env, mix(uGroundHemisphere, uSkyHemisphere, up), roughness * 0.55);
}

void main() {
    // 1. Sample packed PBR maps
    vec3 albedo = texture(uAlbedoMap, vUv).rgb * uBaseColor;
    vec3 orm = texture(uOrmMap, vUv).rgb;
    float ao = mix(1.0, orm.r, uOrmFactor.x);
    float roughness = clamp(orm.g * uOrmFactor.y, 0.06, 0.98);
    float metallic = clamp(orm.b * uOrmFactor.z, 0.0, 1.0);

    // 2. Tangent-space normal perturbation
    vec3 N0 = normalize(vWorldNormal);
    vec3 T = normalize(vWorldTangent - N0 * dot(vWorldTangent, N0));
    vec3 B = cross(N0, T) * vBitangentSign;
    vec3 tsNormal = texture(uNormalMap, vUv).xyz * 2.0 - 1.0;
    tsNormal.xy *= uNormalStrength;
    vec3 N = normalize(T * tsNormal.x + B * tsNormal.y + N0 * tsNormal.z);

    highp vec3 toCam = uCameraPos - vWorldPos;
    highp float dist = length(toCam);
    vec3 V = vec3(toCam / max(dist, 0.0001));
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // 3. Crisp Coastal Midday Sun + 4-tap PCF Shadow
    float sunNoL = max(dot(N, uSunDir), 0.0);
    float shadow = sampleCoastalShadow(vLightSpacePos, sunNoL);
    vec3 directSun = evalPbrLight(N, V, uSunDir, uSunColor * shadow, albedo, metallic, roughness, F0);

    // 4. Cool Sky / Warm Ground Hemisphere Ambient Fill + Analytic Coastal IBL Specular
    float hemiBlend = N.y * 0.5 + 0.5;
    vec3 hemiDiffuse = mix(uGroundHemisphere, uSkyHemisphere, hemiBlend);
    // Boost cool coastal sky fill slightly in shadow pockets for crisp Warzone readability
    vec3 shadowCoolFill = mix(vec3(0.86, 0.94, 1.08), vec3(1.0), shadow);
    vec3 R = reflect(-V, N);
    float NoV = max(dot(N, V), 0.0);
    vec3 F_ibl = F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(1.0 - NoV, 5.0);
    vec3 specIbl = sampleCoastalSkyIBL(R, roughness) * F_ibl * (1.0 - roughness * 0.45);
    vec3 diffIbl = (1.0 - F_ibl) * (1.0 - metallic) * albedo * hemiDiffuse;
    vec3 ambient = (diffIbl + specIbl) * (uAmbientIntensity * ao) * shadowCoolFill;

    // 5. Branchless 1-2 Frame Dynamic Muzzle Flash Point Light
    highp vec3 toMuzzle = uMuzzleLightPosInvRadius.xyz - vWorldPos;
    highp float mDist = length(toMuzzle);
    float mAtten = clamp(1.0 - mDist * uMuzzleLightPosInvRadius.w, 0.0, 1.0);
    mAtten *= mAtten;
    vec3 L_muzzle = vec3(toMuzzle / max(mDist, 0.0001));
    vec3 muzzleDirect = evalPbrLight(N, V, L_muzzle, uMuzzleLightColor * mAtten, albedo, metallic, roughness, F0);

    vec3 color = directSun + ambient + muzzleDirect;

    // 6. Exponential Height + Distance Coastal Sea Haze
    float heightDelta = max(vWorldPos.y - uFogParams.z, 0.0);
    float heightAtten = exp(-heightDelta * uFogParams.y);
    float fogFactor = 1.0 - exp(-dist * uFogParams.x * (0.45 + 0.55 * heightAtten));
    color = mix(color, uFogColor, clamp(fogFactor, 0.0, 0.85));

    fragColor = vec4(color, 1.0);
}
