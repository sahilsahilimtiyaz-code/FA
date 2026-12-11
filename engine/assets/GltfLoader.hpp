#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/TextureLoader.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace g68 {

struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv0;
    glm::vec4 tangent; // xyz = tangent, w = handedness
    glm::vec2 uv1;     // Baked lightmap coordinates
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

struct WeaponModelData {
    std::vector<SceneInstance> parts;
    std::string displayName = "M4A1";
    glm::vec3 muzzleLocalPos{0.0f, 0.012f, -0.45f};
    glm::vec3 ejectionPortLocalPos{0.024f, 0.014f, -0.02f};
    glm::vec3 opticMountLocalPos{0.0f, 0.044f, -0.02f};
    glm::vec3 rightHandAnchor{0.0f, -0.045f, 0.04f};
    glm::vec3 leftHandAnchor{0.0f, -0.015f, -0.24f};
    glm::vec3 magAnchor{0.0f, -0.06f, -0.04f};
    glm::vec3 chargingHandleAnchor{0.0f, 0.040f, 0.10f};
    glm::vec3 adsPose{0.0f, -0.125f, -0.25f};
    bool hasOpticMount = false;
    bool hasCustomAdsPose = false;
    bool hasAuthoredScope = false;
    bool isProceduralFallback = false;
    bool hasTexturedPbr = false;
    f32 adsFovDeg = 52.0f;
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

struct LoadedSceneData {
    static constexpr u32 kMaxWeaponSlots = 2;

    std::vector<Vertex> vertices;
    std::vector<u32> indices;
    std::vector<ImageData> textures;
    std::vector<MaterialDesc> materials;
    std::vector<MeshSubmesh> submeshes;
    std::vector<SceneInstance> instances;
    std::vector<SceneInstance> hlodProxies;
    std::vector<CollisionTriangle> collisionTriangles;

    WeaponModelData weaponSlots[kMaxWeaponSlots];
    BotMeshIndices botMeshes{};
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

    // Loads an articulated humanoid tactical operator .glb (e.g. Mixamo Vanguard soldier),
    // splits joints around anatomical pivots for smooth procedural locomotion & aim,
    // and attaches a realistic M4A1 carbine mesh for Warzone-style combat bots.
    static bool loadBotOperatorFromAsset(const PlatformServices& platform,
                                         const std::string& relativePath,
                                         bool astcSupported,
                                         LoadedSceneData& outScene);
};

} // namespace g68
