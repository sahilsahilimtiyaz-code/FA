#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/LinearArena.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/GltfLoader.hpp"
#include "engine/assets/MapLoader.hpp"
#include "engine/gameplay/FpsController.hpp"
#include "engine/gameplay/WeaponViewmodel.hpp"
#include "engine/gameplay/BotSystem.hpp"
#include "engine/gameplay/BattleRoyaleSystem.hpp"
#include "engine/gameplay/DamageIndicator.hpp"
#include "engine/gameplay/FiringRangeSystem.hpp"
#include "engine/gameplay/TelemetryHud.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/renderer/QualityProfile.hpp"
#include "engine/renderer/SpatialCuller.hpp"
#include "engine/renderer/VulkanContext.hpp"
#include "engine/renderer/VulkanSwapchain.hpp"
#include "engine/renderer/PipelineCache.hpp"
#include "engine/renderer/FrameResources.hpp"
#include <glm/glm.hpp>
#include <array>
#include <vector>

namespace g68 {

struct GpuTexture {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation alloc = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct GpuMaterial {
    VkBuffer uboBuffer = VK_NULL_HANDLE;
    VmaAllocation uboAlloc = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
};

struct BatchCmd {
    u32 firstIndex = 0;
    u32 indexCount = 0;
    i32 vertexOffset = 0;
    u32 materialIndex = 0;
    u32 firstInstance = 0;
    u32 instanceCount = 0;
};

struct CombatRenderState {
    AppScreen screen = AppScreen::Playing;
    f32 loadProgress = 1.0f;
    const char* loadStageText = "READY";
    bool loadReady = true;
    GameMapId selectedMapId = GameMapId::ArborValeBr;
    GameMapId loadedMapId = GameMapId::ArborValeBr;
    const char* primaryWeaponName = "M5K SMG";
    const char* secondaryWeaponName = "P50 PISTOL";
    WarzoneWeaponId primaryWeaponId = WarzoneWeaponId::M5kSmg;
    WarzoneWeaponId secondaryWeaponId = WarzoneWeaponId::P50Heavy;
    i32 frontendFlashBtn = -1;
    f32 frontendFlashTimer = 0.0f;

    bool useCameraOverride = false;
    glm::vec3 overrideCamPos{0.0f};
    glm::vec3 overrideCamTarget{0.0f};
    f32 overrideFovDeg = 68.0f;

    f32 playerHealth = 100.0f;
    f32 playerMaxHealth = 100.0f;
    f32 playerArmor = 50.0f;
    f32 playerMaxArmor = 100.0f;
    f32 damageVignetteIntensity = 0.0f;
    f32 damageVignetteAngleRad = 0.0f;
    f32 fireFlash = 0.0f;
    f32 reloadFlash = 0.0f;
    f32 swapFlash = 0.0f;
    f32 inspectFlash = 0.0f;
    f32 qualityFlash = 0.0f;
    bool hitMarkerArmorBreak = false;
    const FloatingXpPopup* xpPopups = nullptr;
    u32 xpPopupCount = 0;
    const DamageIndicatorArc* damageArcs = nullptr;
    u32 damageArcCount = 0;
    bool temperedPerkEnabled = false;
    DamageIndicatorMode damageIndicatorMode = DamageIndicatorMode::WarzoneColor;
    f32 armorBrokenBannerAlpha = 0.0f;
    const char* hudToastText = nullptr;
    f32 hudToastAlpha = 0.0f;
    bool telemetryExpanded = false;
    bool settingsOpen = false;
    i32 settingsFlashRow = -1;
    f32 settingsFlashTimer = 0.0f;
    bool armoryOpen = false;
    u32 armoryTargetSlot = 0;
    u32 armoryClassFilter = 0;
    i32 armoryFlashWeapon = -1;
    f32 armoryFlashTimer = 0.0f;
    f32 flashbangBlind = 0.0f;
    u32 armorPlatesReserve = 2;
    u32 fragCount = 2;
    u32 smokeCount = 1;
    u32 flashCount = 1;
    f32 fragFlash = 0.0f;
    f32 plateFlash = 0.0f;
    f32 pingFlash = 0.0f;
    f32 uavFlash = 0.0f;
    bool uavSweepActive = false;
    u32 playerCash = 16550;
    const HudCustomizationConfig* hudConfig = nullptr;
    bool hudEditorOpen = false;
    HudWidgetId hudEditorSelected = HudWidgetId::RightFire;
    bool hudEditorDragging = false;
};

class ForwardRenderer {
public:
    bool initDevice(const PlatformServices& platform, bool preferDiscreteGpu);

    // Phase 1 core init: creates swapchain, descriptors, render passes, pipelines, font atlas & fallback resources
    // so the Main Loading Screen can render immediately on frame 1.
    bool initCore(const PlatformServices& platform, bool preferFifo, const TelemetryHud& hud, bool isAndroid = false);

    // Uploads (or swaps on map change) world geometry, PBR textures, HDRI cubemap, materials, and spatial culler.
    bool uploadWorldScene(const LoadedSceneData& sceneData, const MapManifest& manifest);
    void unloadWorldScene();

    void shutdown(const PlatformServices& platform);

    void setQualityTier(QualityTier tier);
    void setGraphicsProfile(const GraphicsQualityProfile& profile);
    QualityTier qualityTier() const noexcept { return m_quality.tier; }
    const GraphicsQualityProfile& qualityProfile() const noexcept { return m_quality; }

    void onWindowResized(Extent2D newExtent);

    void renderFrame(const FpsController& fps,
                     const WeaponViewmodel& viewmodel,
                     const PhysicsWorld& physics,
                     const BotSystem& bots,
                     const BattleRoyaleSystem& br,
                     const FiringRangeSystem& range,
                     TelemetryHud& hud,
                     const InputState& input,
                     const CombatRenderState& combat,
                     f32 timeSec,
                     f32 fpsValue,
                     f32 frameTimeMs,
                     const char* audioStatus,
                     bool isAndroid);

    Extent2D logicalExtent() const noexcept {
        const VkExtent2D e = m_swapchain.logicalExtent();
        return {e.width, e.height};
    }

    bool supportsAstcLdr() const noexcept { return m_ctx.supportsAstcLdr(); }
    const char* gpuName() const noexcept { return m_ctx.deviceName(); }

private:
    static constexpr u32 kMaxSceneMaterials = 512;

    bool createDescriptorLayoutsAndPool();
    bool uploadCoreAssets(const TelemetryHud& hud);
    bool uploadStaticGeometry(const std::vector<Vertex>& vertices, const std::vector<u32>& indices);
    bool uploadSceneTexturesAndMaterials(const LoadedSceneData& sceneData);
    bool createSamplers();
    bool createRenderPasses();
    bool createPipelines(const PlatformServices& platform);
    bool createSizeDependentTargets();
    void destroySizeDependentTargets();
    void recreateSwapchain();
    bool createShadowTarget();
    void destroyShadowTarget();
    void updateGlobalDescriptorSets();
    void updateMaterialDescriptors();
    void destroyGpuTexture(GpuTexture& t);

    bool loadShaderModule(const PlatformServices& platform, const char* path, VkShaderModule& outMod);
    void transitionImageLayout(VkCommandBuffer cmd, VkImage img, VkImageLayout oldLayout,
                               VkImageLayout newLayout, VkImageAspectFlags aspect,
                               u32 mipLevels, u32 layerCount = 1);

    const PlatformServices* m_platform = nullptr;
    bool m_preferFifo = true;
    bool m_sceneReady = false;
    bool m_envCubemapLoaded = false;
    GraphicsQualityProfile m_quality = GraphicsQualityProfile::fromTier(QualityTier::Ultra_Flagship_120FPS);

    VulkanContext m_ctx;
    VulkanSwapchain m_swapchain;
    PipelineCache m_pipelineCache;
    FrameResources m_frames;
    SpatialCuller m_culler;
    u32 m_frameIndex = 0;
    bool m_framebufferResized = false;

    VkBuffer m_vertexBuffer = VK_NULL_HANDLE;
    VmaAllocation m_vertexAlloc = VK_NULL_HANDLE;
    VkBuffer m_indexBuffer = VK_NULL_HANDLE;
    VmaAllocation m_indexAlloc = VK_NULL_HANDLE;

    std::vector<MeshSubmesh> m_submeshes;
    std::vector<SceneInstance> m_worldInstances;
    std::vector<SceneInstance> m_hlodProxies;
    std::array<std::vector<SceneInstance>, LoadedSceneData::kMaxWeaponSlots> m_weaponSlotParts;
    std::vector<SceneInstance> m_masterArmsParts;
    glm::mat4 m_masterArmsToViewmodel{1.0f};
    std::string m_loadedMapName;
    RangeTargetMeshIndices m_rangeMeshes{};
    u32 m_shellSubmeshIndex = 0;
    u32 m_shellMaterialIndex = 0;
    bool m_hasShellMesh = false;

    std::vector<GpuTexture> m_textures;
    GpuTexture m_fontTexture;
    GpuTexture m_fallbackWhite;
    GpuTexture m_fallbackFlatNormal;
    GpuTexture m_fallbackBlack;
    GpuTexture m_envCubemap;
    std::vector<MaterialDesc> m_materialDescs;
    std::vector<GpuMaterial> m_materials;

    VkSampler m_colorSampler = VK_NULL_HANDLE;
    VkSampler m_shadowSampler = VK_NULL_HANDLE;
    VkSampler m_linearClampSampler = VK_NULL_HANDLE;
    VkSampler m_nearestClampSampler = VK_NULL_HANDLE;
    VkSampler m_cubeSampler = VK_NULL_HANDLE;

    VkDescriptorPool m_descPool = VK_NULL_HANDLE;
    VkDescriptorPool m_materialDescPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_globalSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_materialSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_singleTexSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_ssaoBlurSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_temporalSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_resolveSetLayout = VK_NULL_HANDLE;
    VkDescriptorSet m_resolveSet = VK_NULL_HANDLE;
    VkDescriptorSet m_resolveSetTemporal[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSet m_hudFontSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ssaoSet = VK_NULL_HANDLE;
    VkDescriptorSet m_ssaoBlurSet = VK_NULL_HANDLE;
    VkDescriptorSet m_particleFallbackSet = VK_NULL_HANDLE;
    VkDescriptorSet m_temporalSet[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSet m_bloomDownSet = VK_NULL_HANDLE;
    VkDescriptorSet m_bloomDown2Set = VK_NULL_HANDLE;
    VkDescriptorSet m_bloomDown3Set = VK_NULL_HANDLE;
    VkDescriptorSet m_bloomUp1Set = VK_NULL_HANDLE;
    VkDescriptorSet m_bloomBlurSet = VK_NULL_HANDLE;

    VkFormat m_depthFormat = VK_FORMAT_D24_UNORM_S8_UINT;
    VkFormat m_shadowFormat = VK_FORMAT_D16_UNORM;
    VkFormat m_offscreenFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkFormat m_historyFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkFormat m_ssaoFormat = VK_FORMAT_R8G8_UNORM;
    VkFormat m_bloomFormat = VK_FORMAT_B10G11R11_UFLOAT_PACK32;

    VkRenderPass m_shadowRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_offscreenRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_offscreenRenderPassStoreDepth = VK_NULL_HANDLE;
    VkRenderPass m_particleQuarterRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_ssaoRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_bloomRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_temporalRenderPass = VK_NULL_HANDLE;
    VkRenderPass m_resolveRenderPass = VK_NULL_HANDLE;

    static constexpr u32 kShadowCascadeCount = 2;
    GpuTexture m_shadowTarget;
    std::array<VkImageView, kShadowCascadeCount> m_shadowLayerViews{VK_NULL_HANDLE, VK_NULL_HANDLE};
    std::array<VkFramebuffer, kShadowCascadeCount> m_shadowLayerFBs{VK_NULL_HANDLE, VK_NULL_HANDLE};

    GpuTexture m_transientDepth;
    GpuTexture m_offscreenColor;
    VkExtent2D m_offscreenExtent{};
    VkFramebuffer m_offscreenFB = VK_NULL_HANDLE;
    bool m_offscreenDepthStored = false;

    GpuTexture m_ssaoColor;
    GpuTexture m_ssaoBlurColor;
    VkExtent2D m_ssaoExtent{};
    VkFramebuffer m_ssaoFB = VK_NULL_HANDLE;
    VkFramebuffer m_ssaoBlurFB = VK_NULL_HANDLE;

    GpuTexture m_particleQuarterColor;
    VkExtent2D m_particleQuarterExtent{};
    VkFramebuffer m_particleQuarterFB = VK_NULL_HANDLE;

    GpuTexture m_historyColor[2];
    VkFramebuffer m_historyFB[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    glm::mat4 m_prevUnjitteredVP{1.0f};
    u32 m_temporalFrameCount = 0;
    u32 m_historyFrameIdx = 0;
    bool m_hasHistory = false;

    GpuTexture m_bloomA;
    GpuTexture m_bloomB;
    GpuTexture m_bloomC;
    GpuTexture m_bloomD;
    VkExtent2D m_bloomExtent{};
    VkExtent2D m_bloomExtent8{};
    VkExtent2D m_bloomExtent16{};
    VkFramebuffer m_bloomFB_A = VK_NULL_HANDLE;
    VkFramebuffer m_bloomFB_B = VK_NULL_HANDLE;
    VkFramebuffer m_bloomFB_C = VK_NULL_HANDLE;
    VkFramebuffer m_bloomFB_D = VK_NULL_HANDLE;

    std::vector<VkFramebuffer> m_resolveFBs;
    std::vector<VkSemaphore> m_renderFinishedSemaphores;

    VkPipelineLayout m_shadowPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_pbrPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_tracerPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_particlePipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_ssaoPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_ssaoBlurPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_bloomPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_temporalPipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_resolvePipeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_hudPipeLayout = VK_NULL_HANDLE;

    VkPipeline m_shadowPipeline = VK_NULL_HANDLE;
    VkPipeline m_pbrOffscreenPipeline = VK_NULL_HANDLE;
    VkPipeline m_skyOffscreenPipeline = VK_NULL_HANDLE;
    VkPipeline m_tracerOffscreenPipeline = VK_NULL_HANDLE;
    VkPipeline m_particleOffscreenPipeline = VK_NULL_HANDLE;
    VkPipeline m_particleQuarterPipeline = VK_NULL_HANDLE;
    VkPipeline m_ssaoPipeline = VK_NULL_HANDLE;
    VkPipeline m_ssaoBlurPipeline = VK_NULL_HANDLE;
    VkPipeline m_bloomDownPipeline = VK_NULL_HANDLE;
    VkPipeline m_bloomBlurPipeline = VK_NULL_HANDLE;
    VkPipeline m_temporalPipeline = VK_NULL_HANDLE;
    VkPipeline m_resolvePipeline = VK_NULL_HANDLE;
    VkPipeline m_hudResolvePipeline = VK_NULL_HANDLE;

    // Zero-alloc per-frame culling & batch scratch buffers
    FixedFrameBuffer<u32> m_visibleWorldIndices;
    FixedFrameBuffer<u32> m_visibleProxyIndices;
    FixedFrameBuffer<u32> m_visibleShadowIndices;
    FixedFrameBuffer<BatchCmd> m_drawBatches;
    FixedFrameBuffer<BatchCmd> m_viewmodelBatches;
    FixedFrameBuffer<BatchCmd> m_shadowBatches;
    FixedFrameBuffer<BatchCmd> m_shadowFarBatches;
    u32 m_lastDrawCalls = 0;
    u32 m_lastCulledCount = 0;
    u32 m_lastHlodSwapped = 0;
    f32 m_autoExposure = 1.18f;
    f32 m_prevTimeSec = 0.0f;
    DrydockLightingParams m_coastalLighting{};
};

} // namespace g68
