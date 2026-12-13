#pragma once

#include "Math.hpp"

#include <cmath>
#include <cstdint>

namespace drydock7 {

enum class WeaponArchetype : uint8_t {
  CoastalAR = 0,
  CoastalSMG = 1,
  TacticalPistol = 2,
  BoltSniper = 3,
};

struct WeaponFeelSpec {
  WeaponArchetype archetype = WeaponArchetype::CoastalAR;

  // Recoil impulse per shot
  float verticalKickDeg = 1.45f;
  float horizontalJitterDeg = 0.52f;
  float zKickbackMeters = 0.036f;
  float viewmodelPitchKickDeg = 3.2f;
  float fovPunchDeg = 1.15f;

  // Spring-damper recovery constants (stiffness & damping)
  float recoilStiffness = 145.0f;
  float recoilDamping = 18.5f;
  float kickbackStiffness = 210.0f;
  float kickbackDamping = 22.0f;

  // Hip vs ADS pose & FOV (right-handed camera space: +X right, +Y up, -Z forward)
  Vec3 hipOffset = {0.18f, -0.17f, -0.38f};
  Vec3 adsOffset = {0.0f, -0.105f, -0.28f};
  float hipFovDeg = 82.0f;
  float adsFovDeg = 56.0f;
  float adsSpeed = 14.5f;

  // Angled Warzone-style tactical sprint posture
  Vec3 tacSprintOffset = {-0.05f, -0.04f, -0.05f};
  Vec3 tacSprintRotDeg = {22.0f, 34.0f, -26.0f};  // Pitch up, yaw inward, canted roll
  float tacSprintSpeed = 11.5f;

  // Movement bob & look sway
  float walkBobFreq = 9.2f;
  float sprintBobFreq = 13.8f;
  float bobAmplitude = 0.012f;
  float swayClampDeg = 4.2f;

  static WeaponFeelSpec makeCoastalAR() noexcept { return WeaponFeelSpec{}; }

  static WeaponFeelSpec makeCoastalSMG() noexcept {
    WeaponFeelSpec s;
    s.archetype = WeaponArchetype::CoastalSMG;
    s.verticalKickDeg = 1.05f;
    s.horizontalJitterDeg = 0.68f;
    s.zKickbackMeters = 0.026f;
    s.viewmodelPitchKickDeg = 2.4f;
    s.fovPunchDeg = 0.85f;
    s.recoilStiffness = 175.0f;
    s.recoilDamping = 20.5f;
    s.adsFovDeg = 62.0f;
    s.adsSpeed = 18.0f;
    return s;
  }

  static WeaponFeelSpec makeTacticalPistol() noexcept {
    WeaponFeelSpec s;
    s.archetype = WeaponArchetype::TacticalPistol;
    s.verticalKickDeg = 1.95f;
    s.horizontalJitterDeg = 0.35f;
    s.zKickbackMeters = 0.030f;
    s.viewmodelPitchKickDeg = 5.4f;
    s.fovPunchDeg = 0.95f;
    s.adsFovDeg = 64.0f;
    s.adsSpeed = 21.0f;
    return s;
  }

  static WeaponFeelSpec makeBoltSniper() noexcept {
    WeaponFeelSpec s;
    s.archetype = WeaponArchetype::BoltSniper;
    s.verticalKickDeg = 4.4f;
    s.horizontalJitterDeg = 0.45f;
    s.zKickbackMeters = 0.062f;
    s.viewmodelPitchKickDeg = 7.2f;
    s.fovPunchDeg = 2.4f;
    s.recoilStiffness = 95.0f;
    s.recoilDamping = 14.5f;
    s.adsFovDeg = 28.0f;
    s.adsSpeed = 9.0f;
    return s;
  }
};

struct WeaponFeelInput {
  float moveSpeed01 = 0.0f;     // [0..1] normalized horizontal movement speed
  float strafeInput = 0.0f;     // [-1..+1] left/right strafe
  float lookDeltaX = 0.0f;      // yaw delta deg this frame
  float lookDeltaY = 0.0f;      // pitch delta deg this frame
  bool adsHeld = false;
  bool sprintHeld = false;
  bool grounded = true;
  bool crouching = false;
};

struct WeaponFeelOutput {
  Vec3 viewmodelPosition;       // Camera-space local weapon offset
  Vec3 viewmodelRotationDeg;    // Camera-space local Euler tilt (pitch, yaw, roll)
  float cameraPitchRecoilDeg = 0.0f;
  float cameraYawRecoilDeg = 0.0f;
  float cameraRollDeg = 0.0f;
  float fovDeg = 82.0f;
  float adsBlend = 0.0f;
  float tacSprintBlend = 0.0f;
  float adsVignette = 0.0f;
  float boltBlowback01 = 0.0f;  // [0..1] slide/bolt rear displacement
};

// Zero-allocation procedural first-person weapon feel & camera recoil controller.
class WeaponFeelController {
 public:
  explicit WeaponFeelController(const WeaponFeelSpec& spec = WeaponFeelSpec::makeCoastalAR()) noexcept
      : spec_(spec), currentFovDeg_(spec.hipFovDeg) {}

  void setSpec(const WeaponFeelSpec& spec) noexcept {
    spec_ = spec;
    currentFovDeg_ = lerpf(spec_.hipFovDeg, spec_.adsFovDeg, adsBlend_);
  }

  const WeaponFeelSpec& spec() const noexcept { return spec_; }

  void reset() noexcept {
    recoilPitch_ = 0.0f;
    recoilPitchVel_ = 0.0f;
    recoilYaw_ = 0.0f;
    recoilYawVel_ = 0.0f;
    zKick_ = 0.0f;
    zKickVel_ = 0.0f;
    vmPitchKick_ = 0.0f;
    vmPitchKickVel_ = 0.0f;
    fovPunch_ = 0.0f;
    boltBlowback_ = 0.0f;
    adsBlend_ = 0.0f;
    tacSprintBlend_ = 0.0f;
    bobPhase_ = 0.0f;
    swayYaw_ = 0.0f;
    swayPitch_ = 0.0f;
    strafeRoll_ = 0.0f;
    currentFovDeg_ = spec_.hipFovDeg;
  }

  // Trigger a single shot impulse; rngSigned in [-1, +1] controls horizontal jitter.
  void triggerShot(float rngSigned) noexcept {
    const float adsControl = lerpf(1.0f, 0.62f, adsBlend_);
    const float jitter = clampf(rngSigned, -1.0f, 1.0f);

    recoilPitchVel_ += spec_.verticalKickDeg * 14.0f * adsControl;
    recoilYawVel_ += jitter * spec_.horizontalJitterDeg * 15.0f * adsControl;
    zKickVel_ += spec_.zKickbackMeters * 18.0f * lerpf(1.0f, 0.72f, adsBlend_);
    vmPitchKickVel_ += spec_.viewmodelPitchKickDeg * 16.0f * adsControl;
    fovPunch_ = std::min(spec_.fovPunchDeg * 2.2f, fovPunch_ + spec_.fovPunchDeg * adsControl);
    boltBlowback_ = 1.0f;
  }

  WeaponFeelOutput update(float rawDt, const WeaponFeelInput& in) noexcept {
    const float dt = clampf(rawDt, 0.0f, 0.05f);

    // ADS and tactical sprint state blending (ADS cancels tac sprint immediately)
    const float targetAds = in.adsHeld ? 1.0f : 0.0f;
    const bool wantsTacSprint = in.sprintHeld && !in.adsHeld && in.grounded && in.moveSpeed01 > 0.35f;
    const float targetTacSprint = wantsTacSprint ? 1.0f : 0.0f;

    adsBlend_ = expDecay(adsBlend_, targetAds, spec_.adsSpeed, dt);
    tacSprintBlend_ = expDecay(tacSprintBlend_, targetTacSprint, spec_.tacSprintSpeed, dt);

    // Spring-damper integration (semi-implicit Euler, unconditionally stable for dt <= 0.05s)
    auto stepSpring = [dt](float& pos, float& vel, float k, float c) noexcept {
      const float accel = -k * pos - c * vel;
      vel += accel * dt;
      pos += vel * dt;
    };

    stepSpring(recoilPitch_, recoilPitchVel_, spec_.recoilStiffness, spec_.recoilDamping);
    stepSpring(recoilYaw_, recoilYawVel_, spec_.recoilStiffness * 1.15f, spec_.recoilDamping * 1.1f);
    stepSpring(zKick_, zKickVel_, spec_.kickbackStiffness, spec_.kickbackDamping);
    stepSpring(vmPitchKick_, vmPitchKickVel_, spec_.kickbackStiffness * 0.9f, spec_.kickbackDamping * 0.95f);

    fovPunch_ = expDecay(fovPunch_, 0.0f, 16.0f, dt);
    boltBlowback_ = expDecay(boltBlowback_, 0.0f, 26.0f, dt);

    // Look lag sway & strafe roll
    const float swayScale = lerpf(1.0f, 0.28f, adsBlend_);
    const float targetSwayYaw = clampf(-in.lookDeltaX * 0.45f, -spec_.swayClampDeg, spec_.swayClampDeg) * swayScale;
    const float targetSwayPitch = clampf(-in.lookDeltaY * 0.35f, -spec_.swayClampDeg, spec_.swayClampDeg) * swayScale;
    swayYaw_ = expDecay(swayYaw_, targetSwayYaw, 11.0f, dt);
    swayPitch_ = expDecay(swayPitch_, targetSwayPitch, 11.0f, dt);
    strafeRoll_ = expDecay(strafeRoll_, -in.strafeInput * lerpf(2.8f, 0.7f, adsBlend_), 10.0f, dt);

    // Figure-8 walk/sprint weapon bob
    const float speed = clampf(in.moveSpeed01, 0.0f, 1.0f);
    const float freq = lerpf(spec_.walkBobFreq, spec_.sprintBobFreq, tacSprintBlend_);
    if (in.grounded && speed > 0.05f) {
      bobPhase_ += dt * freq * (0.45f + 0.55f * speed);
    }
    const float bobWeight = (in.grounded ? speed : 0.1f) * lerpf(1.0f, 0.16f, adsBlend_);
    const float bobX = std::cos(bobPhase_) * spec_.bobAmplitude * bobWeight * lerpf(1.0f, 1.65f, tacSprintBlend_);
    const float bobY = std::fabs(std::sin(bobPhase_)) * spec_.bobAmplitude * 1.15f * bobWeight;

    // Compose viewmodel local transform
    const Vec3 basePos = lerp(spec_.hipOffset, spec_.adsOffset, adsBlend_);
    const Vec3 sprintPos = spec_.tacSprintOffset * tacSprintBlend_;
    const Vec3 crouchOffset = in.crouching ? Vec3{0.0f, -0.012f, 0.008f} * (1.0f - adsBlend_) : Vec3{};

    WeaponFeelOutput out;
    out.viewmodelPosition = {
        basePos.x + sprintPos.x + crouchOffset.x + bobX,
        basePos.y + sprintPos.y + crouchOffset.y - bobY,
        basePos.z + sprintPos.z + crouchOffset.z + zKick_,  // +Z kicks back toward camera
    };
    out.viewmodelRotationDeg = {
        spec_.tacSprintRotDeg.x * tacSprintBlend_ + vmPitchKick_ + swayPitch_,
        spec_.tacSprintRotDeg.y * tacSprintBlend_ + swayYaw_ + recoilYaw_ * 0.45f,
        spec_.tacSprintRotDeg.z * tacSprintBlend_ + strafeRoll_,
    };

    const float targetFov = lerpf(spec_.hipFovDeg, spec_.adsFovDeg, adsBlend_) +
                            tacSprintBlend_ * 3.5f + fovPunch_;
    currentFovDeg_ = expDecay(currentFovDeg_, targetFov, 22.0f, dt);

    out.cameraPitchRecoilDeg = recoilPitch_;
    out.cameraYawRecoilDeg = recoilYaw_;
    out.cameraRollDeg = strafeRoll_ * 0.35f;
    out.fovDeg = currentFovDeg_;
    out.adsBlend = adsBlend_;
    out.tacSprintBlend = tacSprintBlend_;
    out.adsVignette = adsBlend_ * (spec_.archetype == WeaponArchetype::BoltSniper ? 0.52f : 0.24f);
    out.boltBlowback01 = boltBlowback_;
    return out;
  }

 private:
  WeaponFeelSpec spec_;
  float recoilPitch_ = 0.0f;
  float recoilPitchVel_ = 0.0f;
  float recoilYaw_ = 0.0f;
  float recoilYawVel_ = 0.0f;
  float zKick_ = 0.0f;
  float zKickVel_ = 0.0f;
  float vmPitchKick_ = 0.0f;
  float vmPitchKickVel_ = 0.0f;
  float fovPunch_ = 0.0f;
  float boltBlowback_ = 0.0f;
  float adsBlend_ = 0.0f;
  float tacSprintBlend_ = 0.0f;
  float bobPhase_ = 0.0f;
  float swayYaw_ = 0.0f;
  float swayPitch_ = 0.0f;
  float strafeRoll_ = 0.0f;
  float currentFovDeg_ = 82.0f;
};

}  // namespace drydock7
