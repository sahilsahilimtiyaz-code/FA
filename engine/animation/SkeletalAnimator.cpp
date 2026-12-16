#include "engine/animation/SkeletalAnimator.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace g68 {

namespace {

glm::quat eulerDegToQuat(f32 pitchDeg, f32 yawDeg, f32 rollDeg) noexcept {
    const glm::quat qY = glm::angleAxis(glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::quat qX = glm::angleAxis(glm::radians(pitchDeg), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::quat qZ = glm::angleAxis(glm::radians(rollDeg), glm::vec3(0.0f, 0.0f, 1.0f));
    return glm::normalize(qY * qX * qZ);
}

bool containsCaseInsensitive(const std::string& haystack, const char* needle) noexcept {
    if (!needle || needle[0] == '\0') {
        return false;
    }
    const size_t nLen = std::strlen(needle);
    if (haystack.size() < nLen) {
        return false;
    }
    for (size_t i = 0; i + nLen <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nLen; ++j) {
            const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            const unsigned char b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool mapSoundName(const std::string& name, SoundId& outId) noexcept {
    if (name == "inspect_lift" || name == "cloth_lift") { outId = SoundId::InspectLift; return true; }
    if (name == "reload_mag_out" || name == "mag_out") { outId = SoundId::ReloadMagOut; return true; }
    if (name == "reload_mag_in" || name == "mag_in") { outId = SoundId::ReloadMagIn; return true; }
    if (name == "inspect_bolt" || name == "bolt_pull" || name == "press_check") { outId = SoundId::InspectBolt; return true; }
    if (name == "inspect_slap" || name == "hk_slap" || name == "mag_slap") { outId = SoundId::InspectSlap; return true; }
    if (name == "inspect_settle" || name == "cloth_rustle" || name == "grip_settle") { outId = SoundId::InspectSettle; return true; }
    if (name == "reload_bolt" || name == "bolt_rack") { outId = SoundId::ReloadBolt; return true; }
    if (name == "ads_click" || name == "safety_click") { outId = SoundId::AdsClick; return true; }
    if (name == "weapon_swap") { outId = SoundId::WeaponSwap; return true; }
    if (name == "shell_clink") { outId = SoundId::ShellClink; return true; }
    return false;
}

void pushKey(BoneAnimChannel& ch, f32 timeSec, glm::vec3 pos, glm::vec3 eulerDeg) {
    ch.translation.times.push_back(timeSec);
    ch.translation.values.push_back(pos);
    ch.rotation.times.push_back(timeSec);
    ch.rotation.values.push_back(eulerDegToQuat(eulerDeg.x, eulerDeg.y, eulerDeg.z));
}

} // namespace

i32 SkeletalRig::findBoneByName(const char* needle) const noexcept {
    const u32 limit = std::min<u32>(boneCount, static_cast<u32>(boneNames.size()));
    for (u32 i = 0; i < limit; ++i) {
        if (containsCaseInsensitive(boneNames[i], needle)) {
            return static_cast<i32>(i);
        }
    }
    return -1;
}

void SkeletalRig::detectCameraBone() noexcept {
    const char* kCandidates[] = {"tag_camera", "cam_bone", "camera_bone", "j_camera", "camera"};
    for (const char* name : kCandidates) {
        const i32 idx = findBoneByName(name);
        if (idx >= 0) {
            cameraBoneIndex = idx;
            return;
        }
    }
}

SkeletalRig SkeletalRig::buildUnifiedFpsWeaponRig(bool isSmg,
                                                  const glm::vec3& magAnchor,
                                                  const glm::vec3& leftHandAnchor,
                                                  const glm::vec3& rightHandAnchor,
                                                  const glm::vec3& chargingHandleAnchor) {
    SkeletalRig rig;
    rig.boneCount = static_cast<u32>(CanonicalBone::Count);

    static constexpr const char* kNames[static_cast<size_t>(CanonicalBone::Count)] = {
        "j_root",
        "j_gun",
        "j_mag",
        "j_bolt",
        "j_charging_handle",
        "j_trigger",
        "j_bullet",
        "j_charm",
        "ik_hand_l",
        "ik_hand_r",
        "tag_camera",
    };

    for (u32 i = 0; i < rig.boneCount; ++i) {
        rig.boneNames[i] = kNames[i];
        rig.restPose[i] = BoneTRS{};
        rig.inverseBindMatrices[i] = glm::mat4(1.0f);
    }

    // Unified hierarchy: gun parts + IK hand targets parented to j_gun; tag_camera parented to j_root
    rig.parentIndices[static_cast<u32>(CanonicalBone::Root)] = -1;
    rig.parentIndices[static_cast<u32>(CanonicalBone::Gun)] = static_cast<i32>(CanonicalBone::Root);
    rig.parentIndices[static_cast<u32>(CanonicalBone::Magazine)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::Bolt)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::ChargingHandle)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::Trigger)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::Bullet)] = static_cast<i32>(CanonicalBone::Magazine);
    rig.parentIndices[static_cast<u32>(CanonicalBone::Charm)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::LeftHandIK)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::RightHandIK)] = static_cast<i32>(CanonicalBone::Gun);
    rig.parentIndices[static_cast<u32>(CanonicalBone::CameraBone)] = static_cast<i32>(CanonicalBone::Root);
    rig.cameraBoneIndex = static_cast<i32>(CanonicalBone::CameraBone);

    // Anchor rest poses + exact inverse bind matrices so GPU vertex skinning pivots around mechanical joints
    rig.restPose[static_cast<u32>(CanonicalBone::Magazine)].t = magAnchor;
    rig.restPose[static_cast<u32>(CanonicalBone::LeftHandIK)].t = leftHandAnchor;
    rig.restPose[static_cast<u32>(CanonicalBone::RightHandIK)].t = rightHandAnchor;
    rig.restPose[static_cast<u32>(CanonicalBone::ChargingHandle)].t = chargingHandleAnchor;
    rig.restPose[static_cast<u32>(CanonicalBone::Bullet)].t = glm::vec3(0.0f, 0.045f, 0.0f);
    rig.restPose[static_cast<u32>(CanonicalBone::Charm)].t = glm::vec3(-0.028f, 0.012f, -0.10f);

    std::array<glm::mat4, kMaxSkeletonBones> restGlobal{};
    restGlobal.fill(glm::mat4(1.0f));
    for (u32 i = 0; i < rig.boneCount; ++i) {
        const glm::mat4 local = glm::translate(glm::mat4(1.0f), rig.restPose[i].t);
        const i32 parent = rig.parentIndices[i];
        restGlobal[i] = (parent >= 0) ? (restGlobal[static_cast<u32>(parent)] * local) : local;
        rig.inverseBindMatrices[i] = glm::inverse(restGlobal[i]);
    }

    // -------------------------------------------------------------------------
    // Clip 0: Idle subtle tactical breathing
    // -------------------------------------------------------------------------
    {
        SkeletalAnimClip idle;
        idle.name = isSmg ? "mp5_idle" : "m4a1_idle";
        idle.durationSec = 2.8f;
        idle.looping = true;
        BoneAnimChannel gunCh;
        gunCh.boneIndex = static_cast<i32>(CanonicalBone::Gun);
        pushKey(gunCh, 0.0f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
        pushKey(gunCh, 1.4f, {0.0f, -0.0022f, 0.001f}, {-0.35f, 0.15f, -0.25f});
        pushKey(gunCh, 2.8f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
        idle.channels.push_back(std::move(gunCh));
        rig.clips[static_cast<size_t>(AnimClipState::Idle)] = std::move(idle);
        rig.hasClip[static_cast<size_t>(AnimClipState::Idle)] = true;
    }

    // -------------------------------------------------------------------------
    // Clip 7: 100% Hand-Keyframed Warzone Mobile Inspection with dedicated tag_camera
    //         (deliberate anticipation, wrist snaps, micro-overshoot & camera shudder)
    // -------------------------------------------------------------------------
    {
        SkeletalAnimClip inspect;
        inspect.name = isSmg ? "mp5_inspect_warzone" : "m4a1_inspect_warzone";
        inspect.durationSec = isSmg ? 4.65f : 5.10f;
        inspect.looping = false;

        BoneAnimChannel gunCh;
        gunCh.boneIndex = static_cast<i32>(CanonicalBone::Gun);
        BoneAnimChannel magCh;
        magCh.boneIndex = static_cast<i32>(CanonicalBone::Magazine);
        BoneAnimChannel boltCh;
        boltCh.boneIndex = static_cast<i32>(CanonicalBone::Bolt);
        BoneAnimChannel chCh;
        chCh.boneIndex = static_cast<i32>(CanonicalBone::ChargingHandle);
        BoneAnimChannel lhCh;
        lhCh.boneIndex = static_cast<i32>(CanonicalBone::LeftHandIK);
        BoneAnimChannel rhCh;
        rhCh.boneIndex = static_cast<i32>(CanonicalBone::RightHandIK);
        BoneAnimChannel camCh;
        camCh.boneIndex = static_cast<i32>(CanonicalBone::CameraBone);

        if (!isSmg) {
            // ======================== M4A1 (5.10s) ========================
            // Weighty anticipation dip -> hero cant -> STANAG mag release/brass check/firm lock-in bounce
            // -> snappy right-side flip -> rear T-handle brass press-check -> optic HDRI glint -> settle
            pushKey(gunCh, 0.00f, {0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f});
            pushKey(gunCh, 0.22f, {-0.015f, -0.014f,  0.008f}, { -3.5f,   5.0f,   4.0f}); // anticipation dip
            pushKey(gunCh, 0.52f, {-0.108f,  0.042f, -0.022f}, {  9.5f,  35.5f, -24.0f}); // hero lift overshoot
            pushKey(gunCh, 0.72f, {-0.104f,  0.036f, -0.016f}, {  8.0f,  34.0f, -22.5f}); // settle hold
            pushKey(gunCh, 0.92f, {-0.122f,  0.022f, -0.010f}, {  6.5f,  46.0f, -31.0f}); // mag release cant
            pushKey(gunCh, 1.38f, {-0.118f,  0.048f, -0.034f}, { 14.0f,  52.0f, -35.0f}); // brass mag inspect
            pushKey(gunCh, 1.88f, {-0.114f,  0.026f, -0.014f}, {  7.5f,  40.0f, -27.0f}); // pre-slap
            pushKey(gunCh, 1.98f, {-0.108f,  0.044f, -0.018f}, { 11.8f,  38.0f, -24.5f}); // mag lock-in upward bounce!
            pushKey(gunCh, 2.12f, {-0.112f,  0.032f, -0.014f}, {  8.5f,  39.0f, -26.0f}); // rebound settle
            pushKey(gunCh, 2.52f, {-0.072f,  0.048f, -0.048f}, { 10.5f, -32.0f,  39.0f}); // brisk right flip
            pushKey(gunCh, 2.86f, {-0.068f,  0.056f, -0.056f}, { 15.5f, -38.5f,  45.5f}); // brass press-check lean
            pushKey(gunCh, 3.28f, {-0.072f,  0.046f, -0.046f}, { 11.5f, -34.0f,  41.0f}); // bolt release snap
            pushKey(gunCh, 3.92f, {-0.088f,  0.028f, -0.010f}, {  4.5f,  23.0f, -15.5f}); // optic HDRI sweep
            pushKey(gunCh, 4.45f, {-0.030f,  0.008f,  0.004f}, {  2.0f,   7.5f,  -4.0f}); // forend re-grip
            pushKey(gunCh, 5.10f, {0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f});

            // Magazine bone (anchored at magAnchor)
            pushKey(magCh, 0.00f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 0.85f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 1.24f, magAnchor + glm::vec3(-0.010f, -0.148f, 0.018f), {-18.0f, 6.0f, 5.0f});
            pushKey(magCh, 1.50f, magAnchor + glm::vec3(-0.026f, -0.120f, 0.038f), {-30.0f, 24.0f, 15.0f});
            pushKey(magCh, 1.84f, magAnchor + glm::vec3(-0.006f, -0.042f, 0.008f), {-8.0f, 4.0f, 2.0f});
            pushKey(magCh, 1.96f, magAnchor + glm::vec3(0.0f, 0.004f, 0.0f), {1.5f, 0.0f, 0.0f}); // crisp seat micro-overshoot
            pushKey(magCh, 2.06f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 5.10f, magAnchor, {0.0f, 0.0f, 0.0f});

            // Bolt + Charging Handle press-check
            pushKey(boltCh, 0.00f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.55f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.86f, {0.0f, 0.0f, 0.058f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 3.16f, {0.0f, 0.0f, 0.058f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 3.30f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 5.10f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});

            pushKey(chCh, 0.00f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 2.55f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 2.86f, chargingHandleAnchor + glm::vec3(0.0f, 0.0f, 0.062f), {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 3.16f, chargingHandleAnchor + glm::vec3(0.0f, 0.0f, 0.062f), {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 3.30f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 5.10f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});

            // Left hand IK follows mag release, brass tilt, firm reseat, and rear press-check
            pushKey(lhCh, 0.00f, leftHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(lhCh, 0.78f, magAnchor + glm::vec3(-0.022f, -0.015f, 0.008f), {14.0f, 18.0f, -24.0f});
            pushKey(lhCh, 1.24f, magAnchor + glm::vec3(-0.032f, -0.160f, 0.026f), {-4.0f, 24.0f, -18.0f});
            pushKey(lhCh, 1.50f, magAnchor + glm::vec3(-0.048f, -0.132f, 0.046f), {-16.0f, 40.0f, -10.0f});
            pushKey(lhCh, 1.96f, magAnchor + glm::vec3(-0.020f, -0.010f, 0.008f), {16.0f, 18.0f, -24.0f});
            pushKey(lhCh, 2.52f, chargingHandleAnchor + glm::vec3(-0.034f, -0.012f, 0.020f), {24.0f, 30.0f, -38.0f});
            pushKey(lhCh, 2.88f, chargingHandleAnchor + glm::vec3(-0.034f, -0.012f, 0.082f), {28.0f, 34.0f, -42.0f});
            pushKey(lhCh, 3.32f, chargingHandleAnchor + glm::vec3(-0.034f, -0.012f, 0.020f), {20.0f, 26.0f, -32.0f});
            pushKey(lhCh, 4.18f, leftHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(lhCh, 5.10f, leftHandAnchor, {0.0f, 0.0f, 0.0f});

            // Right hand subtle ergonomic wrist roll during flip
            pushKey(rhCh, 0.00f, rightHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(rhCh, 2.86f, rightHandAnchor + glm::vec3(0.004f, -0.004f, 0.003f), {4.5f, -5.0f, 8.0f});
            pushKey(rhCh, 4.30f, rightHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(rhCh, 5.10f, rightHandAnchor, {0.0f, 0.0f, 0.0f});

            // Dedicated tag_camera bone: organic Warzone head roll, dip, and mag-lock shudder!
            pushKey(camCh, 0.00f, {0.0f,  0.000f, 0.0f}, { 0.00f,  0.00f,  0.00f});
            pushKey(camCh, 0.55f, {0.0f,  0.006f, 0.0f}, { 0.95f,  1.25f, -1.65f}); // lean with lift
            pushKey(camCh, 1.45f, {0.0f, -0.004f, 0.0f}, {-0.65f,  1.85f, -2.40f}); // glance down at brass mag
            pushKey(camCh, 1.94f, {0.0f, -0.002f, 0.0f}, {-0.40f,  1.20f, -1.50f});
            pushKey(camCh, 2.00f, {0.0f,  0.010f, 0.0f}, { 1.65f,  0.55f, -0.35f}); // crisp mag-seat camera shudder!
            pushKey(camCh, 2.18f, {0.0f,  0.002f, 0.0f}, { 0.35f,  0.80f, -0.95f});
            pushKey(camCh, 2.86f, {0.0f,  0.005f, 0.0f}, { 0.80f, -1.95f,  2.65f}); // lean right for chamber check
            pushKey(camCh, 3.30f, {0.0f, -0.003f, 0.0f}, {-0.55f, -1.10f,  1.60f}); // bolt release micro-kick
            pushKey(camCh, 3.92f, {0.0f,  0.002f, 0.0f}, { 0.30f,  0.95f, -0.95f}); // optic sweep
            pushKey(camCh, 4.48f, {0.0f, -0.002f, 0.0f}, {-0.25f,  0.20f, -0.25f}); // forend settle tap
            pushKey(camCh, 5.10f, {0.0f,  0.000f, 0.0f}, { 0.00f,  0.00f,  0.00f});

            // Default embedded notetracks (can be overridden cleanly by m4a1_inspect.notetracks.json)
            inspect.notetracks = {
                {0.06f, SoundId::InspectLift,   0.72f, 0.98f, false, SoundId::InspectSettle, 0.0f, 1.0f},
                {0.86f, SoundId::ReloadMagOut,  0.76f, 1.02f, true,  SoundId::InspectLift,   0.26f, 1.08f},
                {1.94f, SoundId::ReloadMagIn,   0.86f, 1.00f, true,  SoundId::InspectSettle, 0.32f, 0.88f},
                {2.65f, SoundId::InspectBolt,   0.78f, 1.00f, true,  SoundId::AdsClick,      0.28f, 1.12f},
                {4.28f, SoundId::InspectSettle, 0.64f, 0.98f, false, SoundId::InspectSettle, 0.0f, 1.0f},
            };
        } else {
            // ======================== MP5-9MM (4.65s) ========================
            // Snappy CQB raise -> curved 9mm mag forward rock-out & paddle-latch reseat
            // -> forward cocking handle pull/lock -> iconic open-palm HK SLAP (with violent overshoot & camera kick!)
            // -> reverse receiver showcase -> settle
            pushKey(gunCh, 0.00f, {0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f});
            pushKey(gunCh, 0.18f, {-0.012f, -0.012f,  0.006f}, { -3.0f,   4.5f,   3.5f}); // anticipation
            pushKey(gunCh, 0.44f, {-0.098f,  0.038f, -0.028f}, { 11.0f,  32.5f, -20.5f}); // snappy CQB lift
            pushKey(gunCh, 0.72f, {-0.112f,  0.022f, -0.016f}, {  7.5f,  42.0f, -29.0f}); // paddle latch cant
            pushKey(gunCh, 1.14f, {-0.106f,  0.044f, -0.036f}, { 14.5f,  48.0f, -33.0f}); // curved 9mm brass peek
            pushKey(gunCh, 1.56f, {-0.098f,  0.036f, -0.022f}, { 10.5f,  35.5f, -22.0f}); // paddle lock-in bounce!
            pushKey(gunCh, 2.08f, {-0.088f,  0.048f, -0.040f}, { 14.0f,  29.0f, -34.0f}); // expose MP5 cocking tube
            pushKey(gunCh, 2.52f, {-0.084f,  0.056f, -0.044f}, { 16.5f,  26.5f, -38.0f}); // cocking handle locked + wind-up
            pushKey(gunCh, 2.74f, {-0.082f,  0.058f, -0.045f}, { 17.0f,  25.5f, -39.0f}); // apex right before slap
            pushKey(gunCh, 2.82f, {-0.094f,  0.020f, -0.026f}, {  1.5f,  34.0f, -21.0f}); // VIOLENT HK SLAP IMPACT OVERSHOOT!
            pushKey(gunCh, 2.96f, {-0.086f,  0.036f, -0.032f}, {  9.5f,  29.0f, -28.0f}); // crisp recoil rebound
            pushKey(gunCh, 3.55f, {-0.068f,  0.040f, -0.044f}, {  9.5f, -31.0f,  34.5f}); // reverse receiver twist
            pushKey(gunCh, 4.05f, {-0.026f,  0.010f, -0.006f}, {  2.5f,   7.5f,  -4.5f}); // CQB settle
            pushKey(gunCh, 4.65f, {0.000f,  0.000f,  0.000f}, {  0.0f,   0.0f,   0.0f});

            // Curved 9mm magazine forward rock-out & rock-in
            pushKey(magCh, 0.00f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 0.70f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 1.07f, magAnchor + glm::vec3(-0.010f, -0.136f, -0.032f), {-26.0f, 6.0f, 6.0f});
            pushKey(magCh, 1.24f, magAnchor + glm::vec3(-0.022f, -0.114f, -0.028f), {-36.0f, 20.0f, 16.0f});
            pushKey(magCh, 1.54f, magAnchor + glm::vec3(0.0f, 0.005f, 0.0f), {2.5f, 0.0f, 0.0f}); // paddle lock overshoot
            pushKey(magCh, 1.64f, magAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(magCh, 4.65f, magAnchor, {0.0f, 0.0f, 0.0f});

            // MP5 Roller-Delayed Bolt & Forward Cocking Handle (lock open -> HK slap snap!)
            pushKey(boltCh, 0.00f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.08f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.34f, {0.0f, 0.0f, 0.062f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.77f, {0.0f, 0.0f, 0.062f}, {0.0f, 0.0f, 0.0f});
            pushKey(boltCh, 2.83f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}); // instant slap home!
            pushKey(boltCh, 4.65f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});

            pushKey(chCh, 0.00f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 2.08f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 2.34f, chargingHandleAnchor + glm::vec3(0.0f, 0.006f, 0.062f), {0.0f, 0.0f, 42.0f}); // notched upward!
            pushKey(chCh, 2.77f, chargingHandleAnchor + glm::vec3(0.0f, 0.006f, 0.062f), {0.0f, 0.0f, 42.0f});
            pushKey(chCh, 2.83f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(chCh, 4.65f, chargingHandleAnchor, {0.0f, 0.0f, 0.0f});

            // Left hand IK: mag rock-out -> cocking tube lock -> HIGH OPEN-PALM WIND-UP -> HK SLAP STRIKE!
            pushKey(lhCh, 0.00f, leftHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(lhCh, 0.65f, magAnchor + glm::vec3(-0.020f, -0.012f, 0.006f), {16.0f, 16.0f, -22.0f});
            pushKey(lhCh, 1.15f, magAnchor + glm::vec3(-0.038f, -0.130f, -0.024f), {-14.0f, 34.0f, -8.0f});
            pushKey(lhCh, 1.56f, magAnchor + glm::vec3(-0.018f, -0.010f, 0.004f), {16.0f, 16.0f, -22.0f});
            pushKey(lhCh, 2.08f, chargingHandleAnchor + glm::vec3(-0.028f, -0.006f, 0.010f), {18.0f, 24.0f, -32.0f});
            pushKey(lhCh, 2.35f, chargingHandleAnchor + glm::vec3(-0.028f, 0.006f, 0.072f), {24.0f, 28.0f, -38.0f});
            pushKey(lhCh, 2.66f, chargingHandleAnchor + glm::vec3(-0.074f, 0.094f, 0.052f), {-18.0f, 10.0f, -68.0f}); // open-palm raise!
            pushKey(lhCh, 2.80f, chargingHandleAnchor + glm::vec3(-0.020f, -0.020f, 0.014f), {34.0f, 14.0f, -12.0f}); // SLAP DOWN!
            pushKey(lhCh, 3.04f, chargingHandleAnchor + glm::vec3(-0.026f, -0.008f, 0.012f), {16.0f, 12.0f, -18.0f});
            pushKey(lhCh, 3.92f, leftHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(lhCh, 4.65f, leftHandAnchor, {0.0f, 0.0f, 0.0f});

            pushKey(rhCh, 0.00f, rightHandAnchor, {0.0f, 0.0f, 0.0f});
            pushKey(rhCh, 2.82f, rightHandAnchor + glm::vec3(-0.003f, -0.006f, 0.002f), {-4.0f, 3.0f, -5.0f});
            pushKey(rhCh, 3.55f, rightHandAnchor + glm::vec3(0.004f, -0.004f, 0.003f), {4.5f, -5.0f, 8.0f});
            pushKey(rhCh, 4.65f, rightHandAnchor, {0.0f, 0.0f, 0.0f});

            // Dedicated tag_camera bone: snappy CQB lean + violent HK SLAP roll/dip shudder!
            pushKey(camCh, 0.00f, {0.0f,  0.000f, 0.0f}, { 0.00f,  0.00f,  0.00f});
            pushKey(camCh, 0.45f, {0.0f,  0.005f, 0.0f}, { 0.85f,  1.15f, -1.45f});
            pushKey(camCh, 1.16f, {0.0f, -0.004f, 0.0f}, {-0.60f,  1.65f, -2.15f});
            pushKey(camCh, 1.56f, {0.0f,  0.008f, 0.0f}, { 1.35f,  0.50f, -0.40f}); // mag lock shudder
            pushKey(camCh, 2.34f, {0.0f,  0.006f, 0.0f}, { 0.90f,  1.25f, -2.10f}); // lock cocking handle
            pushKey(camCh, 2.72f, {0.0f,  0.009f, 0.0f}, { 1.25f,  1.10f, -2.40f}); // wind-up anticipation
            pushKey(camCh, 2.81f, {0.0f, -0.015f, 0.0f}, {-2.85f,  2.10f,  3.20f}); // ICONIC HK SLAP CAMERA KICK!
            pushKey(camCh, 2.98f, {0.0f,  0.003f, 0.0f}, { 0.65f,  0.40f, -0.80f}); // elastic recovery
            pushKey(camCh, 3.55f, {0.0f,  0.004f, 0.0f}, { 0.60f, -1.65f,  2.10f}); // reverse twist glance
            pushKey(camCh, 4.05f, {0.0f, -0.002f, 0.0f}, {-0.25f,  0.20f, -0.25f});
            pushKey(camCh, 4.65f, {0.0f,  0.000f, 0.0f}, { 0.00f,  0.00f,  0.00f});

            inspect.notetracks = {
                {0.05f, SoundId::InspectLift,   0.74f, 1.06f, false, SoundId::InspectSettle, 0.0f, 1.0f},
                {0.71f, SoundId::ReloadMagOut,  0.76f, 1.10f, true,  SoundId::InspectLift,   0.25f, 1.12f},
                {1.53f, SoundId::ReloadMagIn,   0.85f, 1.08f, true,  SoundId::InspectSettle, 0.30f, 0.94f},
                {2.14f, SoundId::InspectBolt,   0.80f, 1.08f, true,  SoundId::AdsClick,      0.30f, 1.18f},
                {2.79f, SoundId::InspectSlap,   0.95f, 1.02f, true,  SoundId::ReloadBolt,    0.45f, 1.08f},
                {3.91f, SoundId::InspectSettle, 0.64f, 1.06f, false, SoundId::InspectSettle, 0.0f, 1.0f},
            };
        }

        inspect.channels.push_back(std::move(gunCh));
        inspect.channels.push_back(std::move(magCh));
        inspect.channels.push_back(std::move(boltCh));
        inspect.channels.push_back(std::move(chCh));
        inspect.channels.push_back(std::move(lhCh));
        inspect.channels.push_back(std::move(rhCh));
        inspect.channels.push_back(std::move(camCh));
        rig.clips[static_cast<size_t>(AnimClipState::Inspect)] = std::move(inspect);
        rig.hasClip[static_cast<size_t>(AnimClipState::Inspect)] = true;
    }

    return rig;
}

SkeletalAnimator::SkeletalAnimator() noexcept {
    m_fromPose.assign(kMaxSkeletonBones, BoneTRS{});
    m_currPose.assign(kMaxSkeletonBones, BoneTRS{});
    m_blendedPose.assign(kMaxSkeletonBones, BoneTRS{});
    m_additiveRotations.assign(kMaxSkeletonBones, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    m_globalMatrices.assign(kMaxSkeletonBones, glm::mat4(1.0f));
    m_skinMatrices.fill(glm::mat4(1.0f));
    m_topoOrder.reserve(kMaxSkeletonBones);
    for (u32 i = 0; i < kMaxSkeletonBones; ++i) {
        m_topoOrder.push_back(i);
    }
}

void SkeletalAnimator::setRig(const SkeletalRig& rig) noexcept {
    m_rig = rig;
    m_rig.detectCameraBone();
    const u32 n = std::max<u32>(m_rig.boneCount, 1u);
    if (m_rig.boneNames.size() < n) m_rig.boneNames.resize(n);
    if (m_rig.parentIndices.size() < n) m_rig.parentIndices.resize(n, -1);
    if (m_rig.restPose.size() < n) m_rig.restPose.resize(n, BoneTRS{});
    if (m_rig.restMatrix.size() < n) m_rig.restMatrix.resize(n, glm::mat4(1.0f));
    if (m_rig.hasRestMatrix.size() < n) m_rig.hasRestMatrix.resize(n, 0u);

    m_fromPose = m_rig.restPose;
    m_currPose = m_rig.restPose;
    m_blendedPose = m_rig.restPose;
    m_additiveRotations.assign(n, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    m_globalMatrices.assign(n, glm::mat4(1.0f));

    // Compute topological parent-before-child ordering once at rig load time
    m_topoOrder.clear();
    m_topoOrder.reserve(n);
    std::vector<u8> visited(n, 0u);
    auto visit = [&](auto& self, u32 idx) -> void {
        if (idx >= n || visited[idx] == 2u) return;
        if (visited[idx] == 1u) return; // Cycle guard
        visited[idx] = 1u;
        const i32 p = m_rig.parentIndices[idx];
        if (p >= 0 && static_cast<u32>(p) < n) {
            self(self, static_cast<u32>(p));
        }
        visited[idx] = 2u;
        m_topoOrder.push_back(idx);
    };
    for (u32 i = 0; i < n; ++i) {
        if (visited[i] == 0u) {
            visit(visit, i);
        }
    }

    m_state = resolveClip(AnimClipState::Idle);
    m_prevState = m_state;
    m_timeSec = 0.0f;
    m_prevTimeSec = 0.0f;
    m_blendTimer = 0.0f;
    m_blendDuration = 0.0f;
    m_playbackRate = 1.0f;
    m_clipFinished = false;
    m_notetracksSuppressed = false;
    m_hasAdditiveRotations = false;
    m_cameraDelta = CameraBoneDelta{};
    m_triggerCount = 0;
    update(0.0f);
}

bool SkeletalAnimator::parseNotetracksJson(const std::string& jsonText, std::vector<FoleyNotetrackEvent>& outEvents) {
    outEvents.clear();
    size_t pos = 0;
    const size_t n = jsonText.size();

    auto skipWs = [&]() {
        while (pos < n && std::isspace(static_cast<unsigned char>(jsonText[pos]))) ++pos;
    };

    auto readString = [&](std::string& out) -> bool {
        skipWs();
        if (pos >= n || jsonText[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < n && jsonText[pos] != '"') {
            if (jsonText[pos] == '\\' && pos + 1 < n) ++pos;
            out.push_back(jsonText[pos++]);
        }
        if (pos < n && jsonText[pos] == '"') {
            ++pos;
            return true;
        }
        return false;
    };

    auto readNumber = [&](f32& out) -> bool {
        skipWs();
        const char* start = jsonText.c_str() + pos;
        char* end = nullptr;
        const float v = std::strtof(start, &end);
        if (end == start) return false;
        pos = static_cast<size_t>(end - jsonText.c_str());
        out = v;
        return true;
    };

    // Find each {...} object inside the array/root
    while (pos < n) {
        const size_t objStart = jsonText.find('{', pos);
        if (objStart == std::string::npos) break;
        pos = objStart + 1;

        FoleyNotetrackEvent ev{};
        bool hasTime = false;
        bool hasSound = false;

        while (pos < n) {
            skipWs();
            if (pos >= n || jsonText[pos] == '}') {
                if (pos < n) ++pos;
                break;
            }
            if (jsonText[pos] == ',') {
                ++pos;
                continue;
            }
            std::string key;
            if (!readString(key)) {
                ++pos;
                continue;
            }
            skipWs();
            if (pos < n && jsonText[pos] == ':') ++pos;
            skipWs();

            if (key == "time" || key == "timeSec") {
                f32 t = 0.0f;
                if (readNumber(t)) {
                    ev.timeSec = std::max(0.0f, t);
                    hasTime = true;
                }
            } else if (key == "sound" || key == "clip") {
                std::string sName;
                if (readString(sName) && mapSoundName(sName, ev.sound)) {
                    hasSound = true;
                }
            } else if (key == "gain" || key == "volume") {
                f32 g = 0.75f;
                if (readNumber(g)) ev.gain = std::clamp(g, 0.0f, 1.5f);
            } else if (key == "pitch") {
                f32 p = 1.0f;
                if (readNumber(p)) ev.pitch = std::clamp(p, 0.4f, 2.0f);
            } else if (key == "layer" || key == "layerSound") {
                std::string lName;
                if (readString(lName) && mapSoundName(lName, ev.layerSound)) {
                    ev.hasLayerSound = true;
                }
            } else if (key == "layerGain") {
                f32 lg = 0.30f;
                if (readNumber(lg)) ev.layerGain = std::clamp(lg, 0.0f, 1.5f);
            } else if (key == "layerPitch") {
                f32 lp = 1.0f;
                if (readNumber(lp)) ev.layerPitch = std::clamp(lp, 0.4f, 2.0f);
            } else {
                // Skip unrecognized value cleanly
                if (pos < n && jsonText[pos] == '"') {
                    std::string dummy;
                    readString(dummy);
                } else {
                    while (pos < n && jsonText[pos] != ',' && jsonText[pos] != '}') ++pos;
                }
            }
        }

        if (hasTime && hasSound) {
            outEvents.push_back(ev);
        }
    }

    std::sort(outEvents.begin(), outEvents.end(),
              [](const FoleyNotetrackEvent& a, const FoleyNotetrackEvent& b) {
                  return a.timeSec < b.timeSec;
              });
    return !outEvents.empty();
}

void SkeletalAnimator::applyNotetracks(AnimClipState clipState, const std::vector<FoleyNotetrackEvent>& events) {
    const size_t idx = static_cast<size_t>(clipState);
    if (idx < static_cast<size_t>(AnimClipState::Count) && !events.empty()) {
        m_rig.clips[idx].notetracks = events;
    }
}

bool SkeletalAnimator::hasClip(AnimClipState state) const noexcept {
    const size_t idx = static_cast<size_t>(state);
    return idx < static_cast<size_t>(AnimClipState::Count) && m_rig.hasClip[idx];
}

AnimClipState SkeletalAnimator::resolveClip(AnimClipState requested) const noexcept {
    if (hasClip(requested)) {
        return requested;
    }
    switch (requested) {
        case AnimClipState::AdsFire:
            if (hasClip(AnimClipState::Fire)) return AnimClipState::Fire;
            break;
        case AnimClipState::AdsIdle:
            if (hasClip(AnimClipState::Idle)) return AnimClipState::Idle;
            if (hasClip(AnimClipState::Walk)) return AnimClipState::Walk;
            break;
        case AnimClipState::AimIn:
            if (hasClip(AnimClipState::AdsIdle)) return AnimClipState::AdsIdle;
            if (hasClip(AnimClipState::Idle)) return AnimClipState::Idle;
            break;
        case AnimClipState::AimOut:
            if (hasClip(AnimClipState::Idle)) return AnimClipState::Idle;
            if (hasClip(AnimClipState::Walk)) return AnimClipState::Walk;
            break;
        case AnimClipState::ReloadTactical:
            if (hasClip(AnimClipState::ReloadEmpty)) return AnimClipState::ReloadEmpty;
            break;
        case AnimClipState::ReloadEmpty:
            if (hasClip(AnimClipState::ReloadTactical)) return AnimClipState::ReloadTactical;
            break;
        case AnimClipState::Sprint:
            if (hasClip(AnimClipState::Walk)) return AnimClipState::Walk;
            break;
        case AnimClipState::SwapIn:
            if (hasClip(AnimClipState::Cock)) return AnimClipState::Cock;
            break;
        case AnimClipState::SlideLock:
            if (hasClip(AnimClipState::Fire)) return AnimClipState::Fire;
            break;
        case AnimClipState::Idle:
            break;
        default:
            break;
    }
    return hasClip(AnimClipState::Idle) ? AnimClipState::Idle : requested;
}

const char* SkeletalAnimator::clipStateName(AnimClipState state) noexcept {
    switch (state) {
        case AnimClipState::Idle:           return "Idle";
        case AnimClipState::Walk:           return "Walk";
        case AnimClipState::Fire:           return "Fire";
        case AnimClipState::ReloadTactical: return "Reload_Tactical";
        case AnimClipState::ReloadEmpty:    return "Reload_Empty";
        case AnimClipState::SwapOut:        return "Holster";
        case AnimClipState::SwapIn:         return "Equip";
        case AnimClipState::Inspect:        return "Inspect";
        case AnimClipState::StrafeLeft:     return "StrafeLeft";
        case AnimClipState::StrafeRight:    return "StrafeRight";
        case AnimClipState::WalkBack:       return "WalkBack";
        case AnimClipState::Death1:         return "Death1";
        case AnimClipState::Death2:         return "Death2";
        case AnimClipState::AdsIdle:        return "ADS_Idle";
        case AnimClipState::AdsFire:        return "ADS_Fire";
        case AnimClipState::AimIn:          return "Aim_In";
        case AnimClipState::AimOut:         return "Aim_Out";
        case AnimClipState::Sprint:         return "Sprint";
        case AnimClipState::DryFire:        return "DryFire";
        case AnimClipState::Cock:           return "Cock";
        case AnimClipState::SlideLock:      return "Slide_Lock";
        default:                            return "Unknown";
    }
}

void SkeletalAnimator::transitionTo(AnimClipState nextState, f32 blendDurationSec, bool restartIfSame) noexcept {
    const AnimClipState resolved = resolveClip(nextState);
    if (resolved == m_state && !restartIfSame) {
        return;
    }
    m_fromPose = m_blendedPose;
    m_prevState = m_state;
    m_state = resolved;
    m_prevTimeSec = -0.001f; // Ensures t=0.0 notetracks trigger cleanly on first frame
    m_timeSec = 0.0f;
    m_blendTimer = 0.0f;
    m_blendDuration = std::clamp(blendDurationSec, 0.0f, 0.5f);
    m_clipFinished = false;
    m_notetracksSuppressed = false;
}

void SkeletalAnimator::interruptInspect(AnimClipState combatState, f32 blendDurationSec) noexcept {
    if (m_state != AnimClipState::Inspect) {
        return;
    }
    m_triggerCount = 0;
    m_notetracksSuppressed = true;
    transitionTo(combatState, std::clamp(blendDurationSec, 0.08f, 0.16f), true);
}

f32 SkeletalAnimator::normalizedProgress() const noexcept {
    const size_t idx = static_cast<size_t>(m_state);
    if (idx >= static_cast<size_t>(AnimClipState::Count) || !m_rig.hasClip[idx]) {
        return 0.0f;
    }
    const f32 dur = std::max(m_rig.clips[idx].durationSec, 1e-4f);
    return std::clamp(m_timeSec / dur, 0.0f, 1.0f);
}

glm::vec3 SkeletalAnimator::sampleVec3Track(const AnimTrackVec3& track, f32 t, const glm::vec3& fallback) noexcept {
    const size_t n = track.times.size();
    if (n == 0 || track.values.empty()) return fallback;
    if (n == 1 || t <= track.times.front()) return track.values.front();
    if (t >= track.times.back()) {
        return (track.interp == AnimInterp::CubicSpline && track.values.size() >= n * 3)
            ? track.values[(n - 1) * 3 + 1]
            : track.values.back();
    }

    auto it = std::upper_bound(track.times.begin(), track.times.end(), t);
    const size_t i1 = static_cast<size_t>(std::distance(track.times.begin(), it));
    const size_t i0 = i1 - 1;
    const f32 dt = std::max(track.times[i1] - track.times[i0], 1e-6f);
    const f32 u = std::clamp((t - track.times[i0]) / dt, 0.0f, 1.0f);

    if (track.interp == AnimInterp::Step) {
        return track.values[i0];
    }
    if (track.interp == AnimInterp::CubicSpline && track.values.size() >= n * 3) {
        const glm::vec3 v0 = track.values[i0 * 3 + 1];
        const glm::vec3 b0 = track.values[i0 * 3 + 2] * dt;
        const glm::vec3 a1 = track.values[i1 * 3 + 0] * dt;
        const glm::vec3 v1 = track.values[i1 * 3 + 1];
        const f32 u2 = u * u;
        const f32 u3 = u2 * u;
        return (2.0f * u3 - 3.0f * u2 + 1.0f) * v0 +
               (u3 - 2.0f * u2 + u) * b0 +
               (-2.0f * u3 + 3.0f * u2) * v1 +
               (u3 - u2) * a1;
    }
    // Smooth Hermite ease for crisp hand-keyframed motion feel without robotic linear corners
    const f32 su = u * u * (3.0f - 2.0f * u);
    return glm::mix(track.values[i0], track.values[i1], su);
}

glm::quat SkeletalAnimator::slerpShortest(const glm::quat& a, const glm::quat& b, f32 alpha) noexcept {
    glm::quat bAdj = b;
    if (glm::dot(a, bAdj) < 0.0f) {
        bAdj = -bAdj;
    }
    return glm::normalize(glm::slerp(a, bAdj, std::clamp(alpha, 0.0f, 1.0f)));
}

glm::quat SkeletalAnimator::sampleQuatTrack(const AnimTrackQuat& track, f32 t, const glm::quat& fallback) noexcept {
    const size_t n = track.times.size();
    if (n == 0 || track.values.empty()) return fallback;
    if (n == 1 || t <= track.times.front()) return glm::normalize(track.values.front());
    if (t >= track.times.back()) {
        return glm::normalize(
            (track.interp == AnimInterp::CubicSpline && track.values.size() >= n * 3)
                ? track.values[(n - 1) * 3 + 1]
                : track.values.back());
    }

    auto it = std::upper_bound(track.times.begin(), track.times.end(), t);
    const size_t i1 = static_cast<size_t>(std::distance(track.times.begin(), it));
    const size_t i0 = i1 - 1;
    const f32 dt = std::max(track.times[i1] - track.times[i0], 1e-6f);
    const f32 u = std::clamp((t - track.times[i0]) / dt, 0.0f, 1.0f);

    if (track.interp == AnimInterp::Step) {
        return glm::normalize(track.values[i0]);
    }
    if (track.interp == AnimInterp::CubicSpline && track.values.size() >= n * 3) {
        const glm::quat v0 = track.values[i0 * 3 + 1];
        const glm::quat v1 = track.values[i1 * 3 + 1];
        return slerpShortest(v0, v1, u);
    }
    const f32 su = u * u * (3.0f - 2.0f * u);
    return slerpShortest(track.values[i0], track.values[i1], su);
}

glm::mat4 SkeletalAnimator::trsToMat4(const BoneTRS& trs) noexcept {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), trs.t);
    m *= glm::mat4_cast(glm::normalize(trs.r));
    m = glm::scale(m, trs.s);
    return m;
}

glm::vec3 SkeletalAnimator::quatToEulerXYZ(const glm::quat& qIn) noexcept {
    const glm::quat q = glm::normalize(qIn);
    // Extract pitch (X), yaw (Y), roll (Z) cleanly for camera-bone injection
    const f32 sinp = 2.0f * (q.w * q.x - q.y * q.z);
    const f32 pitch = (std::abs(sinp) >= 1.0f) ? std::copysign(1.5707963f, sinp) : std::asin(sinp);
    const f32 siny = 2.0f * (q.w * q.y + q.z * q.x);
    const f32 cosy = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    const f32 yaw = std::atan2(siny, cosy);
    const f32 sinr = 2.0f * (q.w * q.z + q.x * q.y);
    const f32 cosr = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);
    const f32 roll = std::atan2(sinr, cosr);
    return {pitch, yaw, roll};
}

void SkeletalAnimator::evaluateClipPose(AnimClipState state, f32 timeSec,
                                        std::vector<BoneTRS>& outPose) const noexcept {
    outPose = m_rig.restPose;
    const size_t idx = static_cast<size_t>(state);
    if (idx >= static_cast<size_t>(AnimClipState::Count) || !m_rig.hasClip[idx]) {
        return;
    }
    const SkeletalAnimClip& clip = m_rig.clips[idx];
    for (const BoneAnimChannel& ch : clip.channels) {
        if (ch.boneIndex < 0 || static_cast<u32>(ch.boneIndex) >= m_rig.boneCount ||
            static_cast<size_t>(ch.boneIndex) >= outPose.size()) {
            continue;
        }
        BoneTRS& dst = outPose[static_cast<u32>(ch.boneIndex)];
        if (!ch.translation.times.empty()) {
            dst.t = sampleVec3Track(ch.translation, timeSec, dst.t);
        }
        if (!ch.rotation.times.empty()) {
            dst.r = sampleQuatTrack(ch.rotation, timeSec, dst.r);
        }
        if (!ch.scale.times.empty()) {
            dst.s = sampleVec3Track(ch.scale, timeSec, dst.s);
        }
    }
}

void SkeletalAnimator::pushTrigger(SoundId sound, f32 gain, f32 pitch) noexcept {
    if (m_triggerCount < kMaxTriggersPerFrame) {
        m_triggers[m_triggerCount++] = FoleyTrigger{sound, gain, pitch};
    }
}

void SkeletalAnimator::clearAdditiveRotations() noexcept {
    if (m_hasAdditiveRotations) {
        std::fill(m_additiveRotations.begin(), m_additiveRotations.end(), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        m_hasAdditiveRotations = false;
    }
}

void SkeletalAnimator::setAdditiveBoneRotation(i32 boneIdx, const glm::quat& delta) noexcept {
    if (boneIdx >= 0 && static_cast<size_t>(boneIdx) < m_additiveRotations.size()) {
        if (!m_hasAdditiveRotations) {
            std::fill(m_additiveRotations.begin(), m_additiveRotations.end(), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
            m_hasAdditiveRotations = true;
        }
        m_additiveRotations[static_cast<u32>(boneIdx)] = glm::normalize(delta);
    }
}

void SkeletalAnimator::update(f32 dt) noexcept {
    m_triggerCount = 0;
    const f32 stepDt = std::clamp(dt, 0.0f, 0.1f);
    const f32 animDt = stepDt * std::clamp(m_playbackRate, 0.0f, 3.0f);
    const size_t idx = static_cast<size_t>(m_state);
    const bool hasActiveClip = (idx < static_cast<size_t>(AnimClipState::Count) && m_rig.hasClip[idx]);

    m_prevTimeSec = m_timeSec;
    if (hasActiveClip) {
        const SkeletalAnimClip& clip = m_rig.clips[idx];
        const f32 dur = std::max(clip.durationSec, 1e-4f);
        m_timeSec += animDt;
        if (clip.looping) {
            while (m_timeSec >= dur) {
                m_timeSec -= dur;
            }
            m_clipFinished = false;
        } else if (m_timeSec >= dur) {
            m_timeSec = dur;
            m_clipFinished = true;
        }

        // Frame-exact timestamped foley notetracks: prevTime < event.time && currTime >= event.time
        if (!m_notetracksSuppressed && stepDt > 0.0f) {
            for (const FoleyNotetrackEvent& ev : clip.notetracks) {
                if (m_prevTimeSec < ev.timeSec && m_timeSec >= ev.timeSec) {
                    pushTrigger(ev.sound, ev.gain, ev.pitch);
                    if (ev.hasLayerSound) {
                        pushTrigger(ev.layerSound, ev.layerGain, ev.layerPitch);
                    }
                }
            }
        }
    } else {
        m_clipFinished = true;
    }

    evaluateClipPose(m_state, m_timeSec, m_currPose);

    // Smooth cross-fade blending (glm::mix for pos/scale, shortest-arc glm::slerp for rotation)
    f32 blendAlpha = 1.0f;
    if (m_blendDuration > 1e-5f && m_blendTimer < m_blendDuration) {
        m_blendTimer = std::min(m_blendTimer + stepDt, m_blendDuration);
        const f32 u = m_blendTimer / m_blendDuration;
        blendAlpha = u * u * (3.0f - 2.0f * u);
    }

    const u32 count = static_cast<u32>(std::min<size_t>(m_rig.boneCount, m_blendedPose.size()));
    for (u32 i = 0; i < count; ++i) {
        if (blendAlpha < 0.9999f && i < m_fromPose.size()) {
            m_blendedPose[i].t = glm::mix(m_fromPose[i].t, m_currPose[i].t, blendAlpha);
            m_blendedPose[i].r = slerpShortest(m_fromPose[i].r, m_currPose[i].r, blendAlpha);
            m_blendedPose[i].s = glm::mix(m_fromPose[i].s, m_currPose[i].s, blendAlpha);
        } else {
            m_blendedPose[i] = m_currPose[i];
        }
        if (m_hasAdditiveRotations && i < m_additiveRotations.size()) {
            m_blendedPose[i].r = glm::normalize(m_blendedPose[i].r * m_additiveRotations[i]);
        }
    }

    // Hierarchical forward kinematics in precomputed parent-before-child topological order (O(N), zero alloc)
    for (const u32 i : m_topoOrder) {
        if (i >= count) continue;
        const glm::mat4 localM = (i < m_rig.hasRestMatrix.size() && m_rig.hasRestMatrix[i] != 0u)
            ? m_rig.restMatrix[i]
            : trsToMat4(m_blendedPose[i]);
        const i32 parent = m_rig.parentIndices[i];
        if (parent >= 0 && static_cast<u32>(parent) < count) {
            m_globalMatrices[i] = m_globalMatrices[static_cast<u32>(parent)] * localM;
        } else {
            m_globalMatrices[i] = localM;
        }
    }

    const glm::mat4 meshInv = (m_rig.skinnedMeshNodeIndex >= 0 &&
                               static_cast<u32>(m_rig.skinnedMeshNodeIndex) < count)
        ? glm::inverse(m_globalMatrices[static_cast<u32>(m_rig.skinnedMeshNodeIndex)])
        : glm::mat4(1.0f);
    const u32 skinCount = (m_rig.skinJointCount > 0u)
        ? std::min(m_rig.skinJointCount, kMaxSkeletonBones)
        : std::min(count, kMaxSkeletonBones);
    for (u32 i = 0; i < skinCount; ++i) {
        const i32 nodeIdx = (m_rig.skinJointNodeIndices[i] >= 0)
            ? m_rig.skinJointNodeIndices[i]
            : static_cast<i32>(i);
        if (nodeIdx >= 0 && static_cast<u32>(nodeIdx) < count) {
            m_skinMatrices[i] = meshInv * m_globalMatrices[static_cast<u32>(nodeIdx)] * m_rig.inverseBindMatrices[i];
        } else {
            m_skinMatrices[i] = glm::mat4(1.0f);
        }
    }
    for (u32 i = skinCount; i < kMaxSkeletonBones; ++i) {
        m_skinMatrices[i] = glm::mat4(1.0f);
    }

    // Extract dedicated tag_camera bone rotation & dip delta relative to rest pose
    m_cameraDelta = CameraBoneDelta{};
    if (m_rig.cameraBoneIndex >= 0 && static_cast<u32>(m_rig.cameraBoneIndex) < count) {
        const u32 ci = static_cast<u32>(m_rig.cameraBoneIndex);
        const BoneTRS& rest = m_rig.restPose[ci];
        const BoneTRS& live = m_blendedPose[ci];
        const glm::quat qDelta = glm::normalize(live.r * glm::inverse(glm::normalize(rest.r)));
        m_cameraDelta.eulerRad = quatToEulerXYZ(qDelta);
        m_cameraDelta.posOffset = live.t - rest.t;
    }
}

void SkeletalAnimator::setBoneLocalPose(i32 boneIdx, const BoneTRS& trs) noexcept {
    if (boneIdx >= 0 && static_cast<size_t>(boneIdx) < m_blendedPose.size()) {
        m_blendedPose[static_cast<size_t>(boneIdx)] = trs;
    }
}

void SkeletalAnimator::recomputeFkAndSkinMatrices() noexcept {
    const u32 count = static_cast<u32>(std::min<size_t>(m_rig.boneCount, m_blendedPose.size()));
    for (const u32 i : m_topoOrder) {
        if (i >= count) continue;
        const glm::mat4 localM = (i < m_rig.hasRestMatrix.size() && m_rig.hasRestMatrix[i] != 0u)
            ? m_rig.restMatrix[i]
            : trsToMat4(m_blendedPose[i]);
        const i32 parent = m_rig.parentIndices[i];
        if (parent >= 0 && static_cast<u32>(parent) < count) {
            m_globalMatrices[i] = m_globalMatrices[static_cast<u32>(parent)] * localM;
        } else {
            m_globalMatrices[i] = localM;
        }
    }

    const glm::mat4 meshInv = (m_rig.skinnedMeshNodeIndex >= 0 &&
                               static_cast<u32>(m_rig.skinnedMeshNodeIndex) < count)
        ? glm::inverse(m_globalMatrices[static_cast<u32>(m_rig.skinnedMeshNodeIndex)])
        : glm::mat4(1.0f);
    const u32 skinCount = (m_rig.skinJointCount > 0u)
        ? std::min(m_rig.skinJointCount, kMaxSkeletonBones)
        : std::min(count, kMaxSkeletonBones);
    for (u32 i = 0; i < skinCount; ++i) {
        const i32 nodeIdx = (m_rig.skinJointNodeIndices[i] >= 0)
            ? m_rig.skinJointNodeIndices[i]
            : static_cast<i32>(i);
        if (nodeIdx >= 0 && static_cast<u32>(nodeIdx) < count) {
            m_skinMatrices[i] = meshInv * m_globalMatrices[static_cast<u32>(nodeIdx)] * m_rig.inverseBindMatrices[i];
        } else {
            m_skinMatrices[i] = glm::mat4(1.0f);
        }
    }
    for (u32 i = skinCount; i < kMaxSkeletonBones; ++i) {
        m_skinMatrices[i] = glm::mat4(1.0f);
    }
}

} // namespace g68
