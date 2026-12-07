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
    // Slot 0: Primary Tactical Rifle (M4A1 — 750 RPM, 30/120, crisp mid-range punch)
    {
        auto& s = m_slots[0];
        s.spec.displayName = "M4A1";
        s.spec.magCapacity = 30;
        s.spec.startingReserve = 120;
        s.spec.fireIntervalSec = 0.080f;
        s.spec.reloadTacticalSec = 1.95f;
        s.spec.reloadEmptySec = 2.45f;
        s.spec.recoilPosScale = 1.00f;
        s.spec.recoilRotScale = 1.00f;
        s.spec.cameraKickScale = 1.00f;
        s.spec.springStiffness = 240.0f;
        s.spec.springDamping = 28.0f;
        s.spec.bloomPerShot = 0.19f;
        s.spec.headDamage = 85.0f;
        s.spec.bodyDamage = 32.0f;
        s.spec.limbDamage = 22.0f;
        s.spec.falloffStartDist = 35.0f;
        s.spec.falloffEndDist = 85.0f;
        s.spec.adsFovDeg = 46.0f;
        s.spec.hipPose = {0.19f, -0.175f, -0.33f};
        s.spec.adsPose = {0.0f, -0.165f, -0.10f};
        std::snprintf(s.nameBuf, sizeof(s.nameBuf), "%s", s.spec.displayName);
        s.magAmmo = s.spec.magCapacity;
        s.reserveAmmo = s.spec.startingReserve;
    }

    // Slot 1: Secondary Compact Tactical SMG (MP5-9MM — 923 RPM, 25/125, agile CQB handling)
    {
        auto& s = m_slots[1];
        s.spec.displayName = "MP5-9MM";
        s.spec.magCapacity = 25;
        s.spec.startingReserve = 125;
        s.spec.fireIntervalSec = 0.065f;
        s.spec.reloadTacticalSec = 1.55f;
        s.spec.reloadEmptySec = 2.00f;
        s.spec.recoilPosScale = 0.72f;
        s.spec.recoilRotScale = 0.78f;
        s.spec.cameraKickScale = 0.74f;
        s.spec.springStiffness = 290.0f;
        s.spec.springDamping = 31.0f;
        s.spec.bloomPerShot = 0.14f;
        s.spec.headDamage = 68.0f;
        s.spec.bodyDamage = 25.0f;
        s.spec.limbDamage = 18.0f;
        s.spec.falloffStartDist = 25.0f;
        s.spec.falloffEndDist = 65.0f;
        s.spec.adsFovDeg = 56.0f;
        s.spec.hipPose = {0.17f, -0.165f, -0.30f};
        s.spec.adsPose = {0.0f, -0.155f, -0.09f};
        std::snprintf(s.nameBuf, sizeof(s.nameBuf), "%s", s.spec.displayName);
        s.magAmmo = s.spec.magCapacity;
        s.reserveAmmo = s.spec.startingReserve;
    }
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
    s.spec.leftHandAnchor = modelData.leftHandAnchor;
    s.spec.magAnchor = modelData.magAnchor;
    s.spec.chargingHandleAnchor = modelData.chargingHandleAnchor;
    s.spec.adsFovDeg = modelData.adsFovDeg;
    if (modelData.hasCustomAdsPose) {
        s.spec.adsPose = modelData.adsPose;
    }
    if (!modelData.displayName.empty()) {
        std::snprintf(s.nameBuf, sizeof(s.nameBuf), "%.20s", modelData.displayName.c_str());
    }
}

void WeaponViewmodel::refillAllAmmo() noexcept {
    for (auto& s : m_slots) {
        s.magAmmo = s.spec.magCapacity;
        s.reserveAmmo = s.spec.startingReserve;
    }
    m_state = WeaponState::Ready;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_swapTimer = 0.0f;
    m_barrelHeat = 0.0f;
    m_postShotSmokeTimer = 0.0f;
    m_lingerSmokeAccum = 0.0f;
    m_emptyLockOpen = false;
}

void WeaponViewmodel::requestSwap(u32 targetSlot) noexcept {
    if (targetSlot >= kSlotCount) {
        return;
    }
    if (targetSlot == m_activeSlot && !isSwapping()) {
        return;
    }
    if (isSwapping() && targetSlot == m_pendingSlot) {
        return;
    }
    m_pendingSlot = targetSlot;
    m_state = WeaponState::SwappingOut;
    m_swapTimer = 0.0f;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_weaponSwapTriggered = true;
}

void WeaponViewmodel::beginReload(bool emptyReload) noexcept {
    auto& cur = m_slots[m_activeSlot];
    if (cur.reserveAmmo == 0 || cur.magAmmo >= cur.spec.magCapacity || isReloading() || isSwapping()) {
        return;
    }
    m_state = emptyReload ? WeaponState::ReloadEmpty : WeaponState::ReloadTactical;
    m_reloadTimer = 0.0f;
    m_inspectTimer = 0.0f;
    m_reloadDuration = emptyReload ? cur.spec.reloadEmptySec : cur.spec.reloadTacticalSec;
    m_cueOutPlayed = false;
    m_cueInPlayed = false;
    m_cueBoltPlayed = false;
}

void WeaponViewmodel::beginInspect() noexcept {
    if (m_state != WeaponState::Ready) {
        return;
    }
    m_state = WeaponState::Inspecting;
    m_inspectTimer = 0.0f;
    m_inspectLiftTriggered = true;
    m_cueInspectBoltPlayed = false;
    m_cueInspectMagPlayed = false;
    m_posSpring.impulse({-0.08f, 0.14f, 0.10f});
    m_rotSpring.impulse({0.18f, -0.22f, -0.35f});
}

void WeaponViewmodel::update(f32 dt, const InputState& input, FpsController& fps) noexcept {
    dt = std::clamp(dt, 0.0001f, 0.05f);
    m_firedThisFrame = false;
    m_dryFireTriggered = false;
    m_reloadMagOutTriggered = false;
    m_reloadMagInTriggered = false;
    m_reloadBoltTriggered = false;
    m_weaponSwapTriggered = false;
    m_inspectLiftTriggered = false;
    m_inspectBoltTriggered = false;

    m_shootBlur = std::max(0.0f, m_shootBlur - dt * 11.0f);
    m_muzzleFlash = std::max(0.0f, m_muzzleFlash - dt * 24.0f);
    m_recoilBloom = std::max(0.0f, m_recoilBloom - dt * 2.6f);
    m_boltCycle = std::max(0.0f, m_boltCycle - dt * 16.0f);
    m_triggerPull = std::max(0.0f, m_triggerPull - dt * 12.0f);
    m_barrelHeat = std::max(0.0f, m_barrelHeat - dt * 0.16f);
    m_postShotSmokeTimer = std::max(0.0f, m_postShotSmokeTimer - dt);

    if (fps.landedThisFrame()) {
        m_posSpring.impulse({0.0f, -0.45f, 0.08f});
        m_rotSpring.impulse({-0.55f, 0.0f, 0.25f});
    }

    // Handle weapon swap request (SWAP button or 1/2 keys)
    if (input.selectWeaponSlot >= 0 && input.selectWeaponSlot < static_cast<i32>(kSlotCount)) {
        requestSwap(static_cast<u32>(input.selectWeaponSlot));
    } else if (input.swapWeaponPressed) {
        requestSwap((m_activeSlot + 1u) % kSlotCount);
    }

    // Smooth drop / raise weapon swap transition
    if (m_state == WeaponState::SwappingOut) {
        m_swapTimer += dt;
        if (m_swapTimer >= kSwapHalfDurationSec) {
            m_activeSlot = m_pendingSlot;
            m_state = WeaponState::SwappingIn;
            m_swapTimer = 0.0f;
            m_fireCooldown = 0.08f;
            m_barrelHeat *= 0.35f;
            m_postShotSmokeTimer = 0.0f;
            m_lingerSmokeAccum = 0.0f;
            m_posSpring.impulse({0.0f, 0.24f, -0.05f});
            m_rotSpring.impulse({-0.25f, 0.0f, 0.14f});
        }
    } else if (m_state == WeaponState::SwappingIn) {
        m_swapTimer += dt;
        if (m_swapTimer >= kSwapHalfDurationSec) {
            m_state = WeaponState::Ready;
            m_swapTimer = 0.0f;
        }
    }

    auto& cur = m_slots[m_activeSlot];
    const WeaponSpec& spec = cur.spec;

    // 0-frame interruption if player fires, aims, reloads, swaps, sprints, or slides during inspection
    if (isInspecting() &&
        (input.fireHeld || input.fireJustPressed || input.adsHeld ||
         input.reloadPressed || input.swapWeaponPressed || input.selectWeaponSlot >= 0 ||
         fps.isSprinting() || fps.isSliding())) {
        m_state = WeaponState::Ready;
        m_inspectTimer = 0.0f;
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
        cur.magAmmo < spec.magCapacity && cur.reserveAmmo > 0) {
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
            const u32 needed = spec.magCapacity - cur.magAmmo;
            const u32 take = std::min(needed, cur.reserveAmmo);
            cur.magAmmo += take;
            cur.reserveAmmo -= take;
            m_state = WeaponState::Ready;
            m_reloadTimer = 0.0f;
        }
    } else if (isInspecting()) {
        m_inspectTimer += dt;
        const f32 ip = inspectProgress();
        if (!m_cueInspectBoltPlayed && ip >= 0.21f) {
            m_cueInspectBoltPlayed = true;
            m_inspectBoltTriggered = true;
            m_posSpring.impulse({0.02f, -0.03f, 0.10f});
            m_rotSpring.impulse({0.10f, 0.08f, -0.12f});
        }
        if (!m_cueInspectMagPlayed && ip >= 0.63f) {
            m_cueInspectMagPlayed = true;
            m_posSpring.impulse({0.03f, 0.14f, -0.02f});
            m_rotSpring.impulse({0.16f, -0.06f, 0.12f});
        }
        if (m_inspectTimer >= kInspectDurationSec) {
            m_state = WeaponState::Ready;
            m_inspectTimer = 0.0f;
        }
    }

    // ADS, tactical sprint, and slide pose blends
    const f32 targetAds = (input.adsHeld && !isReloading() && !isSwapping() && !isInspecting() && !fps.isSprinting()) ? 1.0f : 0.0f;
    m_adsBlend = glm::mix(m_adsBlend, targetAds, 1.0f - std::exp(-16.0f * dt));

    const f32 targetSprint = (fps.isSprinting() && !isReloading() && !isSwapping() && !isInspecting()) ? 1.0f : 0.0f;
    m_sprintBlend = glm::mix(m_sprintBlend, targetSprint, 1.0f - std::exp(-12.0f * dt));

    const f32 targetSlide = (fps.isSliding() && !input.adsHeld && !isReloading() && !isSwapping() && !isInspecting()) ? 1.0f : 0.0f;
    m_slideBlend = glm::mix(m_slideBlend, targetSlide, 1.0f - std::exp(-12.0f * dt));

    // Look inertia sway + Figure-8 movement bob
    const f32 swayScale = glm::mix(1.0f, 0.20f, m_adsBlend);
    m_swayX = glm::mix(m_swayX, std::clamp(-input.lookDeltaX * 1.45f * swayScale, -0.042f, 0.042f), 1.0f - std::exp(-14.0f * dt));
    m_swayY = glm::mix(m_swayY, std::clamp(-input.lookDeltaY * 1.45f * swayScale, -0.042f, 0.042f), 1.0f - std::exp(-14.0f * dt));

    const f32 phase = fps.walkCyclePhase();
    const f32 bobAmp = fps.speedNormalized() * glm::mix(1.0f, 0.18f, m_adsBlend) * (1.0f - m_slideBlend * 0.7f);
    const f32 targetBobX = std::sin(phase) * 0.011f * bobAmp;
    const f32 targetBobY = -std::abs(std::cos(phase)) * 0.010f * bobAmp;
    m_bobX = glm::mix(m_bobX, targetBobX, 1.0f - std::exp(-16.0f * dt));
    m_bobY = glm::mix(m_bobY, targetBobY, 1.0f - std::exp(-16.0f * dt));

    // Full-auto firing + weapon-specific spring recoil, bloom & barrel heat
    m_fireCooldown = std::max(0.0f, m_fireCooldown - dt);
    if (!isReloading() && !isSwapping()) {
        if ((input.fireHeld || input.fireJustPressed) && m_fireCooldown <= 0.0f) {
            if (cur.magAmmo > 0) {
                --cur.magAmmo;
                m_state = WeaponState::Firing;
                m_inspectTimer = 0.0f;
                m_fireCooldown = spec.fireIntervalSec;
                m_muzzleFlash = 1.0f;
                m_shootBlur = 0.85f * spec.recoilPosScale;
                m_recoilBloom = std::min(1.0f, m_recoilBloom + spec.bloomPerShot);
                m_boltCycle = 1.0f;
                m_triggerPull = 1.0f;
                m_firedThisFrame = true;

                // Heat & post-shot pipe/barrel smoke memory (heavier on final 5 rounds & empty lockback)
                m_barrelHeat = std::min(1.0f, m_barrelHeat + 0.14f);
                const bool lastFive = (cur.magAmmo <= 5u);
                m_postShotSmokeTimer = std::max(m_postShotSmokeTimer, lastFive ? 3.50f : 1.75f);

                const f32 adsMult = glm::mix(1.0f, 0.50f, m_adsBlend);
                const f32 rSide = nextSignedRand(m_rngState);
                const f32 rYaw = nextSignedRand(m_rngState);
                const f32 rRoll = nextSignedRand(m_rngState);

                m_posSpring.impulse(glm::vec3(rSide * 0.10f, 0.14f, 0.96f) * (adsMult * spec.recoilPosScale));
                m_rotSpring.impulse(glm::vec3(0.92f, rYaw * 0.45f, rRoll * 0.65f) * (adsMult * spec.recoilRotScale));

                fps.addCameraKick(0.11f * adsMult * spec.cameraKickScale,
                                  rYaw * 0.045f * adsMult * spec.cameraKickScale,
                                  rRoll * 0.12f * adsMult * spec.cameraKickScale);
                fps.notifyWeaponFired();
            } else if (input.fireJustPressed) {
                m_dryFireTriggered = true;
                m_fireCooldown = 0.25f;
                m_posSpring.impulse({0.0f, -0.06f, 0.08f});
                if (cur.reserveAmmo > 0) {
                    beginReload(true);
                }
            } else if (!isInspecting()) {
                m_state = WeaponState::Ready;
            }
        } else if (!input.fireHeld && !isInspecting()) {
            m_state = WeaponState::Ready;
        }
    }

    m_emptyLockOpen = (cur.magAmmo == 0u);

    m_posSpring.step(dt, spec.springStiffness, spec.springDamping);
    m_rotSpring.step(dt, spec.springStiffness * 0.92f, spec.springDamping * 0.90f);
}

bool WeaponViewmodel::sampleLingeringSmoke(f32 dt, u32& outCount, f32& outHeat) noexcept {
    outCount = 0;
    outHeat = 0.0f;
    if (m_postShotSmokeTimer <= 0.0f || m_barrelHeat <= 0.05f || isSwapping()) {
        m_lingerSmokeAccum = 0.0f;
        return false;
    }

    const auto& cur = m_slots[m_activeSlot];
    const f32 lastRoundMult = (cur.magAmmo == 0u) ? 2.25f : ((cur.magAmmo <= 5u) ? 1.55f : 1.0f);
    const f32 rateHz = (8.0f + 16.0f * m_barrelHeat) * lastRoundMult;
    m_lingerSmokeAccum += std::clamp(dt, 0.0f, 0.05f) * rateHz;
    if (m_lingerSmokeAccum >= 1.0f) {
        outCount = std::min(3u, static_cast<u32>(m_lingerSmokeAccum));
        m_lingerSmokeAccum -= static_cast<f32>(outCount);
        outHeat = std::clamp(m_barrelHeat * lastRoundMult, 0.25f, 1.35f);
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
    if (!isInspecting() || kInspectDurationSec <= 1e-4f) {
        return 0.0f;
    }
    return std::clamp(m_inspectTimer / kInspectDurationSec, 0.0f, 1.0f);
}

glm::mat4 WeaponViewmodel::weaponRootMatrix(const FpsController& fps) const noexcept {
    const WeaponSpec& spec = m_slots[m_activeSlot].spec;
    const glm::mat4 camWorld = glm::inverse(fps.viewMatrix());
    glm::vec3 localPos = glm::mix(spec.hipPose, spec.adsPose, m_adsBlend);
    localPos.x += m_swayX * 0.35f + m_bobX + m_posSpring.value.x;
    localPos.y += m_swayY * 0.35f + m_bobY + m_posSpring.value.y;
    localPos.z += m_posSpring.value.z;

    // Angled tactical sprint offset
    localPos += glm::vec3(-0.045f, -0.045f, 0.03f) * m_sprintBlend;

    f32 yawRad = m_rotSpring.value.y - m_swayX * 0.45f + glm::radians(30.0f) * m_sprintBlend;
    f32 pitchRad = m_rotSpring.value.x + m_swayY * 0.45f + glm::radians(-14.0f) * m_sprintBlend;
    f32 rollRad = m_rotSpring.value.z + glm::radians(-14.0f) * m_sprintBlend + glm::radians(-18.0f) * m_slideBlend;

    // Smooth weapon drop / raise swap curve
    if (isSwapping()) {
        const f32 t = std::clamp(m_swapTimer / kSwapHalfDurationSec, 0.0f, 1.0f);
        const f32 drop = (m_state == WeaponState::SwappingOut) ? smoothStep01(t) : (1.0f - smoothStep01(t));
        localPos += glm::vec3(0.05f * drop, -0.26f * drop, 0.08f * drop);
        pitchRad += glm::radians(-38.0f) * drop;
        rollRad += glm::radians(16.0f) * drop;
    }

    // Smooth tactical / empty reload keyframe pose
    if (isReloading()) {
        const f32 p = reloadProgress();
        const f32 tiltEnvelope = smoothBell(p, 0.0f, 0.92f);
        const f32 slamBump = smoothBell(p, 0.56f, 0.72f);
        const f32 boltRack = (m_state == WeaponState::ReloadEmpty) ? smoothBell(p, 0.72f, 0.94f) : 0.0f;

        localPos += glm::vec3(-0.035f, -0.055f + 0.022f * slamBump - 0.015f * boltRack, 0.045f + 0.025f * boltRack) * tiltEnvelope;
        rollRad += glm::radians(28.0f) * tiltEnvelope - glm::radians(10.0f) * boltRack;
        pitchRad += glm::radians(16.0f) * tiltEnvelope + glm::radians(6.0f) * slamBump;
        yawRad += glm::radians(18.0f) * tiltEnvelope;
    } else if (isInspecting()) {
        // Multi-stage Warzone-style weapon inspection choreography (~4.8s)
        const f32 p = inspectProgress();
        struct Kf { f32 t; glm::vec3 pos; glm::vec3 deg; }; // deg = (pitch, yaw, roll)
        static constexpr Kf kFrames[] = {
            {0.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}},
            {0.14f, {-0.055f,  0.026f,  0.055f}, {  6.0f, -38.0f, -32.0f}}, // Stage 1: Hero cant & receiver presentation
            {0.24f, {-0.068f,  0.034f,  0.072f}, { 11.0f, -46.0f, -38.0f}}, // Stage 2a: Chamber angle for press check
            {0.42f, {-0.062f,  0.030f,  0.065f}, {  9.0f, -40.0f, -34.0f}}, // Stage 2b: Hold press-check release
            {0.54f, {-0.030f,  0.020f,  0.050f}, { 10.0f,  34.0f,  36.0f}}, // Stage 3a: Reverse flip (ejection port & mag check)
            {0.68f, {-0.028f,  0.024f,  0.046f}, {  8.0f,  28.0f,  30.0f}}, // Stage 3b: Mag seat & brass glance
            {0.82f, {-0.052f,  0.014f,  0.038f}, {-12.0f, -14.0f,  10.0f}}, // Stage 4: Barrel / optic sky sweep
            {1.00f, { 0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f}}, // Stage 5: Smooth settle
        };
        constexpr size_t kNum = sizeof(kFrames) / sizeof(kFrames[0]);
        size_t i0 = 0;
        for (size_t i = 0; i + 1 < kNum; ++i) {
            if (p <= kFrames[i + 1].t) {
                i0 = i;
                break;
            }
            i0 = i;
        }
        const Kf& a = kFrames[i0];
        const Kf& b = kFrames[std::min(i0 + 1, kNum - 1)];
        const f32 span = std::max(b.t - a.t, 1e-4f);
        const f32 u = smoothStep01((p - a.t) / span);
        const glm::vec3 insPos = glm::mix(a.pos, b.pos, u);
        const glm::vec3 insDeg = glm::mix(a.deg, b.deg, u);

        localPos += insPos;
        pitchRad += glm::radians(insDeg.x);
        yawRad += glm::radians(insDeg.y);
        rollRad += glm::radians(insDeg.z);
    }

    glm::mat4 root = camWorld;
    root = glm::translate(root, localPos);
    root = glm::rotate(root, yawRad, {0.0f, 1.0f, 0.0f});
    root = glm::rotate(root, pitchRad, {1.0f, 0.0f, 0.0f});
    root = glm::rotate(root, rollRad, {0.0f, 0.0f, 1.0f});
    return root;
}

glm::mat4 WeaponViewmodel::partLocalTransform(WeaponPartRole role) const noexcept {
    const WeaponSpec& spec = m_slots[m_activeSlot].spec;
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
        m = glm::translate(m, {0.0f, -0.26f * drop, 0.02f * drop});
        m = glm::rotate(m, glm::radians(-16.0f * drop), {1.0f, 0.0f, 0.0f});
    } else if (role == WeaponPartRole::Magazine && isInspecting()) {
        const f32 ip = inspectProgress();
        const f32 magCheck = smoothBell(ip, 0.48f, 0.68f);
        m = glm::translate(m, {0.0f, -0.055f * magCheck, 0.008f * magCheck});
        m = glm::rotate(m, glm::radians(-8.0f * magCheck), {1.0f, 0.0f, 0.0f});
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
            const f32 pressCheck = smoothBell(ip, 0.20f, 0.44f) * 0.056f;
            pullZ = std::max(pullZ, pressCheck);
        }
        m = glm::translate(m, {0.0f, 0.0f, pullZ});
    } else if (role == WeaponPartRole::Trigger) {
        m = glm::translate(m, {0.0f, 0.0f, m_triggerPull * 0.008f});
    } else if (role == WeaponPartRole::LeftHand && isReloading()) {
        const f32 p = reloadProgress();
        const glm::vec3 toMag = spec.magAnchor - spec.leftHandAnchor;
        const glm::vec3 toBolt = (spec.chargingHandleAnchor + glm::vec3(-0.025f, 0.008f, 0.015f)) - spec.leftHandAnchor;

        glm::vec3 offset(0.0f);
        if (p < 0.11f) {
            offset = toMag * smoothStep01(p / 0.11f);
        } else if (p < 0.36f) {
            const f32 drop = smoothStep01((p - 0.11f) / 0.25f);
            offset = toMag + glm::vec3(-0.02f * drop, -0.26f * drop, 0.02f * drop);
        } else if (p < 0.46f) {
            offset = toMag + glm::vec3(-0.02f, -0.26f, 0.02f);
        } else if (p < 0.66f) {
            const f32 drop = 1.0f - smoothStep01((p - 0.46f) / 0.20f);
            offset = toMag + glm::vec3(-0.02f * drop, -0.26f * drop, 0.02f * drop);
        } else if (m_state == WeaponState::ReloadEmpty) {
            if (p < 0.77f) {
                const f32 u = smoothStep01((p - 0.66f) / 0.11f);
                offset = glm::mix(toMag, toBolt, u);
            } else if (p < 0.90f) {
                const f32 rack = smoothBell(p, 0.76f, 0.90f);
                offset = toBolt + glm::vec3(0.0f, 0.0f, rack * 0.082f);
            } else {
                const f32 u = smoothStep01((p - 0.90f) / 0.10f);
                offset = glm::mix(toBolt, glm::vec3(0.0f), u);
            }
        } else {
            const f32 u = smoothStep01((p - 0.66f) / 0.34f);
            offset = glm::mix(toMag, glm::vec3(0.0f), u);
        }
        m = glm::translate(m, offset);
    } else if (role == WeaponPartRole::LeftHand && isInspecting()) {
        const f32 ip = inspectProgress();
        const glm::vec3 toBolt = (spec.chargingHandleAnchor + glm::vec3(-0.024f, 0.010f, 0.014f)) - spec.leftHandAnchor;
        const glm::vec3 toMag = (spec.magAnchor + glm::vec3(-0.012f, -0.028f, 0.010f)) - spec.leftHandAnchor;
        glm::vec3 offset(0.0f);
        if (ip < 0.16f) {
            offset = glm::mix(glm::vec3(0.0f), glm::vec3(-0.025f, -0.015f, 0.020f), smoothStep01(ip / 0.16f));
        } else if (ip < 0.24f) {
            const f32 u = smoothStep01((ip - 0.16f) / 0.08f);
            offset = glm::mix(glm::vec3(-0.025f, -0.015f, 0.020f), toBolt, u);
        } else if (ip < 0.44f) {
            const f32 pull = smoothBell(ip, 0.20f, 0.44f);
            offset = toBolt + glm::vec3(0.0f, 0.0f, pull * 0.056f);
        } else if (ip < 0.52f) {
            const f32 u = smoothStep01((ip - 0.44f) / 0.08f);
            offset = glm::mix(toBolt, toMag, u);
        } else if (ip < 0.68f) {
            const f32 tug = smoothBell(ip, 0.48f, 0.68f);
            offset = toMag + glm::vec3(0.0f, -0.042f * tug, 0.008f * tug);
        } else if (ip < 0.84f) {
            const f32 u = smoothStep01((ip - 0.68f) / 0.16f);
            offset = glm::mix(toMag, glm::vec3(-0.015f, -0.010f, 0.010f), u);
        } else {
            const f32 u = smoothStep01((ip - 0.84f) / 0.16f);
            offset = glm::mix(glm::vec3(-0.015f, -0.010f, 0.010f), glm::vec3(0.0f), u);
        }
        m = glm::translate(m, offset);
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
