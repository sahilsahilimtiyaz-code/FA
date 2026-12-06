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
static constexpr JPH::uint NUM_LAYERS = 3;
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
                return true;
            case Layers::ENEMY_MOVING:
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
                return inObject2 == Layers::MOVING || inObject2 == Layers::ENEMY_MOVING;
            case Layers::MOVING:
                return true;
            case Layers::ENEMY_MOVING:
                return inObject2 == Layers::NON_MOVING || inObject2 == Layers::MOVING;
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

struct PhysicsWorld::Impl {
    BPLayerInterfaceImpl bpLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objVsObjFilter;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;

    JPH::RefConst<JPH::Shape> standingShape;
    JPH::RefConst<JPH::Shape> crouchingShape;
    JPH::RefConst<JPH::Shape> botCapsuleShape;
    JPH::Ref<JPH::CharacterVirtual> character;

    std::array<JPH::RefConst<JPH::PhysicsMaterial>, static_cast<size_t>(SurfaceMaterial::Count)> surfaceMaterials;
    std::array<JPH::BodyID, PhysicsWorld::kMaxBotSlots> botBodyIds;

    JPH::BodyID mapBodyId;
    bool isCrouched = false;
    bool initialized = false;
};

PhysicsWorld::PhysicsWorld() : m_impl(std::make_unique<Impl>()) {
    m_tracers.init(kMaxTracers);
    m_sparks.init(kMaxSparks);
    m_flashes.init(kMaxFlashes);
    m_shells.init(kMaxShells);
    m_debris.init(kMaxDebris);
    m_lightningArcs.init(kMaxLightningArcs);
    m_smoke.init(kMaxSmoke);
    m_decals.init(kMaxDecals);
    m_effectVertices.init(kMaxTracerVertices);
    m_particleVertices.init(kMaxParticleVertices);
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
    m_impl->botCapsuleShape = nullptr;

    if (m_impl->physicsSystem) {
        JPH::BodyInterface& bi = m_impl->physicsSystem->GetBodyInterface();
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
                                   bool sliding) {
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

    // Handle crouch / stand capsule transition cleanly
    const bool targetCrouch = wantsCrouch || sliding;
    if (targetCrouch != m_impl->isCrouched) {
        const JPH::Shape* nextShape = targetCrouch ? m_impl->crouchingShape.GetPtr() : m_impl->standingShape.GetPtr();
        const f32 maxPenetration = 1.5f * m_impl->physicsSystem->GetPhysicsSettings().mPenetrationSlop;
        if (m_impl->character->SetShape(nextShape, maxPenetration, bpFilter, objFilter, bodyFilter, shapeFilter, *m_impl->tempAllocator)) {
            m_impl->isCrouched = targetCrouch;
        }
    }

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
        if (grounded) {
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

void PhysicsWorld::spawnImpactSparks(glm::vec3 point, glm::vec3 normal, SurfaceMaterial surface, bool blueTracer) noexcept {
    const glm::vec3 up = (std::abs(normal.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 t1 = glm::normalize(glm::cross(up, normal));
    const glm::vec3 t2 = glm::cross(normal, t1);

    glm::vec3 sparkCol{1.0f, 0.62f, 0.22f};
    int count = 6;
    f32 speedScale = 3.6f;
    if (blueTracer) {
        sparkCol = {0.22f, 0.82f, 1.0f};
        count = 9;
        speedScale = 4.6f;
    } else {
        switch (surface) {
            case SurfaceMaterial::Metal:
                sparkCol = {1.0f, 0.90f, 0.42f}; // Bright hot yellow-white ricochet sparks
                count = 9;
                speedScale = 5.4f;
                break;
            case SurfaceMaterial::Wood:
                sparkCol = {0.78f, 0.56f, 0.30f}; // Warm wood splinter chips
                count = 6;
                speedScale = 3.1f;
                break;
            case SurfaceMaterial::Dirt:
                sparkCol = {0.54f, 0.42f, 0.28f}; // Earthy dust & gravel puff
                count = 5;
                speedScale = 2.6f;
                break;
            case SurfaceMaterial::Concrete:
            default:
                sparkCol = {0.92f, 0.74f, 0.46f}; // Concrete chip + amber spark
                count = 6;
                speedScale = 3.8f;
                break;
        }
    }

    for (int s = 0; s < count; ++s) {
        const f32 r1 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r2 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r3 = 0.5f + nextRandFloat(m_rngState) * 1.4f;
        const glm::vec3 vel = (normal * r3 + t1 * r1 + t2 * r2) * speedScale;
        const glm::vec3 col = (blueTracer && (s % 3 == 0)) ? glm::vec3(0.80f, 0.97f, 1.0f) : sparkCol;
        const ImpactSpark sp{point + normal * 0.02f, vel, col, 0.24f, 0.24f, 14.0f, blueTracer ? 0.022f : 0.018f};

        if (m_sparks.size() >= kMaxSparks) {
            for (size_t i = 1; i < m_sparks.size(); ++i) {
                m_sparks[i - 1] = m_sparks[i];
            }
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }
    if (blueTracer) {
        spawnGunSmoke(point + normal * 0.04f, normal * 0.65f, 0.06f, {0.42f, 0.86f, 1.0f}, 0.36f);
    }
}

void PhysicsWorld::spawnBotHitSparks(glm::vec3 point, glm::vec3 normal, bool headshot, bool blueTracer) noexcept {
    const glm::vec3 up = (std::abs(normal.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 t1 = glm::normalize(glm::cross(up, normal));
    const glm::vec3 t2 = glm::cross(normal, t1);
    const glm::vec3 baseCol = blueTracer
        ? (headshot ? glm::vec3(0.68f, 0.96f, 1.0f) : glm::vec3(0.14f, 0.72f, 1.0f))
        : (headshot ? glm::vec3(1.0f, 0.26f, 0.16f) : glm::vec3(0.85f, 0.14f, 0.12f));
    const int count = headshot ? (blueTracer ? 14 : 9) : (blueTracer ? 10 : 6);

    for (int s = 0; s < count; ++s) {
        const f32 r1 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r2 = nextRandFloat(m_rngState) * 2.0f - 1.0f;
        const f32 r3 = 0.4f + nextRandFloat(m_rngState) * 1.3f;
        const glm::vec3 vel = (normal * r3 + t1 * r1 + t2 * r2) * (headshot ? 5.2f : 3.8f);
        const glm::vec3 col = (blueTracer && (s % 2 == 0))
            ? glm::vec3(0.42f, 0.90f, 1.0f)
            : baseCol;
        const ImpactSpark sp{point + normal * 0.02f, vel, col, 0.24f, 0.24f, 11.5f, blueTracer ? 0.024f : 0.018f};
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t i = 1; i < m_sparks.size(); ++i) {
                m_sparks[i - 1] = m_sparks[i];
            }
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }
    if (blueTracer) {
        spawnGunSmoke(point + normal * 0.04f, normal * 0.55f + glm::vec3(0.0f, 0.3f, 0.0f),
                      headshot ? 0.11f : 0.075f, {0.44f, 0.88f, 1.0f}, 0.42f);
    }
}

void PhysicsWorld::spawnImpactDecal(glm::vec3 point, glm::vec3 normal, SurfaceMaterial surface) noexcept {
    const glm::vec3 n = glm::normalize(normal);
    const glm::vec3 up = (std::abs(n.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 tBase = glm::normalize(glm::cross(up, n));
    const glm::vec3 bBase = glm::cross(n, tBase);
    const f32 ang = nextRandFloat(m_rngState) * 6.2831853f;
    const glm::vec3 tang = tBase * std::cos(ang) + bBase * std::sin(ang);
    const f32 sz = 0.055f + nextRandFloat(m_rngState) * 0.025f;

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

void PhysicsWorld::spawnMuzzleFlash(glm::vec3 pos, glm::vec3 forward, glm::vec3 right, glm::vec3 up, bool blueTracer) noexcept {
    const f32 roll = nextRandFloat(m_rngState) * 6.2831853f;
    const f32 sz = (blueTracer ? 0.155f : 0.13f) + nextRandFloat(m_rngState) * 0.06f;
    const glm::vec3 coreCol  = blueTracer ? glm::vec3(0.76f, 0.97f, 1.00f) : glm::vec3(1.0f, 0.88f, 0.48f);
    const glm::vec3 petalCol = blueTracer ? glm::vec3(0.08f, 0.56f, 1.00f) : glm::vec3(1.0f, 0.52f, 0.14f);
    MuzzleFlashBurst f{pos, glm::normalize(forward), glm::normalize(right), glm::normalize(up),
                       coreCol, petalCol, roll, sz, 0.042f, 0.042f};
    if (m_flashes.size() >= kMaxFlashes) {
        for (size_t i = 1; i < m_flashes.size(); ++i) {
            m_flashes[i - 1] = m_flashes[i];
        }
        m_flashes[m_flashes.size() - 1] = f;
    } else {
        m_flashes.push_back(f);
    }
}

void PhysicsWorld::spawnGunSmoke(glm::vec3 pos, glm::vec3 initialVel, f32 initialSize,
                                 glm::vec3 color, f32 baseAlpha) noexcept {
    const f32 maxLife = 0.85f + nextRandFloat(m_rngState) * 0.55f;
    const glm::vec3 jitter(
        (nextRandFloat(m_rngState) - 0.5f) * 0.18f,
        0.32f + nextRandFloat(m_rngState) * 0.25f,
        (nextRandFloat(m_rngState) - 0.5f) * 0.18f);
    SmokePuff p{pos, initialVel + jitter, color, baseAlpha, initialSize,
                0.15f + nextRandFloat(m_rngState) * 0.08f, maxLife, maxLife};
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

void PhysicsWorld::spawnCryoShatterEffect(glm::vec3 centerPos, f32 floorY) noexcept {
    // 1. Exploding 3D crystalline blue ice shards tumbling outward from frozen operator
    for (int i = 0; i < 22; ++i) {
        const f32 a = nextRandFloat(m_rngState) * 6.2831853f;
        const f32 elev = -0.35f + nextRandFloat(m_rngState) * 1.35f;
        const f32 spd = 2.6f + nextRandFloat(m_rngState) * 4.4f;
        const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(a), elev, std::sin(a)));
        const glm::vec3 origin = centerPos + glm::vec3(
            (nextRandFloat(m_rngState) - 0.5f) * 0.52f,
            (nextRandFloat(m_rngState) - 0.5f) * 1.25f,
            (nextRandFloat(m_rngState) - 0.5f) * 0.52f);
        const glm::vec3 ang(
            (nextRandFloat(m_rngState) - 0.5f) * 18.0f,
            (nextRandFloat(m_rngState) - 0.5f) * 18.0f,
            (nextRandFloat(m_rngState) - 0.5f) * 18.0f);
        const f32 sc = 0.70f + nextRandFloat(m_rngState) * 1.15f;
        const f32 life = 1.45f + nextRandFloat(m_rngState) * 0.90f;

        DeathDebris deb{origin, dir * spd + glm::vec3(0.0f, 1.4f, 0.0f),
                        {a, elev, a * 0.5f}, ang, sc, life, life, floorY + 0.04f,
                        DeathDebrisKind::IceShard, false};
        if (m_debris.size() >= kMaxDebris) {
            for (size_t k = 1; k < m_debris.size(); ++k) m_debris[k - 1] = m_debris[k];
            m_debris[m_debris.size() - 1] = deb;
        } else {
            m_debris.push_back(deb);
        }
    }

    // 2. Brilliant icy-white & electric-cyan shatter burst streaks
    for (int s = 0; s < 28; ++s) {
        const f32 a = nextRandFloat(m_rngState) * 6.2831853f;
        const f32 elev = -0.3f + nextRandFloat(m_rngState) * 1.4f;
        const f32 spd = 3.2f + nextRandFloat(m_rngState) * 5.8f;
        const glm::vec3 vel = glm::normalize(glm::vec3(std::cos(a), elev, std::sin(a))) * spd;
        const glm::vec3 col = (s % 3 == 0) ? glm::vec3(0.84f, 0.98f, 1.0f) : glm::vec3(0.16f, 0.78f, 1.0f);
        const f32 life = 0.36f + nextRandFloat(m_rngState) * 0.28f;
        const ImpactSpark sp{centerPos + glm::vec3(0.0f, (nextRandFloat(m_rngState) - 0.5f) * 1.0f, 0.0f),
                             vel, col, life, life, 9.5f, 0.032f};
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t k = 1; k < m_sparks.size(); ++k) m_sparks[k - 1] = m_sparks[k];
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }

    // 3. Expanding glacial frost mist cloud
    for (int m = 0; m < 8; ++m) {
        const f32 a = (static_cast<f32>(m) / 8.0f) * 6.2831853f;
        const glm::vec3 off(std::cos(a) * 0.38f, (nextRandFloat(m_rngState) - 0.4f) * 0.9f, std::sin(a) * 0.38f);
        spawnGunSmoke(centerPos + off, off * 1.9f + glm::vec3(0.0f, 0.25f, 0.0f),
                      0.28f, {0.58f, 0.90f, 1.0f}, 0.52f);
    }
}

void PhysicsWorld::spawnDigitalDissolveEffect(glm::vec3 centerPos, f32 floorY) noexcept {
    // 1. Exploding 3D glowing blue 16-bit voxel cubes drifting in quantized glitch vectors
    for (int i = 0; i < 26; ++i) {
        const f32 gx = std::round((nextRandFloat(m_rngState) - 0.5f) * 6.0f) * 0.12f;
        const f32 gy = std::round((nextRandFloat(m_rngState) - 0.5f) * 10.0f) * 0.14f;
        const f32 gz = std::round((nextRandFloat(m_rngState) - 0.5f) * 6.0f) * 0.12f;
        const glm::vec3 origin = centerPos + glm::vec3(gx, gy, gz);

        const f32 a = std::round(nextRandFloat(m_rngState) * 8.0f) * 0.785398f; // 45-deg quantized bursts
        const f32 spd = 1.6f + nextRandFloat(m_rngState) * 3.4f;
        const glm::vec3 vel(std::cos(a) * spd, 0.9f + nextRandFloat(m_rngState) * 2.4f, std::sin(a) * spd);
        const f32 sc = 0.65f + nextRandFloat(m_rngState) * 1.10f;
        const f32 life = 1.10f + nextRandFloat(m_rngState) * 0.65f;

        DeathDebris deb{origin, vel, {0.0f, 0.0f, 0.0f},
                        {0.0f, (nextRandFloat(m_rngState) > 0.5f ? 5.5f : -5.5f), 0.0f},
                        sc, life, life, floorY + 0.04f,
                        DeathDebrisKind::DigitalVoxel, true};
        if (m_debris.size() >= kMaxDebris) {
            for (size_t k = 1; k < m_debris.size(); ++k) m_debris[k - 1] = m_debris[k];
            m_debris[m_debris.size() - 1] = deb;
        } else {
            m_debris.push_back(deb);
        }
    }

    // 2. Cyberpunk blue digital glitch streaks (horizontal & vertical data burst)
    for (int s = 0; s < 24; ++s) {
        const bool horiz = (s % 2 == 0);
        const f32 sign = (nextRandFloat(m_rngState) > 0.5f) ? 1.0f : -1.0f;
        const f32 a = nextRandFloat(m_rngState) * 6.2831853f;
        const glm::vec3 vel = horiz
            ? glm::vec3(std::cos(a) * 5.2f, 0.25f, std::sin(a) * 5.2f)
            : glm::vec3((nextRandFloat(m_rngState) - 0.5f) * 1.4f, sign * 4.5f + 2.5f, (nextRandFloat(m_rngState) - 0.5f) * 1.4f);
        const glm::vec3 col = (s % 3 == 0) ? glm::vec3(0.42f, 0.96f, 1.0f) : glm::vec3(0.08f, 0.52f, 1.0f);
        const f32 life = 0.30f + nextRandFloat(m_rngState) * 0.22f;
        const ImpactSpark sp{centerPos + glm::vec3(
                                 (nextRandFloat(m_rngState) - 0.5f) * 0.55f,
                                 (nextRandFloat(m_rngState) - 0.5f) * 1.2f,
                                 (nextRandFloat(m_rngState) - 0.5f) * 0.55f),
                             vel, col, life, life, 0.5f, 0.036f};
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t k = 1; k < m_sparks.size(); ++k) m_sparks[k - 1] = m_sparks[k];
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }

    for (int m = 0; m < 5; ++m) {
        spawnGunSmoke(centerPos + glm::vec3(0.0f, (nextRandFloat(m_rngState) - 0.5f) * 0.8f, 0.0f),
                      glm::vec3(0.0f, 0.8f, 0.0f), 0.24f, {0.16f, 0.74f, 1.0f}, 0.42f);
    }
}

void PhysicsWorld::spawnLightningArcBurst(glm::vec3 centerPos, f32 radius, u32 boltCount) noexcept {
    for (u32 b = 0; b < boltCount; ++b) {
        LightningArc arc{};
        const f32 a0 = nextRandFloat(m_rngState) * 6.2831853f;
        const f32 a1 = a0 + (nextRandFloat(m_rngState) - 0.5f) * 2.6f;
        const glm::vec3 start = centerPos + glm::vec3(
            std::cos(a0) * radius * 0.25f,
            (nextRandFloat(m_rngState) - 0.4f) * radius * 1.15f,
            std::sin(a0) * radius * 0.25f);
        const glm::vec3 end = centerPos + glm::vec3(
            std::cos(a1) * radius * (0.75f + nextRandFloat(m_rngState) * 0.55f),
            (nextRandFloat(m_rngState) - 0.55f) * radius * 1.35f,
            std::sin(a1) * radius * (0.75f + nextRandFloat(m_rngState) * 0.55f));

        arc.pts[0] = start;
        arc.pts[LightningArc::kPointCount - 1] = end;
        for (u32 p = 1; p + 1 < LightningArc::kPointCount; ++p) {
            const f32 t = static_cast<f32>(p) / static_cast<f32>(LightningArc::kPointCount - 1);
            const f32 jitterScale = radius * 0.28f;
            arc.pts[p] = glm::mix(start, end, t) + glm::vec3(
                (nextRandFloat(m_rngState) - 0.5f) * 2.0f * jitterScale,
                (nextRandFloat(m_rngState) - 0.5f) * 2.0f * jitterScale,
                (nextRandFloat(m_rngState) - 0.5f) * 2.0f * jitterScale);
        }
        arc.color = (b % 2 == 0) ? glm::vec3(0.68f, 0.94f, 1.0f) : glm::vec3(0.14f, 0.64f, 1.0f);
        arc.thickness = 0.018f + nextRandFloat(m_rngState) * 0.016f;
        arc.maxLife = 0.11f + nextRandFloat(m_rngState) * 0.09f;
        arc.life = arc.maxLife;

        if (m_lightningArcs.size() >= kMaxLightningArcs) {
            for (size_t k = 1; k < m_lightningArcs.size(); ++k) m_lightningArcs[k - 1] = m_lightningArcs[k];
            m_lightningArcs[m_lightningArcs.size() - 1] = arc;
        } else {
            m_lightningArcs.push_back(arc);
        }
    }
}

void PhysicsWorld::spawnPlasmaVaporizeEffect(glm::vec3 centerPos, f32 /*floorY*/) noexcept {
    // 1. Final branching high-voltage blue lightning discharge
    spawnLightningArcBurst(centerPos, 1.45f, 10u);

    // 2. Buoyant glowing blue plasma ash & embers rising into the air
    for (int s = 0; s < 32; ++s) {
        const f32 a = nextRandFloat(m_rngState) * 6.2831853f;
        const f32 r = nextRandFloat(m_rngState) * 0.50f;
        const glm::vec3 origin = centerPos + glm::vec3(
            std::cos(a) * r,
            (nextRandFloat(m_rngState) - 0.5f) * 1.35f,
            std::sin(a) * r);
        const glm::vec3 vel(
            std::cos(a) * (0.9f + nextRandFloat(m_rngState) * 2.0f),
            1.1f + nextRandFloat(m_rngState) * 2.4f,
            std::sin(a) * (0.9f + nextRandFloat(m_rngState) * 2.0f));
        const glm::vec3 col = (s % 3 == 0) ? glm::vec3(0.74f, 0.96f, 1.0f) : glm::vec3(0.12f, 0.62f, 1.0f);
        const f32 life = 0.55f + nextRandFloat(m_rngState) * 0.60f;
        const ImpactSpark sp{origin, vel, col, life, life, -1.8f, 0.026f}; // negative gravity = rising plasma ash!
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t k = 1; k < m_sparks.size(); ++k) m_sparks[k - 1] = m_sparks[k];
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
    }

    // 3. Electric cyan plasma vapor cloud
    for (int m = 0; m < 7; ++m) {
        const f32 a = (static_cast<f32>(m) / 7.0f) * 6.2831853f;
        const glm::vec3 off(std::cos(a) * 0.30f, (nextRandFloat(m_rngState) - 0.5f) * 1.0f, std::sin(a) * 0.30f);
        spawnGunSmoke(centerPos + off, off * 1.2f + glm::vec3(0.0f, 0.95f, 0.0f),
                      0.26f, {0.26f, 0.78f, 1.0f}, 0.48f);
    }
}

void PhysicsWorld::spawnMastercraftFrostBreath(glm::vec3 muzzlePos, glm::vec3 forward,
                                               glm::vec3 right, glm::vec3 up, f32 intensity) noexcept {
    if (intensity <= 0.05f) {
        return;
    }
    const glm::vec3 fwd = glm::normalize(forward);
    const glm::vec3 rgt = glm::normalize(right);
    const glm::vec3 upv = glm::normalize(up);

    // Exhaled glacial mist plumes billowing from the Ice Drake dragon snout
    const f32 spreadX = (nextRandFloat(m_rngState) - 0.5f) * 0.45f;
    const f32 spreadY = (nextRandFloat(m_rngState) - 0.4f) * 0.35f;
    const glm::vec3 mistVel = fwd * (1.25f + intensity * 0.85f) + rgt * spreadX + upv * (0.22f + spreadY);
    spawnGunSmoke(muzzlePos + fwd * 0.03f, mistVel, 0.042f + intensity * 0.032f,
                  {0.50f, 0.90f, 1.0f}, 0.42f * intensity);

    // Shimmering micro frost crystals drifting out with the breath
    for (int s = 0; s < 2; ++s) {
        const f32 sx = (nextRandFloat(m_rngState) - 0.5f) * 0.85f;
        const f32 sy = (nextRandFloat(m_rngState) - 0.4f) * 0.65f;
        const glm::vec3 vel = fwd * (1.8f + nextRandFloat(m_rngState) * 1.6f) + rgt * sx + upv * sy;
        const glm::vec3 col = (s == 0) ? glm::vec3(0.76f, 0.98f, 1.0f) : glm::vec3(0.18f, 0.78f, 1.0f);
        const f32 life = 0.24f + nextRandFloat(m_rngState) * 0.18f;
        const ImpactSpark sp{muzzlePos + fwd * 0.02f, vel, col, life, life, 1.4f, 0.011f};
        if (m_sparks.size() >= kMaxSparks) {
            for (size_t k = 1; k < m_sparks.size(); ++k) m_sparks[k - 1] = m_sparks[k];
            m_sparks[m_sparks.size() - 1] = sp;
        } else {
            m_sparks.push_back(sp);
        }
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

    auto emitQuad = [&](glm::vec3 a, glm::vec3 b, f32 halfWidth, glm::vec4 col) {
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

        m_effectVertices.push_back({v0, col});
        m_effectVertices.push_back({v1, col});
        m_effectVertices.push_back({v2, col});
        m_effectVertices.push_back({v0, col});
        m_effectVertices.push_back({v2, col});
        m_effectVertices.push_back({v3, col});
    };

    // Update & compact active tracers in-place (dual-layer neon core + sheath for Blue Tracers)
    size_t tWrite = 0;
    for (size_t i = 0; i < m_tracers.size(); ++i) {
        TracerEffect& t = m_tracers[i];
        t.life -= dt;
        if (t.life > 0.0f) {
            const f32 alpha = std::clamp(t.life / t.maxLife, 0.0f, 1.0f);
            const bool isBlueTracer = (t.color.b > t.color.r + 0.25f);
            if (isBlueTracer) {
                // Wide electric-blue plasma outer sheath + razor-bright icy-white core
                emitQuad(t.start, t.end, 0.022f * (0.45f + 0.55f * alpha),
                         {t.color.r, t.color.g, t.color.b, t.color.a * alpha * 0.78f});
                emitQuad(t.start, t.end, 0.0085f * (0.45f + 0.55f * alpha),
                         {0.82f, 0.97f, 1.00f, alpha * 0.98f});
            } else {
                emitQuad(t.start, t.end, 0.012f * (0.4f + 0.6f * alpha),
                         {t.color.r, t.color.g, t.color.b, t.color.a * alpha});
            }
            m_tracers[tWrite++] = t;
        }
    }
    m_tracers.truncate(tWrite);

    // Update surface-tinted sparks, blue impact sparks, plasma embers & frost glints
    size_t sWrite = 0;
    for (size_t i = 0; i < m_sparks.size(); ++i) {
        ImpactSpark& sp = m_sparks[i];
        sp.life -= dt;
        if (sp.life > 0.0f) {
            const glm::vec3 prevPos = sp.pos;
            sp.vel.y -= sp.gravity * dt;
            sp.pos += sp.vel * dt;
            const f32 alpha = std::clamp(sp.life / sp.maxLife, 0.0f, 1.0f);
            emitQuad(prevPos, sp.pos + sp.vel * 0.014f, sp.width * alpha,
                     {sp.color.r, sp.color.g, sp.color.b, alpha});
            m_sparks[sWrite++] = sp;
        }
    }
    m_sparks.truncate(sWrite);

    // Update layered crossed-quad muzzle flashes (parameterized warm gold vs cryo electric blue)
    size_t fWrite = 0;
    for (size_t i = 0; i < m_flashes.size(); ++i) {
        MuzzleFlashBurst& fl = m_flashes[i];
        fl.life -= dt;
        if (fl.life > 0.0f) {
            const f32 alpha = std::clamp(fl.life / fl.maxLife, 0.0f, 1.0f);
            const f32 len = fl.size * (0.65f + 0.55f * alpha);
            const glm::vec4 coreCol(fl.coreColor.r, fl.coreColor.g, fl.coreColor.b, alpha * 0.96f);
            const glm::vec4 petalCol(fl.petalColor.r, fl.petalColor.g, fl.petalColor.b, alpha * 0.82f);

            emitQuad(fl.pos, fl.pos + fl.forward * (len * 1.45f), len * 0.24f, coreCol);
            const glm::vec3 d1 = fl.right * std::cos(fl.roll) + fl.up * std::sin(fl.roll);
            const glm::vec3 d2 = fl.right * std::cos(fl.roll + 1.0472f) + fl.up * std::sin(fl.roll + 1.0472f);
            emitQuad(fl.pos - d1 * (len * 0.55f), fl.pos + d1 * (len * 0.55f), len * 0.20f, petalCol);
            emitQuad(fl.pos - d2 * (len * 0.55f), fl.pos + d2 * (len * 0.55f), len * 0.20f, petalCol);
            m_flashes[fWrite++] = fl;
        }
    }
    m_flashes.truncate(fWrite);

    // Update jagged electric-blue Lightning / Plasma death arcs
    size_t lWrite = 0;
    for (size_t i = 0; i < m_lightningArcs.size(); ++i) {
        LightningArc& arc = m_lightningArcs[i];
        arc.life -= dt;
        if (arc.life > 0.0f) {
            const f32 alpha = std::clamp(arc.life / arc.maxLife, 0.0f, 1.0f);
            for (u32 seg = 0; seg + 1 < LightningArc::kPointCount; ++seg) {
                emitQuad(arc.pts[seg], arc.pts[seg + 1], arc.thickness * (0.45f + 0.55f * alpha),
                         {arc.color.r, arc.color.g, arc.color.b, alpha * 0.95f});
            }
            m_lightningArcs[lWrite++] = arc;
        }
    }
    m_lightningArcs.truncate(lWrite);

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

    // Update 3D Death Effect Debris (tumbling Cryo Ice Shards & floating 16-bit Digital Voxels)
    size_t debWrite = 0;
    for (size_t i = 0; i < m_debris.size(); ++i) {
        DeathDebris& deb = m_debris[i];
        deb.life -= dt;
        if (deb.life > 0.0f) {
            const f32 grav = deb.floaty ? 2.4f : 15.5f;
            deb.vel.y -= grav * dt;
            if (deb.floaty) {
                const f32 drag = std::exp(-2.4f * dt);
                deb.vel.x *= drag;
                deb.vel.z *= drag;
            }
            deb.pos += deb.vel * dt;
            deb.rotEuler += deb.angVel * dt;
            if (deb.pos.y <= deb.floorY) {
                deb.pos.y = deb.floorY;
                if (deb.vel.y < -0.45f) {
                    deb.vel.y = -deb.vel.y * (deb.floaty ? 0.55f : 0.34f);
                    deb.vel.x *= 0.68f;
                    deb.vel.z *= 0.68f;
                    deb.angVel *= 0.60f;
                } else {
                    deb.vel.y = 0.0f;
                    deb.vel.x *= std::exp(-6.0f * dt);
                    deb.vel.z *= std::exp(-6.0f * dt);
                    deb.angVel *= std::exp(-5.0f * dt);
                }
            }
            m_debris[debWrite++] = deb;
        }
    }
    m_debris.truncate(debWrite);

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

    // Bullet-hole impact decals (surface-tinted, mode = 1)
    size_t dWrite = 0;
    for (size_t i = 0; i < m_decals.size(); ++i) {
        BulletDecal& d = m_decals[i];
        d.life -= dt;
        if (d.life > 0.0f) {
            const f32 alpha = std::clamp(d.life / 2.0f, 0.0f, 1.0f);
            const glm::vec3 bitan = glm::cross(d.normal, d.tangent);
            const glm::vec3 u = d.tangent * d.size;
            const glm::vec3 v = bitan * d.size;
            emitParticleQuad(d.pos - u - v, d.pos + u - v, d.pos + u + v, d.pos - u + v,
                             {d.tint.r, d.tint.g, d.tint.b, alpha}, 1.0f);
            m_decals[dWrite++] = d;
        }
    }
    m_decals.truncate(dWrite);

    // Drifting gunsmoke & cryo frost mist wisps (mode = 0)
    size_t smWrite = 0;
    for (size_t i = 0; i < m_smoke.size(); ++i) {
        SmokePuff& sm = m_smoke[i];
        sm.life -= dt;
        if (sm.life > 0.0f) {
            sm.pos += sm.vel * dt;
            sm.vel.x *= std::exp(-2.2f * dt);
            sm.vel.z *= std::exp(-2.2f * dt);
            sm.size += sm.growth * dt;
            const f32 t = 1.0f - std::clamp(sm.life / sm.maxLife, 0.0f, 1.0f);
            const f32 alpha = (1.0f - t) * (1.0f - t) * sm.baseAlpha;
            const glm::vec3 toCam = glm::normalize(cameraPos - sm.pos);
            glm::vec3 r = glm::cross(glm::vec3(0, 1, 0), toCam);
            r = (glm::dot(r, r) < 1e-4f) ? glm::vec3(1, 0, 0) : glm::normalize(r);
            const glm::vec3 u = glm::cross(toCam, r);
            const glm::vec3 rx = r * sm.size;
            const glm::vec3 uy = u * sm.size;
            emitParticleQuad(sm.pos - rx - uy, sm.pos + rx - uy, sm.pos + rx + uy, sm.pos - rx + uy,
                             {sm.color.r, sm.color.g, sm.color.b, alpha}, 0.0f);
            m_smoke[smWrite++] = sm;
        }
    }
    m_smoke.truncate(smWrite);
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

u32 PhysicsWorld::bodyCount() const noexcept {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return 0;
    }
    return m_impl->physicsSystem->GetNumBodies();
}

} // namespace g68
