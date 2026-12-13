#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/InputState.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include <glm/glm.hpp>
#include <algorithm>

namespace g68 {

class FpsController {
public:
    void reset(glm::vec3 spawnPos = {0.0f, 0.0f, 11.5f}, f32 yawRadians = 0.0f) noexcept;
    void setBaseEyeHeight(f32 eyeHeightMeters) noexcept {
        m_baseEyeHeight = std::clamp(eyeHeightMeters, 1.4f, 2.0f);
    }
    void update(f32 dt, const InputState& input, PhysicsWorld& physics) noexcept;

    void addCameraKick(f32 pitchRad, f32 yawRad, f32 rollRad) noexcept;
    void setCameraBoneDelta(const glm::vec3& eulerRad, const glm::vec3& posOffset) noexcept {
        m_camBoneEuler = eulerRad;
        m_camBoneOffset = posOffset;
    }
    void notifyWeaponFired(f32 kickScale = 1.0f) noexcept {
        m_fireShakeTimer = 0.095f;
        m_fovPunch = std::min(3.4f, m_fovPunch + 1.15f * std::clamp(kickScale, 0.4f, 2.2f));
    }
    void setAdsFovTarget(f32 fovDeg) noexcept { m_adsFovTarget = std::clamp(fovDeg, 35.0f, 70.0f); }

    glm::vec3 eyePosition() const noexcept;
    glm::vec3 forwardDir() const noexcept;
    glm::vec3 rightDir() const noexcept;
    glm::mat4 viewMatrix() const noexcept;
    f32 currentFovDegrees() const noexcept { return m_currentFovDeg + m_fovPunch; }
    f32 angularTurnVelocity() const noexcept { return m_angularTurnVel; }
    f32 speedNormalized() const noexcept;
    bool isSliding() const noexcept { return m_slideTimer > 0.0f; }
    bool isSprinting() const noexcept { return m_sprinting; }
    bool isTacSprinting() const noexcept { return m_tacSprinting; }
    bool isCrouching() const noexcept { return m_crouching; }
    bool isProne() const noexcept { return m_prone; }
    bool isDiving() const noexcept { return m_diveTimer > 0.0f; }
    bool isMantling() const noexcept { return m_mantling; }
    bool isGrounded() const noexcept { return m_grounded; }
    f32 walkCyclePhase() const noexcept { return m_walkPhase; }
    f32 tacSprintStaminaNormalized() const noexcept { return std::clamp(m_tacSprintStamina / kMaxTacStamina, 0.0f, 1.0f); }

    // Per-frame audio/gameplay event flags
    bool slideJustStarted() const noexcept { return m_slideJustStarted; }
    bool diveJustStarted() const noexcept { return m_diveJustStarted; }
    bool mantleJustStarted() const noexcept { return m_mantleJustStarted; }
    bool footstepJustTriggered() const noexcept { return m_footstepTriggered; }
    bool adsJustToggled() const noexcept { return m_adsJustToggled; }
    bool landedThisFrame() const noexcept { return m_landedThisFrame; }

private:
    static constexpr f32 kMaxTacStamina = 3.8f;

    glm::vec3 m_position{0.0f, 0.0f, 11.5f};
    glm::vec3 m_velocity{0.0f, 0.0f, 0.0f};
    glm::vec3 m_desiredHorizVel{0.0f, 0.0f, 0.0f};
    glm::vec3 m_slideVel{0.0f, 0.0f, 0.0f};
    glm::vec3 m_mantleStart{0.0f};
    glm::vec3 m_mantleEnd{0.0f};

    f32 m_yaw = 0.0f;
    f32 m_pitch = 0.0f;
    f32 m_baseEyeHeight = 1.80f;
    f32 m_eyeHeight = 1.80f;
    f32 m_currentFovDeg = 75.0f;
    f32 m_adsFovTarget = 52.0f;
    f32 m_walkPhase = 0.0f;
    f32 m_prevStepBucket = 0.0f;
    f32 m_slideTimer = 0.0f;
    f32 m_slideCooldown = 0.0f;
    f32 m_tacSprintStamina = kMaxTacStamina;
    f32 m_tacLatchTimer = 0.0f;
    f32 m_diveTimer = 0.0f;
    f32 m_diveCooldown = 0.0f;
    f32 m_mantleTimer = 0.0f;
    bool m_crouching = false;
    bool m_prone = false;
    bool m_sprinting = false;
    bool m_tacSprinting = false;
    bool m_mantling = false;
    bool m_grounded = true;
    bool m_prevGrounded = true;
    bool m_prevCrouchHeld = false;
    bool m_prevSprintHeld = false;
    bool m_prevAdsHeld = false;
    bool m_slideJustStarted = false;
    bool m_diveJustStarted = false;
    bool m_mantleJustStarted = false;
    bool m_footstepTriggered = false;
    bool m_adsJustToggled = false;
    bool m_landedThisFrame = false;

    glm::vec3 m_camKickAngles{0.0f};
    glm::vec3 m_camKickVel{0.0f};
    glm::vec3 m_camBoneEuler{0.0f};
    glm::vec3 m_camBoneOffset{0.0f};
    f32 m_landingDip = 0.0f;
    f32 m_landingVel = 0.0f;
    f32 m_fireShakeTimer = 0.0f;
    f32 m_fovPunch = 0.0f;
    f32 m_angularTurnVel = 0.0f;
    f32 m_totalTime = 0.0f;
};

} // namespace g68
