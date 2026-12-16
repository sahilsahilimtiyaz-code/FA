#include "engine/animation/TwoBoneIK.hpp"
#include <algorithm>
#include <cmath>

namespace g68 {

namespace {

bool isFiniteVec3(const glm::vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool isFiniteQuat(const glm::quat& q) noexcept {
    return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
}

glm::quat extractOrthonormalRot(const glm::mat4& m) noexcept {
    glm::vec3 x = glm::vec3(m[0]);
    glm::vec3 y = glm::vec3(m[1]);
    glm::vec3 z = glm::vec3(m[2]);
    const f32 lx = glm::length(x);
    const f32 ly = glm::length(y);
    const f32 lz = glm::length(z);
    if (lx < 1e-6f || ly < 1e-6f || lz < 1e-6f) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    x /= lx;
    y = y - x * glm::dot(y, x);
    const f32 ly2 = glm::length(y);
    if (ly2 < 1e-6f) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    y /= ly2;
    z = glm::cross(x, y);
    if (glm::dot(z, glm::vec3(m[2])) < 0.0f) {
        z = -z;
    }
    glm::mat3 r(x, y, glm::normalize(z));
    return glm::normalize(glm::quat_cast(r));
}

glm::quat shortestArcQuat(const glm::vec3& fromDir, const glm::vec3& toDir) noexcept {
    const f32 d = std::clamp(glm::dot(fromDir, toDir), -1.0f, 1.0f);
    if (d > 0.99995f) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    if (d < -0.99995f) {
        glm::vec3 axis = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), fromDir);
        if (glm::dot(axis, axis) < 1e-5f) {
            axis = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), fromDir);
        }
        return glm::angleAxis(3.14159265f, glm::normalize(axis));
    }
    const glm::vec3 c = glm::cross(fromDir, toDir);
    return glm::normalize(glm::quat(1.0f + d, c.x, c.y, c.z));
}

glm::quat slerpSafe(const glm::quat& a, const glm::quat& b, f32 t) noexcept {
    glm::quat bb = (glm::dot(a, b) < 0.0f) ? -b : b;
    return glm::normalize(glm::slerp(a, bb, std::clamp(t, 0.0f, 1.0f)));
}

void setLocalRot(SkeletalAnimator& anim, i32 boneIdx, const glm::quat& rot) noexcept {
    if (boneIdx < 0 || !isFiniteQuat(rot)) return;
    BoneTRS trs = anim.boneLocalPose(static_cast<u32>(boneIdx));
    trs.r = glm::normalize(rot);
    anim.setBoneLocalPose(boneIdx, trs);
}

glm::quat parentGlobalRot(const SkeletalAnimator& anim, i32 boneIdx) noexcept {
    const auto& parents = anim.rig().parentIndices;
    if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= parents.size()) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    const i32 p = parents[static_cast<size_t>(boneIdx)];
    if (p < 0) {
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    }
    return extractOrthonormalRot(anim.nodeGlobalMatrix(p));
}

} // namespace

TwoBoneIkResult TwoBoneIK::solveArm(SkeletalAnimator& animator,
                                    const ArmIkChain& chain,
                                    const glm::vec3& targetArmaturePos,
                                    const glm::quat& targetArmatureRot,
                                    const glm::vec3& poleHintArmaturePos,
                                    f32 ikWeight) noexcept {
    TwoBoneIkResult res{};
    if (!chain.isValid() || ikWeight <= 1e-4f ||
        !isFiniteVec3(targetArmaturePos) || !isFiniteQuat(targetArmatureRot) ||
        !isFiniteVec3(poleHintArmaturePos)) {
        return res;
    }

    const SkeletalRig& rig = animator.rig();
    const auto& rest = rig.restPose;
    auto resetBoneToRest = [&](i32 idx) {
        if (idx >= 0 && static_cast<size_t>(idx) < rest.size()) {
            animator.setBoneLocalPose(idx, rest[static_cast<size_t>(idx)]);
        }
    };
    resetBoneToRest(chain.shoulderIdx);
    resetBoneToRest(chain.upperArmIdx);
    resetBoneToRest(chain.forearmIdx);
    resetBoneToRest(chain.handIdx);
    animator.recomputeFkAndSkinMatrices();

    const glm::quat origRootLocal = animator.boneLocalPose(static_cast<u32>(chain.upperArmIdx)).r;
    const glm::quat origMidLocal  = animator.boneLocalPose(static_cast<u32>(chain.forearmIdx)).r;
    const glm::quat origTipLocal  = animator.boneLocalPose(static_cast<u32>(chain.handIdx)).r;

    glm::vec3 pA = glm::vec3(animator.nodeGlobalMatrix(chain.upperArmIdx)[3]);
    glm::vec3 pB = glm::vec3(animator.nodeGlobalMatrix(chain.forearmIdx)[3]);
    glm::vec3 pC = glm::vec3(animator.nodeGlobalMatrix(chain.handIdx)[3]);

    const f32 lenA = std::max(glm::length(pB - pA), 1e-3f);
    const f32 lenB = std::max(glm::length(pC - pB), 1e-3f);
    const f32 maxReach = (lenA + lenB) * 0.995f;
    const f32 minReach = std::max(0.02f, std::abs(lenA - lenB) + 0.02f);

    // Subtle procedural clavicle lean (shoulder shrug/reach) when target approaches edge of arm span
    if (chain.shoulderIdx >= 0) {
        const f32 rawDist = glm::length(targetArmaturePos - pA);
        if (rawDist > maxReach * 0.86f) {
            const glm::vec3 pSh = glm::vec3(animator.nodeGlobalMatrix(chain.shoulderIdx)[3]);
            const glm::vec3 shToArm = pA - pSh;
            const glm::vec3 shToTarget = targetArmaturePos - pSh;
            if (glm::length(shToArm) > 1e-3f && glm::length(shToTarget) > 1e-3f) {
                const glm::quat qAim = shortestArcQuat(glm::normalize(shToArm), glm::normalize(shToTarget));
                const f32 leanBlend = std::clamp((rawDist - maxReach * 0.86f) / std::max(maxReach * 0.25f, 1e-3f), 0.0f, 1.0f) * 0.28f * ikWeight;
                const glm::quat rShCur = extractOrthonormalRot(animator.nodeGlobalMatrix(chain.shoulderIdx));
                const glm::quat rShParent = parentGlobalRot(animator, chain.shoulderIdx);
                const glm::quat targetShLocal = glm::normalize(glm::inverse(rShParent) * (qAim * rShCur));
                const glm::quat origShLocal = rest[static_cast<size_t>(chain.shoulderIdx)].r;
                setLocalRot(animator, chain.shoulderIdx, slerpSafe(origShLocal, targetShLocal, leanBlend));
                animator.recomputeFkAndSkinMatrices();
                pA = glm::vec3(animator.nodeGlobalMatrix(chain.upperArmIdx)[3]);
                pB = glm::vec3(animator.nodeGlobalMatrix(chain.forearmIdx)[3]);
                pC = glm::vec3(animator.nodeGlobalMatrix(chain.handIdx)[3]);
            }
        }
    }

    const glm::vec3 vecToTarget = targetArmaturePos - pA;
    res.targetReachDist = glm::length(vecToTarget);
    res.clamped = (res.targetReachDist > maxReach || res.targetReachDist < minReach);
    res.clampedDist = std::clamp(res.targetReachDist, minReach, maxReach);

    const glm::vec3 dirT = (res.targetReachDist > 1e-5f)
        ? (vecToTarget / res.targetReachDist)
        : glm::normalize(pC - pA);
    const glm::vec3 pT = pA + dirT * res.clampedDist;

    // Law of Cosines for shoulder elevation angle alpha
    const f32 cosAlpha = std::clamp(
        (lenA * lenA + res.clampedDist * res.clampedDist - lenB * lenB) / (2.0f * lenA * res.clampedDist),
        -0.9999f, 0.9999f);
    const f32 sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));

    glm::vec3 poleDir = poleHintArmaturePos - pA;
    poleDir -= dirT * glm::dot(poleDir, dirT);
    if (glm::dot(poleDir, poleDir) < 1e-6f) {
        poleDir = glm::cross(dirT, glm::vec3(0.0f, 1.0f, 0.0f));
        if (glm::dot(poleDir, poleDir) < 1e-6f) {
            poleDir = glm::cross(dirT, glm::vec3(1.0f, 0.0f, 0.0f));
        }
    }
    poleDir = glm::normalize(poleDir);

    const glm::vec3 pB_solved = pA + dirT * (lenA * cosAlpha) + poleDir * (lenA * sinAlpha);
    const glm::vec3 targetUpperDir = glm::normalize(pB_solved - pA);

    // 1. Solve UpperArm swing + pole-plane twist
    const glm::vec3 curUpperDir = glm::normalize(pB - pA);
    const glm::quat qSwing1 = shortestArcQuat(curUpperDir, targetUpperDir);
    const glm::quat rRootCur = extractOrthonormalRot(animator.nodeGlobalMatrix(chain.upperArmIdx));
    glm::quat rRootNew = qSwing1 * rRootCur;

    // Rotate (pC - pB) virtually by qSwing1 to find residual twist around targetUpperDir toward pT
    const glm::vec3 virtualFore = qSwing1 * (pC - pB);
    glm::vec3 wTemp = virtualFore - targetUpperDir * glm::dot(virtualFore, targetUpperDir);
    glm::vec3 wGoal = (pT - pB_solved) - targetUpperDir * glm::dot(pT - pB_solved, targetUpperDir);
    if (glm::dot(wTemp, wTemp) > 1e-6f && glm::dot(wGoal, wGoal) > 1e-6f) {
        const glm::quat qTwist = shortestArcQuat(glm::normalize(wTemp), glm::normalize(wGoal));
        rRootNew = qTwist * rRootNew;
    }
    const glm::quat rRootParent = parentGlobalRot(animator, chain.upperArmIdx);
    const glm::quat solvedRootLocal = glm::normalize(glm::inverse(rRootParent) * rRootNew);
    setLocalRot(animator, chain.upperArmIdx, slerpSafe(origRootLocal, solvedRootLocal, ikWeight));
    animator.recomputeFkAndSkinMatrices();

    // 2. Solve Forearm swing cleanly from live elbow to target wrist, and distribute ~62% of pronation/supination twist
    //    along ForeArm so the wrist joint never suffers candy-wrapper pinching on C-clamp or pistol grips.
    const glm::vec3 pB_now = glm::vec3(animator.nodeGlobalMatrix(chain.forearmIdx)[3]);
    const glm::vec3 pC_now = glm::vec3(animator.nodeGlobalMatrix(chain.handIdx)[3]);
    const glm::vec3 curForeDir = glm::normalize(pC_now - pB_now);
    const glm::vec3 goalForeDir = glm::normalize(pT - pB_now);
    const glm::quat qSwing2 = shortestArcQuat(curForeDir, goalForeDir);
    const glm::quat rMidCur = extractOrthonormalRot(animator.nodeGlobalMatrix(chain.forearmIdx));
    glm::quat rMidNew = qSwing2 * rMidCur;

    const glm::quat qTargetArm = glm::normalize(targetArmatureRot);
    const glm::vec3 midDorsal = rMidNew * glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 tgtDorsal = qTargetArm * glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 midProj = midDorsal - goalForeDir * glm::dot(midDorsal, goalForeDir);
    const glm::vec3 tgtProj = tgtDorsal - goalForeDir * glm::dot(tgtDorsal, goalForeDir);
    const f32 midLen2 = glm::dot(midProj, midProj);
    const f32 tgtLen2 = glm::dot(tgtProj, tgtProj);
    if (midLen2 > 0.0025f && tgtLen2 > 0.0025f) {
        const glm::vec3 aN = midProj * glm::inversesqrt(midLen2);
        const glm::vec3 bN = tgtProj * glm::inversesqrt(tgtLen2);
        const f32 cosT = std::clamp(glm::dot(aN, bN), -1.0f, 1.0f);
        const f32 sinT = glm::dot(goalForeDir, glm::cross(aN, bN));
        const f32 twistRad = std::atan2(sinT, cosT);
        rMidNew = glm::normalize(glm::angleAxis(twistRad * 0.62f, goalForeDir) * rMidNew);
    }

    const glm::quat rMidParent = extractOrthonormalRot(animator.nodeGlobalMatrix(chain.upperArmIdx));
    const glm::quat solvedMidLocal = glm::normalize(glm::inverse(rMidParent) * rMidNew);
    setLocalRot(animator, chain.forearmIdx, slerpSafe(origMidLocal, solvedMidLocal, ikWeight));
    animator.recomputeFkAndSkinMatrices();

    // 3. Orient Hand wrist to targetArmatureRot cleanly (remaining ~38% twist only)
    const glm::quat rTipParent = extractOrthonormalRot(animator.nodeGlobalMatrix(chain.forearmIdx));
    const glm::quat solvedTipLocal = glm::normalize(glm::inverse(rTipParent) * qTargetArm);
    setLocalRot(animator, chain.handIdx, slerpSafe(origTipLocal, solvedTipLocal, ikWeight));
    animator.recomputeFkAndSkinMatrices();

    const glm::vec3 finalHandPos = glm::vec3(animator.nodeGlobalMatrix(chain.handIdx)[3]);
    res.finalHandError = glm::length(finalHandPos - pT);
    res.solved = isFiniteVec3(finalHandPos);
    return res;
}

void TwoBoneIK::applyFingerCurlPreset(SkeletalAnimator& animator,
                                      const ArmIkChain& chain,
                                      FingerCurlPreset presetA,
                                      FingerCurlPreset presetB,
                                      f32 blendAlpha,
                                      bool isRightHand,
                                      f32 triggerPull) noexcept {
    // 5 fingers x 3 joints: Thumb(0..2), Index(3..5), Middle(6..8), Ring(9..11), Pinky(12..14)
    // Tuned for portrait-derived ergonomic gloves (resting at ~30 deg natural cup), + live trigger pull squeeze on fire
    auto poseAngles = [isRightHand](FingerCurlPreset p) -> std::array<f32, 15> {
        switch (p) {
            case FingerCurlPreset::PistolGrip:
                return isRightHand
                    ? std::array<f32, 15>{0.28f, 0.36f, 0.22f,  0.14f, 0.24f, 0.18f,  0.48f, 0.62f, 0.42f,  0.52f, 0.65f, 0.45f,  0.54f, 0.65f, 0.45f}
                    : std::array<f32, 15>{0.24f, 0.30f, 0.18f,  0.42f, 0.54f, 0.36f,  0.48f, 0.58f, 0.40f,  0.50f, 0.60f, 0.42f,  0.52f, 0.60f, 0.42f};
            case FingerCurlPreset::RifleHandguard:
                return {0.14f, 0.18f, 0.10f,  0.34f, 0.44f, 0.30f,  0.38f, 0.48f, 0.34f,  0.42f, 0.52f, 0.36f,  0.44f, 0.52f, 0.36f};
            case FingerCurlPreset::PistolSupport:
                return {0.18f, 0.22f, 0.12f,  0.44f, 0.56f, 0.38f,  0.48f, 0.60f, 0.40f,  0.50f, 0.62f, 0.42f,  0.48f, 0.58f, 0.40f};
            case FingerCurlPreset::MagGrab:
                return {0.38f, 0.48f, 0.32f,  0.50f, 0.62f, 0.44f,  0.54f, 0.66f, 0.46f,  0.56f, 0.68f, 0.46f,  0.54f, 0.64f, 0.44f};
            case FingerCurlPreset::Rest:
            default:
                return {0.06f, 0.08f, 0.05f,  0.14f, 0.18f, 0.12f,  0.16f, 0.20f, 0.14f,  0.18f, 0.22f, 0.14f,  0.18f, 0.22f, 0.14f};
        }
    };

    const auto a = poseAngles(presetA);
    const auto b = poseAngles(presetB);
    const f32 alpha = std::clamp(blendAlpha, 0.0f, 1.0f);
    const f32 trig = std::clamp(triggerPull, 0.0f, 1.0f);
    const auto& rest = animator.rig().restPose;

    for (size_t i = 0; i < 15; ++i) {
        const i32 boneIdx = chain.fingerBones[i];
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= rest.size()) continue;
        f32 angle = glm::mix(a[i], b[i], alpha);
        if (isRightHand && i >= 3 && i <= 5) {
            angle += trig * ((i == 4) ? 0.38f : 0.26f);
        }
        const bool isThumb = (i < 3);
        const glm::vec3 axis = isThumb
            ? glm::normalize(glm::vec3(isRightHand ? -0.75f : 0.75f, 0.0f, 0.66f))
            : glm::vec3(0.0f, 0.0f, 1.0f);
        BoneTRS trs = animator.boneLocalPose(static_cast<u32>(boneIdx));
        trs.r = glm::normalize(rest[static_cast<size_t>(boneIdx)].r * glm::angleAxis(angle, axis));
        animator.setBoneLocalPose(boneIdx, trs);
    }
}

} // namespace g68
