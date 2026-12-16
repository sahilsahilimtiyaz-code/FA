#include "engine/gameplay/WeaponViewmodel.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace g68 {

namespace {

f32 nextSignedRand(u32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    const f32 u = static_cast<f32>((state >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x00800000u);
    return u - 1.0f;
}

f32 smoothBell(f32 x, f32 start, f32 end) noexcept {
    if (x <= start || x >= end) {
        return 0.0f;
    }
    const f32 t = (x - start) / (end - start);
    return std::sin(t * 3.14159265f);
}

f32 smoothStep01(f32 x) noexcept {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

} // namespace

void SpringVec3::step(f32 dt, f32 stiffness, f32 damping) noexcept {
    f32 rem = dt;
    while (rem > 1e-5f) {
        const f32 h = std::min(rem, 0.004f);
        const glm::vec3 f = -stiffness * value - damping * velocity;
        velocity += f * h;
        value += velocity * h;
        rem -= h;
    }
}

WeaponViewmodel::WeaponViewmodel() noexcept {
    for (u32 i = 0; i < kSlotCount; ++i) {
        applyArsenalDef(i, WarzoneArsenal::getByIndex(i));
    }
    m_loadoutArsenal[0] = WarzoneArsenal::defaultPrimaryIndex();
    m_loadoutArsenal[1] = WarzoneArsenal::defaultSecondaryIndex();
    m_activeLoadoutIdx = 0;
    m_pendingLoadoutIdx = 0;
    m_activeSlot = m_loadoutArsenal[0];
    m_pendingSlot = m_activeSlot;
    m_feelCtrl.setSpec(drydock7::WeaponFeelSpec::makeCoastalAR());
}

namespace {

drydock7::WeaponFeelSpec makeDrydockFeelSpec(const WarzoneWeaponDef& def) noexcept {
    drydock7::WeaponFeelSpec fs = drydock7::WeaponFeelSpec::makeCoastalAR();
    if (def.weaponClass == WeaponClass::Smg || def.weaponClass == WeaponClass::Shotgun) {
        fs = drydock7::WeaponFeelSpec::makeCoastalSMG();
    } else if (def.weaponClass == WeaponClass::Pistol) {
        fs = drydock7::WeaponFeelSpec::makeTacticalPistol();
    } else if (def.weaponClass == WeaponClass::Sniper) {
        fs = drydock7::WeaponFeelSpec::makeBoltSniper();
    }
    fs.verticalKickDeg *= std::clamp(def.cameraKickScale, 0.5f, 1.8f);
    fs.zKickbackMeters *= std::clamp(def.recoilPosScale, 0.5f, 1.8f);
    fs.adsFovDeg = def.adsFovDeg;
    return fs;
}

} // namespace

void WeaponViewmodel::applyArsenalDef(u32 arsenalIdx, const WarzoneWeaponDef& def) noexcept {
    if (arsenalIdx >= kSlotCount) {
        return;
    }
    auto& s = m_slots[arsenalIdx];
    s.spec.displayName = def.displayName;
    s.spec.magCapacity = def.magCapacity;
    s.spec.startingReserve = def.startingReserve;
    s.spec.fireIntervalSec = 60.0f / static_cast<f32>(std::max(def.rpm, 1u));
    s.spec.reloadTacticalSec = def.reloadTacticalSec;
    s.spec.reloadEmptySec = def.reloadEmptySec;
    s.spec.recoilPosScale = def.recoilPosScale;
    s.spec.recoilRotScale = def.recoilRotScale;
    s.spec.cameraKickScale = def.cameraKickScale;
    const bool compact = (def.weaponClass == WeaponClass::Smg || def.weaponClass == WeaponClass::Pistol);
    s.spec.springStiffness = compact ? 290.0f : ((def.weaponClass == WeaponClass::Sniper || def.weaponClass == WeaponClass::Lmg) ? 205.0f : 240.0f);
    s.spec.springDamping = compact ? 31.0f : ((def.weaponClass == WeaponClass::Sniper || def.weaponClass == WeaponClass::Lmg) ? 25.0f : 28.0f);
    s.spec.bloomPerShot = def.bloomPerShot;
    s.spec.headDamage = def.headDamage;
    s.spec.bodyDamage = def.bodyDamage;
    s.spec.limbDamage = def.limbDamage;
    s.spec.falloffStartDist = def.falloffStartDist;
    s.spec.falloffEndDist = def.falloffEndDist;
    s.spec.adsFovDeg = def.adsFovDeg;
    s.spec.hipPose = compact ? glm::vec3{0.17f, -0.165f, -0.30f} : glm::vec3{0.19f, -0.175f, -0.33f};
    s.spec.adsPose = compact ? glm::vec3{0.0f, -0.155f, -0.09f} : glm::vec3{0.0f, -0.165f, -0.10f};
    s.spec.inspectDurationSec = def.usesSmgInspectRig ? kSmgInspectDurationSec : kRifleInspectDurationSec;
    s.fitTransform = glm::mat4(1.0f);
    s.hasExternalSkin = false;
    s.hasExternalNodeAnim = false;
    s.hasBuiltInArms = false;
    s.hasRootMotionAds = false;
    s.usesSmgInspectRig = def.usesSmgInspectRig;
    s.hasSniperScopeOverlay = def.hasSniperScopeOverlay;
    s.fireMode = def.fireMode;
    s.smokeEveryNShots = std::max(def.smokeEveryNShots, 1u);
    std::snprintf(s.nameBuf, sizeof(s.nameBuf), "%.20s", def.displayName);
    s.magAmmo = s.spec.magCapacity;
    s.reserveAmmo = m_unlimitedReserve ? 999u : s.spec.startingReserve;
    m_animators[arsenalIdx].setRig(SkeletalRig::buildUnifiedFpsWeaponRig(
        s.usesSmgInspectRig, s.spec.magAnchor, s.spec.leftHandAnchor, s.spec.rightHandAnchor, s.spec.chargingHandleAnchor));
}

void WeaponViewmodel::configureSlot(u32 slotIdx, const WeaponModelData& modelData) noexcept {
    if (slotIdx >= kSlotCount) {
        return;
    }
    auto& s = m_slots[slotIdx];
    s.spec.muzzleLocalPos = modelData.muzzleLocalPos;
    s.spec.ejectionPortLocalPos = modelData.ejectionPortLocalPos;
    if (modelData.hasOpticMount) {
        s.spec.opticMountLocalPos = modelData.opticMountLocalPos;
    }
    s.spec.rightHandAnchor = modelData.rightHandAnchor;
    s.spec.leftHandAnchor = modelData.leftHandAnchor;
    s.spec.magAnchor = modelData.magAnchor;
    s.spec.chargingHandleAnchor = modelData.chargingHandleAnchor;
    s.spec.adsFovDeg = modelData.adsFovDeg;
    if (modelData.hasCustomHipPose) {
        s.spec.hipPose = modelData.hipPose;
    }
    if (modelData.hasCustomAdsPose) {
        s.spec.adsPose = modelData.adsPose;
    }
    if (!modelData.displayName.empty()) {
        std::snprintf(s.nameBuf, sizeof(s.nameBuf), "%.20s", modelData.displayName.c_str());
    }
    s.fitTransform = modelData.fitTransform;
    s.hasExternalSkin = modelData.hasExternalRig && modelData.rig.hasExternalSkin;
    s.hasExternalNodeAnim = modelData.hasExternalNodeAnim || (modelData.hasExternalRig && modelData.rig.hasNodeAnimations);
    s.hasBuiltInArms = modelData.hasBuiltInArms;
    s.hasRootMotionAds = modelData.hasRootMotionAds;
    s.ikConfig = modelData.ikConfig;
    s.rootMotionNodeIndex = modelData.rootMotionNodeIndex;
    s.invRestRootNodeMatrix = (modelData.rootMotionNodeIndex >= 0)
        ? glm::inverse(modelData.restRootNodeMatrix)
        : glm::mat4(1.0f);
    if (modelData.hasExternalRig) {
        m_animators[slotIdx].setRig(modelData.rig);
        if (s.hasExternalNodeAnim && modelData.rig.hasClip[static_cast<size_t>(AnimClipState::Inspect)]) {
            const f32 clipDur = modelData.rig.clips[static_cast<size_t>(AnimClipState::Inspect)].durationSec;
            if (clipDur > 0.2f) {
                s.spec.inspectDurationSec = clipDur;
            }
        }
    } else {
        m_animators[slotIdx].setRig(SkeletalRig::buildUnifiedFpsWeaponRig(
            s.usesSmgInspectRig, s.spec.magAnchor, s.spec.leftHandAnchor, s.spec.rightHandAnchor, s.spec.chargingHandleAnchor));
    }
}

glm::mat4 WeaponViewmodel::attachedRootDeltaMatrix() const noexcept {
    const auto& s = m_slots[m_activeSlot];
    if (!s.hasExternalNodeAnim || s.rootMotionNodeIndex < 0) {
        return glm::mat4(1.0f);
    }
    const glm::mat4& animG = m_animators[m_activeSlot].nodeGlobalMatrix(s.rootMotionNodeIndex);
    return s.fitTransform * animG * s.invRestRootNodeMatrix * glm::inverse(s.fitTransform);
}

void WeaponViewmodel::configureArsenalSlot(u32 arsenalIdx, const WarzoneWeaponDef& def, const WeaponModelData& modelData) noexcept {
    if (arsenalIdx >= kSlotCount) {
        return;
    }
    applyArsenalDef(arsenalIdx, def);
    configureSlot(arsenalIdx, modelData);
    // Preserve authoritative Warzone ballistic ADS FOV (e.g. 22 deg for KATT-AMR 6x scope)
    m_slots[arsenalIdx].spec.adsFovDeg = def.adsFovDeg;
    std::snprintf(m_slots[arsenalIdx].nameBuf, sizeof(m_slots[arsenalIdx].nameBuf), "%.20s", def.displayName);
    if (arsenalIdx == m_activeSlot) {
        m_feelCtrl.setSpec(makeDrydockFeelSpec(def));
    }
}

void WeaponViewmodel::configureMasterArms(const MasterFpArmsData& armsData) noexcept {
    m_masterArms = armsData;
    m_leftAltTargetBlend = 0.0f;
    m_leftAltTargetMode = 0u;
    if (m_masterArms.valid) {
        m_masterArmsAnimator.setRig(m_masterArms.rig);
        m_masterArmsAnimator.recomputeFkAndSkinMatrices();
    }
}

void WeaponViewmodel::equipLoadoutWeapon(u32 loadoutSlot, WarzoneWeaponId id) noexcept {
    const u32 slot = (loadoutSlot < kLoadoutSlots) ? loadoutSlot : 0u;
    const u32 arsenalIdx = static_cast<u32>(id) < kSlotCount ? static_cast<u32>(id) : 0u;
    const u32 otherSlot = 1u - slot;
    // Prevent identical duplicate in both loadout slots by swapping if already in the other slot
    if (m_loadoutArsenal[otherSlot] == arsenalIdx) {
        m_loadoutArsenal[otherSlot] = m_loadoutArsenal[slot];
    }
    m_loadoutArsenal[slot] = arsenalIdx;

    // Ensure freshly equipped weapon has a full magazine ready for immediate combat
    auto& runtime = m_slots[arsenalIdx];
    runtime.magAmmo = runtime.spec.magCapacity;
    runtime.reserveAmmo = m_unlimitedReserve ? 999u : std::max(runtime.reserveAmmo, runtime.spec.startingReserve);

    if (slot == m_activeLoadoutIdx) {
        m_pendingLoadoutIdx = slot;
        m_pendingSlot = arsenalIdx;
        m_activeSlot = arsenalIdx;
        m_state = WeaponState::SwappingIn;
        m_swapTimer = 0.0f;
        m_reloadTimer = 0.0f;
        m_inspectTimer = 0.0f;
        m_barrelHeat = 0.0f;
        m_postShotSmokeTimer = 0.0f;
        m_lingerSmokeAccum = 0.0f;
        m_shotCounter = 0;
        m_weaponSwapTriggered = true;
        m_animators[m_activeSlot].interruptInspect(AnimClipState::Idle, 0.08f);
        m_posSpring.impulse({0.0f, 0.22f, -0.05f});
        m_rotSpring.impulse({-0.22f, 0.0f, 0.12f});
        m_feelCtrl.setSpec(makeDrydockFeelSpec(WarzoneArsenal::getByIndex(m_activeSlot)));
        m_feelCtrl.reset();
    }
}

void WeaponViewmodel::loadInspectNotetracksJson(u32 slotIdx, const std::string& jsonText) {
    if (slotIdx >= kSlotCount || jsonText.empty()) {
        return;
    }
    std::vector<FoleyNotetrackEvent> events;
    if (SkeletalAnimator::parseNotetracksJson(jsonText, events) && !events.empty()) {
        m_animators[slotIdx].applyNotetracks(AnimClipState::Inspect, events);
    }
}

void WeaponViewmodel::refillAllAmmo() noexcept {
    for (auto& s : m_slots) {
        s.magAmmo = s.spec.magCapacity;
        s.reserveAmmo = m_unlimitedReserve ? 999u : s.spec.startingReserve;
    }
    m_state = WeaponState::Ready;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_inspectDofBlend = 0.0f;
    m_swapTimer = 0.0f;
    m_barrelHeat = 0.0f;
    m_postShotSmokeTimer = 0.0f;
    m_lingerSmokeAccum = 0.0f;
    m_shotCounter = 0;
    m_emptyLockOpen = false;
    for (auto& anim : m_animators) {
        anim.interruptInspect(AnimClipState::Idle, 0.05f);
    }
}

void WeaponViewmodel::requestSwap(u32 targetLoadoutSlot) noexcept {
    if (targetLoadoutSlot >= kLoadoutSlots) {
        return;
    }
    const u32 targetArsenal = m_loadoutArsenal[targetLoadoutSlot];
    if (targetLoadoutSlot == m_activeLoadoutIdx && m_activeSlot == targetArsenal && !isSwapping()) {
        return;
    }
    if (isSwapping() && targetLoadoutSlot == m_pendingLoadoutIdx) {
        return;
    }
    m_pendingLoadoutIdx = targetLoadoutSlot;
    m_pendingSlot = targetArsenal;
    m_state = WeaponState::SwappingOut;
    m_swapTimer = 0.0f;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_weaponSwapTriggered = true;
    auto& anim = m_animators[m_activeSlot];
    if (anim.hasClip(AnimClipState::SwapOut)) {
        anim.transitionTo(AnimClipState::SwapOut, 0.08f, true);
    } else {
        anim.interruptInspect(AnimClipState::Idle, 0.10f);
    }
}

f32 WeaponViewmodel::sniperScopeBlend() const noexcept {
    if (!m_slots[m_activeSlot].hasSniperScopeOverlay || isReloading() || isSwapping() || isInspecting() || isPlating()) {
        return 0.0f;
    }
    return smoothStep01((m_adsBlend - 0.62f) / 0.34f);
}

bool WeaponViewmodel::beginPlateUp() noexcept {
    if (isSwapping() || isPlating()) {
        return false;
    }
    m_state = WeaponState::ArmorPlating;
    m_plateTimer = 0.0f;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_cuePlateInsertPlayed = false;
    m_animators[m_activeSlot].interruptInspect(AnimClipState::Idle, 0.12f);
    m_posSpring.impulse({-0.08f, -0.22f, 0.06f});
    m_rotSpring.impulse({-0.32f, 0.25f, 0.42f});
    return true;
}

void WeaponViewmodel::cancelPlateUp() noexcept {
    if (isPlating()) {
        m_state = WeaponState::Ready;
        m_plateTimer = 0.0f;
        m_posSpring.impulse({0.04f, 0.14f, -0.04f});
        m_rotSpring.impulse({0.18f, -0.14f, -0.22f});
    }
}

void WeaponViewmodel::beginReload(bool emptyReload) noexcept {
    auto& cur = m_slots[m_activeSlot];
    if ((!m_unlimitedReserve && cur.reserveAmmo == 0) || cur.magAmmo >= cur.spec.magCapacity || isReloading() || isSwapping()) {
        return;
    }
    m_state = emptyReload ? WeaponState::ReloadEmpty : WeaponState::ReloadTactical;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_reloadDuration = emptyReload ? cur.spec.reloadEmptySec : cur.spec.reloadTacticalSec;
    m_cueOutPlayed = false;
    m_cueInPlayed = false;
    m_cueBoltPlayed = false;
    auto& anim = m_animators[m_activeSlot];
    const AnimClipState relClip = emptyReload ? AnimClipState::ReloadEmpty : AnimClipState::ReloadTactical;
    if (anim.hasClip(relClip)) {
        anim.transitionTo(relClip, 0.10f, true);
        const f32 d = anim.currentClipDurationSec();
        if (d > 0.25f) {
            m_reloadDuration = d;
        }
    } else {
        const AnimClipState resolved = anim.resolveClip(relClip);
        if (resolved != AnimClipState::Idle && anim.hasClip(resolved)) {
            anim.transitionTo(resolved, 0.10f, true);
            const f32 d = anim.currentClipDurationSec();
            if (d > 0.25f) {
                m_reloadDuration = d;
            }
        } else {
            anim.interruptInspect(AnimClipState::Idle, 0.11f);
        }
    }
}

void WeaponViewmodel::beginInspect() noexcept {
    if (m_state != WeaponState::Ready) {
        return;
    }
    m_state = WeaponState::Inspecting;
    m_inspectTimer = 0.0f;
    m_inspectDuration = m_slots[m_activeSlot].spec.inspectDurationSec;
    m_inspectLiftTriggered = true;
    m_cueInspectMagOutPlayed = false;
    m_cueInspectMagInPlayed = false;
    m_cueInspectBoltPlayed = false;
    m_cueInspectSlapPlayed = false;
    m_cueInspectSettlePlayed = false;
    auto& anim = m_animators[m_activeSlot];
    anim.transitionTo(AnimClipState::Inspect, 0.12f, true);
    if (m_slots[m_activeSlot].hasExternalNodeAnim && anim.currentState() == AnimClipState::Inspect) {
        const f32 d = anim.currentClipDurationSec();
        if (d > 0.25f) {
            m_inspectDuration = d;
        }
    }
    if (!m_slots[m_activeSlot].hasExternalNodeAnim) {
        if (!m_slots[m_activeSlot].usesSmgInspectRig) {
            // Weighty tactical rifle / sniper / LMG lift
            m_posSpring.impulse({-0.07f, 0.14f, 0.09f});
            m_rotSpring.impulse({0.16f, -0.22f, -0.32f});
        } else {
            // Snappy agile CQB SMG / pistol raise
            m_posSpring.impulse({-0.09f, 0.17f, 0.12f});
            m_rotSpring.impulse({0.22f, -0.28f, -0.40f});
        }
    }
}

void WeaponViewmodel::update(f32 dt, const InputState& input, FpsController& fps) noexcept {
    dt = std::clamp(dt, 0.0001f, 0.05f);
    m_firedThisFrame = false;
    m_spawnShotSmokeThisFrame = false;
    m_dryFireTriggered = false;
    m_reloadMagOutTriggered = false;
    m_reloadMagInTriggered = false;
    m_reloadBoltTriggered = false;
    m_weaponSwapTriggered = false;
    m_inspectLiftTriggered = false;
    m_inspectBoltTriggered = false;
    m_inspectSlapTriggered = false;
    m_inspectSettleTriggered = false;
    m_plateInsertTriggered = false;

    m_shootBlur = std::max(0.0f, m_shootBlur - dt * 11.0f);
    m_muzzleFlash = std::max(0.0f, m_muzzleFlash - dt * 34.0f); // Crisp 1-2 frame peak flash at 60Hz
    m_recoilBloom = std::max(0.0f, m_recoilBloom - dt * 2.6f);
    m_boltCycle = std::max(0.0f, m_boltCycle - dt * 15.0f);
    m_triggerPull = std::max(0.0f, m_triggerPull - dt * 12.0f);
    m_barrelHeat = std::max(0.0f, m_barrelHeat - dt * 0.24f);
    m_postShotSmokeTimer = std::max(0.0f, m_postShotSmokeTimer - dt);

    if (fps.landedThisFrame()) {
        m_posSpring.impulse({0.0f, -0.45f, 0.08f});
        m_rotSpring.impulse({-0.55f, 0.0f, 0.25f});
    }

    // Handle Primary/Secondary loadout weapon swap (SWAP button or 1/2 keys)
    if (input.selectWeaponSlot >= 0 && input.selectWeaponSlot < static_cast<i32>(kLoadoutSlots)) {
        requestSwap(static_cast<u32>(input.selectWeaponSlot));
    } else if (input.swapWeaponPressed) {
        requestSwap((m_activeLoadoutIdx + 1u) % kLoadoutSlots);
    }

    // Smooth drop / raise weapon swap transition
    if (m_state == WeaponState::SwappingOut) {
        m_swapTimer += dt;
        if (m_swapTimer >= kSwapHalfDurationSec) {
            m_activeLoadoutIdx = m_pendingLoadoutIdx;
            m_activeSlot = m_pendingSlot;
            m_state = WeaponState::SwappingIn;
            m_swapTimer = 0.0f;
            m_fireCooldown = 0.08f;
            m_barrelHeat *= 0.25f;
            m_postShotSmokeTimer = 0.0f;
            m_lingerSmokeAccum = 0.0f;
            m_shotCounter = 0;
            m_posSpring.impulse({0.0f, 0.24f, -0.05f});
            m_rotSpring.impulse({-0.25f, 0.0f, 0.14f});
            if (m_animators[m_activeSlot].hasClip(AnimClipState::SwapIn)) {
                m_animators[m_activeSlot].transitionTo(AnimClipState::SwapIn, 0.08f, true);
            } else {
                m_animators[m_activeSlot].transitionTo(AnimClipState::Idle, 0.10f, true);
            }
        }
    } else if (m_state == WeaponState::SwappingIn) {
        m_swapTimer += dt;
        if (m_swapTimer >= kSwapHalfDurationSec) {
            m_state = WeaponState::Ready;
            m_swapTimer = 0.0f;
            m_animators[m_activeSlot].transitionTo(AnimClipState::Idle, 0.12f);
        }
    }

    auto& cur = m_slots[m_activeSlot];
    const WeaponSpec& spec = cur.spec;

    // 0-frame interruption if player fires, aims, reloads, or swaps during armor plating
    if (isPlating() &&
        (input.fireHeld || input.fireJustPressed || input.adsHeld ||
         input.reloadPressed || input.swapWeaponPressed || input.selectWeaponSlot >= 0)) {
        cancelPlateUp();
    }

    // 0-frame interruption if player fires, aims, reloads, swaps, sprints, or slides during inspection
    if (isInspecting() &&
        (input.fireHeld || input.fireJustPressed || input.adsHeld ||
         input.reloadPressed || input.swapWeaponPressed || input.selectWeaponSlot >= 0 ||
         fps.isSprinting() || fps.isSliding() || fps.isDiving() || fps.isMantling())) {
        m_state = WeaponState::Ready;
        m_inspectTimer = 0.0f;
        m_animators[m_activeSlot].interruptInspect(AnimClipState::Idle, 0.11f);
        m_posSpring.impulse({0.04f, -0.08f, -0.04f});
        m_rotSpring.impulse({-0.12f, 0.10f, 0.18f});
    }

    // Manual inspect request
    if (input.inspectPressed && m_state == WeaponState::Ready &&
        !input.adsHeld && !fps.isSprinting() && !fps.isSliding() && !input.fireHeld) {
        beginInspect();
    }

    // Manual reload request
    if (input.reloadPressed && !isReloading() && !isSwapping() &&
        cur.magAmmo < spec.magCapacity && (cur.reserveAmmo > 0 || m_unlimitedReserve)) {
        beginReload(cur.magAmmo == 0);
    }

    // Reload state machine progression + synchronized mechanical audio cues
    if (isReloading()) {
        m_reloadTimer += dt;
        const f32 p = reloadProgress();

        if (!m_cueOutPlayed && p >= 0.12f) {
            m_cueOutPlayed = true;
            m_reloadMagOutTriggered = true;
            m_posSpring.impulse({-0.06f, -0.18f, 0.04f});
            m_rotSpring.impulse({-0.25f, 0.15f, -0.20f});
        }
        if (!m_cueInPlayed && p >= 0.62f) {
            m_cueInPlayed = true;
            m_reloadMagInTriggered = true;
            m_posSpring.impulse({0.04f, 0.34f, -0.05f});
            m_rotSpring.impulse({0.42f, -0.12f, 0.18f});
        }
        if (m_state == WeaponState::ReloadEmpty && !m_cueBoltPlayed && p >= 0.78f) {
            m_cueBoltPlayed = true;
            m_reloadBoltTriggered = true;
            m_posSpring.impulse({-0.05f, -0.10f, 0.28f});
            m_rotSpring.impulse({0.35f, 0.18f, -0.25f});
        }

        if (m_reloadTimer >= m_reloadDuration) {
            if (m_unlimitedReserve) {
                cur.magAmmo = spec.magCapacity;
                cur.reserveAmmo = 999u;
            } else {
                const u32 needed = spec.magCapacity - cur.magAmmo;
                const u32 take = std::min(needed, cur.reserveAmmo);
                cur.magAmmo += take;
                cur.reserveAmmo -= take;
            }
            m_state = WeaponState::Ready;
            m_reloadTimer = 0.0f;
            const AnimClipState nextIdle = input.adsHeld ? AnimClipState::AdsIdle : AnimClipState::Idle;
            m_animators[m_activeSlot].transitionTo(nextIdle, 0.12f);
        }
    } else if (isInspecting()) {
        m_inspectTimer += dt;
        const f32 ip = inspectProgress();

        if (!cur.usesSmgInspectRig) {
            // ==================== RIFLE / SNIPER / LMG WARZONE INSPECTION CUES ====================
            // 1. STANAG Mag release & draw out for brass inspection
            if (!m_cueInspectMagOutPlayed && ip >= 0.18f) {
                m_cueInspectMagOutPlayed = true;
                m_reloadMagOutTriggered = true;
                m_posSpring.impulse({-0.04f, -0.14f, 0.03f});
                m_rotSpring.impulse({-0.18f, 0.10f, -0.14f});
                fps.addCameraKick(-0.014f, 0.008f, -0.020f);
            }
            // 2. Firm STANAG Mag seat tap
            if (!m_cueInspectMagInPlayed && ip >= 0.36f) {
                m_cueInspectMagInPlayed = true;
                m_reloadMagInTriggered = true;
                m_posSpring.impulse({0.03f, 0.28f, -0.04f});
                m_rotSpring.impulse({0.34f, -0.09f, 0.16f});
                fps.addCameraKick(0.026f, -0.010f, 0.026f);
            }
            // 3. Rear charging-handle chamber brass press-check
            if (!m_cueInspectBoltPlayed && ip >= 0.50f) {
                m_cueInspectBoltPlayed = true;
                m_inspectBoltTriggered = true;
                m_posSpring.impulse({-0.02f, -0.04f, 0.15f});
                m_rotSpring.impulse({0.14f, 0.10f, -0.16f});
                fps.addCameraKick(0.012f, 0.012f, -0.018f);
            }
            // 4. Support hand re-grip on handguard before tactical settle
            if (!m_cueInspectSettlePlayed && ip >= 0.84f) {
                m_cueInspectSettlePlayed = true;
                m_inspectSettleTriggered = true;
                m_posSpring.impulse({0.02f, -0.06f, -0.02f});
                m_rotSpring.impulse({-0.08f, 0.05f, 0.10f});
            }
        } else {
            // ==================== MP5-9MM WARZONE CQB INSPECTION + ICONIC HK SLAP ====================
            // 1. Curved 9mm mag rock-out
            if (!m_cueInspectMagOutPlayed && ip >= 0.16f) {
                m_cueInspectMagOutPlayed = true;
                m_reloadMagOutTriggered = true;
                m_posSpring.impulse({-0.03f, -0.15f, -0.03f});
                m_rotSpring.impulse({-0.20f, 0.08f, -0.15f});
                fps.addCameraKick(-0.012f, 0.008f, -0.018f);
            }
            // 2. Curved 9mm mag rock-in & paddle-latch lock
            if (!m_cueInspectMagInPlayed && ip >= 0.32f) {
                m_cueInspectMagInPlayed = true;
                m_reloadMagInTriggered = true;
                m_posSpring.impulse({0.03f, 0.29f, 0.03f});
                m_rotSpring.impulse({0.32f, -0.08f, 0.18f});
                fps.addCameraKick(0.024f, -0.008f, 0.024f);
            }
            // 3. Forward cocking handle pull & lock into notch
            if (!m_cueInspectBoltPlayed && ip >= 0.45f) {
                m_cueInspectBoltPlayed = true;
                m_inspectBoltTriggered = true;
                m_posSpring.impulse({-0.02f, 0.05f, 0.14f});
                m_rotSpring.impulse({0.14f, 0.09f, -0.15f});
                fps.addCameraKick(0.010f, 0.010f, -0.014f);
            }
            // 4. ICONIC OPEN-PALM MP5 HK SLAP!
            if (!m_cueInspectSlapPlayed && ip >= 0.60f) {
                m_cueInspectSlapPlayed = true;
                m_inspectSlapTriggered = true;
                m_posSpring.impulse({0.06f, -0.34f, -0.09f});
                m_rotSpring.impulse({-0.44f, 0.22f, 0.52f});
                fps.addCameraKick(-0.036f, 0.022f, 0.055f);
            }
            // 5. Crisp CQB forend re-grip settle
            if (!m_cueInspectSettlePlayed && ip >= 0.84f) {
                m_cueInspectSettlePlayed = true;
                m_inspectSettleTriggered = true;
                m_posSpring.impulse({0.02f, -0.05f, -0.02f});
                m_rotSpring.impulse({-0.08f, 0.06f, 0.10f});
            }
        }

        if (m_inspectTimer >= m_inspectDuration) {
            m_state = WeaponState::Ready;
            m_inspectTimer = 0.0f;
            m_animators[m_activeSlot].transitionTo(AnimClipState::Idle, 0.14f);
        }
    }

    // Advance Armor Plating state machine (single plate slide + chest slam)
    if (isPlating()) {
        m_plateTimer += dt;
        const f32 pp = plateProgress();
        if (!m_cuePlateInsertPlayed && pp >= 0.72f) {
            m_cuePlateInsertPlayed = true;
            m_plateInsertTriggered = true;
            m_posSpring.impulse({0.02f, 0.28f, -0.05f});
            m_rotSpring.impulse({0.36f, -0.10f, -0.25f});
            fps.addCameraKick(0.035f, -0.012f, 0.032f);
        }
        if (m_plateTimer >= kPlateDurationSec) {
            m_state = WeaponState::Ready;
            m_plateTimer = 0.0f;
        }
    }

    // Subtle continuous breathing phase for idle life even when standing still
    m_breathPhase += dt * (input.adsHeld ? 1.55f : 2.15f);
    if (m_breathPhase > 62.831853f) {
        m_breathPhase -= 62.831853f;
    }

    // ADS, tactical sprint, omni-sprint, slide, and dive/mantle pose blends
    const f32 targetAds = (input.adsHeld && !isReloading() && !isSwapping() && !isInspecting() && !isPlating() && !fps.isSprinting()) ? 1.0f : 0.0f;
    m_adsBlend = glm::mix(m_adsBlend, targetAds, 1.0f - std::exp(-16.0f * dt));
    const bool adsTargetNow = (targetAds > 0.5f);

    const f32 targetSprint = (fps.isSprinting() && !fps.isTacSprinting() && !isReloading() && !isSwapping() && !isInspecting() && !isPlating()) ? 1.0f : 0.0f;
    m_sprintBlend = glm::mix(m_sprintBlend, targetSprint, 1.0f - std::exp(-12.0f * dt));

    const f32 targetTacSprint = (fps.isTacSprinting() && !isReloading() && !isSwapping() && !isInspecting() && !isPlating()) ? 1.0f : 0.0f;
    m_tacSprintBlend = glm::mix(m_tacSprintBlend, targetTacSprint, 1.0f - std::exp(-13.0f * dt));

    const f32 targetSlide = (fps.isSliding() && !input.adsHeld && !isReloading() && !isSwapping() && !isInspecting() && !isPlating()) ? 1.0f : 0.0f;
    m_slideBlend = glm::mix(m_slideBlend, targetSlide, 1.0f - std::exp(-12.0f * dt));

    const f32 targetDiveMantle = ((fps.isDiving() || fps.isMantling()) && !isSwapping()) ? 1.0f : 0.0f;
    m_diveMantleBlend = glm::mix(m_diveMantleBlend, targetDiveMantle, 1.0f - std::exp(-14.0f * dt));

    m_plateBlend = glm::mix(m_plateBlend, isPlating() ? 1.0f : 0.0f, 1.0f - std::exp(-14.0f * dt));

    // Look inertia sway + Figure-8 movement bob + breathing sway
    const f32 swayScale = glm::mix(1.0f, 0.20f, m_adsBlend);
    const f32 breathScale = glm::mix(1.0f, 0.22f, m_adsBlend);
    const f32 breathX = std::sin(m_breathPhase * 0.5f) * 0.0014f * breathScale;
    const f32 breathY = std::sin(m_breathPhase) * 0.0018f * breathScale;
    m_swayX = glm::mix(m_swayX, std::clamp(-input.lookDeltaX * 1.45f * swayScale, -0.042f, 0.042f) + breathX, 1.0f - std::exp(-14.0f * dt));
    m_swayY = glm::mix(m_swayY, std::clamp(-input.lookDeltaY * 1.45f * swayScale, -0.042f, 0.042f) + breathY, 1.0f - std::exp(-14.0f * dt));

    const f32 phase = fps.walkCyclePhase();
    const f32 bobAmp = fps.speedNormalized() * glm::mix(1.0f, 0.18f, m_adsBlend) * (1.0f - m_slideBlend * 0.7f);
    const f32 targetBobX = std::sin(phase) * 0.011f * bobAmp;
    const f32 targetBobY = -std::abs(std::cos(phase)) * 0.010f * bobAmp;
    m_bobX = glm::mix(m_bobX, targetBobX, 1.0f - std::exp(-16.0f * dt));
    m_bobY = glm::mix(m_bobY, targetBobY, 1.0f - std::exp(-16.0f * dt));

    // Firing (respects FullAuto vs SemiAuto / BoltAction / PumpAction) + Warzone smoke throttling
    m_fireCooldown = std::max(0.0f, m_fireCooldown - dt);
    if (!isReloading() && !isSwapping() && !isPlating()) {
        const bool triggerPulled = (cur.fireMode == WeaponFireMode::FullAuto)
            ? (input.fireHeld || input.fireJustPressed)
            : input.fireJustPressed;
        if (triggerPulled && m_fireCooldown <= 0.0f) {
            if (cur.magAmmo > 0) {
                --cur.magAmmo;
                ++m_shotCounter;
                m_state = WeaponState::Firing;
                m_inspectTimer = 0.0f;
                m_fireCooldown = spec.fireIntervalSec;
                m_muzzleFlash = 1.0f;
                m_shootBlur = 0.72f * spec.recoilPosScale;
                m_recoilBloom = std::min(1.0f, m_recoilBloom + spec.bloomPerShot);
                m_boltCycle = 1.0f;
                m_triggerPull = 1.0f;
                m_firedThisFrame = true;

                // Restart Fire/AdsFire clip from frame 0 on every shot trigger
                auto& anim = m_animators[m_activeSlot];
                const AnimClipState fireClip = (adsTargetNow && anim.hasClip(AnimClipState::AdsFire))
                    ? AnimClipState::AdsFire
                    : AnimClipState::Fire;
                if (anim.hasClip(fireClip)) {
                    anim.transitionTo(fireClip, 0.05f, true);
                }

                // Warzone PC calibrated gunsmoke on every shot (ADS shifts & thins plume out of sightline)
                m_spawnShotSmokeThisFrame = true;

                // Barrel heat builds gradually during sustained automatic fire; thin heat wisps only after 5+ consecutive rounds
                m_barrelHeat = std::min(1.0f, m_barrelHeat + 0.11f);
                m_postShotSmokeTimer = std::max(m_postShotSmokeTimer, (m_barrelHeat > 0.55f) ? 1.45f : 0.45f);

                const f32 adsMult = glm::mix(1.0f, 0.48f, m_adsBlend);
                const f32 rSide = nextSignedRand(m_rngState);
                const f32 rYaw = nextSignedRand(m_rngState);
                const f32 rRoll = nextSignedRand(m_rngState);

                m_feelCtrl.triggerShot(rSide);

                m_posSpring.impulse(glm::vec3(rSide * 0.14f, 0.18f, 1.12f) * (adsMult * spec.recoilPosScale));
                m_rotSpring.impulse(glm::vec3(1.06f, rYaw * 0.52f, rRoll * 0.72f) * (adsMult * spec.recoilRotScale));

                fps.addCameraKick(0.125f * adsMult * spec.cameraKickScale,
                                  rYaw * 0.052f * adsMult * spec.cameraKickScale,
                                  rRoll * 0.13f * adsMult * spec.cameraKickScale);
                fps.notifyWeaponFired(adsMult * spec.cameraKickScale);
            } else if (input.fireJustPressed) {
                m_dryFireTriggered = true;
                m_fireCooldown = 0.25f;
                if (m_animators[m_activeSlot].hasClip(AnimClipState::DryFire)) {
                    m_animators[m_activeSlot].transitionTo(AnimClipState::DryFire, 0.06f, true);
                }
                m_posSpring.impulse({0.0f, -0.06f, 0.08f});
                if (cur.reserveAmmo > 0 || m_unlimitedReserve) {
                    beginReload(true);
                }
            } else if (!isInspecting()) {
                m_state = WeaponState::Ready;
            }
        } else if (!input.fireHeld && !isInspecting()) {
            m_state = WeaponState::Ready;
            if (m_fireCooldown <= 0.0f && m_barrelHeat < 0.15f) {
                m_shotCounter = 0;
            }
        }
    }

    // Autonomous glTF locomotion / ADS / Idle clip transitions when Ready or returning after non-looping one-shot
    {
        auto& anim = m_animators[m_activeSlot];
        const AnimClipState st = anim.currentState();
        const bool fireJustEnded = ((st == AnimClipState::Fire || st == AnimClipState::AdsFire ||
                                     st == AnimClipState::DryFire || st == AnimClipState::SwapIn) &&
                                    anim.clipFinished());
        const bool aimOneShotEnded = ((st == AnimClipState::AimIn || st == AnimClipState::AimOut) && anim.clipFinished());

        if (m_state == WeaponState::Ready || fireJustEnded) {
            if (adsTargetNow && !m_prevAdsTarget && anim.hasClip(AnimClipState::AimIn)) {
                anim.transitionTo(AnimClipState::AimIn, 0.09f, true);
            } else if (!adsTargetNow && m_prevAdsTarget && anim.hasClip(AnimClipState::AimOut)) {
                anim.transitionTo(AnimClipState::AimOut, 0.09f, true);
            } else if ((st != AnimClipState::AimIn && st != AnimClipState::AimOut) || aimOneShotEnded || fireJustEnded) {
                if (adsTargetNow && anim.hasClip(AnimClipState::AdsIdle)) {
                    if (st != AnimClipState::AdsIdle) {
                        anim.transitionTo(AnimClipState::AdsIdle, 0.11f);
                    }
                } else if ((fps.isSprinting() || fps.isTacSprinting()) && anim.hasClip(AnimClipState::Sprint)) {
                    if (st != AnimClipState::Sprint) {
                        anim.transitionTo(AnimClipState::Sprint, 0.12f);
                    }
                } else if (fps.speedNormalized() > ((st == AnimClipState::Walk) ? 0.25f : 0.40f) &&
                           anim.hasClip(AnimClipState::Walk)) {
                    if (st != AnimClipState::Walk) {
                        anim.transitionTo(AnimClipState::Walk, 0.12f);
                    }
                } else if (st != AnimClipState::Idle && (st != AnimClipState::Fire || fireJustEnded) &&
                           (st != AnimClipState::AdsFire || fireJustEnded) &&
                           (st != AnimClipState::DryFire || fireJustEnded)) {
                    anim.transitionTo(AnimClipState::Idle, 0.12f);
                }
            }
        }
    }
    m_prevAdsTarget = adsTargetNow;

    m_emptyLockOpen = (cur.magAmmo == 0u);

    // Smooth Inspect Depth-of-Field blur envelope (fast cut on combat interrupt)
    const f32 targetDof = isInspecting() ? 1.0f : 0.0f;
    const f32 dofRate = isInspecting() ? 9.0f : 18.0f;
    m_inspectDofBlend = glm::mix(m_inspectDofBlend, targetDof, 1.0f - std::exp(-dofRate * dt));

    // Step unified skeletal animation state machine & apply dedicated tag_camera bone motion
    m_animators[m_activeSlot].update(dt);
    const CameraBoneDelta& camD = m_animators[m_activeSlot].cameraBoneDelta();
    fps.setCameraBoneDelta(camD.eulerRad, camD.posOffset);

    // Step drydock7 spring-damper WeaponFeelController for coastal recoil, ADS, & tactical sprint curves
    drydock7::WeaponFeelInput feelIn{};
    feelIn.moveSpeed01 = fps.speedNormalized();
    feelIn.strafeInput = std::clamp(input.moveX, -1.0f, 1.0f);
    feelIn.lookDeltaX = glm::degrees(input.lookDeltaX);
    feelIn.lookDeltaY = glm::degrees(input.lookDeltaY);
    feelIn.adsHeld = (targetAds > 0.5f);
    feelIn.sprintHeld = fps.isSprinting() || fps.isTacSprinting();
    feelIn.grounded = fps.isGrounded();
    feelIn.crouching = fps.isCrouching();
    m_feelOut = m_feelCtrl.update(dt, feelIn);

    m_posSpring.step(dt, spec.springStiffness, spec.springDamping);
    m_rotSpring.step(dt, spec.springStiffness * 0.92f, spec.springDamping * 0.90f);

    // Solve Two-Bone IK & procedural finger curls for the unified Master FP Arms AFTER weapon recoil/animations settle
    if (m_masterArms.valid) {
        updateMasterArmsIK(dt, input, fps);
    }
}

bool WeaponViewmodel::sampleLingeringSmoke(f32 dt, u32& outCount, f32& outHeat) noexcept {
    outCount = 0;
    outHeat = 0.0f;
    // Authentic Warzone behavior: ONLY emit a subtle thin heat wisp after sustained bursts (5+ shots)
    // and suppress lingering haze while ADSing so reticle visibility stays 100% crisp.
    if (m_postShotSmokeTimer <= 0.0f || m_barrelHeat <= 0.56f || isSwapping() || m_adsBlend > 0.45f) {
        m_lingerSmokeAccum = 0.0f;
        return false;
    }

    const f32 rateHz = 3.2f + 2.8f * std::clamp((m_barrelHeat - 0.56f) / 0.44f, 0.0f, 1.0f);
    m_lingerSmokeAccum += std::clamp(dt, 0.0f, 0.05f) * rateHz;
    if (m_lingerSmokeAccum >= 1.0f) {
        outCount = 1u;
        m_lingerSmokeAccum -= 1.0f;
        outHeat = std::clamp((m_barrelHeat - 0.50f) * 1.15f, 0.15f, 0.55f);
        return true;
    }
    return false;
}

f32 WeaponViewmodel::reloadProgress() const noexcept {
    if (!isReloading() || m_reloadDuration <= 1e-4f) {
        return 0.0f;
    }
    return std::clamp(m_reloadTimer / m_reloadDuration, 0.0f, 1.0f);
}

f32 WeaponViewmodel::inspectProgress() const noexcept {
    if (!isInspecting() || m_inspectDuration <= 1e-4f) {
        return 0.0f;
    }
    return std::clamp(m_inspectTimer / m_inspectDuration, 0.0f, 1.0f);
}

f32 WeaponViewmodel::plateProgress() const noexcept {
    if (!isPlating()) {
        return 0.0f;
    }
    return std::clamp(m_plateTimer / kPlateDurationSec, 0.0f, 1.0f);
}

glm::mat4 WeaponViewmodel::weaponRootCameraLocal(const FpsController& fps) const noexcept {
    const auto& slotRt = m_slots[m_activeSlot];
    const WeaponSpec& spec = slotRt.spec;
    const AnimClipState activeClip = m_animators[m_activeSlot].currentState();
    const bool clipDrivesAds = slotRt.hasRootMotionAds &&
        (activeClip == AnimClipState::AdsIdle || activeClip == AnimClipState::AdsFire ||
         activeClip == AnimClipState::AimIn || activeClip == AnimClipState::AimOut);
    const f32 effectiveAds = clipDrivesAds ? 0.0f : m_adsBlend;
    glm::vec3 localPos = glm::mix(spec.hipPose, spec.adsPose, effectiveAds);
    const f32 feelRestZ = drydock7::lerpf(m_feelCtrl.spec().hipOffset.z, m_feelCtrl.spec().adsOffset.z, m_feelOut.adsBlend);
    const f32 feelZKick = std::clamp(m_feelOut.viewmodelPosition.z - feelRestZ, -0.02f, 0.08f);
    localPos.x += m_swayX * 0.35f + m_bobX + m_posSpring.value.x;
    localPos.y += m_swayY * 0.35f + m_bobY + m_posSpring.value.y;
    localPos.z += m_posSpring.value.z + feelZKick * 0.65f;

    localPos += glm::vec3(-0.045f, -0.045f, 0.03f) * m_sprintBlend;
    localPos += glm::vec3(-0.085f, 0.035f, 0.075f) * m_tacSprintBlend;
    localPos += glm::vec3(-0.040f, -0.145f, 0.095f) * m_diveMantleBlend;

    f32 yawRad = m_rotSpring.value.y - m_swayX * 0.45f
        + glm::radians(30.0f) * m_sprintBlend
        + glm::radians(26.0f) * m_tacSprintBlend
        + glm::radians(18.0f) * m_diveMantleBlend;
    f32 pitchRad = m_rotSpring.value.x + m_swayY * 0.45f
        + glm::radians(-14.0f) * m_sprintBlend
        + glm::radians(46.0f) * m_tacSprintBlend
        + glm::radians(-34.0f) * m_diveMantleBlend;
    f32 rollRad = m_rotSpring.value.z
        + glm::radians(-14.0f) * m_sprintBlend
        + glm::radians(-26.0f) * m_tacSprintBlend
        + glm::radians(-18.0f) * m_slideBlend
        + glm::radians(24.0f) * m_diveMantleBlend;

    if (m_plateBlend > 0.001f) {
        const f32 p = plateProgress();
        const f32 lift = smoothBell(p, 0.55f, 0.85f);
        localPos += glm::vec3(-0.14f, -0.24f + 0.06f * lift, 0.12f) * m_plateBlend;
        pitchRad += glm::radians(-42.0f + 12.0f * lift) * m_plateBlend;
        yawRad += glm::radians(36.0f) * m_plateBlend;
        rollRad += glm::radians(28.0f) * m_plateBlend;
    }

    if (isSwapping()) {
        const f32 t = std::clamp(m_swapTimer / kSwapHalfDurationSec, 0.0f, 1.0f);
        const f32 drop = (m_state == WeaponState::SwappingOut) ? smoothStep01(t) : (1.0f - smoothStep01(t));
        localPos += glm::vec3(0.05f * drop, -0.26f * drop, 0.08f * drop);
        pitchRad += glm::radians(-38.0f) * drop;
        rollRad += glm::radians(16.0f) * drop;
    }

    const auto& anim = m_animators[m_activeSlot];
    const bool extReloading = slotRt.hasExternalNodeAnim &&
        (anim.currentState() == AnimClipState::ReloadTactical || anim.currentState() == AnimClipState::ReloadEmpty);
    const bool extInspecting = slotRt.hasExternalNodeAnim && (anim.currentState() == AnimClipState::Inspect);
    if (isReloading() && !extReloading) {
        const f32 p = reloadProgress();
        const f32 tiltEnvelope = smoothBell(p, 0.0f, 0.92f);
        const f32 slamBump = smoothBell(p, 0.56f, 0.72f);
        const f32 boltRack = (m_state == WeaponState::ReloadEmpty) ? smoothBell(p, 0.72f, 0.94f) : 0.0f;

        localPos += glm::vec3(-0.035f, -0.055f + 0.022f * slamBump - 0.015f * boltRack, 0.045f + 0.025f * boltRack) * tiltEnvelope;
        rollRad += glm::radians(28.0f) * tiltEnvelope - glm::radians(10.0f) * boltRack;
        pitchRad += glm::radians(16.0f) * tiltEnvelope + glm::radians(6.0f) * slamBump;
        yawRad += glm::radians(18.0f) * tiltEnvelope;
    } else if (isInspecting() && !extInspecting) {
        const f32 p = inspectProgress();
        struct Kf { f32 t; glm::vec3 pos; glm::vec3 deg; };
        static constexpr Kf kRifleFrames[] = {
            {0.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}},
            {0.11f, {-0.058f,  0.030f,  0.062f}, {  9.0f, -34.0f, -28.0f}},
            {0.20f, {-0.052f,  0.042f,  0.068f}, { 16.0f, -26.0f, -36.0f}},
            {0.30f, {-0.046f,  0.048f,  0.072f}, { 18.0f, -20.0f, -32.0f}},
            {0.38f, {-0.054f,  0.038f,  0.064f}, { 13.0f, -28.0f, -30.0f}},
            {0.48f, {-0.028f,  0.026f,  0.058f}, { 10.0f,  34.0f,  36.0f}},
            {0.58f, {-0.024f,  0.028f,  0.062f}, { 12.0f,  38.0f,  40.0f}},
            {0.67f, {-0.034f,  0.024f,  0.054f}, {  8.0f,  26.0f,  28.0f}},
            {0.78f, {-0.056f,  0.018f,  0.044f}, {-13.0f, -18.0f,  12.0f}},
            {0.89f, {-0.024f,  0.008f,  0.018f}, { -4.0f,  -7.0f,   4.0f}},
            {1.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}},
        };
        static constexpr Kf kSmgFrames[] = {
            {0.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}},
            {0.10f, {-0.048f,  0.024f,  0.074f}, {  7.0f, -30.0f, -24.0f}},
            {0.18f, {-0.044f,  0.038f,  0.078f}, { 15.0f, -22.0f, -30.0f}},
            {0.26f, {-0.038f,  0.044f,  0.082f}, { 18.0f, -16.0f, -26.0f}},
            {0.34f, {-0.048f,  0.034f,  0.074f}, { 12.0f, -26.0f, -28.0f}},
            {0.44f, {-0.064f,  0.026f,  0.080f}, { 14.0f, -44.0f, -34.0f}},
            {0.55f, {-0.068f,  0.030f,  0.084f}, { 16.0f, -46.0f, -38.0f}},
            {0.63f, {-0.056f,  0.012f,  0.070f}, {  4.0f, -32.0f, -16.0f}},
            {0.75f, {-0.022f,  0.022f,  0.060f}, {  8.0f,  36.0f,  32.0f}},
            {0.87f, {-0.016f,  0.010f,  0.024f}, {  2.0f,   8.0f,   8.0f}},
            {1.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}},
        };
        const bool useSmgFrames = m_slots[m_activeSlot].usesSmgInspectRig;
        const Kf* frames = !useSmgFrames ? kRifleFrames : kSmgFrames;
        const size_t kNum = !useSmgFrames
            ? (sizeof(kRifleFrames) / sizeof(kRifleFrames[0]))
            : (sizeof(kSmgFrames) / sizeof(kSmgFrames[0]));
        size_t i1 = 0;
        for (size_t i = 0; i + 1 < kNum; ++i) {
            if (p <= frames[i + 1].t) { i1 = i; break; }
            i1 = i;
        }
        const size_t i0 = (i1 > 0) ? (i1 - 1) : 0;
        const size_t i2 = std::min(i1 + 1, kNum - 1);
        const size_t i3 = std::min(i1 + 2, kNum - 1);
        const f32 span = std::max(frames[i2].t - frames[i1].t, 1e-4f);
        const f32 u = smoothStep01((p - frames[i1].t) / span);
        auto catmull = [](const glm::vec3& p0, const glm::vec3& p1,
                          const glm::vec3& p2, const glm::vec3& p3, f32 t) noexcept -> glm::vec3 {
            const f32 t2 = t * t;
            const f32 t3 = t2 * t;
            const glm::vec3 m1 = (p2 - p0) * 0.35f;
            const glm::vec3 m2 = (p3 - p1) * 0.35f;
            return (2.0f * t3 - 3.0f * t2 + 1.0f) * p1 +
                   (t3 - 2.0f * t2 + t) * m1 +
                   (-2.0f * t3 + 3.0f * t2) * p2 +
                   (t3 - t2) * m2;
        };
        glm::vec3 insPos = catmull(frames[i0].pos, frames[i1].pos, frames[i2].pos, frames[i3].pos, u);
        glm::vec3 insDeg = catmull(frames[i0].deg, frames[i1].deg, frames[i2].deg, frames[i3].deg, u);
        const f32 breathEnv = smoothBell(p, 0.04f, 0.96f);
        insPos.y += std::sin(m_inspectTimer * 2.4f) * 0.0028f * breathEnv;
        insDeg.z += std::cos(m_inspectTimer * 1.9f) * 0.85f * breathEnv;
        localPos += insPos;
        pitchRad += glm::radians(insDeg.x);
        yawRad += glm::radians(insDeg.y);
        rollRad += glm::radians(insDeg.z);
    }

    glm::mat4 root(1.0f);
    root = glm::translate(root, localPos);
    root = glm::rotate(root, yawRad, {0.0f, 1.0f, 0.0f});
    root = glm::rotate(root, pitchRad, {1.0f, 0.0f, 0.0f});
    root = glm::rotate(root, rollRad, {0.0f, 0.0f, 1.0f});
    (void)fps;
    return root;
}

void WeaponViewmodel::updateMasterArmsIK(f32 dt, const InputState& /*input*/, const FpsController& fps) noexcept {
    if (!m_masterArms.valid) {
        return;
    }
    const auto& slotRt = m_slots[m_activeSlot];
    const auto& cfg = slotRt.ikConfig;
    const auto& anim = m_animators[m_activeSlot];
    const glm::mat4 weaponCamLocal = weaponRootCameraLocal(fps);
    const glm::mat4 fitM = slotRt.fitTransform;

    auto extractBasisQuat = [](const glm::mat4& m) noexcept -> glm::quat {
        glm::vec3 x = glm::vec3(m[0]);
        glm::vec3 y = glm::vec3(m[1]);
        glm::vec3 z = glm::vec3(m[2]);
        if (glm::length(x) < 1e-6f || glm::length(y) < 1e-6f || glm::length(z) < 1e-6f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        x = glm::normalize(x);
        y = glm::normalize(y - x * glm::dot(y, x));
        z = glm::normalize(glm::cross(x, y));
        if (glm::dot(z, glm::vec3(m[2])) < 0.0f) z = -z;
        return glm::normalize(glm::quat_cast(glm::mat3(x, y, z)));
    };
    auto eulerDegToQuat = [](const glm::vec3& deg) noexcept -> glm::quat {
        return glm::quat(glm::radians(deg));
    };
    // Mixamo RightHand grip basis: palm (-X) faces LEFT & forward into back-right of pistol grip, Z = thumb UP & left, Y = fingers wrap left around grip
    auto makeRightPistolHandRot = [&]() noexcept -> glm::quat {
        glm::vec3 xCol = glm::normalize(glm::vec3( 0.88f, -0.05f,  0.47f));
        glm::vec3 zCol = glm::normalize(glm::vec3(-0.25f,  0.94f,  0.22f));
        glm::vec3 yCol = glm::normalize(glm::cross(zCol, xCol));
        zCol = glm::normalize(glm::cross(xCol, yCol));
        return glm::normalize(glm::quat_cast(glm::mat3(xCol, yCol, zCol)));
    };
    // Mixamo LeftHand basis: under-barrel handguard grip keeps palm UP-RIGHT & fingers below sight line (zero crosshair occlusion); vertical/mag grips cup right
    auto makeLeftHandguardRot = [&](bool verticalMag) noexcept -> glm::quat {
        glm::vec3 xCol = verticalMag
            ? glm::normalize(glm::vec3(-0.88f, -0.44f, -0.18f))
            : glm::normalize(glm::vec3(-0.55f, -0.82f, -0.15f));
        glm::vec3 zCol = verticalMag
            ? glm::normalize(glm::vec3( 0.18f,  0.06f,  0.98f))
            : glm::normalize(glm::vec3( 0.15f, -0.18f,  0.97f));
        glm::vec3 yCol = glm::normalize(glm::cross(zCol, xCol));
        zCol = glm::normalize(glm::cross(xCol, yCol));
        return glm::normalize(glm::quat_cast(glm::mat3(xCol, yCol, zCol)));
    };

    glm::vec3 rPosCam(0.12f, -0.20f, -0.34f);
    glm::quat rRotCam = makeRightPistolHandRot();
    glm::vec3 lPosCam(-0.04f, -0.15f, -0.50f);
    glm::quat lRotCam = makeLeftHandguardRot(false);

    bool useAltLeftMode = false;
    u8 desiredAltMode = 0u; // 0 = handguard, 1 = mag, 2 = bolt
    if (cfg.mode == HandIkMode::GhostBones &&
        cfg.ghostRightHandNode >= 0 && cfg.ghostLeftHandNode >= 0) {
        const glm::mat4 mR = weaponCamLocal * fitM * anim.nodeGlobalMatrix(cfg.ghostRightHandNode);
        const glm::mat4 mL = weaponCamLocal * fitM * anim.nodeGlobalMatrix(cfg.ghostLeftHandNode);
        const glm::quat baseRRot = extractBasisQuat(mR);
        const glm::quat baseLRot = extractBasisQuat(mL);
        rPosCam = glm::vec3(mR[3]) + baseRRot * cfg.rightPosOffset;
        lPosCam = glm::vec3(mL[3]) + baseLRot * cfg.leftPosOffset;
        rRotCam = glm::normalize(baseRRot * eulerDegToQuat(cfg.rightRotDegOffset));
        lRotCam = glm::normalize(baseLRot * eulerDegToQuat(cfg.leftRotDegOffset));

        // Detect active reload/inspect phase purely for LeftHand finger-curl preset blending
        if (isReloading()) {
            const f32 p = reloadProgress();
            useAltLeftMode = (p >= 0.12f && p <= 0.72f);
        } else if (isInspecting()) {
            const f32 ip = inspectProgress();
            useAltLeftMode = (ip >= 0.15f && ip <= 0.68f);
        }
        m_leftAltTargetBlend = glm::mix(m_leftAltTargetBlend, useAltLeftMode ? 1.0f : 0.0f, 1.0f - std::exp(-18.0f * dt));
    } else {
        // Mode B ("sockets"): lock RightHand onto rootNode grip, LeftHand onto handguard/support,
        // and smoothly blend LeftHand (0.10s lerp) to animated PIV_Magazine / PIV_ChargingHandle during Reload & Inspect.
        const glm::mat4 gunRootM = weaponCamLocal * fitM *
            ((cfg.socketRootNode >= 0) ? anim.nodeGlobalMatrix(cfg.socketRootNode) : glm::mat4(1.0f));
        const glm::quat gunRot = extractBasisQuat(gunRootM);
        rPosCam = glm::vec3(gunRootM * glm::vec4(cfg.rightPosOffset, 1.0f));
        rRotCam = glm::normalize(gunRot * makeRightPistolHandRot() * eulerDegToQuat(cfg.rightRotDegOffset));

        const glm::vec3 baseLPos = glm::vec3(gunRootM * glm::vec4(cfg.leftPosOffset, 1.0f));
        const glm::quat baseLRot = glm::normalize(gunRot * makeLeftHandguardRot(cfg.leftFingerPreset == FingerCurlPreset::PistolSupport) * eulerDegToQuat(cfg.leftRotDegOffset));

        if (isReloading() && cfg.socketMagNode >= 0) {
            const f32 p = reloadProgress();
            if (p >= 0.10f && p <= 0.68f) {
                desiredAltMode = 1u;
            } else if (m_state == WeaponState::ReloadEmpty && p >= 0.72f && p <= 0.94f && cfg.socketBoltNode >= 0) {
                desiredAltMode = 2u;
            }
        } else if (isInspecting()) {
            const f32 ip = inspectProgress();
            if (ip >= 0.15f && ip <= 0.36f && cfg.socketMagNode >= 0) {
                desiredAltMode = 1u;
            } else if (ip >= 0.43f && ip <= 0.67f && cfg.socketBoltNode >= 0) {
                desiredAltMode = 2u;
            }
        }
        if (desiredAltMode != 0u) {
            m_leftAltTargetMode = desiredAltMode;
        }
        const f32 blendRate = 1.0f - std::exp(-18.0f * dt); // ~0.10s smooth crossfade
        m_leftAltTargetBlend = glm::mix(m_leftAltTargetBlend, (desiredAltMode != 0u) ? 1.0f : 0.0f, blendRate);

        glm::vec3 altPos = baseLPos;
        glm::quat altRot = baseLRot;
        if (m_leftAltTargetBlend > 0.005f) {
            if (m_leftAltTargetMode == 1u && cfg.socketMagNode >= 0) {
                const glm::mat4 magM = weaponCamLocal * fitM * anim.nodeGlobalMatrix(cfg.socketMagNode);
                const glm::quat mq = extractBasisQuat(magM);
                altPos = glm::vec3(magM * glm::vec4(cfg.magGrabPosOffset, 1.0f));
                altRot = glm::normalize(mq * makeLeftHandguardRot(true) * eulerDegToQuat(cfg.magGrabRotDegOffset));
            } else if (m_leftAltTargetMode == 2u && cfg.socketBoltNode >= 0) {
                const glm::mat4 boltM = weaponCamLocal * fitM * anim.nodeGlobalMatrix(cfg.socketBoltNode);
                const glm::quat bq = extractBasisQuat(boltM);
                altPos = glm::vec3(boltM * glm::vec4(cfg.boltGrabPosOffset, 1.0f));
                altRot = glm::normalize(bq * makeLeftHandguardRot(true) * eulerDegToQuat(cfg.boltGrabRotDegOffset));
            }
        }
        lPosCam = glm::mix(baseLPos, altPos, m_leftAltTargetBlend);
        const glm::quat adjAlt = (glm::dot(baseLRot, altRot) < 0.0f) ? -altRot : altRot;
        lRotCam = glm::normalize(glm::slerp(baseLRot, adjAlt, m_leftAltTargetBlend));
    }

    // Transform camera-space targets & natural down/outward elbow pole hints into master_fp_arms armature space
    const glm::mat4 invArmsBase = glm::inverse(m_masterArms.armatureToViewmodel);
    const glm::quat invArmsRot = extractBasisQuat(invArmsBase);

    const glm::vec3 rPoleCam( 0.34f, -0.44f,  0.08f);
    const glm::vec3 lPoleCam(-0.44f, -0.34f,  0.05f);

    const glm::vec3 rPosArm  = glm::vec3(invArmsBase * glm::vec4(rPosCam, 1.0f));
    const glm::quat rRotArm  = glm::normalize(invArmsRot * rRotCam);
    const glm::vec3 rPoleArm = glm::vec3(invArmsBase * glm::vec4(rPoleCam, 1.0f));

    const glm::vec3 lPosArm  = glm::vec3(invArmsBase * glm::vec4(lPosCam, 1.0f));
    const glm::quat lRotArm  = glm::normalize(invArmsRot * lRotCam);
    const glm::vec3 lPoleArm = glm::vec3(invArmsBase * glm::vec4(lPoleCam, 1.0f));

    m_lastRightIk = TwoBoneIK::solveArm(m_masterArmsAnimator, m_masterArms.rightArm, rPosArm, rRotArm, rPoleArm, 1.0f);
    m_lastLeftIk  = TwoBoneIK::solveArm(m_masterArmsAnimator, m_masterArms.leftArm,  lPosArm, lRotArm, lPoleArm, 1.0f);

    TwoBoneIK::applyFingerCurlPreset(
        m_masterArmsAnimator, m_masterArms.rightArm, cfg.rightFingerPreset, cfg.rightFingerPreset, 0.0f, true, m_triggerPull);
    TwoBoneIK::applyFingerCurlPreset(
        m_masterArmsAnimator, m_masterArms.leftArm, cfg.leftFingerPreset, cfg.reloadLeftFingerPreset, m_leftAltTargetBlend, false);

    // Apply calibrated Warzone anatomical grip wrap & thumb opposition so fingers hug pistol/rifle grips without poking through
    auto refineFingerWrap = [&](const ArmIkChain& ch, FingerCurlPreset presetA, FingerCurlPreset presetB,
                                f32 blendAlpha, bool isRight, f32 trigPull) {
        auto presetAngles = [&](FingerCurlPreset pr, int fingerIdx, glm::vec3& outDeg) {
            // fingerIdx: 0=Thumb, 1=Index, 2=Middle, 3=Ring, 4=Pinky -> returns {j1Deg, j2Deg, j3Deg} curl toward palm (+Z)
            if (pr == FingerCurlPreset::PistolGrip) {
                switch (fingerIdx) {
                    case 0: outDeg = {20.0f, 22.0f, 14.0f}; break;
                    case 1: outDeg = {28.0f + 16.0f * trigPull, 44.0f + 22.0f * trigPull, 28.0f + 14.0f * trigPull}; break;
                    case 2: outDeg = {58.0f, 78.0f, 52.0f}; break;
                    case 3: outDeg = {62.0f, 80.0f, 54.0f}; break;
                    default: outDeg = {64.0f, 78.0f, 52.0f}; break;
                }
            } else if (pr == FingerCurlPreset::PistolSupport) {
                switch (fingerIdx) {
                    case 0: outDeg = {16.0f, 18.0f, 12.0f}; break;
                    case 1: outDeg = {38.0f, 54.0f, 36.0f}; break;
                    case 2: outDeg = {48.0f, 66.0f, 44.0f}; break;
                    case 3: outDeg = {52.0f, 68.0f, 46.0f}; break;
                    default: outDeg = {54.0f, 66.0f, 44.0f}; break;
                }
            } else if (pr == FingerCurlPreset::MagGrab) {
                switch (fingerIdx) {
                    case 0: outDeg = {24.0f, 26.0f, 18.0f}; break;
                    case 1: outDeg = {44.0f, 58.0f, 40.0f}; break;
                    case 2: outDeg = {48.0f, 62.0f, 44.0f}; break;
                    case 3: outDeg = {50.0f, 64.0f, 44.0f}; break;
                    default: outDeg = {52.0f, 62.0f, 42.0f}; break;
                }
            } else { // RifleHandguard
                switch (fingerIdx) {
                    case 0: outDeg = {16.0f, 18.0f, 14.0f}; break;
                    case 1: outDeg = {32.0f, 48.0f, 32.0f}; break;
                    case 2: outDeg = {38.0f, 54.0f, 36.0f}; break;
                    case 3: outDeg = {42.0f, 58.0f, 38.0f}; break;
                    default: outDeg = {46.0f, 60.0f, 38.0f}; break;
                }
            }
        };
        const f32 opposeSign = isRight ? -1.0f : 1.0f;
        const f32 aClamp = std::clamp(blendAlpha, 0.0f, 1.0f);
        for (int fi = 0; fi < 5; ++fi) {
            glm::vec3 dA(0.0f), dB(0.0f);
            presetAngles(presetA, fi, dA);
            presetAngles(presetB, fi, dB);
            const glm::vec3 deg = glm::mix(dA, dB, aClamp);
            for (int ph = 0; ph < 3; ++ph) {
                const i32 bIdx = ch.fingerBones[fi * 3 + ph];
                if (bIdx < 0) continue;
                BoneTRS trs = m_masterArmsAnimator.boneLocalPose(static_cast<u32>(bIdx));
                const f32 curlRad = glm::radians(deg[ph]);
                if (fi == 0) {
                    // Thumb tucks inward across palm (-Z for RightHand, +Z for LeftHand) and curls toward palm (-X)
                    const f32 oppDeg = (ph == 0) ? (18.0f * opposeSign) : ((ph == 1) ? (10.0f * opposeSign) : 0.0f);
                    trs.r = glm::normalize(
                        glm::angleAxis(curlRad, glm::vec3(0.0f, 0.0f, 1.0f)) *
                        glm::angleAxis(glm::radians(oppDeg), glm::vec3(1.0f, 0.0f, 0.0f)));
                } else {
                    trs.r = glm::angleAxis(curlRad, glm::vec3(0.0f, 0.0f, 1.0f));
                }
                m_masterArmsAnimator.setBoneLocalPose(bIdx, trs);
            }
        }
    };
    refineFingerWrap(m_masterArms.rightArm, cfg.rightFingerPreset, cfg.rightFingerPreset, 0.0f, true, m_triggerPull);
    refineFingerWrap(m_masterArms.leftArm, cfg.leftFingerPreset, cfg.reloadLeftFingerPreset, m_leftAltTargetBlend, false, 0.0f);

    m_masterArmsAnimator.recomputeFkAndSkinMatrices();
}

glm::mat4 WeaponViewmodel::weaponRootMatrix(const FpsController& fps) const noexcept {
    const glm::mat4 camWorld = glm::inverse(fps.viewMatrix());
    return camWorld * weaponRootCameraLocal(fps);
}

glm::mat4 WeaponViewmodel::partLocalTransform(WeaponPartRole role) const noexcept {
    const WeaponSpec& spec = m_slots[m_activeSlot].spec;
    const bool isSmg = m_slots[m_activeSlot].usesSmgInspectRig;

    auto pivotTransform = [](glm::vec3 pivot, glm::vec3 trans, glm::vec3 rotDeg) noexcept -> glm::mat4 {
        glm::mat4 mat(1.0f);
        mat = glm::translate(mat, pivot + trans);
        if (std::abs(rotDeg.y) > 1e-3f) {
            mat = glm::rotate(mat, glm::radians(rotDeg.y), {0.0f, 1.0f, 0.0f});
        }
        if (std::abs(rotDeg.x) > 1e-3f) {
            mat = glm::rotate(mat, glm::radians(rotDeg.x), {1.0f, 0.0f, 0.0f});
        }
        if (std::abs(rotDeg.z) > 1e-3f) {
            mat = glm::rotate(mat, glm::radians(rotDeg.z), {0.0f, 0.0f, 1.0f});
        }
        mat = glm::translate(mat, -pivot);
        return mat;
    };

    glm::mat4 m(1.0f);
    if (role == WeaponPartRole::Magazine && isReloading()) {
        const f32 p = reloadProgress();
        f32 drop = 0.0f;
        if (p >= 0.11f && p < 0.36f) {
            drop = (p - 0.11f) / 0.25f;
        } else if (p >= 0.36f && p < 0.46f) {
            drop = 1.0f;
        } else if (p >= 0.46f && p < 0.66f) {
            drop = 1.0f - (p - 0.46f) / 0.20f;
        }
        drop = smoothStep01(drop);
        const glm::vec3 magOffset = isSmg
            ? glm::vec3(0.0f, -0.24f * drop, -0.04f * drop)
            : glm::vec3(0.0f, -0.26f * drop,  0.02f * drop);
        const glm::vec3 magRot = isSmg
            ? glm::vec3(-24.0f * drop, 0.0f, 0.0f)
            : glm::vec3(-16.0f * drop, 0.0f, 0.0f);
        m = pivotTransform(spec.magAnchor, magOffset, magRot);
    } else if (role == WeaponPartRole::Magazine && isInspecting()) {
        const f32 ip = inspectProgress();
        if (!isSmg) {
            // M4A1: Smooth STANAG pull down -> tilt brass toward eye -> crisp reseat
            f32 pull = 0.0f;
            f32 tilt = 0.0f;
            if (ip >= 0.17f && ip < 0.25f) {
                pull = smoothStep01((ip - 0.17f) / 0.08f);
            } else if (ip >= 0.25f && ip < 0.32f) {
                pull = 1.0f;
                tilt = smoothBell(ip, 0.24f, 0.33f);
            } else if (ip >= 0.32f && ip < 0.38f) {
                pull = 1.0f - smoothStep01((ip - 0.32f) / 0.06f);
            }
            const glm::vec3 magTrans(
                -0.022f * tilt,
                -0.145f * pull + 0.025f * tilt,
                 0.018f * pull + 0.020f * tilt);
            const glm::vec3 magRot(
                -18.0f * pull - 12.0f * tilt,
                 22.0f * tilt,
                 14.0f * tilt);
            m = pivotTransform(spec.magAnchor, magTrans, magRot);
        } else {
            // MP5-9MM: Authentic curved-magazine forward rock-out & paddle-latch rock-in
            f32 pull = 0.0f;
            f32 tilt = 0.0f;
            if (ip >= 0.15f && ip < 0.23f) {
                pull = smoothStep01((ip - 0.15f) / 0.08f);
            } else if (ip >= 0.23f && ip < 0.29f) {
                pull = 1.0f;
                tilt = smoothBell(ip, 0.22f, 0.30f);
            } else if (ip >= 0.29f && ip < 0.34f) {
                pull = 1.0f - smoothStep01((ip - 0.29f) / 0.05f);
            }
            const glm::vec3 magTrans(
                -0.018f * tilt,
                -0.135f * pull + 0.020f * tilt,
                -0.032f * pull);
            const glm::vec3 magRot(
                -26.0f * pull - 10.0f * tilt,
                 18.0f * tilt,
                 16.0f * tilt);
            m = pivotTransform(spec.magAnchor, magTrans, magRot);
        }
    } else if (role == WeaponPartRole::Bolt || role == WeaponPartRole::ChargingHandle) {
        f32 pullZ = m_boltCycle * 0.068f;
        if (m_emptyLockOpen && role == WeaponPartRole::Bolt && !isReloading()) {
            pullZ = std::max(pullZ, 0.048f);
        }
        if (m_state == WeaponState::ReloadEmpty) {
            const f32 p = reloadProgress();
            if (p < 0.77f) {
                pullZ = std::max(pullZ, 0.055f);
            } else if (p < 0.90f && role == WeaponPartRole::ChargingHandle) {
                pullZ = std::max(pullZ, smoothBell(p, 0.76f, 0.90f) * 0.082f);
            }
        } else if (isInspecting()) {
            const f32 ip = inspectProgress();
            if (!isSmg) {
                // M4A1 chamber press-check (0.49 .. 0.66)
                const f32 pressCheck = smoothBell(ip, 0.49f, 0.66f) * 0.058f;
                pullZ = std::max(pullZ, pressCheck);
            } else {
                // MP5 cocking handle pulled back & locked (0.45..0.59), then snapped shut on HK Slap (0.60)
                if (ip >= 0.45f && ip < 0.50f) {
                    pullZ = std::max(pullZ, smoothStep01((ip - 0.45f) / 0.05f) * 0.062f);
                } else if (ip >= 0.50f && ip < 0.60f) {
                    pullZ = std::max(pullZ, 0.062f);
                } else if (ip >= 0.60f && ip < 0.63f) {
                    pullZ = std::max(pullZ, (1.0f - smoothStep01((ip - 0.60f) / 0.03f)) * 0.062f);
                }
            }
        }
        m = glm::translate(m, {0.0f, 0.0f, pullZ});
    } else if (role == WeaponPartRole::Trigger) {
        m = glm::translate(m, {0.0f, 0.0f, m_triggerPull * 0.008f});
    } else if (role == WeaponPartRole::RightHand && isInspecting()) {
        // Subtle ergonomic firing-hand grip flex during dramatic inspection flips
        const f32 ip = inspectProgress();
        const f32 flex = smoothBell(ip, 0.08f, 0.92f);
        const f32 flip = isSmg ? smoothBell(ip, 0.66f, 0.84f) : smoothBell(ip, 0.44f, 0.72f);
        m = pivotTransform(spec.rightHandAnchor,
                           {0.0f, -0.004f * flex, 0.004f * flex},
                           {-3.5f * flex, 2.5f * flip, -4.0f * flip});
    } else if (role == WeaponPartRole::LeftHand && isReloading()) {
        const f32 p = reloadProgress();
        const glm::vec3 toMag = spec.magAnchor - spec.leftHandAnchor;
        const glm::vec3 toBolt = (spec.chargingHandleAnchor + glm::vec3(-0.025f, 0.008f, 0.015f)) - spec.leftHandAnchor;

        glm::vec3 offset(0.0f);
        glm::vec3 rotDeg(0.0f);
        if (p < 0.11f) {
            const f32 u = smoothStep01(p / 0.11f);
            offset = toMag * u;
            rotDeg = glm::vec3(-10.0f, -18.0f, 22.0f) * u;
        } else if (p < 0.36f) {
            const f32 drop = smoothStep01((p - 0.11f) / 0.25f);
            offset = toMag + glm::vec3(-0.02f * drop, -0.26f * drop, (isSmg ? -0.04f : 0.02f) * drop);
            rotDeg = glm::vec3(-10.0f - 16.0f * drop, -18.0f, 22.0f + 10.0f * drop);
        } else if (p < 0.46f) {
            offset = toMag + glm::vec3(-0.02f, -0.26f, isSmg ? -0.04f : 0.02f);
            rotDeg = glm::vec3(-26.0f, -18.0f, 32.0f);
        } else if (p < 0.66f) {
            const f32 drop = 1.0f - smoothStep01((p - 0.46f) / 0.20f);
            offset = toMag + glm::vec3(-0.02f * drop, -0.26f * drop, (isSmg ? -0.04f : 0.02f) * drop);
            rotDeg = glm::vec3(-10.0f - 16.0f * drop, -18.0f, 22.0f + 10.0f * drop);
        } else if (m_state == WeaponState::ReloadEmpty) {
            if (p < 0.77f) {
                const f32 u = smoothStep01((p - 0.66f) / 0.11f);
                offset = glm::mix(toMag, toBolt, u);
                rotDeg = glm::mix(glm::vec3(-10.0f, -18.0f, 22.0f), glm::vec3(14.0f, -12.0f, 32.0f), u);
            } else if (p < 0.90f) {
                const f32 rack = smoothBell(p, 0.76f, 0.90f);
                offset = toBolt + glm::vec3(0.0f, 0.0f, rack * 0.082f);
                rotDeg = glm::vec3(14.0f - 8.0f * rack, -12.0f, 32.0f);
            } else {
                const f32 u = smoothStep01((p - 0.90f) / 0.10f);
                offset = glm::mix(toBolt, glm::vec3(0.0f), u);
                rotDeg = glm::mix(glm::vec3(14.0f, -12.0f, 32.0f), glm::vec3(0.0f), u);
            }
        } else {
            const f32 u = smoothStep01((p - 0.66f) / 0.34f);
            offset = glm::mix(toMag, glm::vec3(0.0f), u);
            rotDeg = glm::mix(glm::vec3(-10.0f, -18.0f, 22.0f), glm::vec3(0.0f), u);
        }
        m = pivotTransform(spec.leftHandAnchor, offset, rotDeg);
    } else if (role == WeaponPartRole::LeftHand && isInspecting()) {
        const f32 ip = inspectProgress();
        const glm::vec3 toMag = (spec.magAnchor + glm::vec3(-0.015f, -0.024f, 0.012f)) - spec.leftHandAnchor;
        const glm::vec3 toBolt = (spec.chargingHandleAnchor + glm::vec3(-0.022f, 0.008f, 0.014f)) - spec.leftHandAnchor;
        glm::vec3 offset(0.0f);
        glm::vec3 rotDeg(0.0f);

        if (!isSmg) {
            // ==================== M4A1 6-DOF LEFT-HAND INSPECTION IK ====================
            if (ip < 0.11f) {
                // Slight hand relax on hero raise
                const f32 u = smoothStep01(ip / 0.11f);
                offset = glm::vec3(-0.018f, -0.010f, 0.014f) * u;
                rotDeg = glm::vec3(-4.0f, -6.0f, 8.0f) * u;
            } else if (ip < 0.17f) {
                // Reach smoothly to STANAG magazine
                const f32 u = smoothStep01((ip - 0.11f) / 0.06f);
                offset = glm::mix(glm::vec3(-0.018f, -0.010f, 0.014f), toMag, u);
                rotDeg = glm::mix(glm::vec3(-4.0f, -6.0f, 8.0f), glm::vec3(-12.0f, -20.0f, 24.0f), u);
            } else if (ip < 0.38f) {
                // Pull STANAG mag out, tilt wrist to show brass cartridges, drive cleanly back in
                f32 pull = 0.0f;
                f32 tilt = 0.0f;
                if (ip < 0.25f) {
                    pull = smoothStep01((ip - 0.17f) / 0.08f);
                } else if (ip < 0.32f) {
                    pull = 1.0f;
                    tilt = smoothBell(ip, 0.24f, 0.33f);
                } else {
                    pull = 1.0f - smoothStep01((ip - 0.32f) / 0.06f);
                }
                offset = toMag + glm::vec3(-0.022f * tilt, -0.145f * pull + 0.025f * tilt, 0.018f * pull + 0.020f * tilt);
                rotDeg = glm::vec3(-12.0f - 18.0f * pull - 12.0f * tilt, -20.0f + 22.0f * tilt, 24.0f + 16.0f * tilt);
            } else if (ip < 0.49f) {
                // Swing up from magwell to rear charging handle for chamber press-check
                const f32 u = smoothStep01((ip - 0.38f) / 0.11f);
                offset = glm::mix(toMag, toBolt, u);
                rotDeg = glm::mix(glm::vec3(-12.0f, -20.0f, 24.0f), glm::vec3(16.0f, -15.0f, 34.0f), u);
            } else if (ip < 0.66f) {
                // Pull charging handle back to inspect chambered brass & release
                const f32 pull = smoothBell(ip, 0.49f, 0.66f);
                offset = toBolt + glm::vec3(-0.006f * pull, 0.004f * pull, pull * 0.058f);
                rotDeg = glm::vec3(16.0f - 8.0f * pull, -15.0f - 6.0f * pull, 34.0f + 6.0f * pull);
            } else if (ip < 0.85f) {
                // Glide smoothly back to forward C-clamp rail position during optic sweep
                const f32 u = smoothStep01((ip - 0.66f) / 0.19f);
                offset = glm::mix(toBolt, glm::vec3(-0.012f, -0.008f, 0.008f), u);
                rotDeg = glm::mix(glm::vec3(16.0f, -15.0f, 34.0f), glm::vec3(-2.0f, -4.0f, 4.0f), u);
            } else {
                const f32 u = smoothStep01((ip - 0.85f) / 0.15f);
                offset = glm::mix(glm::vec3(-0.012f, -0.008f, 0.008f), glm::vec3(0.0f), u);
                rotDeg = glm::mix(glm::vec3(-2.0f, -4.0f, 4.0f), glm::vec3(0.0f), u);
            }
        } else {
            // ==================== MP5-9MM 6-DOF LEFT-HAND IK + ICONIC HK SLAP ====================
            const glm::vec3 slapWindup = toBolt + glm::vec3(-0.032f, 0.068f, 0.025f);
            const glm::vec3 slapImpact = toBolt + glm::vec3( 0.008f, -0.014f, -0.005f);
            if (ip < 0.10f) {
                const f32 u = smoothStep01(ip / 0.10f);
                offset = glm::vec3(-0.014f, -0.008f, 0.012f) * u;
                rotDeg = glm::vec3(-5.0f, -6.0f, 10.0f) * u;
            } else if (ip < 0.15f) {
                const f32 u = smoothStep01((ip - 0.10f) / 0.05f);
                offset = glm::mix(glm::vec3(-0.014f, -0.008f, 0.012f), toMag, u);
                rotDeg = glm::mix(glm::vec3(-5.0f, -6.0f, 10.0f), glm::vec3(-16.0f, -18.0f, 22.0f), u);
            } else if (ip < 0.34f) {
                // Rock curved 9mm mag out, inspect feed lips, lock back into magwell
                f32 pull = 0.0f;
                f32 tilt = 0.0f;
                if (ip < 0.23f) {
                    pull = smoothStep01((ip - 0.15f) / 0.08f);
                } else if (ip < 0.29f) {
                    pull = 1.0f;
                    tilt = smoothBell(ip, 0.22f, 0.30f);
                } else {
                    pull = 1.0f - smoothStep01((ip - 0.29f) / 0.05f);
                }
                offset = toMag + glm::vec3(-0.018f * tilt, -0.135f * pull + 0.020f * tilt, -0.032f * pull);
                rotDeg = glm::vec3(-16.0f - 24.0f * pull - 10.0f * tilt, -18.0f + 18.0f * tilt, 22.0f + 18.0f * tilt);
            } else if (ip < 0.45f) {
                // Reach UP to forward MP5 cocking tube handle
                const f32 u = smoothStep01((ip - 0.34f) / 0.11f);
                offset = glm::mix(toMag, toBolt, u);
                rotDeg = glm::mix(glm::vec3(-16.0f, -18.0f, 22.0f), glm::vec3(18.0f, -10.0f, 36.0f), u);
            } else if (ip < 0.51f) {
                // Pull cocking handle rearward & twist up into lock notch
                const f32 u = smoothStep01((ip - 0.45f) / 0.06f);
                offset = toBolt + glm::vec3(-0.004f * u, 0.010f * u, 0.062f * u);
                rotDeg = glm::vec3(18.0f, -10.0f, 36.0f + 14.0f * u);
            } else if (ip < 0.58f) {
                // Open-palm wind-up high above forward cocking tube!
                const f32 u = smoothStep01((ip - 0.51f) / 0.07f);
                offset = glm::mix(toBolt + glm::vec3(-0.004f, 0.010f, 0.062f), slapWindup, u);
                rotDeg = glm::mix(glm::vec3(18.0f, -10.0f, 50.0f), glm::vec3(-28.0f, 12.0f, 62.0f), u);
            } else if (ip < 0.625f) {
                // FAST VIOLENT DOWNWARD HK SLAP!
                const f32 u = smoothStep01((ip - 0.58f) / 0.045f);
                offset = glm::mix(slapWindup, slapImpact, u * u);
                rotDeg = glm::mix(glm::vec3(-28.0f, 12.0f, 62.0f), glm::vec3(24.0f, -14.0f, 18.0f), u);
            } else if (ip < 0.68f) {
                // Brief tactile palm rebound after slapping bolt home
                const f32 u = smoothStep01((ip - 0.625f) / 0.055f);
                offset = glm::mix(slapImpact, toBolt + glm::vec3(-0.020f, -0.018f, 0.005f), u);
                rotDeg = glm::mix(glm::vec3(24.0f, -14.0f, 18.0f), glm::vec3(6.0f, -8.0f, 14.0f), u);
            } else if (ip < 0.85f) {
                // Return cleanly to compact forend grip during reverse receiver showcase
                const f32 u = smoothStep01((ip - 0.68f) / 0.17f);
                offset = glm::mix(toBolt + glm::vec3(-0.020f, -0.018f, 0.005f), glm::vec3(-0.010f, -0.006f, 0.006f), u);
                rotDeg = glm::mix(glm::vec3(6.0f, -8.0f, 14.0f), glm::vec3(-2.0f, -3.0f, 4.0f), u);
            } else {
                const f32 u = smoothStep01((ip - 0.85f) / 0.15f);
                offset = glm::mix(glm::vec3(-0.010f, -0.006f, 0.006f), glm::vec3(0.0f), u);
                rotDeg = glm::mix(glm::vec3(-2.0f, -3.0f, 4.0f), glm::vec3(0.0f), u);
            }
        }
        m = pivotTransform(spec.leftHandAnchor, offset, rotDeg);
    }
    return m;
}

glm::mat4 WeaponViewmodel::weaponViewProjMatrix(const FpsController& fps, f32 aspect) const noexcept {
    const f32 fovDeg = glm::mix(m_config.viewmodelFovDeg, m_config.viewmodelFovDeg * 0.85f, m_adsBlend);
    glm::mat4 proj = glm::perspective(glm::radians(fovDeg), std::max(aspect, 0.1f), 0.03f, 4.0f);
    proj[1][1] *= -1.0f;
    return proj * fps.viewMatrix();
}

glm::vec3 WeaponViewmodel::muzzleWorldPos(const FpsController& fps) const noexcept {
    return glm::vec3(weaponRootMatrix(fps) * glm::vec4(m_slots[m_activeSlot].spec.muzzleLocalPos, 1.0f));
}

glm::vec3 WeaponViewmodel::ejectionPortWorldPos(const FpsController& fps) const noexcept {
    return glm::vec3(weaponRootMatrix(fps) * glm::vec4(m_slots[m_activeSlot].spec.ejectionPortLocalPos, 1.0f));
}

} // namespace g68
