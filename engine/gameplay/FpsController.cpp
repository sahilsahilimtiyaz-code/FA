#include "engine/gameplay/FpsController.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace g68 {

void FpsController::reset(glm::vec3 spawnPos, f32 yawRadians) noexcept {
    m_position = spawnPos;
    m_velocity = glm::vec3(0.0f);
    m_desiredHorizVel = glm::vec3(0.0f);
    m_slideVel = glm::vec3(0.0f);
    m_yaw = yawRadians;
    m_pitch = 0.0f;
    m_eyeHeight = m_baseEyeHeight;
    m_currentFovDeg = 75.0f;
    m_adsFovTarget = 52.0f;
    m_walkPhase = 0.0f;
    m_prevStepBucket = 0.0f;
    m_slideTimer = 0.0f;
    m_slideCooldown = 0.0f;
    m_tacSprintStamina = kMaxTacStamina;
    m_tacLatchTimer = 0.0f;
    m_diveTimer = 0.0f;
    m_diveCooldown = 0.0f;
    m_mantleTimer = 0.0f;
    m_mantleStart = glm::vec3(0.0f);
    m_mantleEnd = glm::vec3(0.0f);
    m_crouching = false;
    m_prone = false;
    m_sprinting = false;
    m_tacSprinting = false;
    m_mantling = false;
    m_grounded = true;
    m_prevGrounded = true;
    m_prevCrouchHeld = false;
    m_prevSprintHeld = false;
    m_prevAdsHeld = false;
    m_slideJustStarted = false;
    m_diveJustStarted = false;
    m_mantleJustStarted = false;
    m_footstepTriggered = false;
    m_adsJustToggled = false;
    m_landedThisFrame = false;
    m_camKickAngles = glm::vec3(0.0f);
    m_camKickVel = glm::vec3(0.0f);
    m_camBoneEuler = glm::vec3(0.0f);
    m_camBoneOffset = glm::vec3(0.0f);
    m_landingDip = 0.0f;
    m_landingVel = 0.0f;
    m_fireShakeTimer = 0.0f;
    m_fovPunch = 0.0f;
    m_angularTurnVel = 0.0f;
    m_totalTime = 0.0f;
}

void FpsController::addCameraKick(f32 pitchRad, f32 yawRad, f32 rollRad) noexcept {
    m_camKickVel.x += pitchRad;
    m_camKickVel.y += yawRad;
    m_camKickVel.z += rollRad;
}

void FpsController::update(f32 dt, const InputState& input, PhysicsWorld& physics) noexcept {
    dt = std::clamp(dt, 0.0001f, 0.05f);
    m_totalTime += dt;
    m_slideJustStarted = false;
    m_diveJustStarted = false;
    m_mantleJustStarted = false;
    m_footstepTriggered = false;
    m_landedThisFrame = false;
    const bool adsJustPressed = input.adsHeld && !m_prevAdsHeld;
    m_adsJustToggled = (input.adsHeld != m_prevAdsHeld);
    m_prevAdsHeld = input.adsHeld;
    m_fireShakeTimer = std::max(0.0f, m_fireShakeTimer - dt);
    m_fovPunch *= std::exp(-22.0f * dt);

    // Step camera kick & landing dip critically damped springs cleanly
    {
        f32 rem = dt;
        while (rem > 1e-5f) {
            const f32 h = std::min(rem, 0.004f);
            const glm::vec3 force = -190.0f * m_camKickAngles - 26.0f * m_camKickVel;
            m_camKickVel += force * h;
            m_camKickAngles += m_camKickVel * h;

            const f32 landF = -160.0f * m_landingDip - 22.0f * m_landingVel;
            m_landingVel += landF * h;
            m_landingDip += m_landingVel * h;
            rem -= h;
        }
    }

    m_yaw -= input.lookDeltaX;
    m_pitch = std::clamp(m_pitch - input.lookDeltaY, glm::radians(-85.0f), glm::radians(85.0f));
    const f32 instTurnRate = std::clamp((input.lookDeltaX / std::max(dt, 0.004f)) * 0.22f, -1.0f, 1.0f);
    m_angularTurnVel = glm::mix(m_angularTurnVel, instTurnRate, 1.0f - std::exp(-18.0f * dt));

    const glm::vec3 flatForward(-std::sin(m_yaw), 0.0f, -std::cos(m_yaw));
    const glm::vec3 flatRight(std::cos(m_yaw), 0.0f, -std::sin(m_yaw));

    glm::vec2 moveInput(input.moveX, input.moveY);
    const f32 inputLen = glm::length(moveInput);
    if (inputLen > 1.0f) {
        moveInput /= inputLen;
    }

    const glm::vec3 wishDir = flatRight * moveInput.x + flatForward * moveInput.y;
    const f32 horizSpeed = glm::length(glm::vec2(m_velocity.x, m_velocity.z));

    m_slideCooldown = std::max(0.0f, m_slideCooldown - dt);
    m_diveCooldown = std::max(0.0f, m_diveCooldown - dt);
    m_tacLatchTimer = std::max(0.0f, m_tacLatchTimer - dt);

    const bool sprintJustPressed = input.sprint && !m_prevSprintHeld;
    m_prevSprintHeld = input.sprint;
    if (sprintJustPressed && input.moveY > 0.25f) {
        if (m_tacLatchTimer > 0.0f) {
            // Double-tap Sprint toggles immediate Tac Sprint if stamina available
            m_tacSprinting = (m_tacSprintStamina > 0.25f);
        }
        m_tacLatchTimer = 0.34f;
    }

    const bool crouchJustPressed = input.crouchOrSlide && !m_prevCrouchHeld;
    m_prevCrouchHeld = input.crouchOrSlide;

    // Smooth Mantle / Vault arc override
    if (m_mantling) {
        constexpr f32 kMantleDur = 0.34f;
        m_mantleTimer += dt;
        const f32 u = std::clamp(m_mantleTimer / kMantleDur, 0.0f, 1.0f);
        const f32 easeY = u < 0.6f ? (u / 0.6f) : 1.0f;
        const f32 easeXZ = std::max(0.0f, (u - 0.12f) / 0.88f);
        const glm::vec3 curPos(
            glm::mix(m_mantleStart.x, m_mantleEnd.x, easeXZ),
            glm::mix(m_mantleStart.y, m_mantleEnd.y, easeY * easeY * (3.0f - 2.0f * easeY)),
            glm::mix(m_mantleStart.z, m_mantleEnd.z, easeXZ));
        physics.teleportCharacter(curPos);
        m_position = physics.characterPosition();
        m_velocity = glm::vec3(0.0f);
        m_grounded = false;
        m_crouching = false;
        m_prone = false;
        m_sprinting = false;
        m_tacSprinting = false;
        m_eyeHeight = glm::mix(m_eyeHeight, 1.48f, 1.0f - std::exp(-16.0f * dt));
        m_currentFovDeg = glm::mix(m_currentFovDeg, 77.0f, 1.0f - std::exp(-14.0f * dt));
        if (u >= 1.0f) {
            m_mantling = false;
            m_mantleTimer = 0.0f;
        }
        return;
    }

    // Prone toggle & wake-up triggers
    if (input.pronePressed && m_slideTimer <= 0.0f && m_diveTimer <= 0.0f) {
        if (m_tacSprinting || (m_sprinting && horizSpeed > 6.8f)) {
            // Sprint/Tac-Sprint + Prone button triggers Dolphin Dive!
            m_diveTimer = 0.65f;
            m_diveCooldown = 1.05f;
            const glm::vec3 diveDir = (glm::length(wishDir) > 0.05f) ? glm::normalize(wishDir) : flatForward;
            m_slideVel = diveDir * 10.6f;
            m_prone = true;
            m_crouching = false;
            m_sprinting = false;
            m_tacSprinting = false;
            m_diveJustStarted = true;
            m_landingVel -= 0.45f;
            physics.updateCharacter(dt, m_slideVel, false, false, m_slideVel, true, true, true, m_slideVel + glm::vec3(0.0f, 4.1f, 0.0f));
            m_position = physics.characterPosition();
            m_velocity = physics.characterVelocity();
            return;
        }
        m_prone = !m_prone;
        if (m_prone) {
            m_crouching = false;
            m_sprinting = false;
            m_tacSprinting = false;
        }
    }

    // Explicit Dive trigger (e.g. X key or double-tap crouch while sprinting)
    if (input.divePressed && m_grounded && m_diveCooldown <= 0.0f && m_diveTimer <= 0.0f && (m_sprinting || m_tacSprinting || horizSpeed > 5.8f)) {
        m_diveTimer = 0.65f;
        m_diveCooldown = 1.05f;
        const glm::vec3 diveDir = (glm::length(wishDir) > 0.05f) ? glm::normalize(wishDir) : flatForward;
        m_slideVel = diveDir * 10.6f;
        m_prone = true;
        m_crouching = false;
        m_sprinting = false;
        m_tacSprinting = false;
        m_slideTimer = 0.0f;
        m_diveJustStarted = true;
        m_landingVel -= 0.45f;
        physics.updateCharacter(dt, m_slideVel, false, false, m_slideVel, true, true, true, m_slideVel + glm::vec3(0.0f, 4.1f, 0.0f));
        m_position = physics.characterPosition();
        m_velocity = physics.characterVelocity();
        return;
    }

    if (m_diveTimer > 0.0f) {
        m_diveTimer = std::max(0.0f, m_diveTimer - dt);
        m_prone = true;
        m_crouching = false;
        m_sprinting = false;
        m_tacSprinting = false;
        const f32 decay = std::exp(-2.6f * dt);
        m_slideVel.x *= decay;
        m_slideVel.z *= decay;
    }

    // Tactical Slide trigger
    if (m_diveTimer <= 0.0f && crouchJustPressed && m_grounded && horizSpeed > 5.4f && m_slideCooldown <= 0.0f && m_slideTimer <= 0.0f) {
        m_slideTimer = 0.58f;
        m_slideCooldown = 0.80f;
        const glm::vec3 slideDir = (glm::length(wishDir) > 0.05f) ? glm::normalize(wishDir) : flatForward;
        m_slideVel = slideDir * (m_tacSprinting ? 12.6f : 11.6f);
        m_prone = false;
        m_tacSprinting = false;
        m_slideJustStarted = true;
    }

    // Warzone Slide-Cancel: Jump OR ADS tap immediately cancels slide and resets tactical readiness
    if (m_slideTimer > 0.0f && (input.jumpPressed || adsJustPressed)) {
        m_slideTimer = 0.0f;
        m_slideCooldown = 0.22f;
        m_crouching = false;
        m_prone = false;
        m_desiredHorizVel = wishDir * 6.8f;
        addCameraKick(0.022f, 0.0f, -0.025f);
    }

    if (m_slideTimer > 0.0f) {
        m_slideTimer = std::max(0.0f, m_slideTimer - dt);
        m_crouching = true;
        m_prone = false;
        m_sprinting = false;
        m_tacSprinting = false;
        const f32 decay = std::exp(-3.1f * dt);
        m_slideVel.x *= decay;
        m_slideVel.z *= decay;
    } else if (m_diveTimer <= 0.0f) {
        if (input.jumpPressed || (input.sprint && input.moveY > 0.5f && !input.adsHeld && !input.fireHeld)) {
            m_prone = false;
        }
        m_crouching = !m_prone && input.crouchOrSlide;
        const bool canSprint = !m_crouching && !m_prone && !input.adsHeld && !input.fireHeld && (input.moveY > 0.2f);
        const bool wantsBaseSprint = canSprint && (input.sprint || input.tacSprint);

        if (wantsBaseSprint && (input.tacSprint || m_tacSprinting) && m_tacSprintStamina > 0.08f) {
            m_tacSprinting = true;
            m_sprinting = true;
            m_tacSprintStamina = std::max(0.0f, m_tacSprintStamina - dt);
        } else {
            m_tacSprinting = false;
            m_sprinting = wantsBaseSprint;
            m_tacSprintStamina = std::min(kMaxTacStamina, m_tacSprintStamina + dt * (wantsBaseSprint ? 0.35f : 1.05f));
        }

        const f32 maxSpeed = m_prone ? 2.15f
            : (m_crouching ? 3.25f
                : (m_tacSprinting ? 9.15f
                    : (m_sprinting ? 7.65f : (input.adsHeld ? 3.85f : 5.25f))));
        const glm::vec3 targetVel = wishDir * maxSpeed;
        const f32 accelRate = m_grounded ? 18.5f : 5.5f;
        const f32 alpha = 1.0f - std::exp(-accelRate * dt);
        m_desiredHorizVel.x = glm::mix(m_desiredHorizVel.x, targetVel.x, alpha);
        m_desiredHorizVel.z = glm::mix(m_desiredHorizVel.z, targetVel.z, alpha);
    }

    // Ledge Mantle / Vault check before normal jump when moving forward against waist-chest cover
    bool wantsJump = false;
    if (input.jumpPressed && !m_prone && m_diveTimer <= 0.0f) {
        if (input.moveY > 0.15f) {
            f32 ledgeY = 0.0f;
            glm::vec3 landPos{0.0f};
            if (physics.probeMantleLedge(m_position, flatForward, ledgeY, landPos)) {
                (void)ledgeY;
                m_mantling = true;
                m_mantleTimer = 0.0f;
                m_mantleStart = m_position;
                m_mantleEnd = landPos;
                m_mantleJustStarted = true;
                m_slideTimer = 0.0f;
                m_crouching = false;
                m_prone = false;
                addCameraKick(-0.045f, 0.0f, 0.040f);
            }
        }
        if (!m_mantling && m_grounded) {
            wantsJump = true;
        }
    }

    // Smooth ladder ascent when moving forward against gantry ladders
    bool onLadder = false;
    glm::vec3 ladderVel(0.0f);
    if (!m_mantling && !m_prone && input.moveY > 0.25f && physics.isNearLadder(m_position)) {
        onLadder = true;
        ladderVel = glm::vec3(m_desiredHorizVel.x * 0.45f, 4.45f, m_desiredHorizVel.z * 0.45f);
    }

    physics.updateCharacter(dt, m_desiredHorizVel, wantsJump, m_crouching, m_slideVel,
                            (m_slideTimer > 0.0f || m_diveTimer > 0.0f), m_prone, onLadder, ladderVel);

    m_position = physics.characterPosition();
    m_velocity = physics.characterVelocity();
    m_prevGrounded = m_grounded;
    m_grounded = physics.isCharacterGrounded();
    m_crouching = physics.isCharacterCrouched();
    m_prone = m_prone || physics.isCharacterProne();

    if (!m_prevGrounded && m_grounded) {
        m_landedThisFrame = true;
        m_landingVel -= (m_diveTimer > 0.0f) ? 1.10f : 0.72f;
    }

    const f32 targetEye = m_prone ? 0.50f : ((m_slideTimer > 0.0f) ? 0.86f : (m_crouching ? 1.00f : m_baseEyeHeight));
    m_eyeHeight = glm::mix(m_eyeHeight, targetEye, 1.0f - std::exp(-14.0f * dt));

    const f32 targetFov = input.adsHeld ? m_adsFovTarget
        : (m_slideTimer > 0.0f ? 82.0f
            : (m_tacSprinting || m_diveTimer > 0.0f ? 80.5f : (m_sprinting ? 77.5f : 75.0f)));
    m_currentFovDeg = glm::mix(m_currentFovDeg, targetFov, 1.0f - std::exp(-16.0f * dt));

    if (m_grounded && m_slideTimer <= 0.0f && m_diveTimer <= 0.0f) {
        const f32 curHoriz = glm::length(glm::vec2(m_velocity.x, m_velocity.z));
        if (curHoriz > 0.8f) {
            m_walkPhase += curHoriz * dt * 1.55f;
            const f32 stepBucket = std::floor(m_walkPhase / 3.14159265f);
            if (stepBucket > m_prevStepBucket) {
                m_prevStepBucket = stepBucket;
                m_footstepTriggered = true;
            }
        }
    }
}

glm::vec3 FpsController::eyePosition() const noexcept {
    const f32 bob = (m_grounded && m_slideTimer <= 0.0f) ? std::sin(m_walkPhase * 2.0f) * 0.025f * speedNormalized() : 0.0f;
    return m_position + glm::vec3(0.0f, m_eyeHeight + bob + m_landingDip + m_camBoneOffset.y, 0.0f);
}

glm::vec3 FpsController::forwardDir() const noexcept {
    const f32 effYaw = m_yaw + m_camKickAngles.y + m_camBoneEuler.y;
    const f32 effPitch = std::clamp(m_pitch + m_camKickAngles.x + m_camBoneEuler.x, glm::radians(-88.0f), glm::radians(88.0f));
    const f32 cp = std::cos(effPitch);
    return glm::normalize(glm::vec3(-std::sin(effYaw) * cp, std::sin(effPitch), -std::cos(effYaw) * cp));
}

glm::vec3 FpsController::rightDir() const noexcept {
    return glm::normalize(glm::cross(forwardDir(), glm::vec3(0.0f, 1.0f, 0.0f)));
}

glm::mat4 FpsController::viewMatrix() const noexcept {
    const glm::vec3 eye = eyePosition();
    const glm::vec3 fwd = forwardDir();
    const f32 shakeAmp = (m_fireShakeTimer > 0.0f) ? (m_fireShakeTimer / 0.09f) * 0.0055f : 0.0f;
    const f32 microRoll = m_camKickAngles.z + m_camBoneEuler.z + std::sin(m_totalTime * 115.0f) * shakeAmp;
    const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::normalize(glm::cross(right, fwd) + right * microRoll);
    return glm::lookAt(eye, eye + fwd, up);
}

f32 FpsController::speedNormalized() const noexcept {
    const f32 horiz = std::sqrt(m_velocity.x * m_velocity.x + m_velocity.z * m_velocity.z);
    return std::clamp(horiz / 7.8f, 0.0f, 1.0f);
}

} // namespace g68
