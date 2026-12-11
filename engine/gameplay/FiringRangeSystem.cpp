#include "engine/gameplay/FiringRangeSystem.hpp"
#include <algorithm>
#include <cmath>

namespace g68 {

namespace {

bool intersectRayAABB(const glm::vec3& ro,
                      const glm::vec3& rd,
                      const glm::vec3& bmin,
                      const glm::vec3& bmax,
                      f32 maxT,
                      f32& outT,
                      glm::vec3& outNormal) noexcept {
    f32 tMin = 0.0f;
    f32 tMax = maxT;
    i32 hitAxis = -1;
    f32 hitSign = 1.0f;

    for (i32 axis = 0; axis < 3; ++axis) {
        const f32 d = rd[axis];
        const f32 o = ro[axis];
        if (std::abs(d) < 1e-6f) {
            if (o < bmin[axis] || o > bmax[axis]) {
                return false;
            }
            continue;
        }
        const f32 invD = 1.0f / d;
        f32 t1 = (bmin[axis] - o) * invD;
        f32 t2 = (bmax[axis] - o) * invD;
        f32 sign = -1.0f;
        if (t1 > t2) {
            std::swap(t1, t2);
            sign = 1.0f;
        }
        if (t1 > tMin) {
            tMin = t1;
            hitAxis = axis;
            hitSign = sign;
        }
        tMax = std::min(tMax, t2);
        if (tMin > tMax) {
            return false;
        }
    }

    if (tMin < 0.0f || tMin > maxT) {
        return false;
    }
    outT = tMin;
    outNormal = glm::vec3(0.0f, 0.0f, 1.0f);
    if (hitAxis >= 0) {
        outNormal = glm::vec3(0.0f);
        outNormal[hitAxis] = hitSign;
    }
    return true;
}

} // namespace

FiringRangeSystem::FiringRangeSystem() noexcept {
    setupTargetRoster();
}

void FiringRangeSystem::setEnabled(bool enabled) noexcept {
    m_enabled = enabled;
    if (enabled) {
        resetAll();
    }
}

f32 FiringRangeSystem::armorMaxDurability(u32 tier) noexcept {
    switch (std::min(tier, kMaxArmorTier)) {
        case 0: return 0.0f;
        case 1: return 40.0f;
        case 2: return 55.0f;
        case 3: return 75.0f;
        case 4: return 95.0f;
        case 5: return 115.0f;
        case 6: return 140.0f;
        default: return 75.0f;
    }
}

const char* FiringRangeSystem::armorTierLabel(u32 tier) noexcept {
    switch (std::min(tier, kMaxArmorTier)) {
        case 0: return "LV.0 NONE";
        case 1: return "LV.1 GRAY";
        case 2: return "LV.2 GREEN";
        case 3: return "LV.3 BLUE";
        case 4: return "LV.4 PURPLE";
        case 5: return "LV.5 GOLD";
        case 6: return "LV.6 RED";
        default: return "LV.3 BLUE";
    }
}

glm::vec4 FiringRangeSystem::armorTierColor(u32 tier) noexcept {
    switch (std::min(tier, kMaxArmorTier)) {
        case 0: return {0.72f, 0.74f, 0.78f, 1.0f};
        case 1: return {0.68f, 0.72f, 0.76f, 1.0f};
        case 2: return {0.22f, 0.84f, 0.44f, 1.0f};
        case 3: return {0.24f, 0.62f, 1.00f, 1.0f};
        case 4: return {0.74f, 0.38f, 1.00f, 1.0f};
        case 5: return {1.00f, 0.74f, 0.16f, 1.0f};
        case 6: return {0.98f, 0.24f, 0.28f, 1.0f};
        default: return {0.24f, 0.62f, 1.00f, 1.0f};
    }
}

const char* FiringRangeSystem::moveModeLabel(RangeMoveMode mode) noexcept {
    switch (mode) {
        case RangeMoveMode::Static: return "STATIC";
        case RangeMoveMode::Walk:   return "WALK";
        case RangeMoveMode::Strafe: return "STRAFE";
        case RangeMoveMode::Sprint: return "SPRINT";
        default: return "WALK";
    }
}

const char* FiringRangeSystem::hitZoneLabel(RangeHitZone zone) noexcept {
    switch (zone) {
        case RangeHitZone::Head:       return "HEAD";
        case RangeHitZone::UpperChest: return "CHEST";
        case RangeHitZone::LowerTorso: return "TORSO";
        case RangeHitZone::Limb:       return "LIMB";
        case RangeHitZone::SprayBoard: return "SPRAY";
        default: return "---";
    }
}

const char* FiringRangeSystem::penResultLabel(RangePenResult pen) noexcept {
    switch (pen) {
        case RangePenResult::Unarmored:    return "FLESH";
        case RangePenResult::FullPen:      return "FULL PEN";
        case RangePenResult::MatchedPen:   return "PARTIAL PEN";
        case RangePenResult::LowPenBlunt:  return "LOW PEN";
        case RangePenResult::ArmorShatter: return "ARMOR BREAK";
        default: return "FLESH";
    }
}

void FiringRangeSystem::setupTargetRoster() noexcept {
    // 6 Static Distance-Lane Silhouette Targets (10m, 20m, 30m, 50m, 75m, 100m)
    // Staggered across X so every lane has a crystal-clear unobstructed sightline from the firing bench!
    struct LaneDef { f32 x; f32 dist; bool rail; f32 phase; };
    static constexpr LaneDef kDefs[kMaxRangeTargets] = {
        { -5.2f,  10.0f, false, 0.0f },
        { -3.0f,  20.0f, false, 0.0f },
        { -0.9f,  30.0f, false, 0.0f },
        {  1.2f,  50.0f, false, 0.0f },
        {  3.5f,  75.0f, false, 0.0f },
        {  5.8f, 100.0f, false, 0.0f },
        // 3 Overhead-Rail Moving Targets on the 20m, 30m, and 50m steel gantry beams
        {  0.0f,  20.0f, true,  0.00f },
        {  2.4f,  30.0f, true,  2.09f },
        { -2.4f,  50.0f, true,  4.18f },
    };

    for (u32 i = 0; i < kMaxRangeTargets; ++i) {
        auto& t = m_targets[i];
        t = RangeTarget{};
        t.baseX = kDefs[i].x;
        t.distanceMeters = kDefs[i].dist;
        t.isRailTarget = kDefs[i].rail;
        t.railPhase = kDefs[i].phase;
        t.railHalfSpan = (kDefs[i].dist <= 20.0f) ? 5.6f : 6.4f;
        t.pos = {t.baseX, 0.0f, -t.distanceMeters};
        t.armorTier = m_telemetry.armorTier;
        resetTargetState(t);
    }
}

void FiringRangeSystem::resetTargetState(RangeTarget& t) noexcept {
    t.armorTier = m_telemetry.armorTier;
    t.maxHp = 100.0f;
    t.hp = t.maxHp;
    t.maxArmorHp = armorMaxDurability(t.armorTier);
    t.armorHp = t.maxArmorHp;
    t.knockedDown = false;
    t.knockdownTimer = 0.0f;
    t.tiltAngleRad = 0.0f;
    t.tiltVel = 0.0f;
    t.firstHitTimeSec = -1.0f;
}

void FiringRangeSystem::resetAll() noexcept {
    const u32 savedTier = m_telemetry.armorTier;
    const RangeMoveMode savedMove = m_telemetry.moveMode;
    const u32 savedBest = m_telemetry.drillBestScore;

    m_telemetry = RangeTelemetry{};
    m_telemetry.armorTier = savedTier;
    m_telemetry.moveMode = savedMove;
    m_telemetry.drillBestScore = savedBest;

    m_clockSec = 0.0f;
    m_popupCursor = 0;
    m_sprayCursor = 0;
    m_damageCursor = 0;
    for (auto& p : m_popups) p.active = false;
    for (auto& s : m_sprayMarks) s.active = false;
    for (auto& d : m_damageRing) d.valid = false;

    setupTargetRoster();
}

void FiringRangeSystem::setArmorTier(u32 tier) noexcept {
    m_telemetry.armorTier = std::min(tier, kMaxArmorTier);
    for (auto& t : m_targets) {
        t.armorTier = m_telemetry.armorTier;
        t.maxArmorHp = armorMaxDurability(t.armorTier);
        t.armorHp = t.maxArmorHp;
        t.hp = t.maxHp;
        t.knockedDown = false;
        t.knockdownTimer = 0.0f;
        t.firstHitTimeSec = -1.0f;
    }
}

void FiringRangeSystem::cycleArmorTier() noexcept {
    setArmorTier((m_telemetry.armorTier + 1u) % (kMaxArmorTier + 1u));
}

void FiringRangeSystem::setMoveMode(RangeMoveMode mode) noexcept {
    m_telemetry.moveMode = mode;
}

void FiringRangeSystem::cycleMoveMode() noexcept {
    const u32 next = (static_cast<u32>(m_telemetry.moveMode) + 1u) % 4u;
    m_telemetry.moveMode = static_cast<RangeMoveMode>(next);
}

void FiringRangeSystem::toggleTimedDrill() noexcept {
    if (m_telemetry.drillActive) {
        m_telemetry.drillActive = false;
        m_telemetry.drillTimeRemainingSec = 0.0f;
        for (auto& t : m_targets) {
            t.drillTarget = false;
            resetTargetState(t);
        }
        return;
    }

    m_telemetry.drillActive = true;
    m_telemetry.drillTimeRemainingSec = kDrillDurationSec;
    m_telemetry.drillScore = 0;
    for (auto& t : m_targets) {
        t.drillTarget = false;
        resetTargetState(t);
        t.knockedDown = true;
        t.tiltAngleRad = 1.42f;
    }
    pickDrillTargets();
}

u32 FiringRangeSystem::nextRand() noexcept {
    m_rngState = m_rngState * 1664525u + 1013904223u;
    return m_rngState;
}

void FiringRangeSystem::pickDrillTargets() noexcept {
    // Keep 3 active targets popped up simultaneously during the 30s drill
    u32 activeCount = 0;
    for (const auto& t : m_targets) {
        if (t.drillTarget && !t.knockedDown) {
            ++activeCount;
        }
    }
    u32 guard = 0;
    while (activeCount < 3u && guard < 32u) {
        ++guard;
        const u32 idx = nextRand() % kMaxRangeTargets;
        auto& t = m_targets[idx];
        if (!t.drillTarget || t.knockedDown) {
            resetTargetState(t);
            t.drillTarget = true;
            ++activeCount;
        }
    }
}

void FiringRangeSystem::update(f32 dt) noexcept {
    if (!m_enabled) {
        return;
    }
    dt = std::clamp(dt, 0.0001f, 0.05f);
    m_clockSec += dt;

    // 1. Overhead-rail moving targets speed based on RangeMoveMode
    f32 railSpeed = 0.0f;
    switch (m_telemetry.moveMode) {
        case RangeMoveMode::Static: railSpeed = 0.0f; break;
        case RangeMoveMode::Walk:   railSpeed = 1.85f; break;
        case RangeMoveMode::Strafe: railSpeed = 3.45f; break;
        case RangeMoveMode::Sprint: railSpeed = 5.40f; break;
    }

    for (auto& t : m_targets) {
        if (t.isRailTarget) {
            if (railSpeed > 0.01f) {
                const f32 omega = railSpeed / std::max(t.railHalfSpan, 1.0f);
                t.railPhase += dt * omega;
                t.pos.x = std::sin(t.railPhase) * t.railHalfSpan;
            }
        }

        // Physical spring-hinge tilt & auto pop-up recovery
        if (t.knockedDown) {
            const f32 targetAngle = 1.44f; // ~82 deg tipped back
            t.tiltAngleRad = glm::mix(t.tiltAngleRad, targetAngle, 1.0f - std::exp(-12.0f * dt));
            t.tiltVel = 0.0f;

            if (!m_telemetry.drillActive) {
                t.knockdownTimer += dt;
                if (t.knockdownTimer >= 2.35f) {
                    resetTargetState(t);
                }
            }
        } else {
            // Spring-damped wobble back to upright 0 rad
            const f32 accel = -140.0f * t.tiltAngleRad - 15.0f * t.tiltVel;
            t.tiltVel += accel * dt;
            t.tiltAngleRad += t.tiltVel * dt;
            t.tiltAngleRad = std::clamp(t.tiltAngleRad, -0.35f, 1.48f);
        }
    }

    // 2. Timed 30s Target Drill countdown
    if (m_telemetry.drillActive) {
        m_telemetry.drillTimeRemainingSec = std::max(0.0f, m_telemetry.drillTimeRemainingSec - dt);
        if (m_telemetry.drillTimeRemainingSec <= 0.0f) {
            m_telemetry.drillActive = false;
            m_telemetry.drillBestScore = std::max(m_telemetry.drillBestScore, m_telemetry.drillScore);
            for (auto& t : m_targets) {
                t.drillTarget = false;
                resetTargetState(t);
            }
        }
    }

    // 3. Advance & fade floating world-space damage popups
    for (auto& p : m_popups) {
        if (!p.active) continue;
        p.age += dt;
        p.worldPos.y += dt * 0.65f;
        if (p.age >= p.maxLife) {
            p.active = false;
        }
    }

    // 4. Rolling DPS calculation over active 3.0s engagement window
    f32 windowDmg = 0.0f;
    f32 earliestT = m_clockSec;
    f32 latestT = 0.0f;
    u32 sampleCount = 0;
    for (auto& s : m_damageRing) {
        if (!s.valid) continue;
        if (m_clockSec - s.timeSec > 3.2f) {
            s.valid = false;
            continue;
        }
        windowDmg += s.damage;
        earliestT = std::min(earliestT, s.timeSec);
        latestT = std::max(latestT, s.timeSec);
        ++sampleCount;
    }
    if (sampleCount == 0u || (m_clockSec - latestT) > 3.0f) {
        m_telemetry.dps = 0.0f;
    } else {
        const f32 span = std::clamp(std::max(m_clockSec - earliestT, latestT - earliestT), 0.25f, 3.0f);
        m_telemetry.dps = windowDmg / span;
    }
}

void FiringRangeSystem::pushDamageSample(f32 dmg) noexcept {
    m_damageRing[m_damageCursor] = {m_clockSec, dmg, true};
    m_damageCursor = (m_damageCursor + 1u) % static_cast<u32>(m_damageRing.size());
}

void FiringRangeSystem::spawnPopup(const glm::vec3& worldPos,
                                   f32 fleshDmg,
                                   f32 armorDmg,
                                   RangeHitZone zone,
                                   RangePenResult pen) noexcept {
    auto& p = m_popups[m_popupCursor];
    m_popupCursor = (m_popupCursor + 1u) % kMaxHitPopups;
    p.worldPos = worldPos + glm::vec3(0.0f, 0.14f, 0.06f);
    p.damage = fleshDmg;
    p.armorDamage = armorDmg;
    p.age = 0.0f;
    p.maxLife = 1.05f;
    p.zone = zone;
    p.penResult = pen;
    p.active = true;
}

void FiringRangeSystem::addSprayMark(const glm::vec3& worldPos) noexcept {
    auto& s = m_sprayMarks[m_sprayCursor];
    m_sprayCursor = (m_sprayCursor + 1u) % kMaxSprayMarks;
    s.worldPos = worldPos;
    s.active = true;
}

RangeShotOutcome FiringRangeSystem::processShot(const glm::vec3& rayOrigin,
                                                const glm::vec3& rayDir,
                                                f32 maxDist,
                                                f32 baseBodyDamage,
                                                f32 baseHeadDamage,
                                                f32 baseLimbDamage,
                                                f32 falloffStartDist,
                                                f32 falloffEndDist,
                                                u32 ammoPenTier) noexcept {
    RangeShotOutcome out{};
    if (!m_enabled) {
        return out;
    }

    ++m_telemetry.shotsFired;

    f32 bestT = maxDist;
    i32 bestTarget = -1;
    RangeHitZone bestZone = RangeHitZone::None;
    glm::vec3 bestNormal{0.0f, 0.0f, 1.0f};

    // 1. Test ray against all upright range targets (Head, Upper Chest, Lower Torso, Limbs)
    for (u32 i = 0; i < kMaxRangeTargets; ++i) {
        const auto& t = m_targets[i];
        if (t.knockedDown) {
            continue;
        }
        const glm::vec3 c = t.pos;
        struct ZoneBox {
            glm::vec3 bmin;
            glm::vec3 bmax;
            RangeHitZone zone;
        };
        const ZoneBox boxes[4] = {
            {{c.x - 0.14f, 1.45f, c.z - 0.09f}, {c.x + 0.14f, 1.78f, c.z + 0.09f}, RangeHitZone::Head},
            {{c.x - 0.27f, 0.90f, c.z - 0.09f}, {c.x + 0.27f, 1.45f, c.z + 0.09f}, RangeHitZone::UpperChest},
            {{c.x - 0.25f, 0.56f, c.z - 0.08f}, {c.x + 0.25f, 0.90f, c.z + 0.08f}, RangeHitZone::LowerTorso},
            {{c.x - 0.27f, 0.14f, c.z - 0.08f}, {c.x + 0.27f, 0.56f, c.z + 0.08f}, RangeHitZone::Limb},
        };

        for (const auto& zb : boxes) {
            f32 hitT = 0.0f;
            glm::vec3 hitN{0.0f, 0.0f, 1.0f};
            if (intersectRayAABB(rayOrigin, rayDir, zb.bmin, zb.bmax, bestT, hitT, hitN)) {
                bestT = hitT;
                bestTarget = static_cast<i32>(i);
                bestZone = zb.zone;
                bestNormal = hitN;
            }
        }
    }

    // 2. Test ray against 10m Spray-Pattern / Recoil Testing Board (x in [7.4, 11.6], y in [0.45, 2.95], z = -9.98)
    {
        f32 boardT = 0.0f;
        glm::vec3 boardN{0.0f, 0.0f, 1.0f};
        if (intersectRayAABB(rayOrigin, rayDir,
                             {7.40f, 0.45f, -10.06f},
                             {11.60f, 2.95f, -9.94f},
                             bestT, boardT, boardN)) {
            bestT = boardT;
            bestTarget = -1;
            bestZone = RangeHitZone::SprayBoard;
            bestNormal = boardN;
        }
    }

    if (bestZone == RangeHitZone::None) {
        return out;
    }

    out.hit = true;
    out.distanceM = bestT;
    out.hitPos = rayOrigin + rayDir * bestT;
    out.hitNormal = bestNormal;
    out.zone = bestZone;

    if (bestZone == RangeHitZone::SprayBoard) {
        out.hitSprayBoard = true;
        ++m_telemetry.shotsHit;
        addSprayMark(glm::vec3(out.hitPos.x, out.hitPos.y, -9.945f));
        m_telemetry.lastShotZone = RangeHitZone::SprayBoard;
        m_telemetry.lastShotDistanceM = bestT;
        m_telemetry.lastShotDamage = 0.0f;
        m_telemetry.lastShotArmorDamage = 0.0f;
        m_telemetry.lastShotPen = RangePenResult::Unarmored;
        return out;
    }

    // 3. Apply Delta Force Distance Falloff + Zone Multipliers + Lv.0-Lv.6 Ballistic Armor Penetration!
    auto& target = m_targets[static_cast<size_t>(bestTarget)];
    out.targetIndex = bestTarget;
    ++m_telemetry.shotsHit;
    if (bestZone == RangeHitZone::Head) {
        ++m_telemetry.headshots;
    }

    if (target.firstHitTimeSec < 0.0f) {
        target.firstHitTimeSec = m_clockSec;
    }

    const f32 falloffRange = std::max(falloffEndDist - falloffStartDist, 1.0f);
    const f32 falloffT = std::clamp((bestT - falloffStartDist) / falloffRange, 0.0f, 1.0f);
    const f32 distMult = glm::mix(1.0f, 0.62f, falloffT);

    f32 rawDamage = baseBodyDamage * distMult;
    if (bestZone == RangeHitZone::Head) {
        rawDamage = baseHeadDamage * distMult;
    } else if (bestZone == RangeHitZone::UpperChest) {
        rawDamage = baseBodyDamage * 1.12f * distMult;
    } else if (bestZone == RangeHitZone::Limb) {
        rawDamage = baseLimbDamage * distMult;
    }

    // Armor protects Head (helmet) and UpperChest (plate carrier) when armorTier > 0 and armorHp > 0
    const bool armorCoversZone = (bestZone == RangeHitZone::Head || bestZone == RangeHitZone::UpperChest);
    const bool hasActiveArmor = armorCoversZone && (target.armorTier > 0u) && (target.armorHp > 0.0f);

    f32 fleshDmg = rawDamage;
    f32 armorDmg = 0.0f;
    RangePenResult penRes = RangePenResult::Unarmored;

    if (hasActiveArmor) {
        if (ammoPenTier > target.armorTier) {
            // Higher ammo pen punches cleanly through ballistic armor
            fleshDmg = rawDamage * 0.95f;
            armorDmg = rawDamage * 0.45f;
            penRes = RangePenResult::FullPen;
        } else if (ammoPenTier == target.armorTier) {
            // Equal tier: ~68% flesh bleed-through + heavy plate durability shred
            fleshDmg = rawDamage * 0.68f;
            armorDmg = rawDamage * 0.85f;
            penRes = RangePenResult::MatchedPen;
        } else {
            // Under-penetrating round: blunt trauma only until plate shatters!
            const u32 gap = target.armorTier - ammoPenTier;
            const f32 bluntRatio = (gap == 1u) ? 0.28f : 0.14f;
            fleshDmg = rawDamage * bluntRatio;
            armorDmg = rawDamage * (gap == 1u ? 0.92f : 0.72f);
            penRes = RangePenResult::LowPenBlunt;
        }

        const f32 prevArmor = target.armorHp;
        target.armorHp = std::max(0.0f, target.armorHp - armorDmg);
        if (prevArmor > 0.0f && target.armorHp <= 0.0f) {
            out.armorBroken = true;
            penRes = RangePenResult::ArmorShatter;
            // Overflow damage bleeds directly into flesh when armor breaks
            const f32 overflow = std::max(0.0f, armorDmg - prevArmor);
            fleshDmg += overflow * 0.55f;
        }
    }

    target.hp = std::max(0.0f, target.hp - fleshDmg);
    target.tiltVel += (bestZone == RangeHitZone::Head) ? 7.2f : 4.8f;

    out.fleshDamage = fleshDmg;
    out.armorDamage = armorDmg;
    out.penResult = penRes;

    m_telemetry.totalDamage += fleshDmg;
    m_telemetry.lastShotDamage = fleshDmg;
    m_telemetry.lastShotArmorDamage = armorDmg;
    m_telemetry.lastShotDistanceM = bestT;
    m_telemetry.lastShotZone = bestZone;
    m_telemetry.lastShotPen = penRes;

    pushDamageSample(fleshDmg);
    spawnPopup(out.hitPos, fleshDmg, armorDmg, bestZone, penRes);

    // Target knockdown & exact TTK measurement (ms)
    if (target.hp <= 0.0f) {
        target.knockedDown = true;
        target.knockdownTimer = 0.0f;
        out.targetDowned = true;
        ++m_telemetry.targetsDown;

        const f32 ttkMs = std::max(0.0f, (m_clockSec - target.firstHitTimeSec) * 1000.0f);
        m_telemetry.lastTtkMs = ttkMs;
        if (m_telemetry.bestTtkMs <= 0.0f || ttkMs < m_telemetry.bestTtkMs) {
            m_telemetry.bestTtkMs = ttkMs;
        }

        if (m_telemetry.drillActive && target.drillTarget) {
            target.drillTarget = false;
            m_telemetry.drillScore += (bestZone == RangeHitZone::Head) ? 150u : 100u;
            m_telemetry.drillBestScore = std::max(m_telemetry.drillBestScore, m_telemetry.drillScore);
            pickDrillTargets();
        }
    }

    return out;
}

} // namespace g68
