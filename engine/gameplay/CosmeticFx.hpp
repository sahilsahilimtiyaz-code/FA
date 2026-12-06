#pragma once

#include "engine/core/Types.hpp"
#include <algorithm>
#include <cmath>

namespace g68 {

// Warzone-inspired Tracer Pack & Dismemberment / Death Effect styles
enum class DeathEffectType : u8 {
    Cryo = 0,       // "Ice Drake" Cryo Dismemberment: freeze into blue ice & shatter into shards
    Digital = 1,    // 16-Bit / Cyberpunk Digital Death: glitch & explode into glowing blue voxels
    Lightning = 2,  // Lightning / Plasma Death: electrocute with blue arcs & vaporize into blue ash
    Standard = 3,   // Classic tactical ragdoll collapse
    Count = 4,
};

// Packed per-instance shader FX mode transmitted in GPUInstanceData::materialAndFlags[3]
enum class InstanceFxMode : u8 {
    None = 0,
    CryoFreeze = 1,      // Blue crystalline frost encasement + rim ice glow
    DigitalGlitch = 2,   // 16-bit blue voxel grid + scrolling cyan scanlines
    LightningShock = 3,  // Branching electric blue arc veins + plasma surge
    MastercraftGlow = 4, // Ice Drake weapon cryo veins + frost energy shimmer
    CryoHitFlash = 5,    // Brief icy-blue impact pulse on living bot hit by Blue Tracers
};

constexpr DeathEffectType nextDeathEffect(DeathEffectType cur) noexcept {
    const u8 next = static_cast<u8>((static_cast<u8>(cur) + 1u) % static_cast<u8>(DeathEffectType::Count));
    return static_cast<DeathEffectType>(next);
}

constexpr const char* deathEffectDisplayName(DeathEffectType fx) noexcept {
    switch (fx) {
        case DeathEffectType::Cryo:      return "CRYO SHATTER";
        case DeathEffectType::Digital:   return "16-BIT VOXEL";
        case DeathEffectType::Lightning: return "PLASMA ARC";
        case DeathEffectType::Standard:
        default:                         return "STANDARD";
    }
}

constexpr const char* deathEffectShortTag(DeathEffectType fx) noexcept {
    switch (fx) {
        case DeathEffectType::Cryo:      return "CRYO";
        case DeathEffectType::Digital:   return "16BIT";
        case DeathEffectType::Lightning: return "PLASMA";
        case DeathEffectType::Standard:
        default:                         return "";
    }
}

constexpr InstanceFxMode deathEffectShaderMode(DeathEffectType fx) noexcept {
    switch (fx) {
        case DeathEffectType::Cryo:      return InstanceFxMode::CryoFreeze;
        case DeathEffectType::Digital:   return InstanceFxMode::DigitalGlitch;
        case DeathEffectType::Lightning: return InstanceFxMode::LightningShock;
        case DeathEffectType::Standard:
        default:                         return InstanceFxMode::None;
    }
}

// Delay before the corpse visually shatters / dissolves / vaporizes into 3D debris & particles
constexpr f32 deathEffectShatterDelaySec(DeathEffectType fx) noexcept {
    switch (fx) {
        case DeathEffectType::Cryo:      return 0.34f;
        case DeathEffectType::Digital:   return 0.24f;
        case DeathEffectType::Lightning: return 0.40f;
        case DeathEffectType::Standard:
        default:                         return 99.0f;
    }
}

// Packs (mode [0..255], intensity [0..1] -> [0..255]) into GPUInstanceData::materialAndFlags[3]
inline u32 packInstanceFx(InstanceFxMode mode, f32 intensity01) noexcept {
    const f32 clamped = std::clamp(intensity01, 0.0f, 1.0f);
    const u32 amt = static_cast<u32>(clamped * 255.0f + 0.5f) & 0xFFu;
    return (static_cast<u32>(mode) & 0xFFu) | (amt << 8u);
}

constexpr InstanceFxMode unpackInstanceFxMode(u32 packed) noexcept {
    return static_cast<InstanceFxMode>(packed & 0xFFu);
}

constexpr f32 unpackInstanceFxAmount(u32 packed) noexcept {
    return static_cast<f32>((packed >> 8u) & 0xFFu) / 255.0f;
}

// Pure math choreography state for the "Ice Drake" Mastercraft Weapon Inspection
struct MastercraftInspectSample {
    // Weapon root showcase translation (meters in viewmodel camera space) & Euler rotation (radians)
    f32 rootPosX = 0.0f;
    f32 rootPosY = 0.0f;
    f32 rootPosZ = 0.0f;
    f32 rootPitchRad = 0.0f;
    f32 rootYawRad = 0.0f;
    f32 rootRollRad = 0.0f;

    // Articulated Ice Drake Mastercraft part parameters
    f32 wingUnfold = 0.0f;      // [0..1] folded against receiver -> swept out like dragon wings
    f32 wingFlapRad = 0.0f;     // dynamic wing-beat oscillation (radians)
    f32 coreLiftMeters = 0.0f;  // floating cryo plasma core vertical levitation above top rail
    f32 coreSpinRad = 0.0f;     // continuous dual-axis core rotation
    f32 spineFlare = 0.0f;      // [0..1] dorsal crystal crest extension
    f32 jawOpenRad = 0.0f;      // snout frost-vent jaw opening angle
    f32 leftHandRelease = 0.0f; // [0..1] support hand drops back to showcase the transforming weapon
    f32 frostBreath = 0.0f;     // [0..1] intensity of blue frost breath exhaled from barrel/jaws
    f32 glowPulse = 0.0f;       // [0..1] shader cryo energy intensity on Mastercraft weapon
};

namespace detail {

inline f32 smoothstep01(f32 x) noexcept {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

inline f32 smoothWindow(f32 p, f32 inStart, f32 inEnd, f32 outStart, f32 outEnd) noexcept {
    const f32 rise = (inEnd > inStart) ? smoothstep01((p - inStart) / (inEnd - inStart)) : (p >= inStart ? 1.0f : 0.0f);
    const f32 fall = (outEnd > outStart) ? (1.0f - smoothstep01((p - outStart) / (outEnd - outStart))) : (p <= outEnd ? 1.0f : 0.0f);
    return rise * fall;
}

} // namespace detail

// Evaluates the 3.8-second "Ice Drake" Mastercraft Inspection choreography at normalized progress p in [0, 1].
// Stage 1 (0.00-0.16): Bring weapon up & tilt into center-left hero showcase; spine wakes with frost glow.
// Stage 2 (0.16-0.44): Dragon wings unfold & beat powerfully; floating cryo core levitates and spins.
// Stage 3 (0.44-0.72): Sweep across to opposite showcase angle while dragon jaws open & breathe blue frost mist.
// Stage 4 (0.72-0.88): Core snaps back into receiver chamber; wings fold tightly back into battle profile.
// Stage 5 (0.88-1.00): Smooth return to tactical ready stance.
inline MastercraftInspectSample evaluateMastercraftInspect(f32 progress01, f32 timeSec) noexcept {
    MastercraftInspectSample s{};
    const f32 p = std::clamp(progress01, 0.0f, 1.0f);
    if (p <= 0.0001f || p >= 0.9999f) {
        return s;
    }

    constexpr f32 kDegToRad = 0.0174532925f;

    // Master showcase envelope: ramps smoothly in [0..0.14] and out [0.84..1.00]
    const f32 showcaseEnv = detail::smoothWindow(p, 0.00f, 0.14f, 0.84f, 1.00f);

    // Hero side-to-side turn: inspect left flank first, then sweep cleanly to display right flank & wings
    const f32 sideSweep = detail::smoothstep01((p - 0.36f) / 0.22f);
    const f32 returnSweep = detail::smoothstep01((p - 0.74f) / 0.16f);
    const f32 yawDeg = (42.0f * (1.0f - sideSweep) + (-34.0f) * sideSweep) * (1.0f - returnSweep * 0.75f);
    const f32 rollDeg = (-34.0f * (1.0f - sideSweep) + 26.0f * sideSweep) * (1.0f - returnSweep * 0.80f);
    const f32 pitchDeg = 12.0f + 7.0f * std::sin(p * 6.2831853f);

    // Subtle organic hover & wing-beat recoil on the weapon chassis
    const f32 wingEnv = detail::smoothWindow(p, 0.14f, 0.28f, 0.72f, 0.86f);
    const f32 flapWave = std::sin((p - 0.18f) * 26.5f);
    const f32 breathEnv = detail::smoothWindow(p, 0.42f, 0.50f, 0.65f, 0.74f);

    s.rootPosX = (-0.095f + 0.055f * sideSweep) * showcaseEnv;
    s.rootPosY = (0.042f + 0.010f * flapWave * wingEnv) * showcaseEnv;
    s.rootPosZ = (-0.045f - 0.020f * breathEnv) * showcaseEnv;

    s.rootYawRad = yawDeg * kDegToRad * showcaseEnv;
    s.rootPitchRad = (pitchDeg + 3.5f * breathEnv) * kDegToRad * showcaseEnv;
    s.rootRollRad = rollDeg * kDegToRad * showcaseEnv;

    // Articulated Ice Drake wings unfold wide and beat like a living frost dragon
    s.wingUnfold = wingEnv;
    s.wingFlapRad = (flapWave * 22.0f + breathEnv * 14.0f) * kDegToRad * wingEnv;

    // Levitating cryo plasma core rises out of the upper receiver, orbits/spins, and locks back down at p~0.76
    const f32 coreEnv = detail::smoothWindow(p, 0.18f, 0.30f, 0.70f, 0.78f);
    s.coreLiftMeters = (0.058f + 0.008f * std::sin(timeSec * 8.0f)) * coreEnv;
    s.coreSpinRad = (p * 18.0f + timeSec * 4.5f) * coreEnv;

    // Dorsal crystal spine crests flare upward throughout active showcase
    s.spineFlare = detail::smoothWindow(p, 0.08f, 0.20f, 0.76f, 0.90f);

    // Dragon snout vents open wide during the frost-breath crescendo
    s.jawOpenRad = 28.0f * kDegToRad * breathEnv;

    // Left support hand pulls gracefully back/down during transformation so wings & core are unobstructed
    s.leftHandRelease = detail::smoothWindow(p, 0.08f, 0.22f, 0.74f, 0.88f);

    // Frost breath emission intensity & shader cryo pulse
    s.frostBreath = breathEnv;
    s.glowPulse = std::clamp(0.32f * showcaseEnv + 0.42f * wingEnv + 0.38f * breathEnv, 0.0f, 1.0f);
    return s;
}

} // namespace g68
