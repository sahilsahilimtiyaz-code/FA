#pragma once

#include "engine/core/Types.hpp"
#include "engine/animation/SkeletalAnimator.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <array>

namespace g68 {

enum class FingerCurlPreset : u8 {
    Rest = 0,
    PistolGrip = 1,
    RifleHandguard = 2,
    PistolSupport = 3,
    MagGrab = 4,
};

struct ArmIkChain {
    i32 shoulderIdx = -1;
    i32 upperArmIdx = -1;
    i32 forearmIdx  = -1;
    i32 handIdx     = -1;
    f32 upperLen    = 0.23f;
    f32 lowerLen    = 0.24f;
    // Ordered: Thumb(0..2), Index(3..5), Middle(6..8), Ring(9..11), Pinky(12..14)
    std::array<i32, 15> fingerBones{
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };

    bool isValid() const noexcept {
        return upperArmIdx >= 0 && forearmIdx >= 0 && handIdx >= 0;
    }
};

struct TwoBoneIkResult {
    f32 targetReachDist = 0.0f;
    f32 clampedDist     = 0.0f;
    f32 finalHandError  = 0.0f;
    bool clamped        = false;
    bool solved         = false;
};

class TwoBoneIK {
public:
    // Analytical Law-of-Cosines Two-Bone IK solver operating in rig/armature local space.
    // Clamps reach to 99.5% of total arm length (lenA + lenB) to avoid full-extension snap or NaN matrices.
    // Updates clavicle lean (when reach > 85%), UpperArm, Forearm, and Hand local poses and refreshes FK + skin matrices.
    static TwoBoneIkResult solveArm(SkeletalAnimator& animator,
                                    const ArmIkChain& chain,
                                    const glm::vec3& targetArmaturePos,
                                    const glm::quat& targetArmatureRot,
                                    const glm::vec3& poleHintArmaturePos,
                                    f32 ikWeight = 1.0f) noexcept;

    // Applies smooth procedural finger curl angles around each phalanx's local curl axis (restPose * curlQuat).
    static void applyFingerCurlPreset(SkeletalAnimator& animator,
                                      const ArmIkChain& chain,
                                      FingerCurlPreset presetA,
                                      FingerCurlPreset presetB,
                                      f32 blendAlpha,
                                      bool isRightHand,
                                      f32 triggerPull = 0.0f) noexcept;
};

} // namespace g68
