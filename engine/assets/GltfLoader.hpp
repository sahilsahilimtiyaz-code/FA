#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/TextureLoader.hpp"
#include "engine/animation/SkeletalAnimator.hpp"
#include "engine/animation/TwoBoneIK.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace g68 {

struct Vertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv0{0.0f};
    glm::vec4 tangent{1.0f, 0.0f, 0.0f, 1.0f}; // xyz = tangent, w = handedness
    glm::vec2 uv1{0.0f};                        // Baked lightmap coordinates
    glm::u16vec4 joints{0u, 0u, 0u, 0u};        // GPU skinning bone indices (up to 64 bones)
    glm::vec4 weights{0.0f, 0.0f, 0.0f, 0.0f};  // GPU skinning bone weights (0 = rigid/unskinned)
};

struct MaterialDesc {
    glm::vec4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec3 emissiveFactor{0.0f, 0.0f, 0.0f};
    f32 metallicFactor = 0.0f;
    f32 roughnessFactor = 0.85f;
    f32 emissiveStrength = 1.0f;
    f32 occlusionStrength = 1.0f;
    f32 alphaCutoff = 0.5f;
    i32 albedoTexIndex = -1;
    i32 normalTexIndex = -1;
    i32 mrTexIndex = -1;
    i32 occlusionTexIndex = -1;
    i32 emissiveTexIndex = -1;
    i32 lightmapTexIndex = -1;

    // Procedural micro-surface detail & shader material classification (MaterialUBO.detailParams)
    // 0 = world/default, 1 = gunmetal/anodized, 2 = tactical polymer/grip,
    // 3 = glove/fabric, 4 = unlit holographic reticle, 5 = brass
    u32 surfaceClass = 0;
    f32 detailStrength = 0.0f;
    f32 edgeWear = 0.0f;
    f32 grainScale = 220.0f;
};

struct MeshSubmesh {
    u32 firstIndex = 0;
    u32 indexCount = 0;
    i32 vertexOffset = 0;
    u32 materialIndex = 0;
    AABB localBounds{};
};

enum class WeaponPartRole : u8 {
    Body = 0,
    Magazine = 1,
    Bolt = 2,
    ChargingHandle = 3,
    Trigger = 4,
    IronSights = 5,
    RightHand = 6,
    LeftHand = 7,
};

enum class SurfaceMaterial : u8 {
    Concrete = 0,
    Metal = 1,
    Wood = 2,
    Dirt = 3,
    Count = 4,
};

struct SceneInstance {
    glm::mat4 model{1.0f};
    u32 submeshIndex = 0;
    u32 materialIndex = 0;
    AABB worldBounds{};
    bool castsShadow = true;
    bool useLightmap = false;
    bool isViewmodel = false;
    bool isSkinned = false;
    i32 rigNodeIndex = -1;
    WeaponPartRole partRole = WeaponPartRole::Body;
    u32 hlodClusterId = UINT32_MAX;
    bool isHlodProxy = false;
};

struct CollisionTriangle {
    glm::vec3 a;
    glm::vec3 b;
    glm::vec3 c;
    SurfaceMaterial surface = SurfaceMaterial::Concrete;
};

enum class HandIkMode : u8 {
    Sockets = 0,     // Gun-only GLBs (M5K, P50): drive RightHand/LeftHand via sockets + animated PIV_Magazine/PIV_ChargingHandle
    GhostBones = 1,  // Gun+Arms GLBs (AKM, UZI, Beretta, P9): strip foreign arms, drive Master Arms from hidden Hand_L/Hand_R
};

struct WeaponIkConfig {
    HandIkMode mode = HandIkMode::Sockets;
    i32 ghostLeftHandNode  = -1;
    i32 ghostRightHandNode = -1;
    i32 socketRootNode     = -1;
    i32 socketMagNode      = -1;
    i32 socketBoltNode     = -1;
    glm::vec3 rightPosOffset{0.0f};
    glm::vec3 rightRotDegOffset{0.0f};
    glm::vec3 leftPosOffset{0.0f};
    glm::vec3 leftRotDegOffset{0.0f};
    glm::vec3 magGrabPosOffset{0.0f};
    glm::vec3 magGrabRotDegOffset{0.0f};
    glm::vec3 boltGrabPosOffset{0.0f};
    glm::vec3 boltGrabRotDegOffset{0.0f};
    FingerCurlPreset rightFingerPreset      = FingerCurlPreset::PistolGrip;
    FingerCurlPreset leftFingerPreset       = FingerCurlPreset::RifleHandguard;
    FingerCurlPreset reloadLeftFingerPreset = FingerCurlPreset::MagGrab;
    bool loadedFromJson = false;
};

struct WeaponModelData {
    std::vector<SceneInstance> parts;
    std::string displayName = "M5K SMG";
    glm::mat4 fitTransform{1.0f};
    glm::vec3 hipPose{0.0f, 0.0f, 0.0f};
    glm::vec3 muzzleLocalPos{0.0f, 0.012f, -0.45f};
    glm::vec3 ejectionPortLocalPos{0.024f, 0.014f, -0.02f};
    glm::vec3 opticMountLocalPos{0.0f, 0.044f, -0.02f};
    glm::vec3 rightHandAnchor{0.0f, -0.045f, 0.04f};
    glm::vec3 leftHandAnchor{0.0f, -0.015f, -0.24f};
    glm::vec3 magAnchor{0.0f, -0.06f, -0.04f};
    glm::vec3 chargingHandleAnchor{0.0f, 0.040f, 0.10f};
    glm::vec3 adsPose{0.0f, -0.125f, -0.25f};
    bool hasOpticMount = false;
    bool hasCustomHipPose = false;
    bool hasCustomAdsPose = false;
    bool hasAuthoredScope = false;
    bool hasBuiltInArms = false;
    bool useWhitePistolHands = false;
    bool hasRootMotionAds = false;
    bool hasExternalNodeAnim = false;
    bool isProceduralFallback = false;
    bool hasTexturedPbr = false;
    bool hasExternalRig = false;
    f32 adsFovDeg = 52.0f;
    i32 rootMotionNodeIndex = -1;
    glm::mat4 restRootNodeMatrix{1.0f};
    SkeletalRig rig{};
    WeaponIkConfig ikConfig{};
};

struct MasterFpArmsData {
    std::vector<SceneInstance> parts;
    glm::mat4 armatureToViewmodel{1.0f};
    SkeletalRig rig{};
    ArmIkChain leftArm{};
    ArmIkChain rightArm{};
    bool valid = false;
};

struct BotMeshIndices {
    u32 helmetSub = 0;
    u32 helmetMat = 0;
    u32 visorSub = 0;
    u32 visorMat = 0;
    u32 torsoSub = 0;
    u32 torsoMat = 0;
    u32 vestSub = 0;
    u32 vestMat = 0;
    u32 armSub = 0;
    u32 armMat = 0;
    u32 legSub = 0;
    u32 legMat = 0;
    u32 leftArmSub = 0;
    u32 leftArmMat = 0;
    u32 rightArmSub = 0;
    u32 rightArmMat = 0;
    u32 leftLegSub = 0;
    u32 leftLegMat = 0;
    u32 rifleSub = 0;
    u32 rifleMat = 0;

    // Full GPU-skinned Mixamo/glTF operator rig & submeshes (Phase 2 upgrade)
    u32 skinnedBodySub = 0;
    u32 skinnedBodyMat = 0;
    u32 skinnedVisorSub = 0;
    u32 skinnedVisorMat = 0;
    glm::mat4 armatureToModel{1.0f};
    i32 hipsBoneIdx = -1;
    i32 lowerSpineBoneIdx = -1;
    i32 spineBoneIdx = -1;
    i32 headBoneIdx = -1;
    i32 leftShoulderBoneIdx = -1;
    i32 rightShoulderBoneIdx = -1;
    i32 leftArmBoneIdx = -1;
    i32 rightArmBoneIdx = -1;
    i32 leftForeArmBoneIdx = -1;
    i32 rightForeArmBoneIdx = -1;
    i32 rightHandBoneIdx = -1;
    i32 leftHandBoneIdx = -1;
    i32 leftUpLegBoneIdx = -1;
    i32 rightUpLegBoneIdx = -1;
    i32 leftLegBoneIdx = -1;
    i32 rightLegBoneIdx = -1;
    i32 leftFootBoneIdx = -1;
    i32 rightFootBoneIdx = -1;
    SkeletalRig operatorRig{};
    bool hasSkinnedRig = false;

    bool isArticulatedOperator = false;
    bool valid = false;
};

struct OperatorHandTextures {
    i32 skinAlbedo = -1;
    i32 skinNormal = -1;
    i32 skinORM = -1;
    i32 gloveAlbedo = -1;
    i32 gloveNormal = -1;
    i32 gloveORM = -1;
    i32 carbonNormal = -1;
    i32 carbonORM = -1;
    i32 sleeveAlbedo = -1;
    i32 sleeveNormal = -1;
};

struct RangeTargetMeshIndices {
    u32 standSub = 0;
    u32 standMat = 0;
    u32 trolleySub = 0;
    u32 trolleyMat = 0;
    u32 bodySub = 0;
    u32 bodyMat = 0;
    u32 headSub = 0;
    u32 headMat = 0;
    u32 bullseyeSub = 0;
    u32 bullseyeMat = 0;
    u32 drillGlowSub = 0;
    u32 drillGlowMat = 0;
    u32 armorVestSub = 0;
    u32 armorTierMat[7] = {0, 0, 0, 0, 0, 0, 0}; // Lv.0..Lv.6 ballistic armor tier materials
    u32 sprayMarkSub = 0;
    u32 sprayMarkMat = 0;
    bool valid = false;
};

struct LoadedSceneData {
    static constexpr u32 kMaxWeaponSlots = 6;

    std::vector<Vertex> vertices;
    std::vector<u32> indices;
    std::vector<ImageData> textures;
    std::vector<MaterialDesc> materials;
    std::vector<MeshSubmesh> submeshes;
    std::vector<SceneInstance> instances;
    std::vector<SceneInstance> hlodProxies;
    std::vector<CollisionTriangle> collisionTriangles;

    WeaponModelData weaponSlots[kMaxWeaponSlots];
    MasterFpArmsData masterFpArms{};
    BotMeshIndices botMeshes{};
    RangeTargetMeshIndices rangeMeshes{};
    OperatorHandTextures handTextures{};

    std::string loadedMapName = "URBAN_DISTRICT";
    u32 shellSubmeshIndex = 0;
    u32 shellMaterialIndex = 0;
    bool hasShellMesh = false;
};

struct PropPlacement {
    glm::vec3 pos{0.0f};
    f32 yawDeg = 0.0f;
    f32 scale = 1.0f;
    SurfaceMaterial surface = SurfaceMaterial::Concrete;
    bool addCollision = true;
    bool castsShadow = true;
};

class GltfLoader {
public:
    // Loads a glTF 2.0 / GLB asset from PlatformServices.
    // When asViewmodel == true, parts are appended to outScene.weaponSlots[weaponSlotIndex].
    static bool loadFromAsset(const PlatformServices& platform,
                              const std::string& relativePath,
                              bool astcSupported,
                              bool asViewmodel,
                              i32 defaultLightmapTexIdx,
                              LoadedSceneData& outScene,
                              u32 weaponSlotIndex = 0,
                              f32 targetWeaponLength = 0.78f);

    // Loads a scanned static prop .glb once and scatters N world-space instances
    // (ground-aligned to y = 0 in local prop space) with lightweight 12-triangle box
    // collision hulls tagged with each placement's SurfaceMaterial.
    static bool loadPropInstances(const PlatformServices& platform,
                                  const std::string& relativePath,
                                  bool astcSupported,
                                  i32 defaultLightmapTexIdx,
                                  const std::vector<PropPlacement>& placements,
                                  LoadedSceneData& outScene);

    // Loads the permanent rigged Master First-Person Arms (3-bone IK chains + 30 finger joints) from assets/characters/master_fp_arms.glb
    static bool loadMasterFpArmsFromAsset(const PlatformServices& platform,
                                          const std::string& relativePath,
                                          bool astcSupported,
                                          LoadedSceneData& outScene);

    // Parses lightweight per-weapon *_ik.json config mapping sockets or ghost hand bones
    static bool parseWeaponIkJson(const std::string& jsonText,
                                  const SkeletalRig& weaponRig,
                                  WeaponIkConfig& outCfg);

    // Loads an articulated humanoid tactical operator .glb (e.g. Mixamo Vanguard soldier),
    // splits joints around anatomical pivots for smooth procedural locomotion & aim,
    // and attaches a realistic M4A1 carbine mesh for Warzone-style combat bots.
    static bool loadBotOperatorFromAsset(const PlatformServices& platform,
                                         const std::string& relativePath,
                                         bool astcSupported,
                                         LoadedSceneData& outScene);
};

} // namespace g68
