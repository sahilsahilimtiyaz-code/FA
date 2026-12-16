#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/InputState.hpp"
#include "engine/assets/GltfLoader.hpp"
#include "engine/animation/SkeletalAnimator.hpp"
#include "engine/animation/TwoBoneIK.hpp"
#include "engine/gameplay/FpsController.hpp"
#include "engine/gameplay/WarzoneArsenal.hpp"
#include "drydock7/WeaponFeel.hpp"
#include <glm/glm.hpp>
#include <array>

namespace g68 {

enum class WeaponState : u8 {
    Ready = 0,
    Firing = 1,
    ReloadTactical = 2,
    ReloadEmpty = 3,
    SwappingOut = 4,
    SwappingIn = 5,
    Inspecting = 6,
    ArmorPlating = 7,
};

struct SpringVec3 {
    glm::vec3 value{0.0f};
    glm::vec3 velocity{0.0f};

    void step(f32 dt, f32 stiffness, f32 damping) noexcept;
    void impulse(glm::vec3 dv) noexcept { velocity += dv; }
    void reset() noexcept {
        value = glm::vec3(0.0f);
        velocity = glm::vec3(0.0f);
    }
};

// Configurable alignment & pose constants for loaded 1P weapon viewmodels (.glb or procedural)
struct ViewmodelAlignmentConfig {
    f32 targetLongestAxisMeters = 0.78f;
    f32 yawOffsetDeg = 0.0f;
    f32 pitchOffsetDeg = 0.0f;
    f32 rollOffsetDeg = 0.0f;
    glm::vec3 localOffset{0.0f, 0.0f, 0.0f};
    f32 viewmodelFovDeg = 60.0f;
    glm::vec3 hipPose{0.19f, -0.175f, -0.33f};
    glm::vec3 adsPose{0.0f, -0.165f, -0.10f};
};

struct WeaponSpec {
    const char* displayName = "MCW";
    u32 magCapacity = 30;
    u32 startingReserve = 150;
    f32 fireIntervalSec = 0.083f;      // 720 RPM
    f32 reloadTacticalSec = 1.85f;
    f32 reloadEmptySec = 2.35f;
    f32 recoilPosScale = 1.0f;
    f32 recoilRotScale = 1.0f;
    f32 cameraKickScale = 1.0f;
    f32 springStiffness = 240.0f;
    f32 springDamping = 28.0f;
    f32 bloomPerShot = 0.16f;
    f32 headDamage = 85.0f;
    f32 bodyDamage = 32.0f;
    f32 limbDamage = 22.0f;
    f32 falloffStartDist = 35.0f;
    f32 falloffEndDist = 85.0f;
    f32 adsFovDeg = 52.0f;
    glm::vec3 hipPose{0.19f, -0.175f, -0.33f};
    glm::vec3 adsPose{0.0f, -0.165f, -0.10f};
    glm::vec3 muzzleLocalPos{0.0f, 0.012f, -0.45f};
    glm::vec3 ejectionPortLocalPos{0.025f, 0.015f, -0.02f};
    glm::vec3 opticMountLocalPos{0.0f, 0.044f, -0.02f};
    glm::vec3 rightHandAnchor{0.0f, -0.045f, 0.04f};
    glm::vec3 leftHandAnchor{0.0f, 0.085f, -0.32f};
    glm::vec3 magAnchor{0.0f, 0.040f, -0.155f};
    glm::vec3 chargingHandleAnchor{0.0f, 0.135f, 0.0f};
    f32 inspectDurationSec = 5.10f;
};

class WeaponViewmodel {
public:
    static constexpr u32 kSlotCount = LoadedSceneData::kMaxWeaponSlots;
    static constexpr u32 kLoadoutSlots = 2;
    static constexpr f32 kSwapHalfDurationSec = 0.18f; // 0.36s total drop/raise
    static constexpr f32 kRifleInspectDurationSec = 5.10f;
    static constexpr f32 kSmgInspectDurationSec = 4.65f;

    WeaponViewmodel() noexcept;

    void configureSlot(u32 slotIdx, const WeaponModelData& modelData) noexcept;
    void configureArsenalSlot(u32 arsenalIdx, const WarzoneWeaponDef& def, const WeaponModelData& modelData) noexcept;
    void configureMasterArms(const MasterFpArmsData& armsData) noexcept;
    void equipLoadoutWeapon(u32 loadoutSlot, WarzoneWeaponId id) noexcept;
    void loadInspectNotetracksJson(u32 slotIdx, const std::string& jsonText);
    void setUnlimitedReserveAmmo(bool unlimited) noexcept { m_unlimitedReserve = unlimited; }
    void setConfig(const ViewmodelAlignmentConfig& cfg) noexcept { m_config = cfg; }
    const ViewmodelAlignmentConfig& config() const noexcept { return m_config; }

    void refillAllAmmo() noexcept;
    void requestSwap(u32 targetLoadoutSlot) noexcept;
    bool beginPlateUp() noexcept;
    void cancelPlateUp() noexcept;

    void update(f32 dt, const InputState& input, FpsController& fps) noexcept;

    glm::mat4 weaponRootMatrix(const FpsController& fps) const noexcept;
    glm::mat4 partLocalTransform(WeaponPartRole role) const noexcept;
    glm::mat4 weaponViewProjMatrix(const FpsController& fps, f32 aspect) const noexcept;
    glm::vec3 muzzleWorldPos(const FpsController& fps) const noexcept;
    glm::vec3 ejectionPortWorldPos(const FpsController& fps) const noexcept;

    // Active resident arsenal index (0..11) for ForwardRenderer model lookup
    u32 activeSlot() const noexcept { return m_activeSlot; }
    u32 activeLoadoutSlot() const noexcept { return m_activeLoadoutIdx; }
    WarzoneWeaponId loadoutWeaponId(u32 loadoutSlot) const noexcept {
        return static_cast<WarzoneWeaponId>(m_loadoutArsenal[loadoutSlot < kLoadoutSlots ? loadoutSlot : 0u]);
    }
    const WarzoneWeaponDef& activeWeaponDef() const noexcept {
        return WarzoneArsenal::getByIndex(m_activeSlot);
    }
    const char* loadoutWeaponName(u32 loadoutSlot) const noexcept {
        const u32 idx = m_loadoutArsenal[loadoutSlot < kLoadoutSlots ? loadoutSlot : 0u];
        return m_slots[idx].nameBuf;
    }
    u32 loadoutMagAmmo(u32 loadoutSlot) const noexcept {
        const u32 idx = m_loadoutArsenal[loadoutSlot < kLoadoutSlots ? loadoutSlot : 0u];
        return m_slots[idx].magAmmo;
    }
    u32 loadoutReserveAmmo(u32 loadoutSlot) const noexcept {
        const u32 idx = m_loadoutArsenal[loadoutSlot < kLoadoutSlots ? loadoutSlot : 0u];
        return m_slots[idx].reserveAmmo;
    }

    const WeaponSpec& activeSpec() const noexcept { return m_slots[m_activeSlot].spec; }
    const char* activeWeaponName() const noexcept { return m_slots[m_activeSlot].nameBuf; }

    f32 fovDegrees() const noexcept { return m_config.viewmodelFovDeg; }
    f32 adsFovDegrees() const noexcept { return m_slots[m_activeSlot].spec.adsFovDeg; }
    f32 adsBlend() const noexcept { return m_adsBlend; }
    f32 sniperScopeBlend() const noexcept;
    f32 muzzleFlashIntensity() const noexcept { return m_muzzleFlash; }
    f32 shootBlurIntensity() const noexcept { return m_shootBlur; }
    f32 inspectDofIntensity() const noexcept { return m_inspectDofBlend; }
    f32 recoilBloom() const noexcept { return m_recoilBloom; }
    f32 barrelHeat() const noexcept { return m_barrelHeat; }
    bool shouldSpawnShotSmoke() const noexcept { return m_spawnShotSmokeThisFrame; }
    u32 shotsFiredInBurst() const noexcept { return m_shotCounter; }
    bool hasExternalSkin() const noexcept { return m_slots[m_activeSlot].hasExternalSkin; }
    bool hasExternalNodeAnim() const noexcept { return m_slots[m_activeSlot].hasExternalNodeAnim; }
    bool hasBuiltInArms() const noexcept { return m_slots[m_activeSlot].hasBuiltInArms; }
    const glm::mat4& fitTransform() const noexcept { return m_slots[m_activeSlot].fitTransform; }
    glm::mat4 attachedRootDeltaMatrix() const noexcept;
    const SkeletalAnimator& activeAnimator() const noexcept { return m_animators[m_activeSlot]; }
    const std::array<glm::mat4, kMaxSkeletonBones>& activeSkinMatrices() const noexcept {
        return m_animators[m_activeSlot].skinMatrices();
    }
    bool hasMasterArms() const noexcept { return m_masterArms.valid; }
    const glm::mat4& masterArmsToViewmodel() const noexcept { return m_masterArms.armatureToViewmodel; }
    const std::array<glm::mat4, kMaxSkeletonBones>& masterArmsSkinMatrices() const noexcept {
        return m_masterArmsAnimator.skinMatrices();
    }
    const SkeletalAnimator& masterArmsAnimator() const noexcept { return m_masterArmsAnimator; }
    const ArmIkChain& masterLeftArmChain() const noexcept { return m_masterArms.leftArm; }
    const ArmIkChain& masterRightArmChain() const noexcept { return m_masterArms.rightArm; }
    const TwoBoneIkResult& lastLeftIkResult() const noexcept { return m_lastLeftIk; }
    const TwoBoneIkResult& lastRightIkResult() const noexcept { return m_lastRightIk; }
    f32 leftIkBlendWeight() const noexcept { return m_leftAltTargetBlend; }
    u32 triggeredFoleyCount() const noexcept { return m_animators[m_activeSlot].triggeredFoleyCount(); }
    const FoleyTrigger& triggeredFoley(u32 idx) const noexcept { return m_animators[m_activeSlot].triggeredFoley(idx); }
    bool postShotSmokeActive() const noexcept { return m_postShotSmokeTimer > 0.0f && m_barrelHeat > 0.52f; }
    bool sampleLingeringSmoke(f32 dt, u32& outCount, f32& outHeat) noexcept;

    WeaponState state() const noexcept { return m_state; }
    bool isReloading() const noexcept {
        return m_state == WeaponState::ReloadTactical || m_state == WeaponState::ReloadEmpty;
    }
    bool isSwapping() const noexcept {
        return m_state == WeaponState::SwappingOut || m_state == WeaponState::SwappingIn;
    }
    bool isInspecting() const noexcept { return m_state == WeaponState::Inspecting; }
    bool isPlating() const noexcept { return m_state == WeaponState::ArmorPlating; }
    f32 reloadProgress() const noexcept;
    f32 inspectProgress() const noexcept;
    f32 plateProgress() const noexcept;
    u32 magAmmo() const noexcept { return m_slots[m_activeSlot].magAmmo; }
    u32 magCapacity() const noexcept { return m_slots[m_activeSlot].spec.magCapacity; }
    u32 reserveAmmo() const noexcept { return m_slots[m_activeSlot].reserveAmmo; }
    f32 swayX() const noexcept { return m_swayX; }
    f32 swayY() const noexcept { return m_swayY; }
    const drydock7::WeaponFeelOutput& weaponFeel() const noexcept { return m_feelOut; }

    bool firedThisFrame() const noexcept { return m_firedThisFrame; }
    bool dryFireJustTriggered() const noexcept { return m_dryFireTriggered; }
    bool reloadMagOutJustTriggered() const noexcept { return m_reloadMagOutTriggered; }
    bool reloadMagInJustTriggered() const noexcept { return m_reloadMagInTriggered; }
    bool reloadBoltJustTriggered() const noexcept { return m_reloadBoltTriggered; }
    bool weaponSwapJustTriggered() const noexcept { return m_weaponSwapTriggered; }
    bool inspectLiftJustTriggered() const noexcept { return m_inspectLiftTriggered; }
    bool inspectBoltJustTriggered() const noexcept { return m_inspectBoltTriggered; }
    bool inspectSlapJustTriggered() const noexcept { return m_inspectSlapTriggered; }
    bool inspectSettleJustTriggered() const noexcept { return m_inspectSettleTriggered; }
    bool plateInsertJustTriggered() const noexcept { return m_plateInsertTriggered; }

private:
    struct SlotRuntime {
        WeaponSpec spec{};
        char nameBuf[24] = "M5K SMG";
        u32 magAmmo = 30;
        u32 reserveAmmo = 150;
        glm::mat4 fitTransform{1.0f};
        i32 rootMotionNodeIndex = -1;
        glm::mat4 invRestRootNodeMatrix{1.0f};
        bool hasExternalSkin = false;
        bool hasExternalNodeAnim = false;
        bool hasBuiltInArms = false;
        bool hasRootMotionAds = false;
        bool usesSmgInspectRig = false;
        bool hasSniperScopeOverlay = false;
        WeaponIkConfig ikConfig{};
        WeaponFireMode fireMode = WeaponFireMode::FullAuto;
        u32 smokeEveryNShots = 2;
    };

    void applyArsenalDef(u32 arsenalIdx, const WarzoneWeaponDef& def) noexcept;
    void beginReload(bool emptyReload) noexcept;
    void beginInspect() noexcept;
    void updateMasterArmsIK(f32 dt, const InputState& input, const FpsController& fps) noexcept;
    glm::mat4 weaponRootCameraLocal(const FpsController& fps) const noexcept;

    ViewmodelAlignmentConfig m_config{};
    std::array<SlotRuntime, kSlotCount> m_slots{};
    std::array<SkeletalAnimator, kSlotCount> m_animators{};
    MasterFpArmsData m_masterArms{};
    SkeletalAnimator m_masterArmsAnimator{};
    TwoBoneIkResult m_lastLeftIk{};
    TwoBoneIkResult m_lastRightIk{};
    f32 m_leftAltTargetBlend = 0.0f;
    u8 m_leftAltTargetMode = 0; // 0 = handguard/support, 1 = mag, 2 = bolt/charging handle
    u32 m_loadoutArsenal[kLoadoutSlots] = {
        WarzoneArsenal::defaultPrimaryIndex(),
        WarzoneArsenal::defaultSecondaryIndex(),
    };
    u32 m_activeLoadoutIdx = 0;
    u32 m_pendingLoadoutIdx = 0;
    u32 m_activeSlot = WarzoneArsenal::defaultPrimaryIndex();
    u32 m_pendingSlot = WarzoneArsenal::defaultPrimaryIndex();
    bool m_unlimitedReserve = false;

    WeaponState m_state = WeaponState::Ready;
    SpringVec3 m_posSpring{};
    SpringVec3 m_rotSpring{}; // x = pitch, y = yaw, z = roll (radians)
    drydock7::WeaponFeelController m_feelCtrl{};
    drydock7::WeaponFeelOutput m_feelOut{};

    static constexpr f32 kPlateDurationSec = 1.35f;

    f32 m_adsBlend = 0.0f;
    f32 m_sprintBlend = 0.0f;
    f32 m_tacSprintBlend = 0.0f;
    f32 m_slideBlend = 0.0f;
    f32 m_diveMantleBlend = 0.0f;
    f32 m_plateBlend = 0.0f;
    f32 m_inspectDofBlend = 0.0f;
    f32 m_reloadTimer = 0.0f;
    f32 m_reloadDuration = 1.95f;
    f32 m_inspectTimer = 0.0f;
    f32 m_inspectDuration = kRifleInspectDurationSec;
    f32 m_plateTimer = 0.0f;
    f32 m_swapTimer = 0.0f;
    f32 m_fireCooldown = 0.0f;
    f32 m_muzzleFlash = 0.0f;
    f32 m_shootBlur = 0.0f;
    f32 m_recoilBloom = 0.0f;
    f32 m_barrelHeat = 0.0f;
    f32 m_postShotSmokeTimer = 0.0f;
    f32 m_lingerSmokeAccum = 0.0f;
    f32 m_boltCycle = 0.0f;
    f32 m_triggerPull = 0.0f;
    f32 m_swayX = 0.0f;
    f32 m_swayY = 0.0f;
    f32 m_bobX = 0.0f;
    f32 m_bobY = 0.0f;
    f32 m_breathPhase = 0.0f;
    bool m_prevAdsTarget = false;
    u32 m_shotCounter = 0;
    u32 m_rngState = 0x7A2B91C3u;

    bool m_firedThisFrame = false;
    bool m_spawnShotSmokeThisFrame = false;
    bool m_dryFireTriggered = false;
    bool m_reloadMagOutTriggered = false;
    bool m_reloadMagInTriggered = false;
    bool m_reloadBoltTriggered = false;
    bool m_weaponSwapTriggered = false;
    bool m_inspectLiftTriggered = false;
    bool m_inspectBoltTriggered = false;
    bool m_inspectSlapTriggered = false;
    bool m_inspectSettleTriggered = false;
    bool m_plateInsertTriggered = false;
    bool m_cuePlateInsertPlayed = false;
    bool m_emptyLockOpen = false;
    bool m_cueOutPlayed = false;
    bool m_cueInPlayed = false;
    bool m_cueBoltPlayed = false;
    bool m_cueInspectMagOutPlayed = false;
    bool m_cueInspectMagInPlayed = false;
    bool m_cueInspectBoltPlayed = false;
    bool m_cueInspectSlapPlayed = false;
    bool m_cueInspectSettlePlayed = false;
};

} // namespace g68
