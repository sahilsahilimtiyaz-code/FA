#pragma once

#include "engine/core/Types.hpp"
#include <glm/glm.hpp>
#include <array>

namespace g68 {

enum class RangeHitZone : u8 {
    None = 0,
    Head = 1,
    UpperChest = 2,
    LowerTorso = 3,
    Limb = 4,
    SprayBoard = 5,
};

enum class RangeMoveMode : u8 {
    Static = 0,
    Walk = 1,
    Strafe = 2,
    Sprint = 3,
};

enum class RangePenResult : u8 {
    Unarmored = 0,
    FullPen = 1,
    MatchedPen = 2,
    LowPenBlunt = 3,
    ArmorShatter = 4,
};

struct RangeTarget {
    glm::vec3 pos{0.0f};
    f32 baseX = 0.0f;
    f32 distanceMeters = 10.0f;
    bool isRailTarget = false;
    f32 railPhase = 0.0f;
    f32 railHalfSpan = 6.2f;

    f32 hp = 100.0f;
    f32 maxHp = 100.0f;
    f32 armorHp = 75.0f;
    f32 maxArmorHp = 75.0f;
    u32 armorTier = 3;

    bool knockedDown = false;
    f32 knockdownTimer = 0.0f;
    f32 tiltAngleRad = 0.0f;
    f32 tiltVel = 0.0f;
    f32 firstHitTimeSec = -1.0f;
    bool drillTarget = false;
};

struct RangeHitPopup {
    glm::vec3 worldPos{0.0f};
    f32 damage = 0.0f;
    f32 armorDamage = 0.0f;
    f32 age = 0.0f;
    f32 maxLife = 1.05f;
    RangeHitZone zone = RangeHitZone::UpperChest;
    RangePenResult penResult = RangePenResult::Unarmored;
    bool active = false;
};

struct RangeSprayMark {
    glm::vec3 worldPos{0.0f};
    bool active = false;
};

struct RangeShotOutcome {
    bool hit = false;
    bool hitSprayBoard = false;
    i32 targetIndex = -1;
    RangeHitZone zone = RangeHitZone::None;
    RangePenResult penResult = RangePenResult::Unarmored;
    glm::vec3 hitPos{0.0f};
    glm::vec3 hitNormal{0.0f, 0.0f, 1.0f};
    f32 distanceM = 0.0f;
    f32 fleshDamage = 0.0f;
    f32 armorDamage = 0.0f;
    bool targetDowned = false;
    bool armorBroken = false;
};

struct RangeTelemetry {
    f32 dps = 0.0f;
    f32 lastTtkMs = 0.0f;
    f32 bestTtkMs = 0.0f;
    f32 totalDamage = 0.0f;
    u32 shotsFired = 0;
    u32 shotsHit = 0;
    u32 headshots = 0;
    u32 targetsDown = 0;

    f32 lastShotDamage = 0.0f;
    f32 lastShotArmorDamage = 0.0f;
    f32 lastShotDistanceM = 0.0f;
    RangeHitZone lastShotZone = RangeHitZone::None;
    RangePenResult lastShotPen = RangePenResult::Unarmored;

    u32 armorTier = 3;
    RangeMoveMode moveMode = RangeMoveMode::Walk;

    bool drillActive = false;
    f32 drillTimeRemainingSec = 0.0f;
    u32 drillScore = 0;
    u32 drillBestScore = 0;

    f32 accuracyPercent() const noexcept {
        return (shotsFired > 0u) ? (100.0f * static_cast<f32>(shotsHit) / static_cast<f32>(shotsFired)) : 0.0f;
    }
    f32 headshotPercent() const noexcept {
        return (shotsHit > 0u) ? (100.0f * static_cast<f32>(headshots) / static_cast<f32>(shotsHit)) : 0.0f;
    }
};

// 100% Delta Force Black Site Firing Range simulation (zero per-frame heap allocations):
// - 6 static distance-lane targets (10m, 20m, 30m, 50m, 75m, 100m) + 3 overhead moving-rail targets (20m, 30m, 50m)
// - Lv.0 - Lv.6 Delta Force ballistic armor penetration & durability shred rules
// - 10m white Spray-Pattern / Recoil Grouping Board with persistent impact marks
// - Real-time DPS, TTK (ms), Accuracy %, Headshot %, floating damage popups, and 30s Timed Target Drill
class FiringRangeSystem {
public:
    static constexpr u32 kMaxRangeTargets = 9;
    static constexpr u32 kMaxHitPopups = 16;
    static constexpr u32 kMaxSprayMarks = 64;
    static constexpr u32 kMaxArmorTier = 6;
    static constexpr f32 kDrillDurationSec = 30.0f;

    FiringRangeSystem() noexcept;

    void setEnabled(bool enabled) noexcept;
    bool isEnabled() const noexcept { return m_enabled; }

    void resetAll() noexcept;
    void setArmorTier(u32 tier) noexcept;
    void cycleArmorTier() noexcept;
    void setMoveMode(RangeMoveMode mode) noexcept;
    void cycleMoveMode() noexcept;
    void toggleTimedDrill() noexcept;

    void update(f32 dt) noexcept;

    // Registers a player gunshot, performs analytical ray-box hit testing against all standing
    // targets and the 10m spray-pattern wall, applies Delta Force Lv.0-6 ballistic armor math,
    // updates DPS/TTK/drill telemetry, and spawns floating damage popups or spray marks.
    RangeShotOutcome processShot(const glm::vec3& rayOrigin,
                                 const glm::vec3& rayDir,
                                 f32 maxDist,
                                 f32 baseBodyDamage,
                                 f32 baseHeadDamage,
                                 f32 baseLimbDamage,
                                 f32 falloffStartDist,
                                 f32 falloffEndDist,
                                 u32 ammoPenTier) noexcept;

    const std::array<RangeTarget, kMaxRangeTargets>& targets() const noexcept { return m_targets; }
    const std::array<RangeHitPopup, kMaxHitPopups>& popups() const noexcept { return m_popups; }
    const std::array<RangeSprayMark, kMaxSprayMarks>& sprayMarks() const noexcept { return m_sprayMarks; }
    const RangeTelemetry& telemetry() const noexcept { return m_telemetry; }

    static f32 armorMaxDurability(u32 tier) noexcept;
    static const char* armorTierLabel(u32 tier) noexcept;
    static glm::vec4 armorTierColor(u32 tier) noexcept;
    static const char* moveModeLabel(RangeMoveMode mode) noexcept;
    static const char* hitZoneLabel(RangeHitZone zone) noexcept;
    static const char* penResultLabel(RangePenResult pen) noexcept;

private:
    struct DamageSample {
        f32 timeSec = 0.0f;
        f32 damage = 0.0f;
        bool valid = false;
    };

    void setupTargetRoster() noexcept;
    void resetTargetState(RangeTarget& t) noexcept;
    void pushDamageSample(f32 dmg) noexcept;
    void spawnPopup(const glm::vec3& worldPos,
                    f32 fleshDmg,
                    f32 armorDmg,
                    RangeHitZone zone,
                    RangePenResult pen) noexcept;
    void addSprayMark(const glm::vec3& worldPos) noexcept;
    void pickDrillTargets() noexcept;
    u32 nextRand() noexcept;

    bool m_enabled = false;
    f32 m_clockSec = 0.0f;
    u32 m_rngState = 0x5D3F19A7u;
    u32 m_popupCursor = 0;
    u32 m_sprayCursor = 0;
    u32 m_damageCursor = 0;

    std::array<RangeTarget, kMaxRangeTargets> m_targets{};
    std::array<RangeHitPopup, kMaxHitPopups> m_popups{};
    std::array<RangeSprayMark, kMaxSprayMarks> m_sprayMarks{};
    std::array<DamageSample, 64> m_damageRing{};
    RangeTelemetry m_telemetry{};
};

} // namespace g68
