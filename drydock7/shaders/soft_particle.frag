#version 300 es
precision mediump float;

in highp vec2 vUv;
in vec4 vColor;
in float vKind;
in float vSoftFade;
in highp float vLinearDepth;

uniform sampler2D uSceneDepth;  // Scene depth texture bound for soft-particle edge fading
uniform vec2 uInvScreenSize;    // 1.0 / viewportResolution
uniform vec2 uNearFar;          // x = nearPlane, y = farPlane

out vec4 fragColor;

highp float linearizeDepth(highp float depth01) {
    highp float zNdc = depth01 * 2.0 - 1.0;
    return (2.0 * uNearFar.x * uNearFar.y) / max(uNearFar.y + uNearFar.x - zNdc * (uNearFar.y - uNearFar.x), 0.0001);
}

void main() {
    vec2 p = vUv * 2.0 - 1.0;
    float r2 = dot(p, p);

    // Branchless dual profile: soft radial puff (dust/smoke) vs sharp incandescent streak (metal sparks)
    float puffMask = smoothstep(1.0, 0.05, sqrt(r2));
    puffMask *= puffMask;

    float sparkMask = smoothstep(1.0, 0.0, abs(p.x)) * smoothstep(0.55, 0.0, abs(p.y));
    sparkMask = pow(sparkMask, 1.6);

    float shape = mix(puffMask, sparkMask, clamp(vKind, 0.0, 1.0));

    // Soft-particle depth fade eliminates hard clipping seams against concrete walls/floors
    highp vec2 screenUv = gl_FragCoord.xy * uInvScreenSize;
    highp float sceneZ = linearizeDepth(texture(uSceneDepth, screenUv).r);
    float depthDelta = clamp((sceneZ - vLinearDepth) / vSoftFade, 0.0, 1.0);
    // Keep hot sparks crisp even right on impact point
    float softFactor = mix(depthDelta, 1.0, clamp(vKind * 0.75, 0.0, 1.0));

    float alpha = shape * vColor.a * softFactor;
    if (alpha < 0.004) discard;

    // Sparks emit HDR radiance (>1.0) so they bloom nicely in ACES post-pass
    float emissiveBoost = mix(1.0, 3.2, clamp(vKind, 0.0, 1.0));
    fragColor = vec4(vColor.rgb * emissiveBoost, alpha);
}
