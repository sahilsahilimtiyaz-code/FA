#version 450

layout(location = 0) in vec2 inUv;

layout(set = 0, binding = 0) uniform sampler2D sceneDepthTex;

layout(push_constant) uniform SsaoPush {
    mat4 invProj;      // Inverse perspective projection (Vulkan Y-flipped, depth [0..1])
    vec4 texelParams;  // x = invDepthW, y = invDepthH, z = nearPlane, w = farPlane
    vec4 aoParams;     // x = radiusMeters, y = biasMeters, z = intensity, w = maxDistMeters
} pc;

layout(location = 0) out float outAo;

vec3 reconstructViewPos(vec2 uv, float rawDepth) {
    // World geometry is rendered into viewport depth range [0.10, 1.00]; unmap to standard NDC [0, 1]
    float ndcDepth = clamp((rawDepth - 0.10) / 0.90, 0.0, 1.0);
    vec4 clip = vec4(uv * 2.0 - 1.0, ndcDepth, 1.0);
    vec4 view = pc.invProj * clip;
    return view.xyz / max(abs(view.w), 1e-5) * sign(view.w);
}

// Fast Jimenez interleaved gradient noise (zero LUT texture bandwidth on mobile TBDR)
float interleavedGradientNoise(vec2 pixelPos) {
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return fract(magic.z * fract(dot(pixelPos, magic.xy)));
}

// 8-direction golden-angle unit disk kernel
const vec2 KERNEL[8] = vec2[](
    vec2( 1.0000,  0.0000),
    vec2(-0.7374,  0.6755),
    vec2( 0.0875, -0.9962),
    vec2( 0.6088,  0.7934),
    vec2(-0.9848, -0.1736),
    vec2( 0.8434, -0.5373),
    vec2(-0.2588,  0.9659),
    vec2(-0.4540, -0.8910)
);

const float RADII[8] = float[](
    0.22, 0.34, 0.46, 0.58, 0.70, 0.81, 0.91, 1.00
);

void main() {
    float centerDepth = texture(sceneDepthTex, inUv).r;
    // Skip 1P viewmodel ([0.00..0.08]) and skybox (1.0)
    if (centerDepth < 0.095 || centerDepth >= 0.9994) {
        outAo = 1.0;
        return;
    }

    vec3 viewPos = reconstructViewPos(inUv, centerDepth);
    float dist = -viewPos.z;
    if (dist < 0.35 || dist > pc.aoParams.w) {
        outAo = 1.0;
        return;
    }

    // Edge-preserving view-space normal from closest depth neighbors (prevents corner/edge halos)
    vec2 texel = pc.texelParams.xy * 1.5;
    vec2 uvL = clamp(inUv - vec2(texel.x, 0.0), vec2(0.001), vec2(0.999));
    vec2 uvR = clamp(inUv + vec2(texel.x, 0.0), vec2(0.001), vec2(0.999));
    vec2 uvU = clamp(inUv - vec2(0.0, texel.y), vec2(0.001), vec2(0.999));
    vec2 uvD = clamp(inUv + vec2(0.0, texel.y), vec2(0.001), vec2(0.999));

    float dL = texture(sceneDepthTex, uvL).r;
    float dR = texture(sceneDepthTex, uvR).r;
    float dU = texture(sceneDepthTex, uvU).r;
    float dD = texture(sceneDepthTex, uvD).r;
    if (dL < 0.095) dL = centerDepth;
    if (dR < 0.095) dR = centerDepth;
    if (dU < 0.095) dU = centerDepth;
    if (dD < 0.095) dD = centerDepth;

    vec3 pL = reconstructViewPos(uvL, dL);
    vec3 pR = reconstructViewPos(uvR, dR);
    vec3 pU = reconstructViewPos(uvU, dU);
    vec3 pD = reconstructViewPos(uvD, dD);

    vec3 dX = (abs(pR.z - viewPos.z) < abs(pL.z - viewPos.z)) ? (pR - viewPos) : (viewPos - pL);
    vec3 dY = (abs(pD.z - viewPos.z) < abs(pU.z - viewPos.z)) ? (pD - viewPos) : (viewPos - pU);
    // Vulkan UV +Y points down, so cross(dY, dX) points toward camera (+Z in view space)
    vec3 viewNormal = normalize(cross(dY, dX) + vec3(0.0, 0.0, 1e-5));

    // Perspective-projected screen-space sampling radius, clamped for mobile cache locality
    float worldRadius = pc.aoParams.x;
    float bias = pc.aoParams.y + dist * 0.004;
    float projScale = 0.68 / max(dist, 0.45);
    vec2 aspectScale = vec2(pc.texelParams.x / max(pc.texelParams.y, 1e-6), 1.0);
    vec2 screenRadius = clamp(vec2(worldRadius * projScale) * aspectScale, vec2(0.004), vec2(0.055));

    float angle = interleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
    float ca = cos(angle);
    float sa = sin(angle);
    mat2 rot = mat2(ca, -sa, sa, ca);

    float occ = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 offset = (rot * KERNEL[i]) * (screenRadius * RADII[i]);
        vec2 sUv = clamp(inUv + offset, vec2(0.002), vec2(0.998));
        float sDepth = texture(sceneDepthTex, sUv).r;
        if (sDepth < 0.095 || sDepth >= 0.9994) {
            continue;
        }
        vec3 sPos = reconstructViewPos(sUv, sDepth);
        vec3 v = sPos - viewPos;
        float vLen2 = dot(v, v);
        float vLen = sqrt(max(vLen2, 1e-6));
        float ndotv = dot(viewNormal, v / vLen);

        // Horizon-based elevation falloff + smooth distance attenuation to eliminate silhouette halos
        float rangeFade = clamp(1.0 - vLen / (worldRadius * 1.45), 0.0, 1.0);
        float horizon = max(ndotv - bias, 0.0);
        occ += horizon * rangeFade * rangeFade;
    }

    float distFade = 1.0 - smoothstep(pc.aoParams.w * 0.70, pc.aoParams.w, dist);
    float rawAo = clamp(1.0 - (occ / 8.0) * pc.aoParams.z * distFade, 0.18, 1.0);
    outAo = rawAo;
}
