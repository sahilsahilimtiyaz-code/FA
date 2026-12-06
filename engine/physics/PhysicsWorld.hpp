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
    glm::vec4 color;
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
    f32 gravity = 14.0f;
    f32 width = 0.018f;
};

struct MuzzleFlashBurst {
    glm::vec3 pos{0.0f};
    glm::vec3 forward{0.0f, 0.0f, -1.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f};
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    glm::vec3 coreColor{1.0f, 0.88f, 0.48f};
    glm::vec3 petalColor{1.0f, 0.52f, 0.14f};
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

enum class DeathDebrisKind : u8 {
    IceShard = 0,
    DigitalVoxel = 1,
};

struct DeathDebris {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 rotEuler{0.0f};
    glm::vec3 angVel{0.0f};
    f32 scale = 1.0f;
    f32 life = 0.0f;
    f32 maxLife = 1.4f;
    f32 floorY = 0.02f;
    DeathDebrisKind kind = DeathDebrisKind::IceShard;
    bool floaty = false;
};

struct LightningArc {
    static constexpr u32 kPointCount = 6;
    glm::vec3 pts[kPointCount]{};
    glm::vec3 color{0.36f, 0.86f, 1.0f};
    f32 thickness = 0.022f;
    f32 life = 0.0f;
    f32 maxLife = 0.16f;
};

struct SmokePuff {
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    glm::vec3 color{0.82f, 0.84f, 0.87f};
    f32 baseAlpha = 0.34f;
    f32 size = 0.05f;
    f32 growth = 0.14f;
    f32 life = 0.0f;
    f32 maxLife = 1.0f;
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

class PhysicsWorld {
public:
    static constexpr f32 kFixedDt = 1.0f / 60.0f;
    static constexpr size_t kMaxBotSlots = 16;
    static constexpr size_t kMaxTracers = 48;
    static constexpr size_t kMaxSparks = 180;
    static constexpr size_t kMaxFlashes = 24;
    static constexpr size_t kMaxShells = 48;
    static constexpr size_t kMaxDebris = 96;
    static constexpr size_t kMaxLightningArcs = 36;
    static constexpr size_t kMaxSmoke = 112;
    static constexpr size_t kMaxDecals = 72;
    static constexpr size_t kMaxTracerVertices =
        (kMaxTracers * 2 + kMaxSparks + kMaxFlashes * 3 + kMaxLightningArcs * (LightningArc::kPointCount - 1)) * 6 + 1024;
    static constexpr size_t kMaxParticleVertices = (kMaxSmoke + kMaxDecals) * 6;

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
                         bool sliding);

    void teleportCharacter(glm::vec3 pos) noexcept;

    // Bot kinematic Jolt capsules (Layers::ENEMY_MOVING) + bone-attached hit volumes (zero alloc)
    void syncBotCapsule(u32 slot, glm::vec3 feetPos, bool active) noexcept;
    void setBotHitVolume(u32 slot, const BotHitVolume& vol) noexcept;

    // Casts bullet ray against static per-surface map geometry and (optionally) bot hitboxes
    bool castBulletRay(glm::vec3 origin,
                       glm::vec3 dir,
                       f32 maxDist,
                       RayHitResult& outHit,
                       bool checkBots = true) const noexcept;

    // World-only visibility check between two points (used by staggered 20 Hz Bot AI)
    bool castLineOfSight(glm::vec3 from, glm::vec3 to) const noexcept;

    // Zero-allocation fixed-pool FX spawners
    void spawnTracer(glm::vec3 start, glm::vec3 end,
                     glm::vec4 color = {1.0f, 0.85f, 0.35f, 0.9f}) noexcept;
    void spawnImpactSparks(glm::vec3 point, glm::vec3 normal,
                           SurfaceMaterial surface = SurfaceMaterial::Concrete,
                           bool blueTracer = false) noexcept;
    void spawnBotHitSparks(glm::vec3 point, glm::vec3 normal, bool headshot,
                           bool blueTracer = false) noexcept;
    void spawnImpactDecal(glm::vec3 point, glm::vec3 normal,
                          SurfaceMaterial surface = SurfaceMaterial::Concrete) noexcept;
    void spawnMuzzleFlash(glm::vec3 pos, glm::vec3 forward, glm::vec3 right, glm::vec3 up,
                          bool blueTracer = false) noexcept;
    void spawnGunSmoke(glm::vec3 pos, glm::vec3 initialVel, f32 initialSize,
                       glm::vec3 color = {0.82f, 0.84f, 0.87f}, f32 baseAlpha = 0.34f) noexcept;
    void spawnEjectedShell(glm::vec3 portPos, glm::vec3 forward, glm::vec3 right, glm::vec3 up) noexcept;

    // Warzone-style Blue Death Effects & Ice Drake Mastercraft Frost Breath (zero-alloc fixed pools)
    void spawnCryoShatterEffect(glm::vec3 centerPos, f32 floorY) noexcept;
    void spawnDigitalDissolveEffect(glm::vec3 centerPos, f32 floorY) noexcept;
    void spawnLightningArcBurst(glm::vec3 centerPos, f32 radius, u32 boltCount) noexcept;
    void spawnPlasmaVaporizeEffect(glm::vec3 centerPos, f32 floorY) noexcept;
    void spawnMastercraftFrostBreath(glm::vec3 muzzlePos, glm::vec3 forward,
                                     glm::vec3 right, glm::vec3 up, f32 intensity) noexcept;

    void updateEffects(f32 dt, glm::vec3 cameraPos) noexcept;
    bool consumeShellClinkEvent() noexcept;

    const TracerVertex* effectVertices() const noexcept { return m_effectVertices.data(); }
    u32 effectVertexCount() const noexcept { return static_cast<u32>(m_effectVertices.size()); }

    const ParticleVertex* particleVertices() const noexcept { return m_particleVertices.data(); }
    u32 particleVertexCount() const noexcept { return static_cast<u32>(m_particleVertices.size()); }

    const EjectedShell* shells() const noexcept { return m_shells.data(); }
    u32 shellCount() const noexcept { return static_cast<u32>(m_shells.size()); }

    const DeathDebris* deathDebris() const noexcept { return m_debris.data(); }
    u32 deathDebrisCount() const noexcept { return static_cast<u32>(m_debris.size()); }

    glm::vec3 characterPosition() const noexcept;
    glm::vec3 characterVelocity() const noexcept;
    bool isCharacterGrounded() const noexcept;
    bool isCharacterCrouched() const noexcept;
    u32 bodyCount() const noexcept;
    f32 lastHitDistance() const noexcept { return m_lastHitDistance; }

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;

    std::array<BotHitVolume, kMaxBotSlots> m_botHitVolumes{};

    FixedFrameBuffer<TracerEffect> m_tracers;
    FixedFrameBuffer<ImpactSpark> m_sparks;
    FixedFrameBuffer<MuzzleFlashBurst> m_flashes;
    FixedFrameBuffer<EjectedShell> m_shells;
    FixedFrameBuffer<DeathDebris> m_debris;
    FixedFrameBuffer<LightningArc> m_lightningArcs;
    FixedFrameBuffer<SmokePuff> m_smoke;
    FixedFrameBuffer<BulletDecal> m_decals;
    FixedFrameBuffer<TracerVertex> m_effectVertices;
    FixedFrameBuffer<ParticleVertex> m_particleVertices;

    glm::vec3 m_prevCharPos{0.0f};
    glm::vec3 m_currCharPos{0.0f};
    f32 m_accumulator = 0.0f;
    mutable f32 m_lastHitDistance = 0.0f;
    u32 m_rngState = 0x1337BEEFu;
    bool m_shellClinkPending = false;
    bool m_pendingJump = false;
};

} // namespace g68
