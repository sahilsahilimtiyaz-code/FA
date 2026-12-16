#pragma once

#include "engine/core/Types.hpp"
#include "engine/audio/AudioEngine.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <string>
#include <vector>

namespace g68 {

static constexpr u32 kMaxSkeletonBones = 96;

// Canonical bone slots in the unified FPS weapon + arms + camera rig
enum class CanonicalBone : u32 {
    Root = 0,
    Gun = 1,
    Magazine = 2,
    Bolt = 3,
    ChargingHandle = 4,
    Trigger = 5,
    Bullet = 6,
    Charm = 7,
    LeftHandIK = 8,
    RightHandIK = 9,
    CameraBone = 10, // tag_camera / cam_bone
    Count = 11,
};

enum class AnimInterp : u8 {
    Linear = 0,
    Step = 1,
    CubicSpline = 2,
};

enum class AnimClipState : u8 {
    Idle = 0,
    Walk = 1,
    Fire = 2,
    ReloadTactical = 3,
    ReloadEmpty = 4,
    SwapOut = 5,
    SwapIn = 6,
    Inspect = 7,
    StrafeLeft = 8,
    StrafeRight = 9,
    WalkBack = 10,
    Death1 = 11,
    Death2 = 12,
    AdsIdle = 13,
    AdsFire = 14,
    AimIn = 15,
    AimOut = 16,
    Sprint = 17,
    DryFire = 18,
    Cock = 19,
    SlideLock = 20,
    Count = 21,
};

struct BoneTRS {
    glm::vec3 t{0.0f, 0.0f, 0.0f};
    glm::quat r{1.0f, 0.0f, 0.0f, 0.0f}; // w, x, y, z
    glm::vec3 s{1.0f, 1.0f, 1.0f};
};

struct AnimTrackVec3 {
    std::vector<f32> times;
    std::vector<glm::vec3> values;
    AnimInterp interp = AnimInterp::Linear;
};

struct AnimTrackQuat {
    std::vector<f32> times;
    std::vector<glm::quat> values;
    AnimInterp interp = AnimInterp::Linear;
};

struct BoneAnimChannel {
    i32 boneIndex = -1;
    AnimTrackVec3 translation;
    AnimTrackQuat rotation;
    AnimTrackVec3 scale;
};

struct FoleyNotetrackEvent {
    f32 timeSec = 0.0f;
    SoundId sound = SoundId::InspectLift;
    f32 gain = 0.75f;
    f32 pitch = 1.0f;
    bool hasLayerSound = false;
    SoundId layerSound = SoundId::InspectSettle;
    f32 layerGain = 0.30f;
    f32 layerPitch = 0.95f;
};

struct SkeletalAnimClip {
    std::string name;
    f32 durationSec = 1.0f;
    bool looping = false;
    std::vector<BoneAnimChannel> channels;
    std::vector<FoleyNotetrackEvent> notetracks;
};

struct SkeletalRig {
    u32 boneCount = 0;
    u32 skinJointCount = 0;
    i32 skinnedMeshNodeIndex = -1;
    std::vector<std::string> boneNames;
    std::vector<i32> parentIndices;
    std::vector<BoneTRS> restPose;
    std::vector<glm::mat4> restMatrix;
    std::vector<u8> hasRestMatrix;
    std::array<glm::mat4, kMaxSkeletonBones> inverseBindMatrices{};
    std::array<i32, kMaxSkeletonBones> skinJointNodeIndices{};
    i32 cameraBoneIndex = -1;
    bool hasExternalSkin = false;
    bool hasNodeAnimations = false;

    std::array<SkeletalAnimClip, static_cast<size_t>(AnimClipState::Count)> clips{};
    std::array<bool, static_cast<size_t>(AnimClipState::Count)> hasClip{};

    SkeletalRig() noexcept {
        resizeNodes(kMaxSkeletonBones);
        inverseBindMatrices.fill(glm::mat4(1.0f));
        skinJointNodeIndices.fill(-1);
    }

    void resizeNodes(u32 count) {
        const u32 n = std::max(count, 1u);
        boneNames.resize(n);
        parentIndices.assign(n, -1);
        restPose.assign(n, BoneTRS{});
        restMatrix.assign(n, glm::mat4(1.0f));
        hasRestMatrix.assign(n, 0u);
    }

    i32 findBoneByName(const char* needle) const noexcept;
    void detectCameraBone() noexcept;

    // Builds the unified 11-bone Warzone-style FPS rig (j_gun, j_mag, j_bolt, j_charging_handle,
    // j_trigger, j_bullet, j_charm, ik_hand_l, ik_hand_r, tag_camera) + hand-keyframed inspect clips
    // with exaggerated weight, anticipation, wrist snaps, micro-overshoot, and camera-bone motion.
    static SkeletalRig buildUnifiedFpsWeaponRig(bool isSmg,
                                                const glm::vec3& magAnchor,
                                                const glm::vec3& leftHandAnchor,
                                                const glm::vec3& rightHandAnchor,
                                                const glm::vec3& chargingHandleAnchor);
};

struct CameraBoneDelta {
    glm::vec3 eulerRad{0.0f}; // pitch (X), yaw (Y), roll (Z) delta relative to rest pose
    glm::vec3 posOffset{0.0f};
};

struct FoleyTrigger {
    SoundId sound = SoundId::InspectLift;
    f32 gain = 0.75f;
    f32 pitch = 1.0f;
};

class SkeletalAnimator {
public:
    static constexpr u32 kMaxTriggersPerFrame = 8;

    SkeletalAnimator() noexcept;

    void setRig(const SkeletalRig& rig) noexcept;
    const SkeletalRig& rig() const noexcept { return m_rig; }

    // Parses lightweight JSON sidecar: [{"time":0.38,"sound":"reload_mag_out","gain":0.75,"pitch":1.0,"layer":"inspect_settle"}]
    static bool parseNotetracksJson(const std::string& jsonText, std::vector<FoleyNotetrackEvent>& outEvents);
    void applyNotetracks(AnimClipState clipState, const std::vector<FoleyNotetrackEvent>& events);

    // State transitions with smooth 0.08-0.15s quaternion slerp cross-fade (with graceful clip fallback)
    bool hasClip(AnimClipState state) const noexcept;
    AnimClipState resolveClip(AnimClipState requested) const noexcept;
    static const char* clipStateName(AnimClipState state) noexcept;
    void transitionTo(AnimClipState nextState, f32 blendDurationSec = 0.12f, bool restartIfSame = false) noexcept;

    // Instant low-priority inspect cancellation: stops all inspect foley immediately and cross-fades to combat pose
    void interruptInspect(AnimClipState combatState = AnimClipState::Idle, f32 blendDurationSec = 0.11f) noexcept;

    // Zero-allocation per-frame evaluation (evaluates active + blending poses, fires frame-exact notetracks,
    // updates 64-bone skinning palette, and extracts tag_camera rotation/dip deltas)
    void setPlaybackRate(f32 rate) noexcept { m_playbackRate = rate; }
    void clearAdditiveRotations() noexcept;
    void setAdditiveBoneRotation(i32 boneIdx, const glm::quat& delta) noexcept;
    void update(f32 dt) noexcept;

    AnimClipState currentState() const noexcept { return m_state; }
    f32 currentTimeSec() const noexcept { return m_timeSec; }
    f32 currentClipDurationSec() const noexcept {
        const size_t idx = static_cast<size_t>(m_state);
        if (idx < static_cast<size_t>(AnimClipState::Count) && m_rig.hasClip[idx]) {
            return m_rig.clips[idx].durationSec;
        }
        return 0.0f;
    }
    f32 normalizedProgress() const noexcept;
    bool isCrossFading() const noexcept { return m_blendDuration > 0.0f && m_blendTimer < m_blendDuration; }
    bool clipFinished() const noexcept { return m_clipFinished; }

    const std::array<glm::mat4, kMaxSkeletonBones>& skinMatrices() const noexcept { return m_skinMatrices; }
    const std::vector<glm::mat4>& globalMatrices() const noexcept { return m_globalMatrices; }
    const glm::mat4& nodeGlobalMatrix(i32 nodeIdx) const noexcept {
        static const glm::mat4 kIdentity(1.0f);
        if (nodeIdx >= 0 && static_cast<size_t>(nodeIdx) < m_globalMatrices.size()) {
            return m_globalMatrices[static_cast<size_t>(nodeIdx)];
        }
        return kIdentity;
    }
    glm::vec3 nodeScale(i32 nodeIdx) const noexcept {
        if (nodeIdx >= 0 && static_cast<size_t>(nodeIdx) < m_blendedPose.size()) {
            return m_blendedPose[static_cast<size_t>(nodeIdx)].s;
        }
        return glm::vec3(1.0f);
    }
    const BoneTRS& boneLocalPose(u32 boneIdx) const noexcept {
        return m_blendedPose[(boneIdx < m_blendedPose.size()) ? boneIdx : 0u];
    }
    void setBoneLocalPose(i32 boneIdx, const BoneTRS& trs) noexcept;
    void recomputeFkAndSkinMatrices() noexcept;
    const CameraBoneDelta& cameraBoneDelta() const noexcept { return m_cameraDelta; }

    u32 triggeredFoleyCount() const noexcept { return m_triggerCount; }
    const FoleyTrigger& triggeredFoley(u32 idx) const noexcept { return m_triggers[idx]; }

private:
    static glm::vec3 sampleVec3Track(const AnimTrackVec3& track, f32 t, const glm::vec3& fallback) noexcept;
    static glm::quat sampleQuatTrack(const AnimTrackQuat& track, f32 t, const glm::quat& fallback) noexcept;
    static glm::quat slerpShortest(const glm::quat& a, const glm::quat& b, f32 alpha) noexcept;
    static glm::mat4 trsToMat4(const BoneTRS& trs) noexcept;
    static glm::vec3 quatToEulerXYZ(const glm::quat& q) noexcept;

    void evaluateClipPose(AnimClipState state, f32 timeSec, std::vector<BoneTRS>& outPose) const noexcept;
    void pushTrigger(SoundId sound, f32 gain, f32 pitch) noexcept;

    SkeletalRig m_rig{};
    AnimClipState m_state = AnimClipState::Idle;
    AnimClipState m_prevState = AnimClipState::Idle;
    f32 m_timeSec = 0.0f;
    f32 m_prevTimeSec = 0.0f;
    f32 m_blendTimer = 0.0f;
    f32 m_blendDuration = 0.0f;
    f32 m_playbackRate = 1.0f;
    bool m_clipFinished = false;
    bool m_notetracksSuppressed = false;

    std::vector<BoneTRS> m_fromPose;
    std::vector<BoneTRS> m_currPose;
    std::vector<BoneTRS> m_blendedPose;
    std::vector<glm::quat> m_additiveRotations;
    std::vector<u32> m_topoOrder;
    bool m_hasAdditiveRotations = false;
    std::vector<glm::mat4> m_globalMatrices;
    std::array<glm::mat4, kMaxSkeletonBones> m_skinMatrices{};
    CameraBoneDelta m_cameraDelta{};

    std::array<FoleyTrigger, kMaxTriggersPerFrame> m_triggers{};
    u32 m_triggerCount = 0;
};

} // namespace g68
