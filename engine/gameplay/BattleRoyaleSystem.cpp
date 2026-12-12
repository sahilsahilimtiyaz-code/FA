#include "engine/gameplay/BattleRoyaleSystem.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace g68 {

namespace {

void copyStr(char* dst, size_t cap, const char* src) noexcept {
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

} // namespace

f32 BattleRoyaleSystem::nextRand01() noexcept {
    m_rngState = m_rngState * 1664525u + 1013904223u;
    return static_cast<f32>((m_rngState >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

void BattleRoyaleSystem::setStatusBanner(const char* text, f32 durationSec) noexcept {
    copyStr(m_statusBanner, sizeof(m_statusBanner), text);
    m_statusBannerTimer = durationSec;
}

void BattleRoyaleSystem::pickNextZoneCenter(f32 fromRadius, f32 toRadius) noexcept {
    // Late-game Phase 4 shifts center more aggressively to flush out static ridge/bunker campers
    const f32 maxShift = std::max(0.0f, (fromRadius - toRadius) * ((m_phaseIdx >= 3u) ? 0.85f : 0.62f));
    const f32 angle = nextRand01() * 6.2831853f;
    const f32 dist = std::sqrt(nextRand01()) * maxShift;
    glm::vec2 candidate = m_currCenter + glm::vec2(std::cos(angle) * dist, std::sin(angle) * dist);
    // Keep final circle on dry playable landmass inside Arbor Vale
    const f32 clampLim = std::max(24.0f, m_worldHalfExtent - toRadius * 0.65f - 28.0f);
    candidate.x = std::clamp(candidate.x, -clampLim, clampLim);
    candidate.y = std::clamp(candidate.y, -clampLim, clampLim);
    m_nextCenter = candidate;
    m_nextRadius = toRadius;
}

void BattleRoyaleSystem::init(const MapManifest& manifest, const char* introBannerText) noexcept {
    m_worldHalfExtent = std::max(manifest.worldHalfExtent, 28.0f);
    m_hasStormZone = manifest.hasStormZone;
    m_initialZoneCenter = manifest.initialZoneCenter;
    m_initialZoneRadius = std::max(manifest.initialZoneRadius, 32.0f);
    copyStr(m_introBanner, sizeof(m_introBanner),
            (introBannerText && introBannerText[0] != '\0')
                ? introBannerText
                : (m_hasStormZone ? "ARBOR VALE - SECURE GEAR & MOVE TO ZONE"
                                  : "BLACKSITE - ELIMINATE ALL HOSTILES"));

    m_poiCount = static_cast<u32>(std::min(manifest.pois.size(), kMaxPois));
    for (u32 i = 0; i < m_poiCount; ++i) {
        PoiHudInfo& dst = m_pois[i];
        copyStr(dst.name, sizeof(dst.name), manifest.pois[i].name.c_str());
        copyStr(dst.shortTag, sizeof(dst.shortTag), manifest.pois[i].shortTag.c_str());
        dst.centerXZ = {manifest.pois[i].center.x, manifest.pois[i].center.z};
        dst.radius = manifest.pois[i].radius;
        dst.tier = manifest.pois[i].lootTier;
    }

    m_lootCount = static_cast<u32>(std::min(manifest.lootSpawns.size(), kMaxLootItems));
    for (u32 i = 0; i < m_lootCount; ++i) {
        LootRuntimeItem item{};
        item.active = true;
        item.pos = manifest.lootSpawns[i].pos;
        item.type = manifest.lootSpawns[i].type;
        item.tier = manifest.lootSpawns[i].tier;
        item.respawnTimer = 0.0f;
        m_initialLoot[i] = item;
    }

    resetMatch();
}

void BattleRoyaleSystem::resetMatch() noexcept {
    for (u32 i = 0; i < m_lootCount; ++i) {
        m_loot[i] = m_initialLoot[i];
    }

    m_phaseIdx = 0;
    m_shrinking = false;
    m_phaseTimer = kPhases[0].holdSec;
    m_startCenter = m_initialZoneCenter;
    m_startRadius = m_hasStormZone ? m_initialZoneRadius : (m_worldHalfExtent * 4.0f);
    m_currCenter = m_startCenter;
    m_currRadius = m_startRadius;
    if (m_hasStormZone) {
        const f32 target0 = std::min(kPhases[0].targetRadius, m_startRadius * 0.72f);
        pickNextZoneCenter(m_currRadius, target0);
    } else {
        m_nextCenter = m_currCenter;
        m_nextRadius = m_currRadius;
    }

    m_playerInStorm = false;
    m_stormTickAccum = 0.0f;
    m_activePoiIdx = -1;
    m_lastAnnouncedPoiIdx = -1;
    m_poiBannerTimer = 0.0f;
    m_contractsCompleted = 0;
    m_victoryAchieved = false;
    setStatusBanner(m_introBanner, 4.2f);
}

BrPickupOutcome BattleRoyaleSystem::update(f32 dt,
                                           glm::vec3 playerPos,
                                           bool playerAlive,
                                           u32 aliveBots,
                                           f32& ioPlayerHealth,
                                           f32 maxHealth,
                                           f32& ioPlayerArmor,
                                           f32 maxArmor,
                                           bool canCarryReservePlate,
                                           f32& outStormDamageApplied) noexcept {
    BrPickupOutcome outcome{};
    outStormDamageApplied = 0.0f;

    m_poiBannerTimer = std::max(0.0f, m_poiBannerTimer - dt);
    m_statusBannerTimer = std::max(0.0f, m_statusBannerTimer - dt);

    // 1. Advance multi-phase shrinking Safe Zone (when enabled for BR/Blitz modes)
    if (m_hasStormZone && m_phaseIdx < kPhaseCount) {
        const ZonePhaseSpec& spec = kPhases[m_phaseIdx];
        m_phaseTimer -= dt;
        if (!m_shrinking) {
            if (m_phaseTimer <= 0.0f) {
                m_shrinking = true;
                m_phaseTimer = spec.shrinkSec;
                m_startCenter = m_currCenter;
                m_startRadius = m_currRadius;
                setStatusBanner("SAFE ZONE SHRINKING - ROTATE INWARD", 3.5f);
            }
        } else {
            const f32 frac = 1.0f - std::clamp(m_phaseTimer / std::max(spec.shrinkSec, 0.1f), 0.0f, 1.0f);
            m_currCenter = glm::mix(m_startCenter, m_nextCenter, frac);
            m_currRadius = glm::mix(m_startRadius, m_nextRadius, frac);
            if (m_phaseTimer <= 0.0f) {
                m_currCenter = m_nextCenter;
                m_currRadius = m_nextRadius;
                m_shrinking = false;
                if (m_phaseIdx + 1u < kPhaseCount) {
                    ++m_phaseIdx;
                    m_phaseTimer = kPhases[m_phaseIdx].holdSec;
                    pickNextZoneCenter(m_currRadius, std::min(kPhases[m_phaseIdx].targetRadius, m_currRadius * 0.72f));
                } else {
                    m_phaseTimer = 0.0f;
                }
            }
        }
    }

    // 2. Check if player is outside the Safe Zone and apply periodic storm ticks
    const f32 distFromCenter = std::hypot(playerPos.x - m_currCenter.x, playerPos.z - m_currCenter.y);
    m_playerInStorm = m_hasStormZone && (distFromCenter > m_currRadius);
    if (playerAlive && m_playerInStorm) {
        const f32 dps = kPhases[std::min(m_phaseIdx, kPhaseCount - 1u)].stormDps;
        m_stormTickAccum += dt;
        if (m_stormTickAccum >= 0.75f) {
            const f32 dmg = dps * m_stormTickAccum;
            m_stormTickAccum = 0.0f;
            ioPlayerHealth = std::max(0.0f, ioPlayerHealth - dmg);
            outStormDamageApplied = dmg;
        }
    } else {
        m_stormTickAccum = 0.0f;
    }

    // 3. Named POI entry detection for tactical banner
    i32 foundPoi = -1;
    f32 bestPoiDistSq = 1e9f;
    for (u32 i = 0; i < m_poiCount; ++i) {
        const f32 dx = playerPos.x - m_pois[i].centerXZ.x;
        const f32 dz = playerPos.z - m_pois[i].centerXZ.y;
        const f32 d2 = dx * dx + dz * dz;
        if (d2 <= m_pois[i].radius * m_pois[i].radius && d2 < bestPoiDistSq) {
            bestPoiDistSq = d2;
            foundPoi = static_cast<i32>(i);
        }
    }
    m_activePoiIdx = foundPoi;
    if (foundPoi >= 0 && foundPoi != m_lastAnnouncedPoiIdx) {
        m_lastAnnouncedPoiIdx = foundPoi;
        m_poiBannerTimer = 3.6f;
    }

    // 4. Supply Cache & Recon Beacon Contract proximity pickup (3.2m radius)
    if (playerAlive) {
        for (u32 i = 0; i < m_lootCount; ++i) {
            LootRuntimeItem& item = m_loot[i];
            if (!item.active) {
                // Respawn standard supply caches after 40s for sustained playability
                if (item.type != LootType::ReconBeacon) {
                    item.respawnTimer -= dt;
                    if (item.respawnTimer <= 0.0f) {
                        item.active = true;
                    }
                }
                continue;
            }

            const f32 dx = playerPos.x - item.pos.x;
            const f32 dz = playerPos.z - item.pos.z;
            const f32 dy = std::abs(playerPos.y - item.pos.y);
            if (dx * dx + dz * dz <= (3.2f * 3.2f) && dy < 3.5f) {
                bool canCollect = false;
                if (item.type == LootType::ArmorPlate && (ioPlayerArmor < maxArmor - 0.5f || canCarryReservePlate)) {
                    const f32 add = std::min(std::max(0.0f, maxArmor - ioPlayerArmor), (item.tier >= 3u) ? 50.0f : 50.0f);
                    ioPlayerArmor += add;
                    outcome.armorAdded = add;
                    setStatusBanner(add > 0.5f ? "ARMOR PLATE EQUIPPED" : "+1 RESERVE ARMOR PLATE", 2.4f);
                    canCollect = true;
                } else if (item.type == LootType::MedKit && ioPlayerHealth < maxHealth - 0.5f) {
                    const f32 add = std::min(maxHealth - ioPlayerHealth, 60.0f);
                    ioPlayerHealth += add;
                    outcome.healthAdded = add;
                    setStatusBanner("MEDKIT APPLIED +60 HP", 2.4f);
                    canCollect = true;
                } else if (item.type == LootType::AmmoCache) {
                    outcome.refillAmmo = true;
                    const f32 bonusArmor = std::min(std::max(0.0f, maxArmor - ioPlayerArmor), 25.0f);
                    ioPlayerArmor += bonusArmor;
                    outcome.armorAdded = bonusArmor;
                    setStatusBanner("TACTICAL AMMO & ORDNANCE RESUPPLIED", 2.4f);
                    canCollect = true;
                } else if (item.type == LootType::ReconBeacon) {
                    outcome.contractCompleted = true;
                    outcome.refillAmmo = true;
                    const f32 bonusArmor = std::min(std::max(0.0f, maxArmor - ioPlayerArmor), 50.0f);
                    ioPlayerArmor += bonusArmor;
                    outcome.armorAdded = bonusArmor;
                    ++m_contractsCompleted;
                    setStatusBanner("RECON CONTRACT COMPLETE +50 ARMOR", 3.6f);
                    canCollect = true;
                }

                if (canCollect) {
                    item.active = false;
                    item.respawnTimer = 40.0f;
                    outcome.pickedUp = true;
                    outcome.type = item.type;
                    break;
                }
            }
        }
    }

    // Victory detection if all hostile combatants are eliminated in Battle Royale
    if (playerAlive && aliveBots == 0 && !m_victoryAchieved) {
        m_victoryAchieved = true;
        setStatusBanner("ARBOR VALE VICTORY - LAST OPERATOR STANDING", 6.0f);
    }

    return outcome;
}

u32 BattleRoyaleSystem::append3DOverlayVertices(TracerVertex* dst, u32 maxCount, f32 timeSec) const noexcept {
    if (!dst || maxCount < 6) {
        return 0;
    }
    u32 written = 0;

    auto pushQuad = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3,
                        glm::vec4 cBot, glm::vec4 cTop) noexcept {
        if (written + 6u > maxCount) return;
        dst[written++] = {p0, cBot};
        dst[written++] = {p1, cBot};
        dst[written++] = {p2, cTop};
        dst[written++] = {p0, cBot};
        dst[written++] = {p2, cTop};
        dst[written++] = {p3, cTop};
    };

    // 1. 48-segment 3D Translucent Safe Zone Energy Wall (colorblind-safe electric cyan-blue)
    if (m_hasStormZone) {
        constexpr f32 kTwoPi = 6.2831853f;
        const f32 pulse = 0.85f + 0.15f * std::sin(timeSec * 3.2f);
        const glm::vec4 wallBottom = m_shrinking
            ? glm::vec4(0.18f, 0.72f, 1.00f, 0.36f * pulse)
            : glm::vec4(0.12f, 0.68f, 0.98f, 0.24f * pulse);
        const glm::vec4 wallTop(0.08f, 0.45f, 0.92f, 0.01f);

        const f32 yBot = -4.0f;
        const f32 yTop = 68.0f;
        for (u32 s = 0; s < kZoneCylinderSegments; ++s) {
            const f32 a0 = kTwoPi * static_cast<f32>(s) / static_cast<f32>(kZoneCylinderSegments);
            const f32 a1 = kTwoPi * static_cast<f32>(s + 1u) / static_cast<f32>(kZoneCylinderSegments);
            const f32 x0 = m_currCenter.x + std::cos(a0) * m_currRadius;
            const f32 z0 = m_currCenter.y + std::sin(a0) * m_currRadius;
            const f32 x1 = m_currCenter.x + std::cos(a1) * m_currRadius;
            const f32 z1 = m_currCenter.y + std::sin(a1) * m_currRadius;

            pushQuad({x0, yBot, z0}, {x1, yBot, z1}, {x1, yTop, z1}, {x0, yTop, z0}, wallBottom, wallTop);
        }
    }

    // 2. Vertical pulsing tactical light beacons for Supply Caches (amber-orange) & Recon Beacons (cyan-blue)
    for (u32 i = 0; i < m_lootCount; ++i) {
        const LootRuntimeItem& item = m_loot[i];
        if (!item.active) continue;

        const bool isRecon = (item.type == LootType::ReconBeacon);
        const f32 beamH = isRecon ? 14.0f : ((item.tier >= 3u) ? 5.5f : 3.6f);
        const f32 halfW = isRecon ? 0.38f : 0.22f;
        const f32 pulse = 0.72f + 0.28f * std::sin(timeSec * (isRecon ? 4.8f : 3.2f) + static_cast<f32>(i));

        glm::vec4 cBot{};
        if (isRecon) {
            cBot = {0.16f, 0.88f, 1.00f, 0.56f * pulse}; // Colorblind-safe bright cyan-blue Recon Contract
        } else if (item.type == LootType::ArmorPlate) {
            cBot = {0.26f, 0.78f, 1.00f, 0.45f * pulse}; // Shield cyan
        } else if (item.type == LootType::MedKit) {
            cBot = {0.98f, 0.92f, 0.42f, 0.44f * pulse}; // Warm gold Medkit
        } else {
            cBot = {1.00f, 0.60f, 0.16f, 0.46f * pulse}; // Colorblind-safe tactical orange Ammo Cache
        }
        const glm::vec4 cTop(cBot.r, cBot.g, cBot.b, 0.0f);

        const glm::vec3 p = item.pos;
        // Crossed vertical quads visible from any angle
        pushQuad({p.x - halfW, p.y - 0.2f, p.z}, {p.x + halfW, p.y - 0.2f, p.z},
                 {p.x + halfW, p.y + beamH, p.z}, {p.x - halfW, p.y + beamH, p.z}, cBot, cTop);
        pushQuad({p.x, p.y - 0.2f, p.z - halfW}, {p.x, p.y - 0.2f, p.z + halfW},
                 {p.x, p.y + beamH, p.z + halfW}, {p.x, p.y + beamH, p.z - halfW}, cBot, cTop);
    }

    return written;
}

void BattleRoyaleSystem::fillHudState(glm::vec3 playerPos,
                                      f32 playerYawRad,
                                      f32 playerArmor,
                                      f32 maxArmor,
                                      BrHudState& outHud) const noexcept {
    outHud.playerPosXZ = {playerPos.x, playerPos.z};
    outHud.playerYawRad = playerYawRad;
    outHud.worldHalfExtent = m_worldHalfExtent;

    outHud.currentZoneCenter = m_currCenter;
    outHud.currentZoneRadius = m_currRadius;
    outHud.nextZoneCenter = m_nextCenter;
    outHud.nextZoneRadius = m_nextRadius;
    outHud.zonePhase = m_phaseIdx + 1u;
    outHud.zoneTimerSec = std::max(0.0f, m_phaseTimer);
    outHud.zoneShrinking = m_shrinking;
    outHud.nextZoneRevealed = m_hasStormZone;
    outHud.hasStormZone = m_hasStormZone;
    outHud.playerInStorm = m_playerInStorm;

    outHud.playerArmor = playerArmor;
    outHud.playerMaxArmor = maxArmor;
    outHud.contractsCompleted = m_contractsCompleted;
    outHud.victoryAchieved = m_victoryAchieved;

    if (m_activePoiIdx >= 0 && static_cast<u32>(m_activePoiIdx) < m_poiCount) {
        outHud.currentPoiName = m_pois[static_cast<u32>(m_activePoiIdx)].name;
    } else if (m_lastAnnouncedPoiIdx >= 0 && static_cast<u32>(m_lastAnnouncedPoiIdx) < m_poiCount && m_poiBannerTimer > 0.0f) {
        outHud.currentPoiName = m_pois[static_cast<u32>(m_lastAnnouncedPoiIdx)].name;
    } else {
        outHud.currentPoiName = "ARBOR VALE";
    }
    outHud.poiBannerAlpha = std::clamp(m_poiBannerTimer / 0.8f, 0.0f, 1.0f);

    outHud.statusBannerText = m_statusBanner;
    outHud.statusBannerAlpha = std::clamp(m_statusBannerTimer / 0.7f, 0.0f, 1.0f);

    outHud.pois = m_pois.data();
    outHud.poiCount = m_poiCount;
    outHud.lootItems = m_loot.data();
    outHud.lootCount = m_lootCount;
}

} // namespace g68
