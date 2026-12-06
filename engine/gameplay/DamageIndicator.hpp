#pragma once

#include "engine/core/Types.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace g68 {

// Warzone directional damage indicator color categories:
// - ArmorBlue: Enemy bullets hit standard 3-plate armor (base health still protected).
// - ArmorTemperedOrange: Enemy bullets hit armor while Tempered perk (2-plate system) is active.
// - HealthRed: Armor is broken/empty and bullets are hitting flesh/base health.
enum class DamageHitType : u8 {
    ArmorBlue = 0,
    ArmorTemperedOrange = 1,
    HealthRed = 2,
};

// Optional HUD accessibility mode addressing bright-sky visibility of blue indicators:
// - WarzoneColor: Blue (standard armor), Orange (Tempered armor), Red (flesh/base health).
// - ClassicRed: Always renders high-contrast bright red directional arcs regardless of armor.
enum class DamageIndicatorMode : u8 {
    WarzoneColor = 0,
    ClassicRed = 1,
};

struct DamageColorRgb {
    f32 r = 1.0f;
    f32 g = 0.2f;
    f32 b = 0.2f;
};

struct DamageHitClassification {
    DamageHitType hitType = DamageHitType::HealthRed;
    bool armorBroken = false;
};

struct DamageIndicatorArc {
    bool active = false;
    // Unit XZ world-space direction vector pointing FROM the player TOWARD the attacker
    f32 attackerDirX = 0.0f;
    f32 attackerDirZ = -1.0f;
    DamageHitType hitType = DamageHitType::HealthRed;
    f32 ageSec = 0.0f;
    f32 durationSec = 1.15f;
    f32 strength = 1.0f;
    bool armorBrokenOnHit = false;
};

constexpr u32 armorPlateCount(bool temperedPerk) noexcept {
    return temperedPerk ? 2u : 3u;
}

constexpr const char* armorPerkLabel(bool temperedPerk) noexcept {
    return temperedPerk ? "TEMPERED (2P)" : "STANDARD (3P)";
}

constexpr const char* damageIndicatorModeLabel(DamageIndicatorMode mode) noexcept {
    return (mode == DamageIndicatorMode::ClassicRed) ? "CLASSIC RED" : "WARZONE COLOR";
}

constexpr DamageIndicatorMode nextDamageIndicatorMode(DamageIndicatorMode mode) noexcept {
    return (mode == DamageIndicatorMode::WarzoneColor)
        ? DamageIndicatorMode::ClassicRed
        : DamageIndicatorMode::WarzoneColor;
}

// Classifies an incoming bullet hit according to Warzone's armor-damage rules:
// - If any base health damage was taken (armor empty or shattered mid-hit) -> HealthRed.
// - If armor absorbed the entire hit -> ArmorTemperedOrange (Tempered) or ArmorBlue (Standard).
// - armorBroken is true whenever armor was > 0 before the hit and reached 0 after the hit.
constexpr DamageHitClassification classifyDamageHit(f32 armorBefore,
                                                    f32 armorAbsorbed,
                                                    f32 hpDamage,
                                                    bool temperedPerk) noexcept {
    DamageHitClassification out{};
    const f32 armorAfter = (armorBefore > armorAbsorbed) ? (armorBefore - armorAbsorbed) : 0.0f;
    out.armorBroken = (armorBefore > 0.01f) && (armorAfter <= 0.01f);

    if (hpDamage > 0.01f || armorAbsorbed <= 0.01f) {
        out.hitType = DamageHitType::HealthRed;
    } else {
        out.hitType = temperedPerk ? DamageHitType::ArmorTemperedOrange : DamageHitType::ArmorBlue;
    }
    return out;
}

constexpr DamageColorRgb damageIndicatorRgb(DamageHitType type, DamageIndicatorMode mode) noexcept {
    if (mode == DamageIndicatorMode::ClassicRed || type == DamageHitType::HealthRed) {
        return {0.98f, 0.16f, 0.14f}; // Classic bright crimson health damage
    }
    if (type == DamageHitType::ArmorTemperedOrange) {
        return {1.00f, 0.56f, 0.10f}; // Tempered 2-plate armor amber-orange
    }
    return {0.14f, 0.66f, 1.00f};     // Warzone standard 3-plate armor blue
}

// Computes the screen-space relative threat angle in radians [-PI, PI]:
//   0      = straight ahead (top of screen)
//   +PI/2  = to the player's right
//   -PI/2  = to the player's left
//   +/-PI  = directly behind (bottom of screen)
inline f32 computeRelativeThreatAngleRad(f32 attackerDirX,
                                         f32 attackerDirZ,
                                         f32 playerFwdX,
                                         f32 playerFwdZ,
                                         f32 playerRightX,
                                         f32 playerRightZ) noexcept {
    const f32 rightDot = attackerDirX * playerRightX + attackerDirZ * playerRightZ;
    const f32 fwdDot = attackerDirX * playerFwdX + attackerDirZ * playerFwdZ;
    return std::atan2(rightDot, fwdDot);
}

// Zero-allocation fixed-capacity pool tracking simultaneous directional incoming-fire arcs.
class DamageIndicatorPool {
public:
    static constexpr size_t kMaxArcs = 8;
    static constexpr f32 kDefaultDurationSec = 1.15f;

    void clear() noexcept {
        for (DamageIndicatorArc& arc : m_arcs) {
            arc = DamageIndicatorArc{};
        }
    }

    void update(f32 dt) noexcept {
        const f32 step = std::max(0.0f, dt);
        for (DamageIndicatorArc& arc : m_arcs) {
            if (!arc.active) {
                continue;
            }
            arc.ageSec += step;
            if (arc.ageSec >= arc.durationSec) {
                arc.active = false;
            }
        }
    }

    // Registers an incoming shot from world XZ offset (dx, dz) pointing player -> attacker.
    // Coalesces rapid bursts from the same direction (< ~20 deg) so the arc pulses crisply
    // instead of cluttering the reticle, while upgrading immediately if armor breaks.
    void addHit(f32 dx, f32 dz, DamageHitType hitType, f32 damageAmount, bool armorBroken) noexcept {
        const f32 len = std::hypot(dx, dz);
        const f32 nx = (len > 1e-4f) ? (dx / len) : 0.0f;
        const f32 nz = (len > 1e-4f) ? (dz / len) : -1.0f;
        const f32 strength = std::clamp(0.68f + damageAmount * 0.025f, 0.68f, 1.35f);
        const f32 duration = armorBroken ? 1.35f : kDefaultDurationSec;

        // 1. Check for an active arc within ~20 degrees (cos(20 deg) ~= 0.94)
        for (DamageIndicatorArc& arc : m_arcs) {
            if (!arc.active) {
                continue;
            }
            const f32 d = arc.attackerDirX * nx + arc.attackerDirZ * nz;
            if (d >= 0.94f) {
                arc.attackerDirX = nx;
                arc.attackerDirZ = nz;
                arc.hitType = hitType;
                arc.ageSec = 0.0f;
                arc.durationSec = duration;
                arc.strength = std::max(arc.strength, strength);
                arc.armorBrokenOnHit = arc.armorBrokenOnHit || armorBroken;
                return;
            }
        }

        // 2. Otherwise use the first inactive slot, or recycle the oldest slot
        size_t chosen = 0;
        f32 oldestAge = -1.0f;
        for (size_t i = 0; i < kMaxArcs; ++i) {
            if (!m_arcs[i].active) {
                chosen = i;
                break;
            }
            if (m_arcs[i].ageSec > oldestAge) {
                oldestAge = m_arcs[i].ageSec;
                chosen = i;
            }
        }

        DamageIndicatorArc& dst = m_arcs[chosen];
        dst.active = true;
        dst.attackerDirX = nx;
        dst.attackerDirZ = nz;
        dst.hitType = hitType;
        dst.ageSec = 0.0f;
        dst.durationSec = duration;
        dst.strength = strength;
        dst.armorBrokenOnHit = armorBroken;
    }

    const DamageIndicatorArc* data() const noexcept { return m_arcs.data(); }
    static constexpr u32 capacity() noexcept { return static_cast<u32>(kMaxArcs); }

private:
    std::array<DamageIndicatorArc, kMaxArcs> m_arcs{};
};

} // namespace g68
