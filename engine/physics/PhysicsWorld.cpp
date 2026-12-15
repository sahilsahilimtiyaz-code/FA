#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/PhysicsMaterial.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include "engine/physics/PhysicsWorld.hpp"
#include <algorithm>
#include <cmath>
#include <thread>

namespace g68 {

namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer ENEMY_MOVING = 2;
static constexpr JPH::ObjectLayer PROJECTILE_DEBRIS = 3;
static constexpr JPH::uint NUM_LAYERS = 4;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS(2);
} // namespace BroadPhaseLayers

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        mObjectToBroadPhase[Layers::MOVING] = BroadPhaseLayers::MOVING;
        mObjectToBroadPhase[Layers::ENEMY_MOVING] = BroadPhaseLayers::MOVING;
        mObjectToBroadPhase[Layers::PROJECTILE_DEBRIS] = BroadPhaseLayers::MOVING;
    }

    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return mObjectToBroadPhase[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
            case 0: return "NON_MOVING";
            case 1: return "MOVING";
            default: return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
            case Layers::NON_MOVING:
                return inLayer2 == BroadPhaseLayers::MOVING;
            case Layers::MOVING:
            case Layers::ENEMY_MOVING:
            case Layers::PROJECTILE_DEBRIS:
                return true;
            default:
                return false;
        }
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
            case Layers::NON_MOVING:
                return inObject2 == Layers::MOVING || inObject2 == Layers::ENEMY_MOVING ||
                       inObject2 == Layers::PROJECTILE_DEBRIS;
            case Layers::MOVING:
                return inObject2 != Layers::PROJECTILE_DEBRIS;
            case Layers::ENEMY_MOVING:
                return inObject2 == Layers::NON_MOVING || inObject2 == Layers::MOVING ||
                       inObject2 == Layers::PROJECTILE_DEBRIS;
            case Layers::PROJECTILE_DEBRIS:
                return inObject2 == Layers::NON_MOVING || inObject2 == Layers::ENEMY_MOVING;
            default:
                return false;
        }
    }
};

f32 nextRandFloat(u32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return static_cast<f32>((state >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

// Fast slab ray-AABB intersection test for broadphase bot reject
bool rayIntersectsAabb(glm::vec3 ro, glm::vec3 rd, f32 maxT, const AABB& b) noexcept {
    f32 tmin = 0.0f;
    f32 tmax = maxT;
    for (int i = 0; i < 3; ++i) {
        const f32 d = rd[i];
        const f32 o = ro[i];
        if (std::abs(d) < 1e-6f) {
            if (o < b.min[i] || o > b.max[i]) {
                return false;
            }
        } else {
            const f32 invD = 1.0f / d;
            f32 t0 = (b.min[i] - o) * invD;
            f32 t1 = (b.max[i] - o) * invD;
            if (t0 > t1) std::swap(t0, t1);
            tmin = std::max(tmin, t0);
            tmax = std::min(tmax, t1);
            if (tmax < tmin) {
                return false;
            }
        }
    }
    return true;
}

bool raySphereIntersect(glm::vec3 ro, glm::vec3 rd, glm::vec3 center, f32 radius,
                        f32 maxT, f32& outT, glm::vec3& outNormal) noexcept {
    const glm::vec3 oc = ro - center;
    const f32 b = glm::dot(oc, rd);
    const f32 c = glm::dot(oc, oc) - radius * radius;
    const f32 disc = b * b - c;
    if (disc < 0.0f) {
        return false;
    }
    const f32 sqrtD = std::sqrt(disc);
    f32 t = -b - sqrtD;
    if (t < 0.0f) {
        t = -b + sqrtD;
    }
    if (t < 0.0f || t > maxT) {
        return false;
    }
    outT = t;
    const glm::vec3 p = ro + rd * t;
    const glm::vec3 n = p - center;
    outNormal = (glm::dot(n, n) > 1e-6f) ? glm::normalize(n) : -rd;
    return true;
}

// Analytical ray-capsule intersection (segment [a, b] with radius r)
bool rayCapsuleIntersect(glm::vec3 ro, glm::vec3 rd, glm::vec3 pa, glm::vec3 pb, f32 r,
                         f32 maxT, f32& outT, glm::vec3& outNormal) noexcept {
    const glm::vec3 ba = pb - pa;
    const f32 baba = glm::dot(ba, ba);
    if (baba < 1e-6f) {
        return raySphereIntersect(ro, rd, pa, r, maxT, outT, outNormal);
    }
    const glm::vec3 oa = ro - pa;
    const f32 bard = glm::dot(ba, rd);
    const f32 baoa = glm::dot(ba, oa);
    const f32 rdoa = glm::dot(rd, oa);
    const f32 oaoa = glm::dot(oa, oa);

    f32 a = baba - bard * bard;
    f32 b = baba * rdoa - baoa * bard;
    f32 c = baba * oaoa - baoa * baoa - r * r * baba;
    f32 h = b * b - a * c;

    f32 bestT = maxT;
    bool hit = false;
    glm::vec3 bestNormal = -rd;

    if (h >= 0.0f && a > 1e-6f) {
        const f32 t = (-b - std::sqrt(h)) / a;
        if (t >= 0.0f && t < bestT) {
            const f32 y = baoa + t * bard;
            if (y >= 0.0f && y <= baba) {
                bestT = t;
                const glm::vec3 p = ro + rd * t;
                const glm::vec3 axisPt = pa + ba * (y / baba);
                const glm::vec3 n = p - axisPt;
                bestNormal = (glm::dot(n, n) > 1e-6f) ? glm::normalize(n) : -rd;
                hit = true;
            }
        }
    }

    // Check spherical endcaps
    f32 capT = 0.0f;
    glm::vec3 capN{0.0f};
    if (raySphereIntersect(ro, rd, pa, r, bestT, capT, capN)) {
        bestT = capT;
        bestNormal = capN;
        hit = true;
    }
    if (raySphereIntersect(ro, rd, pb, r, bestT, capT, capN)) {
        bestT = capT;
        bestNormal = capN;
        hit = true;
    }

    if (hit) {
        outT = bestT;
        outNormal = bestNormal;
    }
    return hit;
}

bool gJoltGlobalInitialized = false;

} // namespace

struct GrenadeSlot {
    JPH::BodyID bodyId;
    bool active = false;
    bool emittingSmoke = false;
    GrenadeType type = GrenadeType::Frag;
    f32 fuseTimer = 0.0f;
    f32 smokeEmitAccum = 0.0f;
    glm::vec3 pos{0.0f};
    glm::vec3 prevVel{0.0f};
};

struct PhysicsWorld::Impl {
    BPLayerInterfaceImpl bpLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objVsObjFilter;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;

    JPH::RefConst<JPH::Shape> standingShape;
    JPH::RefConst<JPH::Shape> crouchingShape;
    JPH::RefConst<JPH::Shape> proneShape;
    JPH::RefConst<JPH::Shape> botCapsuleShape;
    JPH::RefConst<JPH::Shape> grenadeShape;
    JPH::Ref<JPH::CharacterVirtual> character;

    std::array<JPH::RefConst<JPH::PhysicsMaterial>, static_cast<size_t>(SurfaceMaterial::Count)> surfaceMaterials;
    std::array<JPH::BodyID, PhysicsWorld::kMaxBotSlots> botBodyIds;
    std::array<GrenadeSlot, PhysicsWorld::kMaxGrenades> grenades;

    JPH::BodyID mapBodyId;
    bool isCrouched = false;
    bool isProne = false;
    bool initialized = false;
};

PhysicsWorld::PhysicsWorld() : m_impl(std::make_unique<Impl>()) {
    m_tracers.init(kMaxTracers);
    m_sparks.init(kMaxSparks);
    m_flashes.init(kMaxFlashes);
    m_shells.init(kMaxShells);
    m_smoke.init(kMaxSmoke);
    m_decals.init(kMaxDecals);
    m_fireballs.init(kMaxFireballs);
    m_transientLights.init(kMaxDynamicLights);
    m_smokeClouds.init(kMaxSmokeClouds);
    m_dynamicLights.init(kMaxDynamicLights);
    m_effectVertices.init(kMaxTracerVertices);
    m_particleVertices.init(kMaxParticleVertices);
    m_decalVertices.init(kMaxDecalVertices);
}

PhysicsWorld::~PhysicsWorld() {
    shutdown();
}

bool PhysicsWorld::init(const std::vector<CollisionTriangle>& mapTriangles, glm::vec3 spawnPos) {
    if (!gJoltGlobalInitialized) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        gJoltGlobalInitialized = true;
    }

    m_impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(8 * 1024 * 1024);
    const unsigned hwThreads = std::thread::hardware_concurrency();
    const int workerCount = std::clamp(static_cast<int>(hwThreads > 2 ? hwThreads - 1 : 2), 1, 4);
    m_impl->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerCount);

    m_impl->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    m_impl->physicsSystem->Init(1024, 0, 1024, 1024,
                                m_impl->bpLayerInterface,
                                m_impl->objVsBpFilter,
                                m_impl->objVsObjFilter);
    m_impl->physicsSystem->SetGravity(JPH::Vec3(0.0f, -18.0f, 0.0f));

    // Create 4 distinct per-surface physics material instances (Concrete, Metal, Wood, Dirt)
    // Identified by pointer equality so we never require Jolt RTTI (CPP_RTTI_ENABLED=OFF)
    for (u32 i = 0; i < static_cast<u32>(SurfaceMaterial::Count); ++i) {
        m_impl->surfaceMaterials[i] = new JPH::PhysicsMaterial();
    }

    JPH::BodyInterface& bodyInterface = m_impl->physicsSystem->GetBodyInterface();

    if (!mapTriangles.empty()) {
        JPH::TriangleList joltTris;
        joltTris.reserve(mapTriangles.size());
        for (const CollisionTriangle& t : mapTriangles) {
            const u32 matIdx = std::min(static_cast<u32>(t.surface),
                                        static_cast<u32>(SurfaceMaterial::Count) - 1u);
            joltTris.emplace_back(
                JPH::Float3(t.a.x, t.a.y, t.a.z),
                JPH::Float3(t.b.x, t.b.y, t.b.z),
                JPH::Float3(t.c.x, t.c.y, t.c.z),
                matIdx
            );
        }
        JPH::PhysicsMaterialList matList;
        matList.reserve(static_cast<size_t>(SurfaceMaterial::Count));
        for (u32 i = 0; i < static_cast<u32>(SurfaceMaterial::Count); ++i) {
            matList.push_back(m_impl->surfaceMaterials[i]);
        }

        JPH::MeshShapeSettings meshSettings(std::move(joltTris), std::move(matList));
        meshSettings.SetEmbedded();
        auto shapeRes = meshSettings.Create();
        if (shapeRes.HasError()) {
            return false;
        }
        JPH::BodyCreationSettings mapSettings(
            shapeRes.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(),
            JPH::EMotionType::Static, Layers::NON_MOVING);
        m_impl->mapBodyId = bodyInterface.CreateAndAddBody(mapSettings, JPH::EActivation::DontActivate);
    } else {
        JPH::BoxShapeSettings floorSettings(JPH::Vec3(48.0f, 0.25f, 48.0f), 0.05f,
                                            m_impl->surfaceMaterials[static_cast<size_t>(SurfaceMaterial::Concrete)].GetPtr());
        floorSettings.SetEmbedded();
        JPH::BodyCreationSettings floorBody(
            floorSettings.Create().Get(), JPH::RVec3(0.0, -0.25, 0.0), JPH::Quat::sIdentity(),
            JPH::EMotionType::Static, Layers::NON_MOVING);
        m_impl->mapBodyId = bodyInterface.CreateAndAddBody(floorBody, JPH::EActivation::DontActivate);
    }

    // Standing player capsule: total height 1.80m (radius 0.35, halfHeight 0.55), base at y=0
    {
        JPH::CapsuleShapeSettings cap(0.55f, 0.35f);
        cap.SetEmbedded();
        JPH::RotatedTranslatedShapeSettings rt(JPH::Vec3(0.0f, 0.90f, 0.0f), JPH::Quat::sIdentity(), cap.Create().Get());
        rt.SetEmbedded();
        m_impl->standingShape = rt.Create().Get();
    }
    // Crouching/sliding player capsule: total height 1.05m (radius 0.35, halfHeight 0.175), base at y=0
    {
        JPH::CapsuleShapeSettings cap(0.175f, 0.35f);
        cap.SetEmbedded();
        JPH::RotatedTranslatedShapeSettings rt(JPH::Vec3(0.0f, 0.525f, 0.0f), JPH::Quat::sIdentity(), cap.Create().Get());
        rt.SetEmbedded();
        m_impl->crouchingShape = rt.Create().Get();
    }
    // Prone player capsule: total height 0.72m (radius 0.32, halfHeight 0.04), base at y=0
    {
        JPH::CapsuleShapeSettings cap(0.04f, 0.32f);
        cap.SetEmbedded();
        JPH::RotatedTranslatedShapeSettings rt(JPH::Vec3(0.0f, 0.36f, 0.0f), JPH::Quat::sIdentity(), cap.Create().Get());
        rt.SetEmbedded();
        m_impl->proneShape = rt.Create().Get();
    }
    // Physical Jolt Dynamic Rigid-Body Grenade Pool (pre-allocated SphereShapes, zero runtime allocations)
    {
        JPH::SphereShapeSettings gShape(0.085f);
        gShape.SetEmbedded();
        m_impl->grenadeShape = gShape.Create().Get();
        for (size_t i = 0; i < kMaxGrenades; ++i) {
            JPH::BodyCreationSettings gSettings(
                m_impl->grenadeShape,
                JPH::RVec3(0.0, -240.0 - static_cast<double>(i) * 2.0, 0.0),
                JPH::Quat::sIdentity(),
                JPH::EMotionType::Kinematic,
                Layers::PROJECTILE_DEBRIS);
            gSettings.mRestitution = 0.44f;
            gSettings.mFriction = 0.65f;
            gSettings.mLinearDamping = 0.18f;
            gSettings.mAngularDamping = 0.35f;
            gSettings.mAllowSleeping = false;
            m_impl->grenades[i] = GrenadeSlot{};
            m_impl->grenades[i].bodyId = bodyInterface.CreateAndAddBody(gSettings, JPH::EActivation::DontActivate);
        }
    }
    // Kinematic Bot capsules (pre-allocated pool of kMaxBotSlots on Layers::ENEMY_MOVING)
    {
        JPH::CapsuleShapeSettings cap(0.515f, 0.36f);
        cap.SetEmbedded();
        JPH::RotatedTranslatedShapeSettings rt(JPH::Vec3(0.0f, 0.875f, 0.0f), JPH::Quat::sIdentity(), cap.Create().Get());
        rt.SetEmbedded();
        m_impl->botCapsuleShape = rt.Create().Get();

        for (size_t i = 0; i < kMaxBotSlots; ++i) {
            JPH::BodyCreationSettings botSettings(
                m_impl->botCapsuleShape,
                JPH::RVec3(0.0, -120.0 - static_cast<double>(i) * 4.0, 0.0),
                JPH::Quat::sIdentity(),
                JPH::EMotionType::Kinematic,
                Layers::ENEMY_MOVING);
            m_impl->botBodyIds[i] = bodyInterface.CreateAndAddBody(botSettings, JPH::EActivation::DontActivate);
            m_botHitVolumes[i] = BotHitVolume{};
        }
    }

    JPH::CharacterVirtualSettings charSettings;
    charSettings.mMaxSlopeAngle = JPH::DegreesToRadians(48.0f);
    charSettings.mMaxStrength = 100.0f;
    charSettings.mShape = m_impl->standingShape;
    charSettings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -0.35f);
    charSettings.mCharacterPadding = 0.02f;
    charSettings.mPenetrationRecoverySpeed = 1.0f;
    charSettings.mPredictiveContactDistance = 0.1f;

    m_impl->character = new JPH::CharacterVirtual(
        &charSettings,
        JPH::RVec3(spawnPos.x, spawnPos.y, spawnPos.z),
        JPH::Quat::sIdentity(),
        0,
        m_impl->physicsSystem.get());

    m_impl->physicsSystem->OptimizeBroadPhase();
    m_prevCharPos = spawnPos;
    m_currCharPos = spawnPos;
    m_accumulator = 0.0f;
    m_pendingJump = false;
    m_tracers.clear();
    m_sparks.clear();
    m_flashes.clear();
    m_shells.clear();
    m_smoke.clear();
    m_decals.clear();
    m_fireballs.clear();
    m_transientLights.clear();
    m_smokeClouds.clear();
    m_dynamicLights.clear();
    for (auto& p : m_projectiles) {
        p = BallisticProjectile{};
    }
    m_impl->isCrouched = false;
    m_impl->isProne = false;
    m_impl->initialized = true;
    return true;
}

void PhysicsWorld::shutdown() {
    if (!m_impl || !m_impl->initialized) {
        return;
    }
    m_impl->character = nullptr;
    m_impl->standingShape = nullptr;
    m_impl->crouchingShape = nullptr;
    m_impl->proneShape = nullptr;
    m_impl->botCapsuleShape = nullptr;
    m_impl->grenadeShape = nullptr;

    if (m_impl->physicsSystem) {
        JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
        for (GrenadeSlot& gs : m_impl->grenades) {
            if (!gs.bodyId.IsInvalid()) {
                bi.RemoveBody(gs.bodyId);
                bi.DestroyBody(gs.bodyId);
                gs.bodyId = JPH::BodyID();
            }
            gs.active = false;
        }
        for (JPH::BodyID& bid : m_impl->botBodyIds) {
            if (!bid.IsInvalid()) {
                bi.RemoveBody(bid);
                bi.DestroyBody(bid);
                bid = JPH::BodyID();
            }
        }
        if (!m_impl->mapBodyId.IsInvalid()) {
            bi.RemoveBody(m_impl->mapBodyId);
            bi.DestroyBody(m_impl->mapBodyId);
            m_impl->mapBodyId = JPH::BodyID();
        }
    }

    for (auto& m : m_impl->surfaceMaterials) {
        m = nullptr;
    }

    m_impl->physicsSystem.reset();
    m_impl->jobSystem.reset();
    m_impl->tempAllocator.reset();
    m_impl->initialized = false;
}

void PhysicsWorld::teleportCharacter(glm::vec3 pos) noexcept {
    if (!m_impl || !m_impl->initialized || !m_impl->character) {
        return;
    }
    m_impl->character->SetPosition(JPH::RVec3(pos.x, pos.y, pos.z));
    m_impl->character->SetLinearVelocity(JPH::Vec3::sZero());
    m_prevCharPos = pos;
    m_currCharPos = pos;
    m_accumulator = 0.0f;
    m_pendingJump = false;
}

void PhysicsWorld::syncBotCapsule(u32 slot, glm::vec3 feetPos, bool active) noexcept {
    if (!m_impl || !m_impl->initialized || !m_impl->physicsSystem || slot >= kMaxBotSlots) {
        return;
    }
    const JPH::BodyID bid = m_impl->botBodyIds[slot];
    if (bid.IsInvalid()) {
        return;
    }
    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    if (active) {
        bi.SetPosition(bid, JPH::RVec3(feetPos.x, feetPos.y, feetPos.z), JPH::EActivation::DontActivate);
    } else {
        bi.SetPosition(bid, JPH::RVec3(0.0, -120.0 - static_cast<double>(slot) * 4.0, 0.0),
                       JPH::EActivation::DontActivate);
    }
}

void PhysicsWorld::setBotHitVolume(u32 slot, const BotHitVolume& vol) noexcept {
    if (slot >= kMaxBotSlots) {
        return;
    }
    m_botHitVolumes[slot] = vol;
}

void PhysicsWorld::updateCharacter(f32 frameDt,
                                   glm::vec3 desiredHorizVel,
                                   bool wantsJump,
                                   bool wantsCrouch,
                                   glm::vec3 slideVelocity,
                                   bool sliding,
                                   bool wantsProne,
                                   bool launchImpulse,
                                   glm::vec3 launchVel) {
    if (!m_impl->initialized || !m_impl->character) {
        return;
    }

    frameDt = std::clamp(frameDt, 0.0001f, 0.05f);
    m_accumulator += frameDt;
    if (wantsJump) {
        m_pendingJump = true;
    }

    JPH::DefaultBroadPhaseLayerFilter bpFilter = m_impl->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    JPH::DefaultObjectLayerFilter objFilter = m_impl->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);
    JPH::BodyFilter bodyFilter;
    JPH::ShapeFilter shapeFilter;

    // Handle stand / crouch / prone capsule transitions cleanly
    const bool targetProne = wantsProne && !sliding;
    const bool targetCrouch = !targetProne && (wantsCrouch || sliding);
    if (targetProne != m_impl->isProne || targetCrouch != m_impl->isCrouched) {
        const JPH::Shape* nextShape = targetProne
            ? m_impl->proneShape.GetPtr()
            : (targetCrouch ? m_impl->crouchingShape.GetPtr() : m_impl->standingShape.GetPtr());
        const f32 maxPenetration = 1.5f * m_impl->physicsSystem->GetPhysicsSettings().mPenetrationSlop;
        if (m_impl->character->SetShape(nextShape, maxPenetration, bpFilter, objFilter, bodyFilter, shapeFilter, *m_impl->tempAllocator)) {
            m_impl->isProne = targetProne;
            m_impl->isCrouched = targetCrouch;
        }
    }

    bool pendingLaunch = launchImpulse;
    int subSteps = 0;
    while (m_accumulator >= kFixedDt && subSteps < 3) {
        m_accumulator -= kFixedDt;
        ++subSteps;
        m_prevCharPos = m_currCharPos;

        m_impl->character->UpdateGroundVelocity();
        const JPH::Vec3 currentVel = m_impl->character->GetLinearVelocity();
        const JPH::Vec3 groundVel = m_impl->character->GetGroundVelocity();
        const bool grounded = m_impl->character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;

        bool jumpedThisStep = false;
        JPH::Vec3 newVel;
        if (pendingLaunch) {
            newVel = JPH::Vec3(launchVel.x, launchVel.y, launchVel.z);
            jumpedThisStep = (launchVel.y > 0.2f);
            pendingLaunch = false;
            m_pendingJump = false;
        } else if (grounded) {
            f32 vertY = groundVel.GetY();
            if (m_pendingJump) {
                vertY = 6.4f;
                jumpedThisStep = true;
                m_pendingJump = false;
            }
            if (sliding) {
                newVel = JPH::Vec3(slideVelocity.x, vertY, slideVelocity.z);
            } else {
                newVel = JPH::Vec3(desiredHorizVel.x, vertY, desiredHorizVel.z);
            }
        } else {
            m_pendingJump = false;
            const f32 airAlpha = 1.0f - std::exp(-4.5f * kFixedDt);
            const f32 vx = glm::mix(currentVel.GetX(), desiredHorizVel.x, airAlpha);
            const f32 vz = glm::mix(currentVel.GetZ(), desiredHorizVel.z, airAlpha);
            const f32 vy = currentVel.GetY() - 18.0f * kFixedDt;
            newVel = JPH::Vec3(vx, vy, vz);
        }

        m_impl->character->SetLinearVelocity(newVel);

        JPH::CharacterVirtual::ExtendedUpdateSettings extSettings;
        extSettings.mStickToFloorStepDown = jumpedThisStep
            ? JPH::Vec3::sZero()
            : JPH::Vec3(0.0f, -0.45f, 0.0f);
        extSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, 0.42f, 0.0f);
        extSettings.mWalkStairsMinStepForward = 0.02f;
        extSettings.mWalkStairsStepForwardTest = 0.15f;
        extSettings.mWalkStairsCosAngleForwardContact = std::cos(JPH::DegreesToRadians(75.0f));

        m_impl->character->ExtendedUpdate(
            kFixedDt,
            m_impl->physicsSystem->GetGravity(),
            extSettings,
            bpFilter,
            objFilter,
            bodyFilter,
            shapeFilter,
            *m_impl->tempAllocator);

        m_impl->physicsSystem->Update(kFixedDt, 1, m_impl->tempAllocator.get(), m_impl->jobSystem.get());

        const JPH::RVec3 p = m_impl->character->GetPosition();
        m_currCharPos = {static_cast<f32>(p.GetX()), static_cast<f32>(p.GetY()), static_cast<f32>(p.GetZ())};
    }

    if (subSteps >= 3 && m_accumulator > kFixedDt) {
        m_accumulator = kFixedDt * 0.5f;
    }
}

bool PhysicsWorld::castBulletRay(glm::vec3 origin,
                                 glm::vec3 dir,
                                 f32 maxDist,
                                 RayHitResult& outHit,
                                 bool checkBots) const noexcept {
    outHit = RayHitResult{};
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return false;
    }

    const glm::vec3 ndir = glm::normalize(dir);
    f32 bestDist = maxDist;

    // 1. Static world geometry raycast with per-triangle SurfaceMaterial query
    const JPH::RRayCast ray(
        JPH::RVec3(origin.x, origin.y, origin.z),
        JPH::Vec3(ndir.x * maxDist, ndir.y * maxDist, ndir.z * maxDist));

    JPH::RayCastResult hit;
    const JPH::SpecifiedBroadPhaseLayerFilter bpFilter(BroadPhaseLayers::NON_MOVING);
    const JPH::SpecifiedObjectLayerFilter objFilter(Layers::NON_MOVING);

    if (m_impl->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hit, bpFilter, objFilter)) {
        const f32 dist = hit.mFraction * maxDist;
        const glm::vec3 pt = origin + ndir * dist;
        glm::vec3 nrm = -ndir;
        SurfaceMaterial surf = SurfaceMaterial::Concrete;

        JPH::BodyLockRead lock(m_impl->physicsSystem->GetBodyLockInterface(), hit.mBodyID);
        if (lock.Succeeded()) {
            const JPH::Body& body = lock.GetBody();
            const JPH::Vec3 jn = body.GetWorldSpaceSurfaceNormal(
                hit.mSubShapeID2, JPH::RVec3(pt.x, pt.y, pt.z));
            nrm = glm::normalize(glm::vec3(jn.GetX(), jn.GetY(), jn.GetZ()));

            const JPH::PhysicsMaterial* pm = body.GetShape()->GetMaterial(hit.mSubShapeID2);
            for (u32 m = 0; m < static_cast<u32>(SurfaceMaterial::Count); ++m) {
                if (pm == m_impl->surfaceMaterials[m].GetPtr()) {
                    surf = static_cast<SurfaceMaterial>(m);
                    break;
                }
            }
        }

        bestDist = dist;
        outHit.hit = true;
        outHit.distance = dist;
        outHit.point = pt;
        outHit.normal = nrm;
        outHit.surfaceMaterial = surf;
        outHit.hitZone = HitZone::None;
        outHit.botId = -1;
    }

    // 2. Bone-attached Head / Torso / Limb hitboxes for active bots (takes precedence if closer than world)
    if (checkBots) {
        for (const BotHitVolume& bv : m_botHitVolumes) {
            if (!bv.active || bv.botId < 0) {
                continue;
            }
            if (!rayIntersectsAabb(origin, ndir, bestDist, bv.broadBounds)) {
                continue;
            }

            f32 t = 0.0f;
            glm::vec3 nrm{0.0f};

            auto recordBotHit = [&](f32 hitT, glm::vec3 hitN, HitZone zone) noexcept {
                if (hitT < bestDist) {
                    bestDist = hitT;
                    outHit.hit = true;
                    outHit.distance = hitT;
                    outHit.point = origin + ndir * hitT;
                    outHit.normal = hitN;
                    outHit.hitZone = zone;
                    outHit.botId = bv.botId;
                }
            };

            // Head (highest priority sphere)
            if (raySphereIntersect(origin, ndir, bv.headCenter, bv.headRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Head);
            }
            // Torso capsule
            if (rayCapsuleIntersect(origin, ndir, bv.torsoA, bv.torsoB, bv.torsoRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Body);
            }
            // Arms & Legs capsules
            if (rayCapsuleIntersect(origin, ndir, bv.leftArmA, bv.leftArmB, bv.limbRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Limb);
            }
            if (rayCapsuleIntersect(origin, ndir, bv.rightArmA, bv.rightArmB, bv.limbRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Limb);
            }
            if (rayCapsuleIntersect(origin, ndir, bv.leftLegA, bv.leftLegB, bv.limbRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Limb);
            }
            if (rayCapsuleIntersect(origin, ndir, bv.rightLegA, bv.rightLegB, bv.limbRadius, bestDist, t, nrm)) {
                recordBotHit(t, nrm, HitZone::Limb);
            }
        }
    }

    m_lastHitDistance = outHit.hit ? outHit.distance : maxDist;
    return outHit.hit;
}

bool PhysicsWorld::castLineOfSight(glm::vec3 from, glm::vec3 to) const noexcept {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return true;
    }
    const glm::vec3 delta = to - from;
    const f32 len = glm::length(delta);
    if (len < 0.05f) {
        return true;
    }
    const JPH::RRayCast ray(
        JPH::RVec3(from.x, from.y, from.z),
        JPH::Vec3(delta.x, delta.y, delta.z));
    JPH::RayCastResult hit;
    const JPH::SpecifiedBroadPhaseLayerFilter bpFilter(BroadPhaseLayers::NON_MOVING);
    const JPH::SpecifiedObjectLayerFilter objFilter(Layers::NON_MOVING);
    return !m_impl->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hit, bpFilter, objFilter);
}

bool PhysicsWorld::castVisionRay(glm::vec3 from, glm::vec3 to) const noexcept {
    if (!castLineOfSight(from, to)) {
        return false;
    }
    const glm::vec3 ab = to - from;
    const f32 ab2 = glm::dot(ab, ab);
    if (ab2 > 1e-6f) {
        for (size_t i = 0; i < m_smokeClouds.size(); ++i) {
            const SmokeCloudVolume& sc = m_smokeClouds[i];
            const f32 t = std::clamp(glm::dot(sc.pos - from, ab) / ab2, 0.0f, 1.0f);
            const glm::vec3 closest = from + ab * t;
            const glm::vec3 d = closest - sc.pos;
            if (glm::dot(d, d) <= sc.radius * sc.radius) {
                return false;
            }
        }
    }
    return true;
}

bool PhysicsWorld::probeMantleLedge(glm::vec3 pos, glm::vec3 fwdDir, f32& outLedgeY, glm::vec3& outLandPos) const noexcept {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return false;
    }
    const glm::vec3 flatFwd = glm::normalize(glm::vec3(fwdDir.x, 0.0f, fwdDir.z) + glm::vec3(0.0f, 0.0f, -1e-5f));
    // 1. Check waist/shin blocker within 0.95m forward
    const glm::vec3 lowFrom = pos + glm::vec3(0.0f, 0.55f, 0.0f);
    if (castLineOfSight(lowFrom, lowFrom + flatFwd * 0.95f)) {
        return false; // No obstacle in front
    }
    // 2. Ensure chest/head height (1.65m above feet) is clear to climb onto
    const glm::vec3 highFrom = pos + glm::vec3(0.0f, 1.65f, 0.0f);
    if (!castLineOfSight(highFrom, highFrom + flatFwd * 1.15f)) {
        return false; // Full-height wall
    }
    // 3. Find exact top surface height ahead
    RayHitResult topHit;
    const glm::vec3 downStart = pos + flatFwd * 0.85f + glm::vec3(0.0f, 1.65f, 0.0f);
    if (!castBulletRay(downStart, glm::vec3(0.0f, -1.0f, 0.0f), 1.40f, topHit, false)) {
        return false;
    }
    const f32 climbH = topHit.point.y - pos.y;
    if (climbH < 0.45f || climbH > 1.45f) {
        return false;
    }
    outLedgeY = topHit.point.y;
    outLandPos = glm::vec3(downStart.x, topHit.point.y + 0.05f, downStart.z);
    return true;
}

void PhysicsWorld::spawnGrenade(GrenadeType type, glm::vec3 pos, glm::vec3 velocity, f32 fuseSec) noexcept {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return;
    }
    size_t chosen = 0;
    for (size_t i = 0; i < kMaxGrenades; ++i) {
        if (!m_impl->grenades[i].active) {
            chosen = i;
            break;
        }
    }
    GrenadeSlot& gs = m_impl->grenades[chosen];
    if (gs.bodyId.IsInvalid()) {
        return;
    }
    gs.active = true;
    gs.emittingSmoke = false;
    gs.type = type;
    gs.fuseTimer = fuseSec;
    gs.smokeEmitAccum = 0.0f;
    gs.pos = pos;
    gs.prevVel = velocity;

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    bi.SetMotionType(gs.bodyId, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
    bi.SetPositionAndRotation(gs.bodyId, JPH::RVec3(pos.x, pos.y, pos.z), JPH::Quat::sIdentity(), JPH::EActivation::Activate);
    bi.SetLinearVelocity(gs.bodyId, JPH::Vec3(velocity.x, velocity.y, velocity.z));
    bi.SetAngularVelocity(gs.bodyId, JPH::Vec3(8.0f, -5.0f, 6.0f));
}

void PhysicsWorld::stepGrenades(f32 dt,
                                FixedFrameBuffer<GrenadeExplosionEvent>& outExplosions,
                                bool& outBounceSfx) noexcept {
    outExplosions.clear();
    outBounceSfx = false;
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return;
    }

    JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
    for (size_t i = 0; i < kMaxGrenades; ++i) {
        GrenadeSlot& gs = m_impl->grenades[i];
        if (!gs.active || gs.bodyId.IsInvalid()) {
            continue;
        }
        const JPH::RVec3 jPos = bi.GetCenterOfMassPosition(gs.bodyId);
        const JPH::Vec3 jVel = bi.GetLinearVelocity(gs.bodyId);
        gs.pos = {static_cast<f32>(jPos.GetX()), static_cast<f32>(jPos.GetY()), static_cast<f32>(jPos.GetZ())};
        const glm::vec3 curVel(jVel.GetX(), jVel.GetY(), jVel.GetZ());

        // Detect bounce impulse for metallic clink SFX
        if (glm::length(curVel - gs.prevVel) > 3.2f && glm::length(gs.prevVel) > 2.5f) {
            outBounceSfx = true;
        }
        gs.prevVel = curVel;

        gs.fuseTimer -= dt;
        if (gs.emittingSmoke) {
            gs.smokeEmitAccum += dt * 11.0f;
            while (gs.smokeEmitAccum >= 1.0f) {
                gs.smokeEmitAccum -= 1.0f;
                const f32 ang = nextRandFloat(m_rngState) * 6.2831853f;
                const f32 rad = 0.25f + nextRandFloat(m_rngState) * 1.15f;
                const glm::vec3 off(std::cos(ang) * rad, 0.15f + nextRandFloat(m_rngState) * 0.65f, std::sin(ang) * rad);
                const glm::vec3 vel(std::cos(ang) * 0.65f, 0.35f + nextRandFloat(m_rngState) * 0.45f, std::sin(ang) * 0.65f);
                SmokePuff sp{gs.pos + off, vel, 0.85f + nextRandFloat(m_rngState) * 0.55f,
                             1.15f + nextRandFloat(m_rngState) * 0.55f, 2.8f, 2.8f, 0.95f, nextRandFloat(m_rngState) * 6.28f};
                if (m_smoke.size() >= kMaxSmoke) {
                    for (size_t k = 1; k < m_smoke.size(); ++k) m_smoke[k - 1] = m_smoke[k];
                    m_smoke[m_smoke.size() - 1] = sp;
                } else {
                    m_smoke.push_back(sp);
                }
            }
            if (gs.fuseTimer <= 0.0f) {
                gs.active = false;
                gs.emittingSmoke = false;
                bi.SetMotionType(gs.bodyId, JPH::EMotionType::Kinematic, JPH::EActivation::DontActivate);
                bi.SetPosition(gs.bodyId, JPH::RVec3(0.0, -240.0 - static_cast<double>(i) * 2.0, 0.0), JPH::EActivation::DontActivate);
            }
            continue;
        }

        if (gs.fuseTimer <= 0.0f) {
            if (gs.type == GrenadeType::Smoke) {
                gs.emittingSmoke = true;
                gs.fuseTimer = 9.0f;
                if (m_smokeClouds.size() >= kMaxSmokeClouds) {
                    for (size_t k = 1; k < m_smokeClouds.size(); ++k) m_smokeClouds[k - 1] = m_smokeClouds[k];
                    m_smokeClouds[m_smokeClouds.size() - 1] = {gs.pos + glm::vec3(0.0f, 1.2f, 0.0f), 4.4f, 9.5f};
                } else {
                    m_smokeClouds.push_back({gs.pos + glm::vec3(0.0f, 1.2f, 0.0f), 4.4f, 9.5f});
                }
                if (outExplosions.size() < outExplosions.capacity()) {
                    outExplosions.push_back({GrenadeType::Smoke, gs.pos, 4.4f});
                }
            } else {
                const bool isFlash = (gs.type == GrenadeType::Flashbang);
                spawnExplosionFx(gs.pos, isFlash);
                if (outExplosions.size() < outExplosions.capacity()) {
                    outExplosions.push_back({gs.type, gs.pos, isFlash ? 16.0f : 9.5f});
                }
                gs.active = false;
                bi.SetMotionType(gs.bodyId, JPH::EMotionType::Kinematic, JPH::EActivation::DontActivate);
                bi.SetPosition(gs.bodyId, JPH::RVec3(0.0, -240.0 - static_cast<double>(i) * 2.0, 0.0), JPH::EActivation::DontActivate);
            }
        }
    }
}

void PhysicsWorld::spawnProjectile(bool fromPlayer,
                                   glm::vec3 origin,
                                   glm::vec3 velocity,
                                   f32 bodyDmg,
                                   f32 headDmg,
                                   f32 limbDmg,
                                   f32 falloffStart,
                                   f32 falloffEnd,
                                   u32 ammoPenTier,
                                   const char* weaponName) noexcept {
    size_t slot = 0;
    for (size_t i = 0; i < kMaxProjectiles; ++i) {
        if (!m_projectiles[i].active) {
            slot = i;
            break;
        }
    }
    BallisticProjectile& p = m_projectiles[slot];
    p.active = true;
    p.fromPlayer = fromPlayer;
    p.pos = origin;
    p.prevPos = origin;
    p.vel = velocity;
    p.gravity = 9.81f;
    p.life = 1.6f;
    p.distanceTraveled = 0.0f;
    p.bodyDmg = bodyDmg;
    p.headDmg = headDmg;
    p.limbDmg = limbDmg;
    p.falloffStart = falloffStart;
    p.falloffEnd = falloffEnd;
    p.ammoPenTier = ammoPenTier;
    p.penetrationsLeft = (ammoPenTier >= 4u) ? 1u : 0u;
    p.whizbyTriggered = false;
    if (weaponName) {
        size_t k = 0;
        while (k + 1 < sizeof(p.weaponName) && weaponName[k] != '\0') {
            p.weaponName[k] = weaponName[k];
            ++k;
        }
        p.weaponName[k] = '\0';
    }
}

void PhysicsWorld::stepProjectiles(f32 dt,
                                   glm::vec3 playerEyePos,
                                   FixedFrameBuffer<ProjectileHitEvent>& outHits,
                                   bool& outSupersonicWhizby) noexcept {
    outHits.clear();
    outSupersonicWhizby = false;
    dt = std::clamp(dt, 0.0001f, 0.05f);

    for (BallisticProjectile& p : m_projectiles) {
        if (!p.active) {
            continue;
        }
        p.life -= dt;
        if (p.life <= 0.0f) {
            p.active = false;
            continue;
        }

        p.prevPos = p.pos;
        p.vel.y -= p.gravity * dt;
        const glm::vec3 stepVec = p.vel * dt;
        const f32 stepLen = glm::length(stepVec);
        if (stepLen < 1e-4f) {
            p.active = false;
            continue;
        }
        const glm::vec3 stepDir = stepVec / stepLen;

        // Check supersonic whizby near player camera for incoming enemy rounds
        if (!p.fromPlayer && !p.whizbyTriggered) {
            const f32 projT = std::clamp(glm::dot(playerEyePos - p.prevPos, stepVec) / (stepLen * stepLen), 0.0f, 1.0f);
            const glm::vec3 closest = p.prevPos + stepVec * projT;
            if (glm::length(closest - playerEyePos) < 3.2f) {
                p.whizbyTriggered = true;
                outSupersonicWhizby = true;
            }
        }

        RayHitResult hit;
        if (castBulletRay(p.prevPos, stepDir, stepLen, hit, p.fromPlayer)) {
            p.distanceTraveled += hit.distance;

            if (outHits.size() < outHits.capacity()) {
                ProjectileHitEvent ev{};
                ev.hitBot = (hit.botId >= 0);
                ev.botId = hit.botId;
                ev.zone = hit.hitZone;
                ev.distanceTraveled = p.distanceTraveled;
                ev.hitPos = hit.point;
                ev.hitNormal = hit.normal;
                ev.shotDir = stepDir;
                ev.surface = hit.surfaceMaterial;
                ev.penetrated = (p.penetrationsLeft == 0u && p.ammoPenTier >= 4u);
                ev.bodyDmg = p.bodyDmg;
                ev.headDmg = p.headDmg;
                ev.limbDmg = p.limbDmg;
                ev.falloffStart = p.falloffStart;
                ev.falloffEnd = p.falloffEnd;
                for (size_t k = 0; k < sizeof(ev.weaponName); ++k) {
                    ev.weaponName[k] = p.weaponName[k];
                }
                outHits.push_back(ev);
            }

            // Bullet penetration through Wood (tier >= 3) or thin Concrete/Metal (tier >= 5)
            bool penetratedWall = false;
            if (hit.botId < 0 && p.penetrationsLeft > 0u) {
                const bool canPenSurface =
                    (hit.surfaceMaterial == SurfaceMaterial::Wood && p.ammoPenTier >= 3u) ||
                    ((hit.surfaceMaterial == SurfaceMaterial::Concrete || hit.surfaceMaterial == SurfaceMaterial::Metal) &&
                     p.ammoPenTier >= 5u);
                if (canPenSurface) {
                    const f32 maxThick = (hit.surfaceMaterial == SurfaceMaterial::Wood) ? 0.45f : 0.22f;
                    const glm::vec3 probeStart = hit.point + stepDir * maxThick;
                    RayHitResult exitHit;
                    if (castBulletRay(probeStart, -stepDir, maxThick - 0.02f, exitHit, false)) {
                        const glm::vec3 exitPt = exitHit.point + stepDir * 0.02f;
                        spawnImpactSparks(exitPt, -stepDir, hit.surfaceMaterial);
                        spawnImpactDecal(exitPt, exitHit.normal, hit.surfaceMaterial, 0.85f);
                        p.pos = exitPt;
                        p.vel *= 0.68f;
                        p.bodyDmg *= 0.65f;
                        p.headDmg *= 0.65f;
                        p.limbDmg *= 0.65f;
                        --p.penetrationsLeft;
                        penetratedWall = true;
                    }
                }
            }
            if (!penetratedWall) {
                p.active = false;
            }
        } else {
            p.pos = p.prevPos + stepVec;
            p.distanceTraveled += stepLen;
        }
    }
}

void PhysicsWorld::spawnTracer(glm::vec3 start, glm::vec3 end, glm::vec4 color) noexcept {
    const TracerEffect eff{start, end, color, 0.09f, 0.09f};
    if (m_tracers.size() >= kMaxTracers) {
        for (size_t i = 1; i < m_tracers.size(); ++i) {
            m_tracers[i - 1] = m_tracers[i];
        }
        m_tracers[m_tracers.size() - 1] = eff;
    } else {
        m_tracers.push_back(eff);
    }
}

void PhysicsWorld::spawnImpactSparks(glm::vec3 point, glm::vec3 normal, SurfaceMaterial surface) noexcept {
    const glm::vec3 up = (std::abs(normal.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 t1 = glm::normalize(glm::cross(up, normal));
    const glm::vec3 t2 = glm::cross(normal, t1);

    glm::vec3 sparkCol{1.0f, 0.62f, 0.22f};
    int count = 6;
    f32 speedScale = 3.6f;
    switch (surface) {
        case SurfaceMaterial::Metal:
            sparkCol = {1.00f, 0.92f, 0.46f}; // Hot yellow-white ricochet sparks on painted/corrugated steel
            count = 11;
            speedScale = 5.8f;
            break;
        case SurfaceMaterial::Wood:
            sparkCol = {0.78f, 0.56f, 0.30f}; // Warm wooden crate splinters
            count = 7;
            speedScale = 3.2f;
            break;
        case SurfaceMaterial::Dirt:
            sparkCol = {0.58f, 0.46f, 0.32f}; // Earthy dust & gravel chips
            count = 6;
            speedScale = 2.8f;
            break;
        case SurfaceMaterial::Concrete:
        default:
            sparkCol = {0.92f, 0.78f, 0.56f}; // Concrete chip + amber spark
            count = 7;
            speedScale = 3.9f;
            break;
    }

    for (int s = 0; s < count; ++s) {
        const f32 r1 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r2 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r3 = 0.5f + nextRandFloat(m_rngState) * 1.4f;
        const glm::vec3 vel = (normal * r3 + t1 * r1 + t2 * r2) * speedScale;
        const ImpactSpark sp{point + normal * 0.02f, vel, sparkCol, 0.22f, 0.22f};

        if (m_sparks.size() >= kMaxSparks) {
            for (size_t i = 1; i < m_sparks.size(); ++i) {
                m_sparks[i - 1] = m_sparks[i];
            }
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }

    // Surface-specific dust puffs on Concrete, Dirt, and Wood impacts (zero-alloc ring buffer)
    if (surface == SurfaceMaterial::Concrete || surface == SurfaceMaterial::Dirt || surface == SurfaceMaterial::Wood) {
        const u32 dustCount = (surface == SurfaceMaterial::Wood) ? 1u : 2u;
        for (u32 d = 0; d < dustCount; ++d) {
            const f32 s1 = (nextRandFloat(m_rngState) - 0.5f) * 0.85f;
            const f32 s2 = (nextRandFloat(m_rngState) - 0.5f) * 0.85f;
            const glm::vec3 dustVel = normal * (0.65f + nextRandFloat(m_rngState) * 0.45f) + t1 * s1 + t2 * s2 + glm::vec3(0.0f, 0.25f, 0.0f);
            spawnGunSmoke(point + normal * 0.04f, dustVel, 0.085f, 0.36f);
        }
    }
}

void PhysicsWorld::spawnBotHitSparks(glm::vec3 point, glm::vec3 normal, bool headshot) noexcept {
    const glm::vec3 up = (std::abs(normal.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 t1 = glm::normalize(glm::cross(up, normal));
    const glm::vec3 t2 = glm::cross(normal, t1);
    const glm::vec3 col = headshot ? glm::vec3(1.0f, 0.26f, 0.16f) : glm::vec3(0.85f, 0.14f, 0.12f);
    const int count = headshot ? 9 : 6;

    for (int s = 0; s < count; ++s) {
        const f32 r1 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r2 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r3 = 0.4f + nextRandFloat(m_rngState) * 1.2f;
        const glm::vec3 vel = (normal * r3 + t1 * r1 + t2 * r2) * (headshot ? 4.6f : 3.2f);
        const ImpactSpark sp{point + normal * 0.02f, vel, col, 0.20f, 0.20f};
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t i = 1; i < m_sparks.size(); ++i) {
                m_sparks[i - 1] = m_sparks[i];
            }
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }

    // Subtle enemy impact mist puff
    const glm::vec3 mistVel = normal * 0.55f + glm::vec3(0.0f, 0.18f, 0.0f);
    spawnGunSmoke(point + normal * 0.03f, mistVel, headshot ? 0.095f : 0.072f, 0.26f);
}

void PhysicsWorld::spawnImpactDecal(glm::vec3 point, glm::vec3 normal, SurfaceMaterial surface, f32 sizeScale) noexcept {
    const glm::vec3 n = glm::normalize(normal);
    const glm::vec3 up = (std::abs(n.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 tBase = glm::normalize(glm::cross(up, n));
    const glm::vec3 bBase = glm::cross(n, tBase);
    const f32 ang = nextRandFloat(m_rngState) * 6.2831853f;
    const glm::vec3 tang = tBase * std::cos(ang) + bBase * std::sin(ang);
    const f32 sz = (0.055f + nextRandFloat(m_rngState) * 0.025f) * std::clamp(sizeScale, 0.4f, 12.0f);

    glm::vec3 tint{0.10f, 0.10f, 0.10f};
    switch (surface) {
        case SurfaceMaterial::Metal:    tint = {0.06f, 0.07f, 0.09f}; break;
        case SurfaceMaterial::Wood:     tint = {0.22f, 0.14f, 0.07f}; break;
        case SurfaceMaterial::Dirt:     tint = {0.16f, 0.11f, 0.06f}; break;
        case SurfaceMaterial::Concrete:
        default:                        tint = {0.12f, 0.12f, 0.11f}; break;
    }

    BulletDecal d{point + n * 0.008f, n, tang, tint, sz, 14.0f, 14.0f};
    if (m_decals.size() >= kMaxDecals) {
        for (size_t i = 1; i < m_decals.size(); ++i) {
            m_decals[i - 1] = m_decals[i];
        }
        m_decals[m_decals.size() - 1] = d;
    } else {
        m_decals.push_back(d);
    }
}

void PhysicsWorld::spawnExplosionFx(glm::vec3 pos, bool isFlashbang) noexcept {
    // Primary fireball burst
    if (m_fireballs.size() < kMaxFireballs) {
        FireballBurst fb;
        fb.pos = pos + glm::vec3(0.0f, 0.25f, 0.0f);
        fb.vel = glm::vec3(0.0f, isFlashbang ? 0.8f : 1.8f, 0.0f);
        fb.life = isFlashbang ? 0.16f : 0.42f;
        fb.maxLife = fb.life;
        fb.size = isFlashbang ? 1.6f : 0.95f;
        fb.growth = isFlashbang ? 5.5f : 5.2f;
        m_fireballs.push_back(fb);
    }
    // Dynamic transient point light
    if (m_transientLights.size() < kMaxDynamicLights) {
        TransientLight tl;
        tl.pos = pos + glm::vec3(0.0f, 0.55f, 0.0f);
        tl.radius = isFlashbang ? 18.0f : 14.0f;
        tl.color = isFlashbang ? glm::vec3(0.95f, 0.98f, 1.0f) : glm::vec3(1.0f, 0.52f, 0.16f);
        tl.peakIntensity = isFlashbang ? 34.0f : 26.0f;
        tl.life = isFlashbang ? 0.18f : 0.36f;
        tl.maxLife = tl.life;
        m_transientLights.push_back(tl);
    }
    // Debris sparks
    const u32 sparkCount = isFlashbang ? 18u : 28u;
    for (u32 i = 0; i < sparkCount && m_sparks.size() < kMaxSparks; ++i) {
        const f32 ang = nextRandFloat(m_rngState) * 6.2831853f;
        const f32 elev = nextRandFloat(m_rngState) * 1.15f + 0.15f;
        const f32 spd = (isFlashbang ? 6.0f : 9.0f) + nextRandFloat(m_rngState) * 10.0f;
        const glm::vec3 dir(std::cos(ang) * std::cos(elev), std::sin(elev), std::sin(ang) * std::cos(elev));
        ImpactSpark sp;
        sp.pos = pos + glm::vec3(0.0f, 0.2f, 0.0f);
        sp.vel = dir * spd;
        sp.color = isFlashbang ? glm::vec3(0.92f, 0.96f, 1.0f) : glm::vec3(1.0f, 0.68f, 0.22f);
        sp.life = isFlashbang ? 0.22f : (0.35f + nextRandFloat(m_rngState) * 0.28f);
        sp.maxLife = sp.life;
        m_sparks.push_back(sp);
    }
    if (!isFlashbang) {
        // Dark blast scorch mark underneath + rising smoke plume
        spawnImpactDecal(pos + glm::vec3(0.0f, 0.04f, 0.0f), {0.0f, 1.0f, 0.0f}, SurfaceMaterial::Concrete, 6.5f);
        for (u32 i = 0; i < 12u && m_smoke.size() < kMaxSmoke; ++i) {
            const f32 ang = nextRandFloat(m_rngState) * 6.2831853f;
            const f32 r = nextRandFloat(m_rngState) * 1.1f;
            SmokePuff sm;
            sm.pos = pos + glm::vec3(std::cos(ang) * r, 0.35f + nextRandFloat(m_rngState) * 0.65f, std::sin(ang) * r);
            sm.vel = glm::vec3(std::cos(ang) * 1.4f, 1.8f + nextRandFloat(m_rngState) * 2.2f, std::sin(ang) * 1.4f);
            sm.life = 1.8f + nextRandFloat(m_rngState) * 1.1f;
            sm.maxLife = sm.life;
            sm.size = 0.65f + nextRandFloat(m_rngState) * 0.45f;
            sm.growth = 0.95f;
            sm.phaseSeed = nextRandFloat(m_rngState) * 6.2831853f;
            sm.heat = 0.55f;
            m_smoke.push_back(sm);
        }
    }
}

void PhysicsWorld::spawnMuzzleFlash(glm::vec3 pos, glm::vec3 forward, glm::vec3 right, glm::vec3 up) noexcept {
    const f32 roll = nextRandFloat(m_rngState) * 6.2831853f;
    const f32 sz = 0.15f + nextRandFloat(m_rngState) * 0.07f;
    MuzzleFlashBurst f{pos, glm::normalize(forward), glm::normalize(right), glm::normalize(up), roll, sz, 0.032f, 0.032f};
    if (m_flashes.size() >= kMaxFlashes) {
        for (size_t i = 1; i < m_flashes.size(); ++i) {
            m_flashes[i - 1] = m_flashes[i];
        }
        m_flashes[m_flashes.size() - 1] = f;
    } else {
        m_flashes.push_back(f);
    }
}

void PhysicsWorld::spawnGunSmoke(glm::vec3 pos, glm::vec3 initialVel, f32 initialSize, f32 initialHeat) noexcept {
    // Warzone PC multi-layered propellant & gas dispersion: fast initial muzzle jet followed by curling wispy haze
    const f32 h = std::clamp(initialHeat, 0.12f, 1.65f);
    const f32 maxLife = (0.42f + nextRandFloat(m_rngState) * 0.28f) * (0.90f + 0.16f * h);
    const glm::vec3 jitter(
        (nextRandFloat(m_rngState) - 0.5f) * 0.28f,
        (nextRandFloat(m_rngState) - 0.5f) * 0.08f,
        (nextRandFloat(m_rngState) - 0.5f) * 0.28f);
    const f32 seed = nextRandFloat(m_rngState) * 6.2831853f;
    const f32 growth = (0.14f + nextRandFloat(m_rngState) * 0.10f) * (0.85f + 0.22f * h);
    SmokePuff p{pos, initialVel + jitter, initialSize, growth, maxLife, maxLife, h, seed};
    if (m_smoke.size() >= kMaxSmoke) {
        for (size_t i = 1; i < m_smoke.size(); ++i) {
            m_smoke[i - 1] = m_smoke[i];
        }
        m_smoke[m_smoke.size() - 1] = p;
    } else {
        m_smoke.push_back(p);
    }
}

void PhysicsWorld::spawnEjectedShell(glm::vec3 portPos, glm::vec3 forward, glm::vec3 right, glm::vec3 up) noexcept {
    const f32 spdR = 2.4f + nextRandFloat(m_rngState) * 1.1f;
    const f32 spdU = 1.6f + nextRandFloat(m_rngState) * 0.8f;
    const f32 spdB = 0.45f + nextRandFloat(m_rngState) * 0.65f;
    const glm::vec3 vel = right * spdR + up * spdU - forward * spdB;
    const glm::vec3 ang(
        (nextRandFloat(m_rngState) - 0.5f) * 42.0f,
        (nextRandFloat(m_rngState) - 0.5f) * 48.0f,
        (nextRandFloat(m_rngState) - 0.5f) * 52.0f);

    f32 floorY = 0.015f;
    const f32 savedHitDist = m_lastHitDistance;
    RayHitResult floorHit;
    if (castBulletRay(portPos + right * 0.35f, glm::vec3(0.0f, -1.0f, 0.0f), 14.0f, floorHit, false)) {
        floorY = floorHit.point.y + 0.015f;
    }
    m_lastHitDistance = savedHitDist;

    EjectedShell sh{portPos, vel, {0.2f, 0.5f, 0.1f}, ang, 3.2f, floorY, false};
    if (m_shells.size() >= kMaxShells) {
        for (size_t i = 1; i < m_shells.size(); ++i) {
            m_shells[i - 1] = m_shells[i];
        }
        m_shells[m_shells.size() - 1] = sh;
    } else {
        m_shells.push_back(sh);
    }
}

bool PhysicsWorld::consumeShellClinkEvent() noexcept {
    const bool ev = m_shellClinkPending;
    m_shellClinkPending = false;
    return ev;
}

void PhysicsWorld::updateEffects(f32 dt, glm::vec3 cameraPos) noexcept {
    m_effectVertices.clear();
    m_particleVertices.clear();
    m_decalVertices.clear();

    auto emitQuad = [&](glm::vec3 a, glm::vec3 b, f32 halfWidth, glm::vec4 col, f32 mode) {
        if (m_effectVertices.size() + 6 > m_effectVertices.capacity()) {
            return;
        }
        const glm::vec3 dir = b - a;
        const f32 len = glm::length(dir);
        if (len < 1e-4f) {
            return;
        }
        const glm::vec3 mid = (a + b) * 0.5f;
        const glm::vec3 viewDir = glm::normalize(cameraPos - mid);
        glm::vec3 side = glm::cross(dir / len, viewDir);
        if (glm::dot(side, side) < 1e-5f) {
            side = glm::vec3(1.0f, 0.0f, 0.0f);
        } else {
            side = glm::normalize(side);
        }
        side *= halfWidth;

        const glm::vec3 v0 = a - side;
        const glm::vec3 v1 = a + side;
        const glm::vec3 v2 = b + side;
        const glm::vec3 v3 = b - side;

        m_effectVertices.push_back({v0, {0.0f, 0.0f}, col, mode});
        m_effectVertices.push_back({v1, {0.0f, 1.0f}, col, mode});
        m_effectVertices.push_back({v2, {1.0f, 1.0f}, col, mode});
        m_effectVertices.push_back({v0, {0.0f, 0.0f}, col, mode});
        m_effectVertices.push_back({v2, {1.0f, 1.0f}, col, mode});
        m_effectVertices.push_back({v3, {1.0f, 0.0f}, col, mode});
    };

    // Update & compact active tracers in-place (mode = 0 incandescent ribbon)
    size_t tWrite = 0;
    for (size_t i = 0; i < m_tracers.size(); ++i) {
        TracerEffect& t = m_tracers[i];
        t.life -= dt;
        if (t.life > 0.0f) {
            const f32 alpha = std::clamp(t.life / t.maxLife, 0.0f, 1.0f);
            emitQuad(t.start, t.end, 0.017f * (0.45f + 0.55f * alpha),
                     {t.color.r, t.color.g, t.color.b, t.color.a * alpha}, 0.0f);
            m_tracers[tWrite++] = t;
        }
    }
    m_tracers.truncate(tWrite);

    // Update surface-tinted sparks & flesh blood mist droplets (mode = 3 crisp streak)
    size_t sWrite = 0;
    for (size_t i = 0; i < m_sparks.size(); ++i) {
        ImpactSpark& sp = m_sparks[i];
        sp.life -= dt;
        if (sp.life > 0.0f) {
            const glm::vec3 prevPos = sp.pos;
            sp.vel.y -= 14.0f * dt;
            sp.pos += sp.vel * dt;
            const f32 alpha = std::clamp(sp.life / sp.maxLife, 0.0f, 1.0f);
            emitQuad(prevPos, sp.pos + sp.vel * 0.016f, 0.024f * alpha,
                     {sp.color.r, sp.color.g, sp.color.b, alpha}, 3.0f);
            m_sparks[sWrite++] = sp;
        }
    }
    m_sparks.truncate(sWrite);

    // Update layered muzzle flash: axial orange-yellow flame cone (mode = 1) + 6-prong radial star (mode = 2)
    size_t fWrite = 0;
    for (size_t i = 0; i < m_flashes.size(); ++i) {
        MuzzleFlashBurst& fl = m_flashes[i];
        fl.life -= dt;
        if (fl.life > 0.0f) {
            const f32 alpha = std::clamp(fl.life / fl.maxLife, 0.0f, 1.0f);
            const f32 len = fl.size * (0.72f + 0.52f * alpha);
            const glm::vec4 coneCol(1.0f, 0.84f, 0.36f, alpha);
            const glm::vec4 starCol(1.0f, 0.78f, 0.28f, alpha * 0.92f);

            emitQuad(fl.pos, fl.pos + fl.forward * (len * 1.75f), len * 0.42f, coneCol, 1.0f);

            // Facing radial 6-prong muzzle brake flash quad
            const glm::vec3 camDir = glm::normalize(cameraPos - fl.pos);
            glm::vec3 rx = glm::cross(fl.up, camDir);
            rx = (glm::dot(rx, rx) < 1e-4f) ? fl.right : glm::normalize(rx);
            const glm::vec3 ry = glm::normalize(glm::cross(camDir, rx));
            const glm::vec3 rotX = (rx * std::cos(fl.roll) + ry * std::sin(fl.roll)) * (len * 0.72f);
            const glm::vec3 rotY = (-rx * std::sin(fl.roll) + ry * std::cos(fl.roll)) * (len * 0.72f);
            if (m_effectVertices.size() + 6 <= m_effectVertices.capacity()) {
                const glm::vec3 q0 = fl.pos - rotX - rotY;
                const glm::vec3 q1 = fl.pos + rotX - rotY;
                const glm::vec3 q2 = fl.pos + rotX + rotY;
                const glm::vec3 q3 = fl.pos - rotX + rotY;
                m_effectVertices.push_back({q0, {0.0f, 0.0f}, starCol, 2.0f});
                m_effectVertices.push_back({q1, {1.0f, 0.0f}, starCol, 2.0f});
                m_effectVertices.push_back({q2, {1.0f, 1.0f}, starCol, 2.0f});
                m_effectVertices.push_back({q0, {0.0f, 0.0f}, starCol, 2.0f});
                m_effectVertices.push_back({q2, {1.0f, 1.0f}, starCol, 2.0f});
                m_effectVertices.push_back({q3, {0.0f, 1.0f}, starCol, 2.0f});
            }
            m_flashes[fWrite++] = fl;
        }
    }
    m_flashes.truncate(fWrite);

    // Update 3D brass shell casings
    size_t shWrite = 0;
    for (size_t i = 0; i < m_shells.size(); ++i) {
        EjectedShell& sh = m_shells[i];
        sh.life -= dt;
        if (sh.life > 0.0f) {
            sh.vel.y -= 18.0f * dt;
            sh.pos += sh.vel * dt;
            sh.rotEuler += sh.angVel * dt;
            if (sh.pos.y <= sh.floorY) {
                sh.pos.y = sh.floorY;
                if (sh.vel.y < -0.5f) {
                    sh.vel.y = -sh.vel.y * 0.42f;
                    sh.vel.x *= 0.65f;
                    sh.vel.z *= 0.65f;
                    sh.angVel *= 0.55f;
                    if (!sh.bounced) {
                        sh.bounced = true;
                        m_shellClinkPending = true;
                    }
                } else {
                    sh.vel = {0.0f, 0.0f, 0.0f};
                    sh.angVel = {0.0f, 0.0f, 0.0f};
                }
            }
            m_shells[shWrite++] = sh;
        }
    }
    m_shells.truncate(shWrite);

    auto emitParticleQuad = [&](glm::vec3 v0, glm::vec3 v1, glm::vec3 v2, glm::vec3 v3, glm::vec4 col, f32 mode) {
        if (m_particleVertices.size() + 6 > m_particleVertices.capacity()) {
            return;
        }
        m_particleVertices.push_back({v0, {0.0f, 0.0f}, col, mode});
        m_particleVertices.push_back({v1, {1.0f, 0.0f}, col, mode});
        m_particleVertices.push_back({v2, {1.0f, 1.0f}, col, mode});
        m_particleVertices.push_back({v0, {0.0f, 0.0f}, col, mode});
        m_particleVertices.push_back({v2, {1.0f, 1.0f}, col, mode});
        m_particleVertices.push_back({v3, {0.0f, 1.0f}, col, mode});
    };

    auto emitDecalQuad = [&](glm::vec3 v0, glm::vec3 v1, glm::vec3 v2, glm::vec3 v3, glm::vec4 col) {
        if (m_decalVertices.size() + 6 > m_decalVertices.capacity()) {
            return;
        }
        m_decalVertices.push_back({v0, {0.0f, 0.0f}, col, 1.0f});
        m_decalVertices.push_back({v1, {1.0f, 0.0f}, col, 1.0f});
        m_decalVertices.push_back({v2, {1.0f, 1.0f}, col, 1.0f});
        m_decalVertices.push_back({v0, {0.0f, 0.0f}, col, 1.0f});
        m_decalVertices.push_back({v2, {1.0f, 1.0f}, col, 1.0f});
        m_decalVertices.push_back({v3, {0.0f, 1.0f}, col, 1.0f});
    };

    // Bullet-hole impact decals (full-res world pass, mode = 1)
    size_t dWrite = 0;
    for (size_t i = 0; i < m_decals.size(); ++i) {
        BulletDecal& d = m_decals[i];
        d.life -= dt;
        if (d.life > 0.0f) {
            const f32 alpha = std::clamp(d.life / 2.0f, 0.0f, 1.0f);
            const glm::vec3 bitan = glm::cross(d.normal, d.tangent);
            const glm::vec3 u = d.tangent * d.size;
            const glm::vec3 v = bitan * d.size;
            emitDecalQuad(d.pos - u - v, d.pos + u - v, d.pos + u + v, d.pos - u + v,
                          {d.tint.r, d.tint.g, d.tint.b, alpha});
            m_decals[dWrite++] = d;
        }
    }
    m_decals.truncate(dWrite);

    // Warzone PC volumetric propellant jets & curling chamber wisps (mode = 0)
    size_t smWrite = 0;
    for (size_t i = 0; i < m_smoke.size(); ++i) {
        SmokePuff& sm = m_smoke[i];
        sm.life -= dt;
        if (sm.life > 0.0f) {
            const f32 ageFrac = 1.0f - std::clamp(sm.life / std::max(sm.maxLife, 1e-4f), 0.0f, 1.0f);
            const f32 curlPhase = sm.phaseSeed + ageFrac * 6.4f;
            const f32 lateralSwirl = 0.42f + 0.20f * std::clamp(sm.heat, 0.0f, 1.4f);
            const f32 buoyancy = (0.14f + 0.18f * std::clamp(sm.heat, 0.0f, 1.4f)) * (0.35f + 0.65f * ageFrac);
            const glm::vec3 curlForce(
                std::sin(curlPhase) * lateralSwirl,
                buoyancy + std::sin(curlPhase * 1.35f + 0.4f) * 0.06f,
                std::cos(curlPhase * 0.92f + 1.1f) * lateralSwirl);
            sm.vel += curlForce * dt;
            // Two-stage ballistic gas drag: strong brake on initial supersonic blast (first ~0.12s), then gentle airborne drift
            const f32 dragRate = (ageFrac < 0.22f) ? 5.80f : 2.15f;
            const f32 horizDamp = std::exp(-dragRate * dt);
            sm.vel.x *= horizDamp;
            sm.vel.y *= std::exp(-(dragRate * 1.15f) * dt);
            sm.vel.z *= horizDamp;
            sm.pos += sm.vel * dt;
            sm.size += sm.growth * (1.15f - 0.55f * ageFrac) * dt;

            // Fast ignition bloom + organic wispy dissipation tail
            const f32 fadeIn = std::clamp(ageFrac / 0.07f, 0.40f, 1.0f);
            const f32 rem = 1.0f - ageFrac;
            const f32 fadeOut = rem * rem * (0.65f + 0.35f * rem);
            const f32 baseAlpha = 0.20f + 0.18f * std::clamp(sm.heat, 0.0f, 1.45f);
            const f32 alpha = std::clamp(fadeIn * fadeOut * baseAlpha, 0.0f, 0.44f);

            // Warm powder flash core cooling rapidly into cool translucent gunsmoke gray-blue
            const f32 warm = std::max(0.0f, 1.0f - ageFrac * 5.2f) * std::clamp(sm.heat * 0.55f, 0.0f, 0.85f);
            const glm::vec3 coolCol(0.78f, 0.82f, 0.88f);
            const glm::vec3 hotCol(0.98f, 0.84f, 0.68f);
            const glm::vec3 tint = glm::mix(coolCol, hotCol, warm);

            const glm::vec3 toCam = glm::normalize(cameraPos - sm.pos);
            glm::vec3 r = glm::cross(glm::vec3(0, 1, 0), toCam);
            r = (glm::dot(r, r) < 1e-4f) ? glm::vec3(1, 0, 0) : glm::normalize(r);
            const glm::vec3 u = glm::cross(toCam, r);
            const glm::vec3 rx = r * sm.size;
            const glm::vec3 uy = u * sm.size;
            emitParticleQuad(sm.pos - rx - uy, sm.pos + rx - uy, sm.pos + rx + uy, sm.pos - rx + uy,
                             {tint.r, tint.g, tint.b, alpha}, 0.0f);
            m_smoke[smWrite++] = sm;
        }
    }
    m_smoke.truncate(smWrite);

    // Explosion fireball bursts (mode = 2.0)
    size_t fbWrite = 0;
    for (size_t i = 0; i < m_fireballs.size(); ++i) {
        FireballBurst& fb = m_fireballs[i];
        fb.life -= dt;
        if (fb.life > 0.0f) {
            fb.pos += fb.vel * dt;
            const f32 ageFrac = 1.0f - std::clamp(fb.life / std::max(fb.maxLife, 1e-4f), 0.0f, 1.0f);
            const f32 curSize = fb.size + fb.growth * std::sqrt(ageFrac);
            const f32 alpha = (1.0f - ageFrac) * (1.0f - ageFrac);
            const glm::vec3 fbCol = (fb.maxLife < 0.25f)
                ? glm::vec3(0.96f, 0.98f, 1.0f)
                : glm::vec3(1.0f, 0.54f, 0.14f);
            const glm::vec3 toCam = glm::normalize(cameraPos - fb.pos);
            glm::vec3 r = glm::cross(glm::vec3(0, 1, 0), toCam);
            r = (glm::dot(r, r) < 1e-4f) ? glm::vec3(1, 0, 0) : glm::normalize(r);
            const glm::vec3 u = glm::cross(toCam, r);
            const glm::vec3 rx = r * curSize;
            const glm::vec3 uy = u * curSize;
            emitParticleQuad(fb.pos - rx - uy, fb.pos + rx - uy, fb.pos + rx + uy, fb.pos - rx + uy,
                             {fbCol.r, fbCol.g, fbCol.b, alpha}, 2.0f);
            m_fireballs[fbWrite++] = fb;
        }
    }
    m_fireballs.truncate(fbWrite);

    // Flying ballistic projectile tracers (supersonic streak quads)
    for (size_t i = 0; i < kMaxProjectiles; ++i) {
        const BallisticProjectile& pr = m_projectiles[i];
        if (!pr.active || pr.distanceTraveled < 0.8f) continue;
        const f32 spd = glm::length(pr.vel);
        if (spd > 1.0f) {
            const glm::vec3 dir = pr.vel / spd;
            const f32 streakLen = std::clamp(spd * 0.014f, 0.9f, 3.6f);
            const glm::vec3 tail = pr.pos - dir * streakLen;
            const glm::vec4 col = pr.fromPlayer
                ? glm::vec4(1.0f, 0.86f, 0.44f, 0.88f)
                : glm::vec4(1.0f, 0.42f, 0.24f, 0.92f);
            emitQuad(tail, pr.pos, 0.015f, col, 0.0f);
        }
    }

    // Active physics grenades (glowing metallic canister billboards)
    if (m_impl && m_impl->initialized && m_impl->physicsSystem) {
        JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
        for (size_t i = 0; i < kMaxGrenades; ++i) {
            const GrenadeSlot& gs = m_impl->grenades[i];
            if (!gs.active || gs.bodyId.IsInvalid()) continue;
            const JPH::RVec3 gp = bi.GetPosition(gs.bodyId);
            const glm::vec3 center(static_cast<f32>(gp.GetX()), static_cast<f32>(gp.GetY()), static_cast<f32>(gp.GetZ()));
            const f32 pulse = 0.72f + 0.28f * std::sin(gs.fuseTimer * 28.0f);
            glm::vec4 col{0.35f, 0.90f, 0.35f, 0.95f};
            if (gs.type == GrenadeType::Smoke) {
                col = {0.72f, 0.84f, 0.95f, 0.95f};
            } else if (gs.type == GrenadeType::Flashbang) {
                col = {0.32f, 0.72f, 1.0f, 0.95f};
            } else {
                col = {1.0f, 0.45f * pulse, 0.14f, 0.98f};
            }
            const glm::vec3 toCam = glm::normalize(cameraPos - center);
            glm::vec3 r = glm::cross(glm::vec3(0, 1, 0), toCam);
            r = (glm::dot(r, r) < 1e-4f) ? glm::vec3(1, 0, 0) : glm::normalize(r);
            const glm::vec3 u = glm::cross(toCam, r);
            const glm::vec3 rx = r * 0.11f;
            const glm::vec3 uy = u * 0.13f;
            emitParticleQuad(center - rx - uy, center + rx - uy, center + rx + uy, center - rx + uy, col, 2.0f);
        }
    }

    // Decay tactical smoke cloud volumes & continuously emit volumetric smoke billows inside each
    size_t scWrite = 0;
    for (size_t i = 0; i < m_smokeClouds.size(); ++i) {
        SmokeCloudVolume& sc = m_smokeClouds[i];
        sc.life -= dt;
        if (sc.life > 0.0f) {
            if (m_smoke.size() < kMaxSmoke) {
                const f32 a = nextRandFloat(m_rngState) * 6.2831853f;
                const f32 r = nextRandFloat(m_rngState) * (sc.radius * 0.62f);
                SmokePuff sm;
                sm.pos = sc.pos + glm::vec3(std::cos(a) * r, nextRandFloat(m_rngState) * 1.4f, std::sin(a) * r);
                sm.vel = glm::vec3(std::cos(a) * 0.35f, 0.55f + nextRandFloat(m_rngState) * 0.45f, std::sin(a) * 0.35f);
                sm.life = 1.15f;
                sm.maxLife = 1.15f;
                sm.size = 1.15f + nextRandFloat(m_rngState) * 0.55f;
                sm.growth = 0.65f;
                sm.phaseSeed = nextRandFloat(m_rngState) * 6.2831853f;
                sm.heat = 0.02f;
                m_smoke.push_back(sm);
            }
            m_smokeClouds[scWrite++] = sc;
        }
    }
    m_smokeClouds.truncate(scWrite);

    // Decay transient lights & rebuild frame Forward+ dynamic light list
    m_dynamicLights.clear();
    size_t tlWrite = 0;
    for (size_t i = 0; i < m_transientLights.size(); ++i) {
        TransientLight& tl = m_transientLights[i];
        tl.life -= dt;
        if (tl.life > 0.0f) {
            const f32 fade = std::clamp(tl.life / std::max(tl.maxLife, 1e-4f), 0.0f, 1.0f);
            if (m_dynamicLights.size() < kMaxDynamicLights) {
                m_dynamicLights.push_back({tl.pos, tl.radius, tl.color, tl.peakIntensity * fade, {0.0f, -1.0f, 0.0f}, -2.0f});
            }
            m_transientLights[tlWrite++] = tl;
        }
    }
    m_transientLights.truncate(tlWrite);

    for (size_t i = 0; i < m_flashes.size() && i < 6 && m_dynamicLights.size() < kMaxDynamicLights; ++i) {
        const f32 fade = std::clamp(m_flashes[i].life / std::max(m_flashes[i].maxLife, 1e-4f), 0.0f, 1.0f);
        m_dynamicLights.push_back({m_flashes[i].pos, 7.5f, {1.0f, 0.72f, 0.32f}, 9.5f * fade, {0.0f, -1.0f, 0.0f}, -2.0f});
    }
    u32 projLights = 0;
    for (size_t i = 0; i < kMaxProjectiles && projLights < 4 && m_dynamicLights.size() < kMaxDynamicLights; ++i) {
        if (m_projectiles[i].active) {
            m_dynamicLights.push_back({m_projectiles[i].pos, 4.5f, {1.0f, 0.78f, 0.42f}, 3.2f, {0.0f, -1.0f, 0.0f}, -2.0f});
            ++projLights;
        }
    }
}

glm::vec3 PhysicsWorld::characterPosition() const noexcept {
    if (!m_impl->initialized || !m_impl->character) {
        return {0.0f, 0.0f, 0.0f};
    }
    const f32 alpha = std::clamp(m_accumulator / kFixedDt, 0.0f, 1.0f);
    return glm::mix(m_prevCharPos, m_currCharPos, alpha);
}

glm::vec3 PhysicsWorld::characterVelocity() const noexcept {
    if (!m_impl->initialized || !m_impl->character) {
        return {0.0f, 0.0f, 0.0f};
    }
    const JPH::Vec3 v = m_impl->character->GetLinearVelocity();
    return {v.GetX(), v.GetY(), v.GetZ()};
}

bool PhysicsWorld::isCharacterGrounded() const noexcept {
    if (!m_impl->initialized || !m_impl->character) {
        return true;
    }
    return m_impl->character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
}

bool PhysicsWorld::isCharacterCrouched() const noexcept {
    return m_impl && m_impl->isCrouched;
}

bool PhysicsWorld::isCharacterProne() const noexcept {
    return m_impl && m_impl->isProne;
}

u32 PhysicsWorld::bodyCount() const noexcept {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return 0;
    }
    return m_impl->physicsSystem->GetNumBodies();
}

} // namespace g68
