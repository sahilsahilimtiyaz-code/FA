#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/LinearArena.hpp"
#include "engine/assets/GltfLoader.hpp"
#include "engine/assets/MapLoader.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/gameplay/CosmeticFx.hpp"
#include "engine/gameplay/WeaponViewmodel.hpp"
#include <glm/glm.hpp>
#include <array>

namespace g68 {

enum class BotState : u8 {
    Patrol = 0,
    AlertEngage = 1,
    SeekCover = 2,
    Eliminated = 3,
};

struct HitConfirmEvent {
    bool active = false;
    HitZone zone = HitZone::None;
    bool lethal = false;
    bool blueTracer = false;
    f32 timer = 0.0f;
    f32 duration = 0.14f;
};

struct KillFeedEntry {
    bool active = false;
    char killer[16]{};
    char victim[16]{};
    char weapon[16]{};
    bool headshot = false;
    DeathEffectType deathEffect = DeathEffectType::Standard;
    f32 ageSec = 0.0f;
};

struct BotShotEvent {
    glm::vec3 muzzlePos{0.0f};
    glm::vec3 targetPos{0.0f};
    glm::vec3 attackerPos{0.0f};
    bool hitPlayer = false;
    f32 damage = 0.0f;
};

struct BotDeathFxEvent {
    DeathEffectType type = DeathEffectType::Standard;
    glm::vec3 pos{0.0f};
    bool isBurstPhase = false; // false = initial freeze/zap start, true = final shatter/dissolve/vaporize burst
};

struct BotRenderPart {
    glm::mat4 model{1.0f};
    u32 submeshIndex = 0;
    u32 materialIndex = 0;
    AABB worldBounds{};
    u32 fxPacked = 0; // Packed InstanceFxMode + intensity for GPUInstanceData::materialAndFlags[3]
};

struct BotEntity {
    i32 id = -1;
    bool enabled = false;
    char name[16]{};
    BotState state = BotState::Patrol;

    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    f32 yaw = 0.0f;
    f32 targetYaw = 0.0f;
    f32 hp = 100.0f;
    f32 maxHp = 100.0f;

    f32 crouchBlend = 0.0f;
    f32 walkPhase = 0.0f;
    f32 deathBlend = 0.0f;
    f32 flinchTimer = 0.0f;
    f32 aimBlend = 0.0f;
    f32 blueHitFlashTimer = 0.0f;
    DeathEffectType deathEffect = DeathEffectType::Standard;
    f32 deathFxTimer = 0.0f;
    f32 lightningArcCooldown = 0.0f;
    bool deathShattered = false;

    f32 aiTimer = 0.0f;
    f32 reactionTimer = 0.0f;
    f32 burstCooldown = 0.0f;
    f32 shotInterval = 0.0f;
    u32 burstRemaining = 0;
    u32 magAmmo = 24;
    f32 reloadTimer = 0.0f;
    f32 respawnTimer = 0.0f;
    f32 coverHoldTimer = 0.0f;
    f32 strafeDir = 1.0f;
    f32 strafeTimer = 0.0f;
    f32 losMemoryTimer = 0.0f;

    u32 waypointIdx = 0;
    i32 coverIdx = -1;
    glm::vec3 lastKnownPlayerPos{0.0f};
};

struct ShotImpactOutcome {
    bool hitBot = false;
    bool headshot = false;
    bool lethal = false;
    f32 damageApplied = 0.0f;
};

class BotSystem {
public:
    static constexpr size_t kMaxBots = 16;
    static constexpr size_t kDefaultActiveBots = 12;
    static constexpr size_t kMaxKillFeed = 4;
    static constexpr size_t kPartsPerBot = 9;
    static constexpr size_t kMaxRenderParts = kMaxBots * kPartsPerBot;
    static constexpr size_t kMaxShotEvents = 32;
    static constexpr size_t kMaxDeathFxEvents = 16;
    static constexpr f32 kKillFeedLifetimeSec = 4.5f;

    BotSystem();

    // Populates fixed bot slots from MapManifest (no per-frame heap allocations after init)
    void init(const MapManifest& manifest,
              const BotMeshIndices& meshes,
              PhysicsWorld& physics,
              size_t activeBotCount = kDefaultActiveBots);

    // Resets all Battle Royale combatants back to their starting POIs for a fresh match
    void resetMatch(PhysicsWorld& physics) noexcept;

    // Updates staggered 20 Hz AI FSM, Safe Zone inward rotation, smooth locomotion,
    // Jolt kinematic capsules, bone-attached hitboxes, render parts, and kill-feed timers.
    void update(f32 dt,
                glm::vec3 playerPos,
                glm::vec3 playerEyePos,
                bool playerAlive,
                glm::vec2 safeZoneCenter,
                f32 safeZoneRadius,
                PhysicsWorld& physics) noexcept;

    // Applies bullet damage with falloff past weapon.falloffStartDist, updates hit confirm & kill feed
    ShotImpactOutcome applyPlayerShotHit(i32 botId,
                                         HitZone zone,
                                         f32 hitDistance,
                                         const WeaponSpec& weapon,
                                         const char* weaponName,
                                         glm::vec3 playerPos,
                                         DeathEffectType activeDeathEffect = DeathEffectType::Cryo,
                                         bool blueTracers = true) noexcept;

    void notifyPlayerEliminated(const char* killerName) noexcept;

    // Zero-alloc accessors for ForwardRenderer & EngineApp
    const BotRenderPart* renderParts() const noexcept { return m_renderParts.data(); }
    u32 renderPartCount() const noexcept { return static_cast<u32>(m_renderParts.size()); }

    const BotShotEvent* shotEvents() const noexcept { return m_shotEvents.data(); }
    u32 shotEventCount() const noexcept { return static_cast<u32>(m_shotEvents.size()); }

    const BotDeathFxEvent* deathFxEvents() const noexcept { return m_deathFxEvents.data(); }
    u32 deathFxEventCount() const noexcept { return static_cast<u32>(m_deathFxEvents.size()); }

    const HitConfirmEvent& hitConfirm() const noexcept { return m_hitConfirm; }
    const KillFeedEntry* killFeed() const noexcept { return m_killFeed.data(); }
    u32 killFeedCapacity() const noexcept { return static_cast<u32>(kMaxKillFeed); }

    u32 aliveBotCount() const noexcept { return m_aliveBots; }
    u32 activeBotSlotCount() const noexcept { return m_activeBotCount; }
    u32 playerKills() const noexcept { return m_playerKills; }

private:
    static constexpr size_t kMaxSpawns = 16;
    static constexpr size_t kMaxCovers = 24;
    static constexpr size_t kMaxWaypoints = 24;

    void spawnBotAt(BotEntity& bot, glm::vec3 spawnPos, u32 wpIdx) noexcept;
    void tickBotAi20Hz(BotEntity& bot, glm::vec3 playerPos, glm::vec3 playerEyePos,
                       bool playerAlive, const PhysicsWorld& physics) noexcept;
    void pushKillFeed(const char* killer, const char* victim, const char* weapon,
                      bool headshot, DeathEffectType deathEffect = DeathEffectType::Standard) noexcept;
    void emitBotVisualsAndHitboxes(const BotEntity& bot, PhysicsWorld& physics) noexcept;
    f32 nextRand01() noexcept;

    std::array<BotEntity, kMaxBots> m_bots{};
    std::array<KillFeedEntry, kMaxKillFeed> m_killFeed{};
    HitConfirmEvent m_hitConfirm{};

    // Fixed-capacity copies of MapManifest tactical points for zero-indirection hot-loop access
    std::array<glm::vec3, kMaxSpawns> m_spawns{};
    u32 m_spawnCount = 0;
    std::array<CoverNode, kMaxCovers> m_covers{};
    u32 m_coverCount = 0;
    std::array<glm::vec3, kMaxWaypoints> m_waypoints{};
    u32 m_waypointCount = 0;
    f32 m_worldHalfExtent = 152.0f;

    BotMeshIndices m_meshes{};
    FixedFrameBuffer<BotRenderPart> m_renderParts;
    FixedFrameBuffer<BotShotEvent> m_shotEvents;
    FixedFrameBuffer<BotDeathFxEvent> m_deathFxEvents;

    u32 m_activeBotCount = 0;
    u32 m_aliveBots = 0;
    u32 m_playerKills = 0;
    u32 m_rngState = 0xB07A15E3u;
};

} // namespace g68
