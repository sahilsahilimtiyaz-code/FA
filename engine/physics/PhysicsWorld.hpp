#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/LinearArena.hpp"
#include "engine/assets/GltfLoader.hpp"
#include <glm/glm.hpp>
#include <array>
#include <memory>

namespace g68 {

enum class HitZone : u8 {
    None = 0,
    Limb = 1,
    Body = 2,
    Head = 3,
};

struct RayHitResult {
    bool hit = false;
    f32 distance = 0.0f;
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    SurfaceMaterial surfaceMaterial = SurfaceMaterial::Concrete;
    HitZone hitZone = HitZone::None;
    i32 botId = -1;
};

struct BotHitVolume {
    i32 botId = -1;
    bool active = false;
    glm::vec3 headCenter{0.0f};
    f32 headRadius = 0.145f;
    glm::vec3 torsoA{0.0f};
    glm::vec3 torsoB{0.0f};
    f32 torsoRadius = 0.23f;
    glm::vec3 leftArmA{0.0f}, leftArmB{0.0f};
    glm::vec3 rightArmA{0.0f}, rightArmB{0.0f};
    glm::vec3 leftLegA{0.0f}, leftLegB{0.0f};
    glm::vec3 rightLegA{0.0f}, rightLegB{0.0f};
    f32 limbRadius = 0.115f;
    AABB broadBounds{};
};

struct TracerVertex {
    glm::vec3 pos;
    glm::vec2 uv;
    glm::vec4 color;
    f32 mode; // 0 = tracer ribbon, 1 = muzzle flame cone, 2 = 6-prong radial muzzle star, 3 = spark streak
};

struct ParticleVertex {
    glm::vec3 pos;
    glm::vec2 uv;
    glm::vec4 color;
    f32 mode; // 0 = drifting smoke puff, 1 = bullet-hole decal
};

struct TracerEffect {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f};
    glm::vec4 color{1.0f, 0.85f, 0.35f, 0.9f};
    f32 life = 0.0f;
    f32 maxLife = 0.09f;
};

struct ImpactSpark {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 color{1.0f, 0.58f, 0.16f};
    f32 life = 0.0f;
    f32 maxLife = 0.24f;
};

struct MuzzleFlashBurst {
    glm::vec3 pos{0.0f};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    f32 roll = 0.0f;
    f32 size = 0.14f;
    f32 life = 0.0f;
    f32 maxLife = 0.038f;
};

struct EjectedShell {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 rotEuler{0.0f};
    glm::vec3 angVel{0.0f};
    f32 life = 0.0f;
    f32 floorY = 0.015f;
    bool bounced = false;
};

struct SmokePuff {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    f32 size = 0.05f;
    f32 growth = 0.14f;
    f32 life = 0.0f;
    f32 maxLife = 1.0f;
    f32 heat = 1.0f;
    f32 phaseSeed = 0.0f;
};

struct BulletDecal {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec3 tangent{1.0f, 0.0f, 0.0f};
    glm::vec3 tint{0.10f, 0.10f, 0.10f};
    f32 size = 0.065f;
    f32 life = 0.0f;
    f32 maxLife = 14.0f;
};

struct FireballBurst {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    f32 size = 0.45f;
    f32 growth = 3.2f;
    f32 life = 0.0f;
    f32 maxLife = 0.42f;
};

struct DynamicLightDesc {
    glm::vec3 pos{0.0f};
    f32 radius = 4.0f;
    glm::vec3 color{1.0f};
    f32 intensity = 1.0f;
    glm::vec3 spotDir{0.0f, -1.0f, 0.0f};
    f32 cosOuterCone = -2.0f; // <= -1.5 = omni point light
};

struct TransientLight {
    glm::vec3 pos{0.0f};
    f32 radius = 14.0f;
    glm::vec3 color{1.0f, 0.6f, 0.2f};
    f32 peakIntensity = 18.0f;
    f32 life = 0.0f;
    f32 maxLife = 0.35f;
};

enum class GrenadeType : u8 {
    Frag = 0,
    Smoke = 1,
    Flashbang = 2,
};

struct GrenadeExplosionEvent {
    GrenadeType type = GrenadeType::Frag;
    glm::vec3 pos{0.0f};
    f32 radius = 9.0f;
};

struct SmokeCloudVolume {
    glm::vec3 pos{0.0f};
    f32 radius = 4.2f;
    f32 life = 0.0f;
};

struct BallisticProjectile {
    bool active = false;
    bool fromPlayer = true;
    glm::vec3 pos{0.0f};
    glm::vec3 prevPos{0.0f};
    glm::vec3 vel{0.0f};
    f32 gravity = 9.81f;
    f32 life = 0.0f;
    f32 distanceTraveled = 0.0f;
    f32 bodyDmg = 32.0f;
    f32 headDmg = 85.0f;
    f32 limbDmg = 24.0f;
    f32 falloffStart = 35.0f;
    f32 falloffEnd = 85.0f;
    u32 ammoPenTier = 4u;
    u32 penetrationsLeft = 1u;
    bool whizbyTriggered = false;
    char weaponName[24] = "MCW";
};

struct ProjectileHitEvent {
    bool hitBot = false;
    i32 botId = -1;
    HitZone zone = HitZone::None;
    f32 distanceTraveled = 0.0f;
    glm::vec3 hitPos{0.0f};
    glm::vec3 hitNormal{0.0f, 1.0f, 0.0f};
    glm::vec3 shotDir{0.0f, 0.0f, -1.0f};
    SurfaceMaterial surface = SurfaceMaterial::Concrete;
    bool penetrated = false;
    f32 bodyDmg = 32.0f;
    f32 headDmg = 85.0f;
    f32 limbDmg = 24.0f;
    f32 falloffStart = 35.0f;
    f32 falloffEnd = 85.0f;
    char weaponName[24] = "MCW";
};

class PhysicsWorld {
public:
    static constexpr f32 kFixedDt = 1.0f / 60.0f;
    static constexpr size_t kMaxBotSlots = 16;
    static constexpr size_t kMaxTracers = 64;
    static constexpr size_t kMaxSparks = 112;
    static constexpr size_t kMaxFlashes = 32;
    static constexpr size_t kMaxShells = 48;
    static constexpr size_t kMaxSmoke = 224;
    static constexpr size_t kMaxDecals = 96;
    static constexpr size_t kMaxFireballs = 32;
    static constexpr size_t kMaxGrenades = 8;
    static constexpr size_t kMaxSmokeClouds = 6;
    static constexpr size_t kMaxProjectiles = 128;
    static constexpr size_t kMaxProjectileHits = 128;
    static constexpr size_t kMaxDynamicLights = 48;
    static constexpr size_t kMaxTracerVertices = (kMaxTracers + kMaxSparks + kMaxFlashes * 3 + kMaxProjectiles + kMaxGrenades * 3) * 6 + 1024;
    static constexpr size_t kMaxParticleVertices = (kMaxSmoke + kMaxFireballs + kMaxGrenades) * 6;
    static constexpr size_t kMaxDecalVertices = kMaxDecals * 6;

    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool init(const std::vector<CollisionTriangle>& mapTriangles, glm::vec3 spawnPos);
    void shutdown();

    void updateCharacter(f32 frameDt,
                         glm::vec3 desiredHorizVel,
                         bool wantsJump,
                         bool wantsCrouch,
                         glm::vec3 slideVelocity,
                         bool sliding,
                         bool wantsProne = false,
                         bool launchImpulse = false,
                         glm::vec3 launchVel = {0.0f, 0.0f, 0.0f});

    void teleportCharacter(glm::vec3 pos) noexcept;

    // Zero-allocation ladder climb volumes (for gantry catwalks on DRYDOCK-7, etc.)
    static constexpr size_t kMaxLadders = 8;
    void clearLadders() noexcept { m_ladderCount = 0; }
    void addLadderVolume(const AABB& bounds) noexcept {
        if (m_ladderCount < kMaxLadders) {
            m_ladders[m_ladderCount++] = bounds;
        }
    }
    bool isNearLadder(glm::vec3 feetPos, f32 reachMeters = 0.95f) const noexcept {
        for (size_t i = 0; i < m_ladderCount; ++i) {
            const AABB& b = m_ladders[i];
            if (feetPos.x >= b.min[0] - reachMeters && feetPos.x <= b.max[0] + reachMeters &&
                feetPos.z >= b.min[2] - reachMeters && feetPos.z <= b.max[2] + reachMeters &&
                feetPos.y >= b.min[1] - 0.35f && feetPos.y <= b.max[1] + 0.15f) {
                return true;
            }
        }
        return false;
    }

    // Mantle/Vault obstacle detector: checks waist-to-chest ledge & top clearance
    bool probeMantleLedge(glm::vec3 pos, glm::vec3 fwdDir, f32& outLedgeY, glm::vec3& outLandPos) const noexcept;

    // Bot kinematic Jolt capsules (Layers::ENEMY_MOVING) + bone-attached hit volumes (zero alloc)
    void syncBotCapsule(u32 slot, glm::vec3 feetPos, bool active) noexcept;
    void setBotHitVolume(u32 slot, const BotHitVolume& vol) noexcept;

    // Casts bullet ray against static per-surface map geometry and (optionally) bot hitboxes
    bool castBulletRay(glm::vec3 origin,
                       glm::vec3 dir,
                       f32 maxDist,
                       RayHitResult& outHit,
                       bool checkBots = true) const noexcept;

    // World-only geometry LOS check
    bool castLineOfSight(glm::vec3 from, glm::vec3 to) const noexcept;

    // Vision ray: checks both static geometry AND active smoke grenade clouds
    bool castVisionRay(glm::vec3 from, glm::vec3 to) const noexcept;

    // Physical Jolt Dynamic Rigid-Body Grenades (Frag, Smoke, Flashbang)
    void spawnGrenade(GrenadeType type, glm::vec3 pos, glm::vec3 velocity, f32 fuseSec) noexcept;
    void stepGrenades(f32 dt,
                      FixedFrameBuffer<GrenadeExplosionEvent>& outExplosions,
                      bool& outBounceSfx) noexcept;

    // Ballistic Stepped Projectiles with gravity drop, tracers, wall penetration & whizby detection
    void spawnProjectile(bool fromPlayer,
                         glm::vec3 origin,
                         glm::vec3 velocity,
                         f32 bodyDmg,
                         f32 headDmg,
                         f32 limbDmg,
                         f32 falloffStart,
                         f32 falloffEnd,
                         u32 ammoPenTier,
                         const char* weaponName) noexcept;
    void stepProjectiles(f32 dt,
                         glm::vec3 playerEyePos,
                         FixedFrameBuffer<ProjectileHitEvent>& outHits,
                         bool& outSupersonicWhizby) noexcept;

    // Zero-allocation fixed-pool FX spawners
    void spawnTracer(glm::vec3 start, glm::vec3 end,
                     glm::vec4 color = {1.0f, 0.85f, 0.35f, 0.9f}) noexcept;
    void spawnImpactSparks(glm::vec3 point, glm::vec3 normal,
                           SurfaceMaterial surface = SurfaceMaterial::Concrete) noexcept;
    void spawnBotHitSparks(glm::vec3 point, glm::vec3 normal, bool headshot) noexcept;
    void spawnImpactDecal(glm::vec3 point, glm::vec3 normal,
                          SurfaceMaterial surface = SurfaceMaterial::Concrete,
                          f32 sizeScale = 1.0f) noexcept;
    void spawnMuzzleFlash(glm::vec3 pos, glm::vec3 forward, glm::vec3 right, glm::vec3 up) noexcept;
    void spawnGunSmoke(glm::vec3 pos, glm::vec3 initialVel, f32 initialSize, f32 initialHeat = 1.0f) noexcept;
    void spawnEjectedShell(glm::vec3 portPos, glm::vec3 forward, glm::vec3 right, glm::vec3 up) noexcept;
    void spawnExplosionFx(glm::vec3 pos, bool isFlashbang) noexcept;

    void updateEffects(f32 dt, glm::vec3 cameraPos) noexcept;
    bool consumeShellClinkEvent() noexcept;

    const TracerVertex* effectVertices() const noexcept { return m_effectVertices.data(); }
    u32 effectVertexCount() const noexcept { return static_cast<u32>(m_effectVertices.size()); }

    const ParticleVertex* particleVertices() const noexcept { return m_particleVertices.data(); }
    u32 particleVertexCount() const noexcept { return static_cast<u32>(m_particleVertices.size()); }

    const ParticleVertex* decalVertices() const noexcept { return m_decalVertices.data(); }
    u32 decalVertexCount() const noexcept { return static_cast<u32>(m_decalVertices.size()); }

    const EjectedShell* shells() const noexcept { return m_shells.data(); }
    u32 shellCount() const noexcept { return static_cast<u32>(m_shells.size()); }

    const DynamicLightDesc* dynamicLights() const noexcept { return m_dynamicLights.data(); }
    u32 dynamicLightCount() const noexcept { return static_cast<u32>(m_dynamicLights.size()); }

    glm::vec3 characterPosition() const noexcept;
    glm::vec3 characterVelocity() const noexcept;
    bool isCharacterGrounded() const noexcept;
    bool isCharacterCrouched() const noexcept;
    bool isCharacterProne() const noexcept;
    u32 bodyCount() const noexcept;
    f32 lastHitDistance() const noexcept { return m_lastHitDistance; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;

    std::array<BotHitVolume, kMaxBotSlots> m_botHitVolumes{};
    std::array<AABB, kMaxLadders> m_ladders{};
    size_t m_ladderCount = 0;

    FixedFrameBuffer<TracerEffect> m_tracers;
    FixedFrameBuffer<ImpactSpark> m_sparks;
    FixedFrameBuffer<MuzzleFlashBurst> m_flashes;
    FixedFrameBuffer<EjectedShell> m_shells;
    FixedFrameBuffer<SmokePuff> m_smoke;
    FixedFrameBuffer<BulletDecal> m_decals;
    FixedFrameBuffer<FireballBurst> m_fireballs;
    FixedFrameBuffer<TransientLight> m_transientLights;
    FixedFrameBuffer<SmokeCloudVolume> m_smokeClouds;
    FixedFrameBuffer<DynamicLightDesc> m_dynamicLights;
    FixedFrameBuffer<TracerVertex> m_effectVertices;
    FixedFrameBuffer<ParticleVertex> m_particleVertices;
    FixedFrameBuffer<ParticleVertex> m_decalVertices;
    std::array<BallisticProjectile, kMaxProjectiles> m_projectiles{};

    glm::vec3 m_prevCharPos{0.0f};
    glm::vec3 m_currCharPos{0.0f};
    f32 m_accumulator = 0.0f;
    mutable f32 m_lastHitDistance = 0.0f;
    u32 m_rngState = 0x1337BEEFu;
    bool m_shellClinkPending = false;
    bool m_pendingJump = false;
};

} // namespace g68
