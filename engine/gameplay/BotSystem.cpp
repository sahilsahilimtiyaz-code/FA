#include "engine/gameplay/BotSystem.hpp"
#include "drydock7/CombatVFX.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace g68 {

namespace {

constexpr f32 kPi = 3.14159265f;
constexpr f32 kTwoPi = 6.2831853f;

f32 wrapAngle(f32 a) noexcept {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

f32 lerpAngle(f32 from, f32 to, f32 alpha) noexcept {
    return wrapAngle(from + wrapAngle(to - from) * alpha);
}

void copyLabel(char* dst, size_t cap, const char* src) noexcept {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

AABB approxBoxBounds(const glm::mat4& m, f32 radius) noexcept {
    const glm::vec3 c(m[3].x, m[3].y, m[3].z);
    return {{c.x - radius, c.y - radius, c.z - radius},
            {c.x + radius, c.y + radius, c.z + radius}};
}

} // namespace

BotSystem::BotSystem() {
    m_renderParts.init(kMaxRenderParts);
    m_shotEvents.init(kMaxShotEvents);
    m_skinBonePalette.fill(glm::mat4(1.0f));
}

f32 BotSystem::nextRand01() noexcept {
    m_rngState = m_rngState * 1664525u + 1013904223u;
    return static_cast<f32>((m_rngState >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

void BotSystem::init(const MapManifest& manifest,
                     const BotMeshIndices& meshes,
                     PhysicsWorld& physics,
                     size_t activeBotCount) {
    m_meshes = meshes;
    m_playerKills = 0;
    m_hitConfirm = HitConfirmEvent{};
    for (auto& kf : m_killFeed) {
        kf = KillFeedEntry{};
    }

    m_spawnCount = static_cast<u32>(std::min(manifest.botSpawns.size(), kMaxSpawns));
    for (u32 i = 0; i < m_spawnCount; ++i) {
        m_spawns[i] = manifest.botSpawns[i];
    }
    if (m_spawnCount == 0) {
        m_spawns[0] = {0.0f, 0.0f, -15.0f};
        m_spawnCount = 1;
    }

    m_coverCount = static_cast<u32>(std::min(manifest.coverNodes.size(), kMaxCovers));
    for (u32 i = 0; i < m_coverCount; ++i) {
        m_covers[i] = manifest.coverNodes[i];
    }

    m_waypointCount = static_cast<u32>(std::min(manifest.patrolWaypoints.size(), kMaxWaypoints));
    for (u32 i = 0; i < m_waypointCount; ++i) {
        m_waypoints[i] = manifest.patrolWaypoints[i];
    }

    m_navGraph = manifest.navGraph;
    m_drydockData = manifest.drydockData;
    m_isTeamSkirmish = manifest.isTeamSkirmish;
    m_worldHalfExtent = std::max(manifest.worldHalfExtent - 8.0f, 30.0f);
    m_activeBotCount = static_cast<u32>(std::min(activeBotCount, kMaxBots));

    if (m_meshes.hasSkinnedRig) {
        for (u32 i = 0; i < kMaxBots; ++i) {
            m_animators[i].setRig(m_meshes.operatorRig);
        }
    }

    resetMatch(physics);
}

void BotSystem::resetMatch(PhysicsWorld& physics) noexcept {
    static constexpr const char* kCallsigns[kMaxBots] = {
        "OP-01", "OP-02", "OP-03", "OP-04",
        "OP-05", "OP-06", "OP-07", "OP-08",
        "OP-09", "OP-10", "OP-11", "OP-12",
        "OP-13", "OP-14", "OP-15", "OP-16",
    };

    m_playerKills = 0;
    m_hitConfirm = HitConfirmEvent{};
    for (auto& kf : m_killFeed) {
        kf = KillFeedEntry{};
    }

    for (u32 i = 0; i < kMaxBots; ++i) {
        BotEntity& b = m_bots[i];
        b = BotEntity{};
        b.id = static_cast<i32>(i);
        copyLabel(b.name, sizeof(b.name), kCallsigns[i]);
        b.enabled = (i < m_activeBotCount);
        b.maxArmor = (m_isTeamSkirmish || m_drydockData) ? 50.0f : 0.0f;
        b.aiTimer = static_cast<f32>(i) * 0.008f; // Staggered 20 Hz update cadence

        if (b.enabled) {
            const glm::vec3 sp = m_spawns[i % m_spawnCount];
            const u32 wp = (m_waypointCount > 0) ? ((i * 2u) % m_waypointCount) : 0u;
            spawnBotAt(b, sp, wp);
            if (m_meshes.hasSkinnedRig) {
                m_animators[i].setRig(m_meshes.operatorRig);
                m_animators[i].transitionTo(AnimClipState::Idle, 0.0f, true);
            }
            physics.syncBotCapsule(i, b.pos, true);
        } else {
            physics.syncBotCapsule(i, {0.0f, -120.0f, 0.0f}, false);
            physics.setBotHitVolume(i, BotHitVolume{});
        }
    }
    m_aliveBots = m_activeBotCount;
}

void BotSystem::spawnBotAt(BotEntity& bot, glm::vec3 spawnPos, u32 wpIdx) noexcept {
    bot.state = BotState::Patrol;
    bot.pos = spawnPos;
    bot.vel = glm::vec3(0.0f);
    bot.yaw = std::atan2(-spawnPos.x, -(20.0f - spawnPos.z));
    bot.targetYaw = bot.yaw;
    bot.hp = bot.maxHp;
    bot.armor = bot.maxArmor;
    bot.crouchBlend = 0.0f;
    bot.deathBlend = 0.0f;
    bot.flinchTimer = 0.0f;
    bot.stunTimer = 0.0f;
    bot.aimBlend = 0.0f;
    bot.deathKnockbackVel = glm::vec3(0.0f);
    bot.reactionTimer = 0.0f;
    bot.burstCooldown = 0.35f + nextRand01() * 0.4f;
    bot.shotInterval = 0.0f;
    bot.burstRemaining = 0;
    bot.magAmmo = 24;
    bot.reloadTimer = 0.0f;
    bot.respawnTimer = 0.0f;
    bot.coverHoldTimer = 0.0f;
    bot.strafeDir = (nextRand01() > 0.5f) ? 1.0f : -1.0f;
    bot.strafeTimer = 1.2f + nextRand01() * 1.4f;
    bot.losMemoryTimer = 0.0f;
    bot.waypointIdx = wpIdx;
    bot.prevWaypointIdx = -1;
    bot.coverIdx = -1;
}

void BotSystem::pushKillFeed(const char* killer, const char* victim, const char* weapon, bool headshot) noexcept {
    // Shift older entries down (zero allocations)
    for (size_t i = kMaxKillFeed - 1; i > 0; --i) {
        m_killFeed[i] = m_killFeed[i - 1];
    }
    KillFeedEntry& e = m_killFeed[0];
    e.active = true;
    copyLabel(e.killer, sizeof(e.killer), killer);
    copyLabel(e.victim, sizeof(e.victim), victim);
    copyLabel(e.weapon, sizeof(e.weapon), weapon);
    e.headshot = headshot;
    e.ageSec = 0.0f;
}

void BotSystem::notifyPlayerEliminated(const char* killerName) noexcept {
    pushKillFeed(killerName ? killerName : "HOSTILE", "YOU", "RIFLE", false);
}

ShotImpactOutcome BotSystem::applyPlayerShotHit(i32 botId,
                                                HitZone zone,
                                                f32 hitDistance,
                                                const WeaponSpec& weapon,
                                                const char* weaponName,
                                                glm::vec3 playerPos,
                                                glm::vec3 shotDir) noexcept {
    ShotImpactOutcome out{};
    if (botId < 0 || botId >= static_cast<i32>(kMaxBots)) {
        return out;
    }
    BotEntity& bot = m_bots[static_cast<size_t>(botId)];
    if (!bot.enabled || bot.state == BotState::Eliminated) {
        return out;
    }

    f32 baseDmg = weapon.bodyDamage;
    if (zone == HitZone::Head) baseDmg = weapon.headDamage;
    else if (zone == HitZone::Limb) baseDmg = weapon.limbDamage;

    // Distance falloff past weapon.falloffStartDist (down to 62% floor at falloffEndDist)
    f32 falloff = 1.0f;
    if (hitDistance > weapon.falloffStartDist) {
        const f32 span = std::max(weapon.falloffEndDist - weapon.falloffStartDist, 1.0f);
        const f32 t = std::clamp((hitDistance - weapon.falloffStartDist) / span, 0.0f, 1.0f);
        falloff = glm::mix(1.0f, 0.62f, t);
    }

    const f32 dmg = baseDmg * falloff;
    const f32 armorBefore = bot.armor;
    if (bot.armor > 0.0f) {
        const f32 armAbsorb = std::min(bot.armor, dmg);
        bot.armor -= armAbsorb;
        const f32 bleedHp = dmg - armAbsorb;
        bot.hp -= bleedHp;
        if (armorBefore > 0.0f && bot.armor <= 0.0f) {
            out.armorBroken = true;
        }
    } else {
        bot.hp -= dmg;
    }
    bot.flinchTimer = 0.14f;
    bot.lastKnownPlayerPos = playerPos;
    bot.losMemoryTimer = 4.0f;

    out.hitBot = true;
    out.headshot = (zone == HitZone::Head);
    out.damageApplied = dmg;

    if (bot.hp <= 0.0f) {
        bot.hp = 0.0f;
        bot.state = BotState::Eliminated;
        bot.respawnTimer = 6.0f;
        bot.burstRemaining = 0;
        bot.vel = glm::vec3(0.0f);
        const glm::vec3 horizDir(shotDir.x, 0.0f, shotDir.z);
        const f32 hLen = glm::length(horizDir);
        const f32 impulse = std::clamp(dmg * 0.055f, 1.6f, 6.2f);
        bot.deathKnockbackVel = (hLen > 1e-4f) ? (horizDir / hLen) * impulse : glm::vec3(0.0f);
        out.lethal = true;
        ++m_playerKills;
        pushKillFeed("YOU", bot.name, weaponName ? weaponName : "M4A1", out.headshot);
    } else {
        // Alert patrol bots immediately when hit, or seek cover when wounded
        if (bot.hp < 45.0f && m_coverCount > 0) {
            bot.state = BotState::SeekCover;
            bot.coverIdx = -1;
            bot.coverHoldTimer = 1.8f + nextRand01() * 1.0f;
        } else if (bot.state == BotState::Patrol) {
            bot.state = BotState::AlertEngage;
            bot.reactionTimer = 0.16f;
        }
    }

    m_hitConfirm.active = true;
    m_hitConfirm.zone = zone;
    m_hitConfirm.lethal = out.lethal;
    m_hitConfirm.armorBreak = out.armorBroken;
    m_hitConfirm.duration = (out.headshot || out.lethal || out.armorBroken) ? 0.24f : 0.14f;
    m_hitConfirm.timer = m_hitConfirm.duration;
    return out;
}

u32 BotSystem::applyExplosionDamage(glm::vec3 center,
                                    f32 radius,
                                    f32 maxDamage,
                                    const char* weaponName,
                                    const PhysicsWorld& physics) noexcept {
    u32 kills = 0;
    const f32 safeRadius = std::max(radius, 0.5f);
    for (u32 i = 0; i < m_activeBotCount; ++i) {
        BotEntity& bot = m_bots[i];
        if (!bot.enabled || bot.state == BotState::Eliminated) {
            continue;
        }
        const glm::vec3 botMid = bot.pos + glm::vec3(0.0f, 0.95f, 0.0f);
        const glm::vec3 delta = botMid - center;
        const f32 dist = glm::length(delta);
        if (dist > safeRadius) {
            continue;
        }
        if (!physics.castLineOfSight(center + glm::vec3(0.0f, 0.25f, 0.0f), botMid)) {
            continue;
        }
        const f32 falloff = 1.0f - (dist / safeRadius);
        const f32 dmg = maxDamage * falloff * (0.45f + 0.55f * falloff);
        if (dmg < 1.0f) {
            continue;
        }

        bot.hp -= dmg;
        bot.flinchTimer = 0.22f;
        m_hitConfirm.active = true;
        m_hitConfirm.zone = HitZone::Body;
        m_hitConfirm.duration = 0.18f;
        m_hitConfirm.timer = 0.18f;

        if (bot.hp <= 0.0f) {
            bot.hp = 0.0f;
            bot.state = BotState::Eliminated;
            bot.respawnTimer = 6.0f;
            bot.burstRemaining = 0;
            bot.vel = glm::vec3(0.0f);
            const glm::vec3 horiz(delta.x, 0.0f, delta.z);
            const f32 hLen = glm::length(horiz);
            bot.deathKnockbackVel = (hLen > 1e-4f) ? (horiz / hLen) * (5.5f * falloff + 1.8f) : glm::vec3(0.0f);
            m_hitConfirm.lethal = true;
            m_hitConfirm.duration = 0.24f;
            m_hitConfirm.timer = 0.24f;
            ++kills;
            ++m_playerKills;
            pushKillFeed("YOU", bot.name, weaponName ? weaponName : "FRAG", false);
        } else {
            m_hitConfirm.lethal = false;
            if (bot.state == BotState::Patrol) {
                bot.state = BotState::AlertEngage;
                bot.reactionTimer = 0.25f;
            }
        }
    }
    return kills;
}

u32 BotSystem::stunBotsInRadius(glm::vec3 center, f32 radius, f32 durationSec, const PhysicsWorld& physics) noexcept {
    u32 hitCount = 0;
    const f32 safeRadius = std::max(radius, 0.5f);
    for (u32 i = 0; i < m_activeBotCount; ++i) {
        BotEntity& bot = m_bots[i];
        if (!bot.enabled || bot.state == BotState::Eliminated) {
            continue;
        }
        const glm::vec3 botEye = bot.pos + glm::vec3(0.0f, 1.55f, 0.0f);
        const f32 dist = glm::length(botEye - center);
        if (dist > safeRadius) {
            continue;
        }
        if (!physics.castLineOfSight(center + glm::vec3(0.0f, 0.20f, 0.0f), botEye)) {
            continue;
        }
        const f32 falloff = 1.0f - (dist / safeRadius) * 0.55f;
        bot.stunTimer = std::max(bot.stunTimer, durationSec * falloff);
        bot.burstRemaining = 0;
        bot.flinchTimer = 0.25f;
        ++hitCount;
    }
    if (hitCount > 0) {
        m_hitConfirm.active = true;
        m_hitConfirm.zone = HitZone::Body;
        m_hitConfirm.lethal = false;
        m_hitConfirm.duration = 0.16f;
        m_hitConfirm.timer = 0.16f;
    }
    return hitCount;
}

void BotSystem::tickBotAi20Hz(BotEntity& bot,
                              glm::vec3 playerPos,
                              glm::vec3 playerEyePos,
                              bool playerAlive,
                              const PhysicsWorld& physics) noexcept {
    if (bot.state == BotState::Eliminated) {
        return;
    }

    const glm::vec3 botEye = bot.pos + glm::vec3(0.0f, 1.56f - bot.crouchBlend * 0.42f, 0.0f);
    const glm::vec3 toPlayer = playerPos - bot.pos;
    const f32 distToPlayer = glm::length(toPlayer);

    // Detection check: 72m open Mediterranean sight radius, 120 deg FOV cone (or 360 deg within 12m) + Vision ray (geometry + smoke)
    bool seesPlayer = false;
    if (playerAlive && bot.stunTimer <= 0.0f && distToPlayer < 72.0f && distToPlayer > 0.2f) {
        const glm::vec3 botFwd(-std::sin(bot.yaw), 0.0f, -std::cos(bot.yaw));
        const glm::vec3 horizDir = glm::normalize(glm::vec3(toPlayer.x, 0.0f, toPlayer.z));
        const f32 cosFov = glm::dot(botFwd, horizDir);
        const bool inCone = (distToPlayer < 12.0f) || (bot.state != BotState::Patrol) || (cosFov > 0.42f);
        if (inCone && physics.castVisionRay(botEye, playerEyePos)) {
            seesPlayer = true;
            bot.lastKnownPlayerPos = playerPos;
            bot.losMemoryTimer = 3.5f;
        }
    }

    // Handle reload completion
    if (bot.reloadTimer > 0.0f) {
        bot.reloadTimer = std::max(0.0f, bot.reloadTimer - 0.05f);
        if (bot.reloadTimer <= 0.0f) {
            bot.magAmmo = 24;
        }
    }

    // FSM transitions
    if (bot.state == BotState::Patrol) {
        if (seesPlayer) {
            bot.state = BotState::AlertEngage;
            bot.reactionTimer = 0.24f + nextRand01() * 0.16f;
            bot.burstRemaining = 0;
        }
    } else if (bot.state == BotState::AlertEngage) {
        if (!playerAlive || (!seesPlayer && bot.losMemoryTimer <= 0.0f)) {
            bot.state = BotState::Patrol;
            bot.burstRemaining = 0;
        } else if ((bot.hp < 45.0f || bot.magAmmo == 0) && m_coverCount > 0) {
            bot.state = BotState::SeekCover;
            bot.coverIdx = -1;
            bot.coverHoldTimer = (bot.magAmmo == 0) ? 2.1f : 1.6f;
            if (bot.magAmmo == 0 && bot.reloadTimer <= 0.0f) {
                bot.reloadTimer = 2.0f;
            }
            bot.burstRemaining = 0;
        }
    } else if (bot.state == BotState::SeekCover) {
        if (bot.coverIdx < 0 && m_coverCount > 0) {
            // Choose best tactical cover node shielding against player direction
            f32 bestScore = 1e9f;
            i32 bestIdx = 0;
            for (u32 c = 0; c < m_coverCount; ++c) {
                const CoverNode& cn = m_covers[c];
                const f32 dBot = glm::length(cn.pos - bot.pos);
                const glm::vec3 cnToPlayer = glm::normalize(playerPos - cn.pos + glm::vec3(1e-4f, 0.0f, 0.0f));
                const f32 shieldDot = glm::dot(cn.coverNormal, cnToPlayer);
                const f32 score = dBot - shieldDot * 8.0f;
                if (score < bestScore) {
                    bestScore = score;
                    bestIdx = static_cast<i32>(c);
                }
            }
            bot.coverIdx = bestIdx;
        }

        if (bot.coverIdx >= 0 && static_cast<u32>(bot.coverIdx) < m_coverCount) {
            const glm::vec3 diff = m_covers[static_cast<u32>(bot.coverIdx)].pos - bot.pos;
            const f32 horizDist = std::hypot(diff.x, diff.z);
            if (horizDist < 0.85f) {
                bot.coverHoldTimer -= 0.05f;
                if (bot.coverHoldTimer <= 0.0f && bot.reloadTimer <= 0.0f) {
                    // Re-peek to re-engage player
                    bot.state = (seesPlayer || bot.losMemoryTimer > 0.0f) ? BotState::AlertEngage : BotState::Patrol;
                    bot.reactionTimer = 0.20f;
                    bot.coverIdx = -1;
                }
            }
        }
    }
}

void BotSystem::emitBotVisualsAndHitboxes(const BotEntity& bot, PhysicsWorld& physics) noexcept {
    const bool alive = (bot.state != BotState::Eliminated);
    const f32 crouchOffset = bot.crouchBlend * 0.42f;
    const f32 speed = std::hypot(bot.vel.x, bot.vel.z);
    const f32 strideAmp = alive ? std::clamp(speed / 3.4f, 0.0f, 1.0f) : 0.0f;
    const f32 legSwing = std::sin(bot.walkPhase) * 0.48f * strideAmp;
    const f32 armSwing = std::sin(bot.walkPhase + kPi) * 0.28f * strideAmp * (1.0f - bot.aimBlend);
    const f32 deathPitch = bot.deathBlend * 1.48f;
    const f32 flinchPitch = (bot.flinchTimer > 0.0f) ? (-bot.flinchTimer * 1.2f) : 0.0f;

    // Root transform at feet (yaw rotates local -Z forward)
    glm::mat4 root = glm::translate(glm::mat4(1.0f), bot.pos);
    root = glm::rotate(root, bot.yaw, glm::vec3(0.0f, 1.0f, 0.0f));

    if (m_meshes.hasSkinnedRig && bot.id >= 0 && static_cast<u32>(bot.id) < kMaxBots) {
        const u32 botIdx = static_cast<u32>(bot.id);
        const SkeletalAnimator& anim = m_animators[botIdx];
        const glm::mat4 armatureWorld = root * m_meshes.armatureToModel;
        const auto& gMats = anim.globalMatrices();

        auto boneWorldPos = [&](i32 boneIdx, glm::vec3 fallbackLocal) -> glm::vec3 {
            if (boneIdx >= 0 && static_cast<u32>(boneIdx) < kMaxSkeletonBones) {
                return glm::vec3((armatureWorld * gMats[static_cast<u32>(boneIdx)])[3]);
            }
            return glm::vec3(root * glm::vec4(fallbackLocal, 1.0f));
        };

        BotHitVolume bv{};
        bv.botId = bot.id;
        bv.active = alive;
        if (alive) {
            const glm::vec3 headBase   = boneWorldPos(m_meshes.headBoneIdx, {0.0f, 1.54f - crouchOffset, 0.0f});
            const glm::vec3 hipsPos    = boneWorldPos(m_meshes.hipsBoneIdx, {0.0f, 0.92f - crouchOffset * 0.6f, 0.0f});
            const glm::vec3 spinePos   = boneWorldPos(m_meshes.spineBoneIdx, {0.0f, 1.30f - crouchOffset, 0.0f});
            const glm::vec3 lShoulder  = boneWorldPos(m_meshes.leftArmBoneIdx, spinePos + glm::vec3(-0.20f, 0.14f, 0.0f) - bot.pos);
            const glm::vec3 rShoulder  = boneWorldPos(m_meshes.rightArmBoneIdx, spinePos + glm::vec3(0.20f, 0.14f, 0.0f) - bot.pos);
            const glm::vec3 lElbow     = boneWorldPos(m_meshes.leftForeArmBoneIdx, {-0.24f, 1.24f - crouchOffset, -0.06f});
            const glm::vec3 rElbow     = boneWorldPos(m_meshes.rightForeArmBoneIdx, {0.24f, 1.24f - crouchOffset, -0.06f});
            const glm::vec3 lHand      = boneWorldPos(m_meshes.leftHandBoneIdx, {-0.26f, 1.15f, -0.18f});
            const glm::vec3 rHand      = boneWorldPos(m_meshes.rightHandBoneIdx, {0.26f, 1.15f, -0.18f});
            const glm::vec3 lThigh     = boneWorldPos(m_meshes.leftUpLegBoneIdx, {-0.10f, 0.88f - crouchOffset * 0.5f, 0.0f});
            const glm::vec3 rThigh     = boneWorldPos(m_meshes.rightUpLegBoneIdx, {0.10f, 0.88f - crouchOffset * 0.5f, 0.0f});
            const glm::vec3 lFoot      = boneWorldPos(m_meshes.leftFootBoneIdx, {-0.12f, 0.08f, 0.0f});
            const glm::vec3 rFoot      = boneWorldPos(m_meshes.rightFootBoneIdx, {0.12f, 0.08f, 0.0f});
            (void)lElbow;
            (void)rElbow;

            bv.headCenter  = headBase + glm::vec3(0.0f, 0.09f, 0.0f);
            bv.headRadius  = 0.165f;
            bv.torsoA      = hipsPos - glm::vec3(0.0f, 0.04f, 0.0f);
            bv.torsoB      = spinePos + glm::vec3(0.0f, 0.14f, 0.0f);
            bv.torsoRadius = 0.24f;
            bv.leftArmA    = lShoulder;
            bv.leftArmB    = lHand;
            bv.rightArmA   = rShoulder;
            bv.rightArmB   = rHand;
            bv.leftLegA    = lFoot;
            bv.leftLegB    = glm::mix(hipsPos, lThigh, 0.70f);
            bv.rightLegA   = rFoot;
            bv.rightLegB   = glm::mix(hipsPos, rThigh, 0.70f);
            bv.limbRadius  = 0.125f;

            bv.broadBounds = {
                {bot.pos.x - 0.85f, bot.pos.y - 0.05f, bot.pos.z - 0.85f},
                {bot.pos.x + 0.85f, bot.pos.y + 1.95f, bot.pos.z + 0.85f}
            };
        }
        physics.setBotHitVolume(botIdx, bv);

        if (!m_meshes.valid) {
            return;
        }

        const u32 boneFlag = 1u + (botIdx + 1u) * kMaxSkeletonBones;
        const AABB opBounds = {
            {bot.pos.x - 1.15f, bot.pos.y - 0.15f, bot.pos.z - 1.15f},
            {bot.pos.x + 1.15f, bot.pos.y + 2.05f, bot.pos.z + 1.15f}
        };
        m_renderParts.push_back({armatureWorld, m_meshes.skinnedBodySub, m_meshes.skinnedBodyMat, opBounds, boneFlag});
        if (m_meshes.skinnedVisorSub != 0u) {
            m_renderParts.push_back({armatureWorld, m_meshes.skinnedVisorSub, m_meshes.skinnedVisorMat, opBounds, boneFlag});
        }
        if (m_meshes.rifleSub != 0u) {
            glm::mat4 rifleM(1.0f);
            if (m_meshes.rightHandBoneIdx >= 0 &&
                static_cast<u32>(m_meshes.rightHandBoneIdx) < kMaxSkeletonBones) {
                const glm::mat4 handWorld = armatureWorld * gMats[static_cast<u32>(m_meshes.rightHandBoneIdx)];
                glm::vec3 hx = glm::vec3(handWorld[0]);
                glm::vec3 hy = glm::vec3(handWorld[1]);
                glm::vec3 hz = glm::vec3(handWorld[2]);
                const f32 lx = glm::length(hx);
                const f32 ly = glm::length(hy);
                const f32 lz = glm::length(hz);
                if (lx > 1e-5f && ly > 1e-5f && lz > 1e-5f) {
                    hx /= lx;
                    hy = glm::normalize(hy - hx * glm::dot(hy, hx));
                    hz = glm::normalize(glm::cross(hx, hy));
                    // Construct palm-attached rifle socket basis: weapon barrel is -Z, up is +Y
                    glm::mat4 handSocket(1.0f);
                    handSocket[0] = glm::vec4(-hx, 0.0f);
                    handSocket[1] = glm::vec4(hy, 0.0f);
                    handSocket[2] = glm::vec4(-hz, 0.0f);
                    handSocket[3] = handWorld[3];

                    // While alive & engaging, softly align carbine toward target pitch + recoil while staying pinned in palm
                    glm::mat4 aimAligned(1.0f);
                    aimAligned = glm::translate(aimAligned, glm::vec3(handWorld[3]));
                    aimAligned = glm::rotate(aimAligned, bot.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                    aimAligned = glm::rotate(aimAligned, bot.aimPitch * bot.aimBlend, glm::vec3(1.0f, 0.0f, 0.0f));
                    aimAligned = glm::rotate(aimAligned, glm::mix(glm::radians(22.0f), glm::radians(3.0f), bot.aimBlend),
                                             glm::vec3(0.0f, 1.0f, 0.0f));
                    aimAligned = glm::rotate(aimAligned, glm::mix(glm::radians(-14.0f), 0.0f, bot.aimBlend),
                                             glm::vec3(1.0f, 0.0f, 0.0f));

                    const f32 socketAlpha = alive ? glm::mix(0.45f, 0.85f, bot.aimBlend) : 0.0f;
                    const glm::quat qHand = glm::quat_cast(glm::mat3(handSocket));
                    const glm::quat qAim  = glm::quat_cast(glm::mat3(aimAligned));
                    const glm::quat qBlend = glm::slerp(qHand, qAim, socketAlpha);

                    rifleM = glm::translate(glm::mat4(1.0f), glm::vec3(handWorld[3])) * glm::mat4_cast(qBlend);
                    // Seat pistol grip inside RightHand palm and shift barrel forward (-Z)
                    rifleM = glm::translate(rifleM, glm::vec3(-0.015f, 0.032f, -0.175f));
                    if (bot.recoilTimer > 0.0f) {
                        const f32 rk = bot.recoilTimer / 0.095f;
                        rifleM = glm::translate(rifleM, glm::vec3(0.0f, 0.012f * rk, 0.035f * rk));
                        rifleM = glm::rotate(rifleM, rk * 0.14f, glm::vec3(1.0f, 0.0f, 0.0f));
                    }
                } else {
                    const glm::vec3 rHand = boneWorldPos(m_meshes.rightHandBoneIdx, {0.16f, 1.18f, -0.22f});
                    rifleM = glm::translate(glm::mat4(1.0f), rHand + glm::vec3(0.0f, 0.04f, -0.18f)) *
                             glm::rotate(glm::mat4(1.0f), bot.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                }
            } else {
                const glm::vec3 rHand = boneWorldPos(m_meshes.rightHandBoneIdx, {0.16f, 1.18f, -0.22f});
                rifleM = glm::translate(glm::mat4(1.0f), rHand + glm::vec3(0.0f, 0.04f, -0.18f)) *
                         glm::rotate(glm::mat4(1.0f), bot.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
            }
            m_renderParts.push_back({rifleM, m_meshes.rifleSub, m_meshes.rifleMat, approxBoxBounds(rifleM, 0.55f), 0u});
        }
        return;
    }

    if (deathPitch > 0.001f) {
        // Pivot fall slightly above heels so corpse rests cleanly on floor
        root = glm::translate(root, glm::vec3(0.0f, 0.14f * bot.deathBlend, 0.0f));
        root = glm::rotate(root, deathPitch, glm::vec3(1.0f, 0.0f, 0.0f));
    }

    auto xformPt = [&](glm::vec3 local) -> glm::vec3 {
        return glm::vec3(root * glm::vec4(local, 1.0f));
    };

    // 1. Update bone-attached HitVolume for exact Head / Torso / Limb raycasting
    BotHitVolume bv{};
    bv.botId = bot.id;
    bv.active = alive;
    if (alive) {
        const f32 headY = 1.60f - crouchOffset;
        const f32 torsoBotY = 0.88f - crouchOffset * 0.65f;
        const f32 torsoTopY = 1.38f - crouchOffset;

        bv.headCenter = xformPt({0.0f, headY, 0.0f});
        bv.headRadius = 0.155f;
        bv.torsoA = xformPt({0.0f, torsoBotY, 0.0f});
        bv.torsoB = xformPt({0.0f, torsoTopY, 0.0f});
        bv.torsoRadius = 0.24f;

        const f32 armFwd = -0.22f * bot.aimBlend;
        bv.leftArmA  = xformPt({-0.29f, torsoTopY - 0.05f, 0.0f});
        bv.leftArmB  = xformPt({-0.24f, torsoBotY + 0.08f, armFwd});
        bv.rightArmA = xformPt({ 0.29f, torsoTopY - 0.05f, 0.0f});
        bv.rightArmB = xformPt({ 0.24f, torsoBotY + 0.08f, armFwd});

        bv.leftLegA  = xformPt({-0.12f, 0.08f, 0.0f});
        bv.leftLegB  = xformPt({-0.12f, torsoBotY - 0.04f, 0.0f});
        bv.rightLegA = xformPt({ 0.12f, 0.08f, 0.0f});
        bv.rightLegB = xformPt({ 0.12f, torsoBotY - 0.04f, 0.0f});
        bv.limbRadius = 0.12f;

        bv.broadBounds = {
            {bot.pos.x - 0.72f, bot.pos.y - 0.05f, bot.pos.z - 0.72f},
            {bot.pos.x + 0.72f, bot.pos.y + 1.85f, bot.pos.z + 0.72f}
        };
    }
    physics.setBotHitVolume(static_cast<u32>(bot.id), bv);

    if (!m_meshes.valid) {
        return;
    }

    auto emitPart = [&](const glm::mat4& partMat, u32 sub, u32 mat, f32 rad) noexcept {
        m_renderParts.push_back({partMat, sub, mat, approxBoxBounds(partMat, rad)});
    };

    if (m_meshes.isArticulatedOperator) {
        const f32 pelvisY = 0.92f - crouchOffset * 0.65f;
        glm::mat4 upperBody = glm::translate(root, glm::vec3(0.0f, pelvisY, 0.0f));
        upperBody = glm::rotate(upperBody, flinchPitch + bot.crouchBlend * 0.18f + glm::radians(-4.0f) * bot.aimBlend,
                                glm::vec3(1.0f, 0.0f, 0.0f));

        // 1. Articulated Upper Torso / Tactical Plate Carrier & Pouches
        emitPart(upperBody, m_meshes.torsoSub, m_meshes.torsoMat, 0.55f);

        // 2. Head / Helmet / NVG + Illuminated Tactical Visor (neck pivot at +0.62m above pelvis)
        const f32 scanYaw = std::sin(bot.walkPhase * 0.35f) * 0.08f * (1.0f - bot.aimBlend);
        glm::mat4 headM = glm::translate(upperBody, glm::vec3(0.0f, 0.62f, 0.0f));
        headM = glm::rotate(headM, scanYaw, glm::vec3(0.0f, 1.0f, 0.0f));
        headM = glm::rotate(headM, flinchPitch * 0.65f, glm::vec3(1.0f, 0.0f, 0.0f));
        emitPart(headM, m_meshes.helmetSub, m_meshes.helmetMat, 0.25f);
        if (m_meshes.visorSub != 0) {
            emitPart(headM, m_meshes.visorSub, m_meshes.visorMat, 0.18f);
        }

        // 3. Left & Right Arms rotating smoothly from T-pose around exact shoulder pivots
        const f32 armLiftX = glm::mix(glm::radians(6.0f), glm::radians(16.0f), bot.aimBlend);
        const f32 armYawL  = glm::mix(glm::radians(-54.0f), glm::radians(-72.0f), bot.aimBlend) + armSwing * 0.45f;
        const f32 armDropL = glm::mix(glm::radians(52.0f), glm::radians(34.0f), bot.aimBlend);

        glm::mat4 lArm = glm::translate(upperBody, glm::vec3(-0.20f, 0.56f, 0.02f));
        lArm = glm::rotate(lArm, armLiftX, glm::vec3(1.0f, 0.0f, 0.0f));
        lArm = glm::rotate(lArm, armYawL, glm::vec3(0.0f, 1.0f, 0.0f));
        lArm = glm::rotate(lArm, armDropL, glm::vec3(0.0f, 0.0f, 1.0f));
        emitPart(lArm, m_meshes.leftArmSub, m_meshes.leftArmMat, 0.42f);

        const f32 armYawR  = glm::mix(glm::radians(44.0f), glm::radians(66.0f), bot.aimBlend) - armSwing * 0.45f;
        const f32 armDropR = glm::mix(glm::radians(-58.0f), glm::radians(-36.0f), bot.aimBlend);

        glm::mat4 rArm = glm::translate(upperBody, glm::vec3(0.20f, 0.56f, 0.02f));
        rArm = glm::rotate(rArm, armLiftX, glm::vec3(1.0f, 0.0f, 0.0f));
        rArm = glm::rotate(rArm, armYawR, glm::vec3(0.0f, 1.0f, 0.0f));
        rArm = glm::rotate(rArm, armDropR, glm::vec3(0.0f, 0.0f, 1.0f));
        emitPart(rArm, m_meshes.rightArmSub, m_meshes.rightArmMat, 0.42f);

        // 4. Real Carried M4A1 Carbine across chest (low-ready -> shouldered aim)
        if (m_meshes.rifleSub != 0) {
            glm::mat4 rifleM = glm::translate(upperBody, glm::vec3(
                glm::mix(0.14f, 0.10f, bot.aimBlend),
                glm::mix(0.24f, 0.38f, bot.aimBlend),
                glm::mix(-0.24f, -0.36f, bot.aimBlend)));
            rifleM = glm::rotate(rifleM, glm::mix(glm::radians(22.0f), 0.0f, bot.aimBlend), glm::vec3(0.0f, 1.0f, 0.0f));
            rifleM = glm::rotate(rifleM, glm::mix(glm::radians(-16.0f), 0.0f, bot.aimBlend), glm::vec3(1.0f, 0.0f, 0.0f));
            emitPart(rifleM, m_meshes.rifleSub, m_meshes.rifleMat, 0.45f);
        }

        // 5. Left & Right Legs rotating cleanly at anatomical hip sockets (+0.96m)
        const f32 hipY = 0.96f - crouchOffset * 0.45f;
        const f32 legScaleY = 1.0f - bot.crouchBlend * 0.24f;
        glm::mat4 lLeg = glm::translate(root, glm::vec3(-0.10f, hipY, 0.0f));
        lLeg = glm::rotate(lLeg, legSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        lLeg = glm::scale(lLeg, glm::vec3(1.0f, legScaleY, 1.0f));
        emitPart(lLeg, m_meshes.leftLegSub, m_meshes.leftLegMat, 0.55f);

        glm::mat4 rLeg = glm::translate(root, glm::vec3(0.10f, hipY, 0.0f));
        rLeg = glm::rotate(rLeg, -legSwing, glm::vec3(1.0f, 0.0f, 0.0f));
        rLeg = glm::scale(rLeg, glm::vec3(1.0f, legScaleY, 1.0f));
        emitPart(rLeg, m_meshes.legSub, m_meshes.legMat, 0.55f);
        return;
    }

    const f32 pelvisY = 0.80f - crouchOffset * 0.65f;
    glm::mat4 upperBody = glm::translate(root, glm::vec3(0.0f, pelvisY, 0.0f));
    upperBody = glm::rotate(upperBody, flinchPitch + bot.crouchBlend * 0.16f, glm::vec3(1.0f, 0.0f, 0.0f));

    // Torso & Coyote Plate Carrier Vest
    const glm::mat4 torsoM = glm::translate(upperBody, glm::vec3(0.0f, 0.34f, 0.0f));
    emitPart(torsoM, m_meshes.torsoSub, m_meshes.torsoMat, 0.34f);

    const glm::mat4 vestM = glm::translate(upperBody, glm::vec3(0.0f, 0.36f, -0.006f));
    emitPart(vestM, m_meshes.vestSub, m_meshes.vestMat, 0.34f);

    // Ballistic Helmet + Glowing Amber-Red Tactical Visor
    const glm::mat4 helmetM = glm::translate(upperBody, glm::vec3(0.0f, 0.78f, 0.0f));
    emitPart(helmetM, m_meshes.helmetSub, m_meshes.helmetMat, 0.22f);

    const glm::mat4 visorM = glm::translate(helmetM, glm::vec3(0.0f, -0.01f, -0.145f));
    emitPart(visorM, m_meshes.visorSub, m_meshes.visorMat, 0.15f);

    // Left & Right Arms (raise forward when aiming/engaging)
    const f32 aimPitchL = glm::mix(armSwing, 1.18f, bot.aimBlend);
    const f32 aimPitchR = glm::mix(-armSwing, 1.24f, bot.aimBlend);

    glm::mat4 lArm = glm::translate(upperBody, glm::vec3(-0.275f, 0.54f, 0.0f));
    lArm = glm::rotate(lArm, aimPitchL, glm::vec3(1.0f, 0.0f, 0.0f));
    lArm = glm::translate(lArm, glm::vec3(0.0f, -0.22f, 0.0f));
    emitPart(lArm, m_meshes.armSub, m_meshes.armMat, 0.32f);

    glm::mat4 rArm = glm::translate(upperBody, glm::vec3(0.275f, 0.54f, 0.0f));
    rArm = glm::rotate(rArm, aimPitchR, glm::vec3(1.0f, 0.0f, 0.0f));
    rArm = glm::translate(rArm, glm::vec3(0.0f, -0.22f, 0.0f));
    emitPart(rArm, m_meshes.armSub, m_meshes.armMat, 0.32f);

    // Carried Tactical Rifle
    glm::mat4 rifleM = glm::translate(upperBody, glm::vec3(
        glm::mix(0.20f, 0.14f, bot.aimBlend),
        glm::mix(0.32f, 0.44f, bot.aimBlend),
        glm::mix(-0.24f, -0.38f, bot.aimBlend)));
    rifleM = glm::rotate(rifleM, glm::mix(-0.30f, 0.0f, bot.aimBlend), glm::vec3(1.0f, 0.0f, 0.0f));
    emitPart(rifleM, m_meshes.rifleSub, m_meshes.rifleMat, 0.42f);

    // Left & Right Legs
    const f32 legScaleY = 1.0f - bot.crouchBlend * 0.25f;
    glm::mat4 lLeg = glm::translate(root, glm::vec3(-0.12f, pelvisY, 0.0f));
    lLeg = glm::rotate(lLeg, legSwing, glm::vec3(1.0f, 0.0f, 0.0f));
    lLeg = glm::translate(lLeg, glm::vec3(0.0f, -0.39f * legScaleY, 0.0f));
    lLeg = glm::scale(lLeg, glm::vec3(1.0f, legScaleY, 1.0f));
    emitPart(lLeg, m_meshes.legSub, m_meshes.legMat, 0.45f);

    glm::mat4 rLeg = glm::translate(root, glm::vec3(0.12f, pelvisY, 0.0f));
    rLeg = glm::rotate(rLeg, -legSwing, glm::vec3(1.0f, 0.0f, 0.0f));
    rLeg = glm::translate(rLeg, glm::vec3(0.0f, -0.39f * legScaleY, 0.0f));
    rLeg = glm::scale(rLeg, glm::vec3(1.0f, legScaleY, 1.0f));
    emitPart(rLeg, m_meshes.legSub, m_meshes.legMat, 0.45f);
}

void BotSystem::update(f32 dt,
                       glm::vec3 playerPos,
                       glm::vec3 playerEyePos,
                       bool playerAlive,
                       glm::vec2 safeZoneCenter,
                       f32 safeZoneRadius,
                       PhysicsWorld& physics) noexcept {
    dt = std::clamp(dt, 0.0001f, 0.05f);
    m_renderParts.clear();
    m_shotEvents.clear();

    // Update HitConfirm decay
    if (m_hitConfirm.active) {
        m_hitConfirm.timer -= dt;
        if (m_hitConfirm.timer <= 0.0f) {
            m_hitConfirm.active = false;
            m_hitConfirm.timer = 0.0f;
        }
    }

    // Update KillFeed ages (expire after 4.5s)
    for (KillFeedEntry& kf : m_killFeed) {
        if (!kf.active) continue;
        kf.ageSec += dt;
        if (kf.ageSec >= kKillFeedLifetimeSec) {
            kf.active = false;
        }
    }

    u32 aliveCount = 0;

    for (u32 i = 0; i < m_activeBotCount; ++i) {
        BotEntity& bot = m_bots[i];
        if (!bot.enabled) continue;

        bot.flinchTimer = std::max(0.0f, bot.flinchTimer - dt);
        bot.stunTimer = std::max(0.0f, bot.stunTimer - dt);
        bot.recoilTimer = std::max(0.0f, bot.recoilTimer - dt);
        bot.losMemoryTimer = std::max(0.0f, bot.losMemoryTimer - dt);

        if (bot.state == BotState::Eliminated) {
            bot.deathBlend = std::min(1.0f, bot.deathBlend + dt * 2.6f);
            bot.respawnTimer = std::max(0.0f, bot.respawnTimer - dt);

            // Physical knockback slide + terrain snap on lethal sniper/shotgun/explosion hits
            const f32 kbSpeed = std::hypot(bot.deathKnockbackVel.x, bot.deathKnockbackVel.z);
            if (kbSpeed > 0.05f) {
                const glm::vec3 stepKb = bot.deathKnockbackVel * dt;
                const glm::vec3 probeFrom = bot.pos + glm::vec3(0.0f, 0.55f, 0.0f);
                const glm::vec3 probeTo = probeFrom + stepKb + glm::normalize(glm::vec3(stepKb.x, 0.0f, stepKb.z)) * 0.45f;
                if (physics.castLineOfSight(probeFrom, probeTo)) {
                    bot.pos.x = std::clamp(bot.pos.x + stepKb.x, -m_worldHalfExtent, m_worldHalfExtent);
                    bot.pos.z = std::clamp(bot.pos.z + stepKb.z, -m_worldHalfExtent, m_worldHalfExtent);
                }
                bot.deathKnockbackVel *= std::exp(-6.5f * dt);
                RayHitResult gHit;
                if (physics.castBulletRay(bot.pos + glm::vec3(0.0f, 2.0f, 0.0f),
                                          glm::vec3(0.0f, -1.0f, 0.0f), 6.0f, gHit, false)) {
                    bot.pos.y = glm::mix(bot.pos.y, gHit.point.y, 1.0f - std::exp(-18.0f * dt));
                }
            }

            if (m_meshes.hasSkinnedRig) {
                const AnimClipState deathClip = ((bot.id & 1) != 0 &&
                    m_meshes.operatorRig.hasClip[static_cast<size_t>(AnimClipState::Death2)])
                    ? AnimClipState::Death2
                    : AnimClipState::Death1;
                m_animators[i].clearAdditiveRotations();
                m_animators[i].setPlaybackRate(1.15f);
                m_animators[i].transitionTo(deathClip, 0.10f, false);
                m_animators[i].update(dt);
                std::memcpy(m_skinBonePalette.data() + i * kMaxSkeletonBones,
                            m_animators[i].skinMatrices().data(),
                            sizeof(glm::mat4) * kMaxSkeletonBones);
            }

            physics.syncBotCapsule(i, bot.pos, false);
            if (m_isTeamSkirmish && bot.respawnTimer <= 0.0f) {
                // Anti-spawn-trap skirmish respawn using DRYDOCK-7 OBB SpawnScorer (Team 0 North Base)
                glm::vec3 bestSpawn = m_spawns[i % m_spawnCount];
                if (m_drydockData && !m_drydockData->spawns.empty()) {
                    const drydock7::Vec3 enemyArr[1] = {{playerPos.x, playerPos.y, playerPos.z}};
                    std::array<drydock7::Vec3, kMaxBots> allyBuf{};
                    size_t allyCnt = 0;
                    for (u32 a = 0; a < m_activeBotCount; ++a) {
                        if (a != i && m_bots[a].enabled && m_bots[a].state != BotState::Eliminated) {
                            allyBuf[allyCnt++] = {m_bots[a].pos.x, m_bots[a].pos.y, m_bots[a].pos.z};
                        }
                    }
                    drydock7::SpawnScore scores[8]{};
                    const size_t n = drydock7::SpawnScorer::scoreTeamSpawns(
                        *m_drydockData, 0, enemyArr, 1, allyBuf.data(), allyCnt, scores, 8);
                    if (n > 0 && scores[0].spawnIndex >= 0) {
                        const auto& sp = m_drydockData->spawns[static_cast<size_t>(scores[0].spawnIndex)];
                        bestSpawn = {sp.position.x, sp.position.y + 0.10f, sp.position.z};
                    }
                }
                const u32 wp = (m_waypointCount > 0) ? (static_cast<u32>(nextRand01() * m_waypointCount) % m_waypointCount) : 0u;
                spawnBotAt(bot, bestSpawn, wp);
                if (m_meshes.hasSkinnedRig) {
                    m_animators[i].transitionTo(AnimClipState::Idle, 0.08f, true);
                }
                physics.syncBotCapsule(i, bot.pos, true);
                continue;
            }
            // Battle Royale: keep body visible 2.8s after elimination
            if (bot.respawnTimer > 3.2f) {
                emitBotVisualsAndHitboxes(bot, physics);
            } else {
                physics.setBotHitVolume(i, BotHitVolume{});
            }
            continue;
        }

        ++aliveCount;

        // Staggered 20 Hz AI decision tick
        bot.aiTimer -= dt;
        if (bot.aiTimer <= 0.0f) {
            bot.aiTimer += 0.05f;
            tickBotAi20Hz(bot, playerPos, playerEyePos, playerAlive, physics);
        }

        // Smooth locomotion & state execution
        glm::vec3 desiredMove(0.0f);
        f32 moveSpeed = 3.4f;
        f32 targetCrouch = 0.0f;
        f32 targetAim = 0.0f;

        const f32 distFromZoneCenter = std::hypot(bot.pos.x - safeZoneCenter.x, bot.pos.z - safeZoneCenter.y);
        const bool outsideSafeZone = (distFromZoneCenter > std::max(safeZoneRadius * 0.88f, 6.0f));

        if (bot.state == BotState::Patrol) {
            if (outsideSafeZone) {
                // Actively rotate inward toward the shrinking Safe Zone (Battle Royale storm pressure)
                const glm::vec3 toZone(safeZoneCenter.x - bot.pos.x, 0.0f, safeZoneCenter.y - bot.pos.z);
                const f32 zl = glm::length(toZone);
                if (zl > 0.5f) {
                    desiredMove = toZone / zl;
                    bot.targetYaw = std::atan2(-desiredMove.x, -desiredMove.z);
                    moveSpeed = 4.6f;
                }
            } else if (!m_navGraph.empty()) {
                // Traverse DRYDOCK-7 connected nav graph across 3 lanes, sunken trench, and gantry catwalks
                const u32 curWp = bot.waypointIdx % static_cast<u32>(m_navGraph.size());
                const glm::vec3 activeWp = m_navGraph[curWp].pos;
                const glm::vec3 toWp(activeWp.x - bot.pos.x, 0.0f, activeWp.z - bot.pos.z);
                const f32 dist = glm::length(toWp);
                if (dist < 1.85f) {
                    const auto& nbrs = m_navGraph[curWp].neighbors;
                    if (!nbrs.empty()) {
                        u32 pick = nbrs[static_cast<u32>(nextRand01() * static_cast<f32>(nbrs.size())) % nbrs.size()];
                        if (nbrs.size() > 1 && static_cast<i32>(pick) == bot.prevWaypointIdx) {
                            pick = nbrs[(static_cast<u32>(nextRand01() * static_cast<f32>(nbrs.size())) + 1u) % nbrs.size()];
                        }
                        bot.prevWaypointIdx = static_cast<i32>(curWp);
                        bot.waypointIdx = pick;
                    } else {
                        bot.waypointIdx = (curWp + 1u) % static_cast<u32>(m_navGraph.size());
                    }
                } else {
                    desiredMove = toWp / dist;
                    bot.targetYaw = std::atan2(-desiredMove.x, -desiredMove.z);
                }
                moveSpeed = 3.7f;
            } else if (m_waypointCount > 0) {
                const glm::vec3 wp = m_waypoints[bot.waypointIdx % m_waypointCount];
                const f32 wpZoneDist = std::hypot(wp.x - safeZoneCenter.x, wp.z - safeZoneCenter.y);
                if (wpZoneDist > safeZoneRadius * 0.95f) {
                    // Pick a waypoint inside the Safe Zone
                    bot.waypointIdx = (bot.waypointIdx + 1u) % m_waypointCount;
                }
                const glm::vec3 activeWp = m_waypoints[bot.waypointIdx % m_waypointCount];
                const glm::vec3 toWp(activeWp.x - bot.pos.x, 0.0f, activeWp.z - bot.pos.z);
                const f32 dist = glm::length(toWp);
                if (dist < 2.2f) {
                    bot.waypointIdx = (bot.waypointIdx + 1u + (static_cast<u32>(nextRand01() * 3.0f))) % m_waypointCount;
                } else {
                    desiredMove = toWp / dist;
                    bot.targetYaw = std::atan2(-desiredMove.x, -desiredMove.z);
                }
                moveSpeed = 3.6f;
            }
        } else if (bot.state == BotState::AlertEngage) {
            targetAim = 1.0f;
            const glm::vec3 toTarget = (bot.losMemoryTimer > 0.0f ? bot.lastKnownPlayerPos : playerPos) - bot.pos;
            const f32 horizDist = std::hypot(toTarget.x, toTarget.z);
            if (horizDist > 0.1f) {
                const glm::vec3 fwd(toTarget.x / horizDist, 0.0f, toTarget.z / horizDist);
                const glm::vec3 right(-fwd.z, 0.0f, fwd.x);
                bot.targetYaw = std::atan2(-fwd.x, -fwd.z);

                // Tactical peek / strafe while maintaining ideal 12m..26m engagement range
                bot.strafeTimer -= dt;
                if (bot.strafeTimer <= 0.0f) {
                    bot.strafeDir = -bot.strafeDir;
                    bot.strafeTimer = 1.0f + nextRand01() * 1.4f;
                }
                desiredMove = right * bot.strafeDir * 0.72f;
                if (horizDist > 26.0f) desiredMove += fwd * 0.65f;
                else if (horizDist < 9.0f) desiredMove -= fwd * 0.55f;
                const f32 ml = glm::length(desiredMove);
                if (ml > 1e-4f) desiredMove /= ml;
                moveSpeed = 2.5f;
            }

            // Reaction delay & controlled 3-5 round burst fire (suppressed while stunned by flashbang)
            if (bot.stunTimer > 0.0f) {
                targetAim = 0.0f;
            } else if (bot.reactionTimer > 0.0f) {
                bot.reactionTimer -= dt;
            } else if (playerAlive && bot.reloadTimer <= 0.0f && bot.magAmmo > 0) {
                if (bot.burstRemaining == 0) {
                    bot.burstCooldown -= dt;
                    if (bot.burstCooldown <= 0.0f) {
                        bot.burstRemaining = 3u + static_cast<u32>(nextRand01() * 3.0f);
                        bot.shotInterval = 0.0f;
                    }
                }
                if (bot.burstRemaining > 0) {
                    bot.shotInterval -= dt;
                    if (bot.shotInterval <= 0.0f) {
                        bot.shotInterval = 0.115f;
                        --bot.burstRemaining;
                        --bot.magAmmo;
                        if (bot.burstRemaining == 0) {
                            bot.burstCooldown = 0.65f + nextRand01() * 0.55f;
                        }

                        const glm::vec3 muzzle = bot.pos + glm::vec3(0.0f, 1.38f - bot.crouchBlend * 0.36f, 0.0f)
                            + glm::vec3(-std::sin(bot.yaw), 0.0f, -std::cos(bot.yaw)) * 0.55f;

                        // Only fire if unobstructed vision exists (checks cover + active smoke screens)
                        if (physics.castVisionRay(muzzle, playerEyePos)) {
                            const f32 dist = std::max(glm::length(playerEyePos - muzzle), 1.0f);
                            // Fair tactical hit probability: tighter up close, wider spread at range
                            const f32 hitChance = std::clamp(0.46f - dist * 0.0085f, 0.12f, 0.42f);
                            const bool hitPlayer = (nextRand01() < hitChance);

                            glm::vec3 targetPt = playerEyePos - glm::vec3(0.0f, 0.22f, 0.0f);
                            if (!hitPlayer) {
                                const f32 spread = 0.55f + dist * 0.038f;
                                targetPt += glm::vec3(
                                    (nextRand01() - 0.5f) * 2.0f * spread,
                                    (nextRand01() - 0.5f) * 1.4f * spread,
                                    (nextRand01() - 0.5f) * 2.0f * spread);
                            }

                            const f32 botDamage = hitPlayer ? (7.0f + nextRand01() * 4.0f) : 0.0f;
                            m_shotEvents.push_back({muzzle, targetPt, bot.pos, hitPlayer, botDamage});
                        }
                        bot.recoilTimer = 0.095f;
                    }
                }
            }
        } else if (bot.state == BotState::SeekCover && bot.coverIdx >= 0 &&
                   static_cast<u32>(bot.coverIdx) < m_coverCount) {
            const CoverNode& cn = m_covers[static_cast<u32>(bot.coverIdx)];
            const glm::vec3 toCover(cn.pos.x - bot.pos.x, 0.0f, cn.pos.z - bot.pos.z);
            const f32 dist = glm::length(toCover);
            if (dist > 0.75f) {
                desiredMove = toCover / dist;
                bot.targetYaw = std::atan2(-desiredMove.x, -desiredMove.z);
                moveSpeed = 4.1f;
            } else {
                targetCrouch = 1.0f;
                targetAim = (bot.reloadTimer <= 0.0f) ? 0.6f : 0.0f;
                const glm::vec3 toP = playerPos - bot.pos;
                if (std::hypot(toP.x, toP.z) > 0.1f) {
                    bot.targetYaw = std::atan2(-toP.x, -toP.z);
                }
            }
        }

        // Smooth velocity + obstacle avoidance ray check at waist height
        if (bot.stunTimer > 0.0f) {
            desiredMove *= 0.15f;
        }
        const glm::vec3 targetVel = desiredMove * moveSpeed;
        const f32 velAlpha = 1.0f - std::exp(-9.0f * dt);
        bot.vel = glm::mix(bot.vel, targetVel, velAlpha);

        const glm::vec3 step = bot.vel * dt;
        const f32 stepLen = std::hypot(step.x, step.z);
        if (stepLen > 1e-4f) {
            const glm::vec3 dirH(step.x / stepLen, 0.0f, step.z / stepLen);
            const glm::vec3 waist = bot.pos + glm::vec3(0.0f, 0.90f, 0.0f);
            const glm::vec3 probe = waist + dirH * (stepLen + 0.55f);
            if (physics.castLineOfSight(waist, probe)) {
                bot.pos.x = std::clamp(bot.pos.x + step.x, -m_worldHalfExtent, m_worldHalfExtent);
                bot.pos.z = std::clamp(bot.pos.z + step.z, -m_worldHalfExtent, m_worldHalfExtent);
            } else {
                // Gently pick a fresh waypoint or reverse strafe when blocked by cover
                bot.vel *= 0.2f;
                bot.strafeDir = -bot.strafeDir;
                if (bot.state == BotState::Patrol && m_waypointCount > 0) {
                    bot.waypointIdx = (bot.waypointIdx + 1u) % m_waypointCount;
                }
            }
            bot.walkPhase += stepLen * 2.8f;
        }

        // Keep bot grounded across rolling hills, bridges, and ramps smoothly
        {
            RayHitResult gHit;
            if (physics.castBulletRay(bot.pos + glm::vec3(0.0f, 3.2f, 0.0f),
                                      glm::vec3(0.0f, -1.0f, 0.0f), 8.5f, gHit, false)) {
                bot.pos.y = glm::mix(bot.pos.y, gHit.point.y, 1.0f - std::exp(-16.0f * dt));
            }
        }

        bot.yaw = lerpAngle(bot.yaw, bot.targetYaw, 1.0f - std::exp(-10.0f * dt));
        bot.crouchBlend = glm::mix(bot.crouchBlend, targetCrouch, 1.0f - std::exp(-10.0f * dt));
        bot.aimBlend = glm::mix(bot.aimBlend, targetAim, 1.0f - std::exp(-12.0f * dt));

        // Evaluate GPU-skinned Mixamo skeletal animation + 0.12s crossfades + upper-spine pitch + combat poses
        if (m_meshes.hasSkinnedRig) {
            const glm::vec2 botFwd(-std::sin(bot.yaw), -std::cos(bot.yaw));
            const glm::vec2 botRight(std::cos(bot.yaw), -std::sin(bot.yaw));
            const glm::vec2 velXZ(bot.vel.x, bot.vel.z);
            const f32 speedXZ = glm::length(velXZ);
            const f32 vFwd = glm::dot(velXZ, botFwd);
            const f32 vRight = glm::dot(velXZ, botRight);
            const bool isTacSprint = (bot.stunTimer <= 0.0f && speedXZ > 3.85f && vFwd > 2.6f);

            AnimClipState targetClip = AnimClipState::Idle;
            f32 playRate = 1.0f;
            if (bot.stunTimer <= 0.0f && speedXZ > 0.65f) {
                if (std::abs(vFwd) >= std::abs(vRight)) {
                    targetClip = (vFwd >= 0.0f) ? AnimClipState::Walk : AnimClipState::WalkBack;
                    playRate = isTacSprint
                        ? std::clamp(speedXZ / 3.05f, 1.15f, 1.50f)
                        : std::clamp(speedXZ / 3.40f, 0.72f, 1.32f);
                } else {
                    targetClip = (vRight >= 0.0f) ? AnimClipState::StrafeRight : AnimClipState::StrafeLeft;
                    playRate = std::clamp(speedXZ / 2.60f, 0.72f, 1.38f);
                }
            }
            if (!m_meshes.operatorRig.hasClip[static_cast<size_t>(targetClip)]) {
                targetClip = AnimClipState::Idle;
            }

            m_animators[i].transitionTo(targetClip, 0.12f, false);
            m_animators[i].setPlaybackRate(playRate);
            m_animators[i].clearAdditiveRotations();

            // Compute smooth target pitch (+up / -down) toward playerEyePos when actively engaging
            const f32 horizToPlayer = std::max(0.75f, std::hypot(playerEyePos.x - bot.pos.x, playerEyePos.z - bot.pos.z));
            const f32 eyeY = bot.pos.y + 1.44f - bot.crouchBlend * 0.35f;
            const f32 targetPitch = std::clamp(std::atan2(playerEyePos.y - eyeY, horizToPlayer), -0.55f, 0.55f);
            bot.aimPitch = glm::mix(bot.aimPitch, targetPitch, 1.0f - std::exp(-10.0f * dt));

            const f32 stunSway    = (bot.stunTimer > 0.0f) ? (std::sin(bot.stunTimer * 13.0f) * 0.28f) : 0.0f;
            const f32 reloadAlpha = (bot.reloadTimer > 0.0f) ? std::sin(std::clamp(bot.reloadTimer / 1.85f, 0.0f, 1.0f) * 3.14159265f) : 0.0f;
            const f32 recoilKick  = (bot.recoilTimer > 0.0f) ? (bot.recoilTimer / 0.095f) : 0.0f;
            const f32 sprintLean  = isTacSprint ? 0.24f : 0.0f;

            const f32 lowerSpinePitch = bot.crouchBlend * 0.20f + sprintLean +
                                        (-bot.aimPitch * bot.aimBlend * 0.35f) -
                                        bot.flinchTimer * 0.45f;
            const f32 upperSpinePitch = bot.crouchBlend * 0.16f +
                                        (-bot.aimPitch * bot.aimBlend * 0.65f) -
                                        bot.flinchTimer * 0.90f -
                                        recoilKick * 0.14f +
                                        reloadAlpha * 0.16f;
            const f32 upperSpineRoll  = reloadAlpha * -0.18f + (isTacSprint ? 0.08f : 0.0f);

            if (m_meshes.lowerSpineBoneIdx >= 0 && std::abs(lowerSpinePitch) > 0.004f) {
                m_animators[i].setAdditiveBoneRotation(
                    m_meshes.lowerSpineBoneIdx, glm::angleAxis(lowerSpinePitch, glm::vec3(1.0f, 0.0f, 0.0f)));
            }
            if (m_meshes.spineBoneIdx >= 0 &&
                (std::abs(upperSpinePitch) > 0.004f || std::abs(upperSpineRoll) > 0.004f || std::abs(stunSway) > 0.004f)) {
                const glm::quat qSpine = glm::angleAxis(upperSpinePitch, glm::vec3(1.0f, 0.0f, 0.0f)) *
                                         glm::angleAxis(stunSway * 0.55f, glm::vec3(0.0f, 1.0f, 0.0f)) *
                                         glm::angleAxis(upperSpineRoll, glm::vec3(0.0f, 0.0f, 1.0f));
                m_animators[i].setAdditiveBoneRotation(m_meshes.spineBoneIdx, qSpine);
            }
            if (m_meshes.headBoneIdx >= 0) {
                const f32 headPitch = bot.aimPitch * bot.aimBlend * 0.25f + bot.flinchTimer * 0.45f;
                if (std::abs(headPitch) > 0.004f || std::abs(stunSway) > 0.004f) {
                    const glm::quat qHead = glm::angleAxis(-headPitch, glm::vec3(1.0f, 0.0f, 0.0f)) *
                                            glm::angleAxis(-stunSway, glm::vec3(0.0f, 1.0f, 0.0f));
                    m_animators[i].setAdditiveBoneRotation(m_meshes.headBoneIdx, qHead);
                }
            }
            // Tactical arm articulation: raise shoulder/arm for ADS, cycle weapon reload cant, kick on fire
            if (m_meshes.rightArmBoneIdx >= 0 && (bot.aimBlend > 0.05f || recoilKick > 0.01f || reloadAlpha > 0.01f)) {
                const glm::quat qRArm = glm::angleAxis(-recoilKick * 0.16f - reloadAlpha * 0.22f, glm::vec3(1.0f, 0.0f, 0.0f)) *
                                        glm::angleAxis(bot.aimBlend * 0.10f - reloadAlpha * 0.18f, glm::vec3(0.0f, 0.0f, 1.0f));
                m_animators[i].setAdditiveBoneRotation(m_meshes.rightArmBoneIdx, qRArm);
            }
            if (m_meshes.leftArmBoneIdx >= 0 && reloadAlpha > 0.01f) {
                const glm::quat qLArm = glm::angleAxis(reloadAlpha * 0.34f, glm::vec3(1.0f, 0.0f, 0.0f)) *
                                        glm::angleAxis(reloadAlpha * 0.22f, glm::vec3(0.0f, 1.0f, 0.0f));
                m_animators[i].setAdditiveBoneRotation(m_meshes.leftArmBoneIdx, qLArm);
            }
            if (bot.crouchBlend > 0.05f) {
                const f32 ck = bot.crouchBlend;
                if (m_meshes.leftUpLegBoneIdx >= 0) {
                    m_animators[i].setAdditiveBoneRotation(
                        m_meshes.leftUpLegBoneIdx, glm::angleAxis(-ck * 0.65f, glm::vec3(1.0f, 0.0f, 0.0f)));
                }
                if (m_meshes.rightUpLegBoneIdx >= 0) {
                    m_animators[i].setAdditiveBoneRotation(
                        m_meshes.rightUpLegBoneIdx, glm::angleAxis(-ck * 0.55f, glm::vec3(1.0f, 0.0f, 0.0f)));
                }
                if (m_meshes.leftLegBoneIdx >= 0) {
                    m_animators[i].setAdditiveBoneRotation(
                        m_meshes.leftLegBoneIdx, glm::angleAxis(ck * 0.85f, glm::vec3(1.0f, 0.0f, 0.0f)));
                }
                if (m_meshes.rightLegBoneIdx >= 0) {
                    m_animators[i].setAdditiveBoneRotation(
                        m_meshes.rightLegBoneIdx, glm::angleAxis(ck * 0.78f, glm::vec3(1.0f, 0.0f, 0.0f)));
                }
            }

            m_animators[i].update(dt);
            std::memcpy(m_skinBonePalette.data() + i * kMaxSkeletonBones,
                        m_animators[i].skinMatrices().data(),
                        sizeof(glm::mat4) * kMaxSkeletonBones);
        }

        physics.syncBotCapsule(i, bot.pos, true);
        emitBotVisualsAndHitboxes(bot, physics);
    }

    m_aliveBots = aliveCount;
}

} // namespace g68
