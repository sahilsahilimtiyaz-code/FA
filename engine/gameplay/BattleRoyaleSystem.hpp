#pragma once

#include "engine/core/Types.hpp"
#include "engine/assets/MapLoader.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include <glm/glm.hpp>
#include <array>

namespace g68 {

struct PoiHudInfo {
    char name[28]{};
    char shortTag[6]{};
    glm::vec2 centerXZ{0.0f};
    f32 radius = 24.0f;
    u32 tier = 1;
};

struct LootRuntimeItem {
    bool active = false;
    glm::vec3 pos{0.0f};
    LootType type = LootType::ArmorPlate;
    u32 tier = 1;
    f32 respawnTimer = 0.0f;
};

struct BrPickupOutcome {
    bool pickedUp = false;
    LootType type = LootType::ArmorPlate;
    f32 armorAdded = 0.0f;
    f32 healthAdded = 0.0f;
    bool refillAmmo = false;
    bool contractCompleted = false;
};

struct BrHudState {
    glm::vec2 playerPosXZ{0.0f};
    f32 playerYawRad = 0.0f;
    f32 worldHalfExtent = 160.0f;

    glm::vec2 currentZoneCenter{0.0f};
    f32 currentZoneRadius = 165.0f;
    glm::vec2 nextZoneCenter{0.0f};
    f32 nextZoneRadius = 112.0f;
    u32 zonePhase = 1;
    f32 zoneTimerSec = 30.0f;
    bool zoneShrinking = false;
    bool nextZoneRevealed = true;
    bool hasStormZone = true;
    bool playerInStorm = false;

    f32 playerArmor = 50.0f;
    f32 playerMaxArmor = 100.0f;
    u32 contractsCompleted = 0;
    bool victoryAchieved = false;

    const char* currentPoiName = "";
    f32 poiBannerAlpha = 0.0f;
    const char* statusBannerText = "";
    f32 statusBannerAlpha = 0.0f;

    const PoiHudInfo* pois = nullptr;
    u32 poiCount = 0;
    const LootRuntimeItem* lootItems = nullptr;
    u32 lootCount = 0;
};

class BattleRoyaleSystem {
public:
    static constexpr size_t kMaxPois = 12;
    static constexpr size_t kMaxLootItems = 32;
    static constexpr u32 kZoneCylinderSegments = 48;
    // 48 segments * 6 verts (storm wall) + 32 beacons * 12 verts (crossed light beams)
    static constexpr size_t kMaxOverlayVertices = kZoneCylinderSegments * 6 + kMaxLootItems * 12;

    void init(const MapManifest& manifest, const char* introBannerText = nullptr) noexcept;
    void resetMatch() noexcept;

    // Zero-allocation per-frame update: advances Safe Zone phases, storm DPS,
    // POI detection, and automatic supply cache / Recon Contract pickups.
    BrPickupOutcome update(f32 dt,
                           glm::vec3 playerPos,
                           bool playerAlive,
                           u32 aliveBots,
                           f32& ioPlayerHealth,
                           f32 maxHealth,
                           f32& ioPlayerArmor,
                           f32 maxArmor,
                           bool canCarryReservePlate,
                           f32& outStormDamageApplied) noexcept;

    // Emits glowing 3D Safe Zone Energy Wall + colorblind-safe Loot/Contract beacons
    // into caller's pre-allocated TracerVertex buffer (zero heap allocations).
    u32 append3DOverlayVertices(TracerVertex* dst, u32 maxCount, f32 timeSec) const noexcept;

    // Populates HUD snapshot state with zero allocations
    void fillHudState(glm::vec3 playerPos,
                      f32 playerYawRad,
                      f32 playerArmor,
                      f32 maxArmor,
                      BrHudState& outHud) const noexcept;

    glm::vec2 currentZoneCenter() const noexcept { return m_currCenter; }
    f32 currentZoneRadius() const noexcept { return m_currRadius; }
    bool isPlayerInStorm() const noexcept { return m_playerInStorm; }
    bool isVictory() const noexcept { return m_victoryAchieved; }

private:
    struct ZonePhaseSpec {
        f32 holdSec;
        f32 shrinkSec;
        f32 targetRadius;
        f32 stormDps;
    };

    static constexpr u32 kPhaseCount = 5;
    static constexpr std::array<ZonePhaseSpec, kPhaseCount> kPhases = {{
        {32.0f, 24.0f, 112.0f,  4.0f},
        {26.0f, 22.0f,  72.0f,  7.5f},
        {22.0f, 20.0f,  38.0f, 11.0f},
        {18.0f, 18.0f,  16.0f, 15.0f},
        {14.0f, 16.0f,   5.0f, 22.0f},
    }};

    f32 nextRand01() noexcept;
    void pickNextZoneCenter(f32 fromRadius, f32 toRadius) noexcept;
    void setStatusBanner(const char* text, f32 durationSec) noexcept;

    f32 m_worldHalfExtent = 160.0f;
    bool m_hasStormZone = true;
    glm::vec2 m_initialZoneCenter{0.0f, 6.0f};
    f32 m_initialZoneRadius = 168.0f;
    char m_introBanner[48]{"ARBOR VALE - SECURE GEAR & MOVE TO ZONE"};
    std::array<PoiHudInfo, kMaxPois> m_pois{};
    u32 m_poiCount = 0;

    std::array<LootRuntimeItem, kMaxLootItems> m_initialLoot{};
    std::array<LootRuntimeItem, kMaxLootItems> m_loot{};
    u32 m_lootCount = 0;

    // Safe Zone state
    u32 m_phaseIdx = 0;
    bool m_shrinking = false;
    f32 m_phaseTimer = 32.0f;
    glm::vec2 m_startCenter{0.0f, 0.0f};
    f32 m_startRadius = 170.0f;
    glm::vec2 m_currCenter{0.0f, 0.0f};
    f32 m_currRadius = 170.0f;
    glm::vec2 m_nextCenter{0.0f, 0.0f};
    f32 m_nextRadius = 112.0f;
    bool m_playerInStorm = false;
    f32 m_stormTickAccum = 0.0f;

    // POI & Contract HUD banner state
    i32 m_activePoiIdx = -1;
    i32 m_lastAnnouncedPoiIdx = -1;
    f32 m_poiBannerTimer = 0.0f;
    char m_statusBanner[48]{};
    f32 m_statusBannerTimer = 0.0f;
    u32 m_contractsCompleted = 0;
    bool m_victoryAchieved = false;
    u32 m_rngState = 0xA8B05A1Eu;
};

} // namespace g68
