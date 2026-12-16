#include "engine/renderer/ForwardRenderer.hpp"
#include "engine/renderer/StaticBatcher.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace g68 {

namespace {

struct MaterialUniform {
    glm::vec4 baseColorFactor;
    glm::vec4 mrEmissive;     // x = metallic, y = roughness, z = emissiveStrength, w = alphaCutoff
    glm::vec4 emissiveFactor; // rgb = emissiveColor, w = occlusionStrength
    glm::vec4 detailParams;   // x = surfaceClass, y = detailStrength, z = edgeWear, w = grainScale
};

f32 haltonSeq(u32 index, u32 base) noexcept {
    f32 f = 1.0f;
    f32 r = 0.0f;
    while (index > 0u) {
        f /= static_cast<f32>(base);
        r += f * static_cast<f32>(index % base);
        index /= base;
    }
    return r;
}

std::array<glm::vec4, 6> extractFrustumPlanes(const glm::mat4& vp) noexcept {
    const glm::vec4 r0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 r1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 r2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 r3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

    std::array<glm::vec4, 6> out{};
    out[0] = r3 + r0;
    out[1] = r3 - r0;
    out[2] = r3 + r1;
    out[3] = r3 - r1;
    out[4] = r2;
    out[5] = r3 - r2;

    for (glm::vec4& eq : out) {
        const f32 len = glm::length(glm::vec3(eq));
        if (len > 1e-6f) {
            eq /= len;
        }
    }
    return out;
}

bool aabbInFrustum(const AABB& box, const std::array<glm::vec4, 6>& planes) noexcept {
    for (const glm::vec4& eq : planes) {
        const glm::vec3 n(eq);
        const glm::vec3 pVertex(
            n.x >= 0.0f ? box.max[0] : box.min[0],
            n.y >= 0.0f ? box.max[1] : box.min[1],
            n.z >= 0.0f ? box.max[2] : box.min[2]
        );
        if (glm::dot(n, pVertex) + eq.w < 0.0f) {
            return false;
        }
    }
    return true;
}

VkFormat toVkFormat(TextureFormat fmt) noexcept {
    switch (fmt) {
        case TextureFormat::R8G8B8A8_SRGB:  return VK_FORMAT_R8G8B8A8_SRGB;
        case TextureFormat::R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::ASTC_4x4_SRGB:  return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
        case TextureFormat::ASTC_4x4_UNORM: return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
        case TextureFormat::ASTC_6x6_SRGB:  return VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
        case TextureFormat::ASTC_6x6_UNORM: return VK_FORMAT_ASTC_6x6_UNORM_BLOCK;
        case TextureFormat::R8_UNORM:       return VK_FORMAT_R8_UNORM;
        default:                            return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

VkFormat findSupportedFormat(VkPhysicalDevice gpu, const std::vector<VkFormat>& candidates,
                             VkImageTiling tiling, VkFormatFeatureFlags features) {
    for (VkFormat fmt : candidates) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(gpu, fmt, &props);
        if (tiling == VK_IMAGE_TILING_OPTIMAL && (props.optimalTilingFeatures & features) == features) {
            return fmt;
        }
        if (tiling == VK_IMAGE_TILING_LINEAR && (props.linearTilingFeatures & features) == features) {
            return fmt;
        }
    }
    return candidates.back();
}

const char* presentModeName(VkPresentModeKHR pm) noexcept {
    switch (pm) {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:    return "IMMEDIATE";
        case VK_PRESENT_MODE_MAILBOX_KHR:      return "MAILBOX";
        case VK_PRESENT_MODE_FIFO_KHR:         return "FIFO";
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO_RELAXED";
        default:                               return "OTHER";
    }
}

} // namespace

bool ForwardRenderer::initDevice(const PlatformServices& platform, bool preferDiscreteGpu) {
    m_platform = &platform;
    return m_ctx.init(platform, preferDiscreteGpu);
}

void ForwardRenderer::destroyGpuTexture(GpuTexture& t) {
    if (m_ctx.device() == VK_NULL_HANDLE) {
        return;
    }
    if (t.view != VK_NULL_HANDLE) {
        vkDestroyImageView(m_ctx.device(), t.view, nullptr);
        t.view = VK_NULL_HANDLE;
    }
    if (t.image != VK_NULL_HANDLE) {
        vmaDestroyImage(m_ctx.allocator(), t.image, t.alloc);
        t.image = VK_NULL_HANDLE;
    }
    t.alloc = VK_NULL_HANDLE;
}

bool ForwardRenderer::initCore(const PlatformServices& platform, bool preferFifo, const TelemetryHud& hud, bool isAndroid) {
    m_platform = &platform;
    m_preferFifo = preferFifo;
    m_sceneReady = false;
    m_envCubemapLoaded = false;

    // Default Android mobile GPUs to Balanced 60 FPS (1024x1024 shadows, 78% internal -> 100% Temporal Upscaled,
    // half-res Analytical GTAO + Contact Shadows, quarter-res smoke) so midrange Mali/Adreno stay sharp & locked at 60 FPS.
    m_quality = GraphicsQualityProfile::fromTier(
        isAndroid ? QualityTier::Balanced_60FPS : QualityTier::Ultra_Flagship_120FPS);

    m_visibleWorldIndices.init(8192);
    m_visibleProxyIndices.init(512);
    m_visibleShadowIndices.init(8192);
    m_drawBatches.init(kMaxVisibleInstances);
    m_viewmodelBatches.init(kMaxVisibleInstances);
    m_shadowBatches.init(kMaxVisibleInstances);
    m_shadowFarBatches.init(kMaxVisibleInstances);

    m_depthFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);

    m_shadowFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);

    m_offscreenFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);

    m_historyFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);

    m_ssaoFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8A8_UNORM},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);

    m_bloomFormat = findSupportedFormat(
        m_ctx.physicalDevice(),
        {VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM},
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);

    if (!m_pipelineCache.load(m_ctx.device(), platform, "pipeline_cache.bin")) {
        return false;
    }

    if (!m_swapchain.create(m_ctx, platform.getWindowExtent(), m_preferFifo)) {
        return false;
    }
    platform.logInfo("Swapchain", "Created: phys=%ux%u logi=%ux%u images=%u mode=%s preTransform=0x%x sRGB=%d hdrOffscreen=%d",
                     m_swapchain.physicalExtent().width, m_swapchain.physicalExtent().height,
                     m_swapchain.logicalExtent().width, m_swapchain.logicalExtent().height,
                     m_swapchain.imageCount(), presentModeName(m_swapchain.presentMode()),
                     static_cast<u32>(m_swapchain.preTransform()), m_swapchain.isSrgb() ? 1 : 0,
                     (m_offscreenFormat == VK_FORMAT_R16G16B16A16_SFLOAT) ? 1 : 0);

    if (!createDescriptorLayoutsAndPool()) {
        return false;
    }
    if (!m_frames.init(m_ctx, m_globalSetLayout, m_descPool)) {
        return false;
    }
    if (!createSamplers()) {
        return false;
    }
    if (!uploadCoreAssets(hud)) {
        return false;
    }
    if (!createRenderPasses()) {
        return false;
    }
    if (!createShadowTarget()) {
        return false;
    }
    if (!createSizeDependentTargets()) {
        return false;
    }
    if (!createPipelines(platform)) {
        return false;
    }
    updateGlobalDescriptorSets();
    return true;
}

void ForwardRenderer::unloadWorldScene() {
    if (m_ctx.device() == VK_NULL_HANDLE) {
        return;
    }
    vkDeviceWaitIdle(m_ctx.device());
    m_sceneReady = false;

    for (auto& m : m_materials) {
        if (m.uboBuffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(m_ctx.allocator(), m.uboBuffer, m.uboAlloc);
        }
    }
    m_materials.clear();
    m_materialDescs.clear();

    if (m_materialDescPool != VK_NULL_HANDLE) {
        vkResetDescriptorPool(m_ctx.device(), m_materialDescPool, 0);
    }

    for (auto& t : m_textures) {
        destroyGpuTexture(t);
    }
    m_textures.clear();

    if (m_indexBuffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_ctx.allocator(), m_indexBuffer, m_indexAlloc);
        m_indexBuffer = VK_NULL_HANDLE;
        m_indexAlloc = VK_NULL_HANDLE;
    }
    if (m_vertexBuffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_ctx.allocator(), m_vertexBuffer, m_vertexAlloc);
        m_vertexBuffer = VK_NULL_HANDLE;
        m_vertexAlloc = VK_NULL_HANDLE;
    }

    m_submeshes.clear();
    m_worldInstances.clear();
    m_hlodProxies.clear();
    for (auto& slotParts : m_weaponSlotParts) {
        slotParts.clear();
    }
    m_masterArmsParts.clear();
    m_masterArmsToViewmodel = glm::mat4(1.0f);
    m_rangeMeshes = RangeTargetMeshIndices{};
    m_hasShellMesh = false;
}

bool ForwardRenderer::uploadWorldScene(const LoadedSceneData& sceneData, const MapManifest& manifest) {
    unloadWorldScene();

    // Merge static map architecture & props sharing material/lightmap/HLOD within 24m spatial chunks
    // into shared VBO batches to cut draw calls dramatically while keeping tight CPU frustum culling.
    std::vector<Vertex> batchedVertices;
    std::vector<u32> batchedIndices;
    const StaticBatchStats batchStats = StaticBatcher::buildMergedStaticWorld(
        sceneData.vertices, sceneData.indices, sceneData.submeshes, sceneData.instances,
        batchedVertices, batchedIndices, m_submeshes, m_worldInstances);

    if (m_platform) {
        m_platform->logInfo("Renderer",
                            "StaticBatcher: %u -> %u world instances (%u merged material chunks from %u props)",
                            batchStats.originalInstances, batchStats.batchedInstances,
                            batchStats.mergedGroups, batchStats.mergedSourceInstances);
    }

    m_hlodProxies = sceneData.hlodProxies;
    m_coastalLighting = manifest.coastalLighting;
    for (u32 s = 0; s < LoadedSceneData::kMaxWeaponSlots; ++s) {
        m_weaponSlotParts[s] = sceneData.weaponSlots[s].parts;
    }
    m_masterArmsParts = sceneData.masterFpArms.parts;
    m_masterArmsToViewmodel = sceneData.masterFpArms.armatureToViewmodel;
    m_loadedMapName = sceneData.loadedMapName;
    m_rangeMeshes = sceneData.rangeMeshes;
    m_shellSubmeshIndex = sceneData.shellSubmeshIndex;
    m_shellMaterialIndex = sceneData.shellMaterialIndex;
    m_hasShellMesh = sceneData.hasShellMesh;

    // Sort world instances once at map load by (materialIndex, submeshIndex) to maximize GPU instancing merges
    std::sort(m_worldInstances.begin(), m_worldInstances.end(),
              [](const SceneInstance& a, const SceneInstance& b) {
                  if (a.materialIndex != b.materialIndex) {
                      return a.materialIndex < b.materialIndex;
                  }
                  return a.submeshIndex < b.submeshIndex;
              });

    // Build pre-allocated static spatial grid & HLOD clusters once per map load
    m_culler.build(m_worldInstances, m_hlodProxies, manifest.hlodClusters);

    if (m_worldInstances.size() > m_visibleWorldIndices.capacity()) {
        m_visibleWorldIndices.init(m_worldInstances.size());
        m_visibleShadowIndices.init(m_worldInstances.size());
    }
    if (m_hlodProxies.size() > m_visibleProxyIndices.capacity()) {
        m_visibleProxyIndices.init(m_hlodProxies.size());
    }

    if (!uploadStaticGeometry(batchedVertices, batchedIndices)) {
        return false;
    }
    if (!uploadSceneTexturesAndMaterials(sceneData)) {
        return false;
    }
    updateGlobalDescriptorSets();
    m_sceneReady = true;
    return true;
}

void ForwardRenderer::shutdown(const PlatformServices& platform) {
    if (m_ctx.device() == VK_NULL_HANDLE) {
        return;
    }
    vkDeviceWaitIdle(m_ctx.device());

    m_pipelineCache.save(m_ctx.device(), platform, "pipeline_cache.bin");
    m_pipelineCache.destroy(m_ctx.device());

    auto destroyPipe = [&](VkPipeline& p) {
        if (p != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_ctx.device(), p, nullptr);
            p = VK_NULL_HANDLE;
        }
    };
    destroyPipe(m_shadowPipeline);
    destroyPipe(m_pbrOffscreenPipeline);
    destroyPipe(m_skyOffscreenPipeline);
    destroyPipe(m_tracerOffscreenPipeline);
    destroyPipe(m_particleOffscreenPipeline);
    destroyPipe(m_particleQuarterPipeline);
    destroyPipe(m_ssaoPipeline);
    destroyPipe(m_ssaoBlurPipeline);
    destroyPipe(m_bloomDownPipeline);
    destroyPipe(m_bloomBlurPipeline);
    destroyPipe(m_temporalPipeline);
    destroyPipe(m_resolvePipeline);
    destroyPipe(m_hudResolvePipeline);

    auto destroyPipeLayout = [&](VkPipelineLayout& pl) {
        if (pl != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(m_ctx.device(), pl, nullptr);
            pl = VK_NULL_HANDLE;
        }
    };
    destroyPipeLayout(m_shadowPipeLayout);
    destroyPipeLayout(m_pbrPipeLayout);
    destroyPipeLayout(m_tracerPipeLayout);
    destroyPipeLayout(m_particlePipeLayout);
    destroyPipeLayout(m_ssaoPipeLayout);
    destroyPipeLayout(m_ssaoBlurPipeLayout);
    destroyPipeLayout(m_bloomPipeLayout);
    destroyPipeLayout(m_temporalPipeLayout);
    destroyPipeLayout(m_resolvePipeLayout);
    destroyPipeLayout(m_hudPipeLayout);

    destroySizeDependentTargets();
    destroyShadowTarget();

    auto destroyRP = [&](VkRenderPass& rp) {
        if (rp != VK_NULL_HANDLE) {
            vkDestroyRenderPass(m_ctx.device(), rp, nullptr);
            rp = VK_NULL_HANDLE;
        }
    };
    destroyRP(m_shadowRenderPass);
    destroyRP(m_offscreenRenderPass);
    destroyRP(m_offscreenRenderPassStoreDepth);
    destroyRP(m_particleQuarterRenderPass);
    destroyRP(m_ssaoRenderPass);
    destroyRP(m_bloomRenderPass);
    destroyRP(m_temporalRenderPass);
    destroyRP(m_resolveRenderPass);

    unloadWorldScene();
    destroyGpuTexture(m_envCubemap);
    destroyGpuTexture(m_fontTexture);
    destroyGpuTexture(m_fallbackBlack);
    destroyGpuTexture(m_fallbackFlatNormal);
    destroyGpuTexture(m_fallbackWhite);

    auto destroySamp = [&](VkSampler& s) {
        if (s != VK_NULL_HANDLE) {
            vkDestroySampler(m_ctx.device(), s, nullptr);
            s = VK_NULL_HANDLE;
        }
    };
    destroySamp(m_colorSampler);
    destroySamp(m_shadowSampler);
    destroySamp(m_linearClampSampler);
    destroySamp(m_nearestClampSampler);
    destroySamp(m_cubeSampler);

    m_frames.destroy(m_ctx);

    if (m_materialDescPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(m_ctx.device(), m_materialDescPool, nullptr);
        m_materialDescPool = VK_NULL_HANDLE;
    }
    if (m_descPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(m_ctx.device(), m_descPool, nullptr);
        m_descPool = VK_NULL_HANDLE;
    }
    auto destroyDSL = [&](VkDescriptorSetLayout& dsl) {
        if (dsl != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(m_ctx.device(), dsl, nullptr);
            dsl = VK_NULL_HANDLE;
        }
    };
    destroyDSL(m_globalSetLayout);
    destroyDSL(m_materialSetLayout);
    destroyDSL(m_singleTexSetLayout);
    destroyDSL(m_ssaoBlurSetLayout);
    destroyDSL(m_temporalSetLayout);
    destroyDSL(m_resolveSetLayout);

    m_swapchain.destroy(m_ctx);
    m_ctx.shutdown();
}

void ForwardRenderer::updateMaterialDescriptors() {
    const VkImageView whiteView = (m_fallbackWhite.view != VK_NULL_HANDLE) ? m_fallbackWhite.view : m_fontTexture.view;
    const VkImageView flatNormView = (m_fallbackFlatNormal.view != VK_NULL_HANDLE) ? m_fallbackFlatNormal.view : whiteView;
    const VkImageView blackView = (m_fallbackBlack.view != VK_NULL_HANDLE) ? m_fallbackBlack.view : whiteView;

    for (size_t i = 0; i < m_materials.size() && i < m_materialDescs.size(); ++i) {
        const MaterialDesc& md = m_materialDescs[i];
        auto texView = [&](i32 idx, VkImageView fallback) -> VkImageView {
            return (idx >= 0 && static_cast<size_t>(idx) < m_textures.size())
                ? m_textures[static_cast<size_t>(idx)].view
                : fallback;
        };

        VkDescriptorImageInfo imgInfos[6] = {
            {m_colorSampler, texView(md.albedoTexIndex, whiteView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_colorSampler, texView(md.normalTexIndex, flatNormView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_colorSampler, texView(md.mrTexIndex, whiteView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_colorSampler, texView(md.occlusionTexIndex, whiteView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_colorSampler, texView(md.emissiveTexIndex, blackView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_linearClampSampler, texView(md.lightmapTexIndex, whiteView), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };

        VkWriteDescriptorSet writes[6]{};
        for (u32 b = 0; b < 6; ++b) {
            writes[b] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_materials[i].set, b + 1, 0, 1,
                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imgInfos[b], nullptr, nullptr};
        }
        vkUpdateDescriptorSets(m_ctx.device(), 6, writes, 0, nullptr);
    }
}

void ForwardRenderer::setQualityTier(QualityTier tier) {
    setGraphicsProfile(GraphicsQualityProfile::fromTier(tier));
}

void ForwardRenderer::setGraphicsProfile(const GraphicsQualityProfile& profile) {
    const bool shadowChanged = (profile.shadowMapResolution != m_quality.shadowMapResolution);
    const bool targetsChanged =
        (std::abs(profile.resolutionScale - m_quality.resolutionScale) > 1e-3f) ||
        (profile.ssaoEnabled != m_quality.ssaoEnabled) ||
        (profile.bloomEnabled != m_quality.bloomEnabled) ||
        (profile.temporalEnabled != m_quality.temporalEnabled);
    const bool samplerChanged = (std::abs(profile.maxAnisotropy - m_quality.maxAnisotropy) > 1e-3f);

    m_quality = profile;

    if (shadowChanged || targetsChanged || samplerChanged) {
        vkDeviceWaitIdle(m_ctx.device());

        if (shadowChanged) {
            destroyShadowTarget();
            createShadowTarget();
            updateGlobalDescriptorSets();
        }
        if (targetsChanged) {
            destroySizeDependentTargets();
            createSizeDependentTargets();
        }
        if (samplerChanged) {
            if (m_colorSampler != VK_NULL_HANDLE) {
                vkDestroySampler(m_ctx.device(), m_colorSampler, nullptr);
                m_colorSampler = VK_NULL_HANDLE;
            }
            createSamplers();
            updateMaterialDescriptors();
        }
    }

    if (m_platform) {
        m_platform->logInfo("Renderer",
                            "Graphics Profile -> %s (scale=%.0f%%, shadow=%u, ssao=%d, bloom=%d, fxaa=%d, grade=%d, fps=%u)",
                            m_quality.displayLabel(), m_quality.resolutionScale * 100.0f,
                            m_quality.shadowMapResolution, m_quality.ssaoEnabled ? 1 : 0,
                            m_quality.bloomEnabled ? 1 : 0, m_quality.fxaaEnabled ? 1 : 0,
                            m_quality.colorGradeEnabled ? 1 : 0, m_quality.targetFrameRate);
    }
}

void ForwardRenderer::onWindowResized(Extent2D /*newExtent*/) {
    m_framebufferResized = true;
}

bool ForwardRenderer::createDescriptorLayoutsAndPool() {
    // Set 0: FrameUBO (0), InstanceSSBO (1), shadowMap (2), envCubemap (3), BonePaletteSSBO (4), LightSSBO (5)
    VkDescriptorSetLayoutBinding globalBindings[6]{};
    globalBindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    globalBindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    globalBindings[2] = {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    globalBindings[3] = {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    globalBindings[4] = {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    globalBindings[5] = {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo gInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    gInfo.bindingCount = 6;
    gInfo.pBindings = globalBindings;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &gInfo, nullptr, &m_globalSetLayout) != VK_SUCCESS) {
        return false;
    }

    // Set 1: MaterialUBO (0), albedo (1), normal (2), mr (3), occlusion (4), emissive (5), lightmap (6)
    VkDescriptorSetLayoutBinding matBindings[7]{};
    matBindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    for (u32 b = 1; b <= 6; ++b) {
        matBindings[b] = {b, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }

    VkDescriptorSetLayoutCreateInfo mInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    mInfo.bindingCount = 7;
    mInfo.pBindings = matBindings;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &mInfo, nullptr, &m_materialSetLayout) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetLayoutBinding texBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo tInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    tInfo.bindingCount = 1;
    tInfo.pBindings = &texBinding;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &tInfo, nullptr, &m_singleTexSetLayout) != VK_SUCCESS) {
        return false;
    }

    // SSAO Bilateral Blur Set 0: ssaoTex (0), depthTex (1)
    VkDescriptorSetLayoutBinding ssaoBlurBindings[2]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo sbInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sbInfo.bindingCount = 2;
    sbInfo.pBindings = ssaoBlurBindings;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &sbInfo, nullptr, &m_ssaoBlurSetLayout) != VK_SUCCESS) {
        return false;
    }

    // Temporal Resolve Set 0: currColorTex (0), depthTex (1), historyTex (2), quarterSmokeTex (3)
    VkDescriptorSetLayoutBinding temporalBindings[4]{};
    for (u32 b = 0; b < 4; ++b) {
        temporalBindings[b] = {b, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo trInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    trInfo.bindingCount = 4;
    trInfo.pBindings = temporalBindings;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &trInfo, nullptr, &m_temporalSetLayout) != VK_SUCCESS) {
        return false;
    }

    // Resolve Set 0: sceneColorTex (0), bloomTex (1), ssaoTex (2)
    VkDescriptorSetLayoutBinding resolveBindings[3]{};
    for (u32 b = 0; b < 3; ++b) {
        resolveBindings[b] = {b, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo rInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    rInfo.bindingCount = 3;
    rInfo.pBindings = resolveBindings;
    if (vkCreateDescriptorSetLayout(m_ctx.device(), &rInfo, nullptr, &m_resolveSetLayout) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight + 8},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight * 3 + 8},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * 2 + 64},
    };
    VkDescriptorPoolCreateInfo pInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pInfo.maxSets = kFramesInFlight + 32;
    pInfo.poolSizeCount = 3;
    pInfo.pPoolSizes = poolSizes;
    if (vkCreateDescriptorPool(m_ctx.device(), &pInfo, nullptr, &m_descPool) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorPoolSize matPoolSizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxSceneMaterials},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxSceneMaterials * 6u},
    };
    VkDescriptorPoolCreateInfo mpInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    mpInfo.maxSets = kMaxSceneMaterials;
    mpInfo.poolSizeCount = 2;
    mpInfo.pPoolSizes = matPoolSizes;
    if (vkCreateDescriptorPool(m_ctx.device(), &mpInfo, nullptr, &m_materialDescPool) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetAllocateInfo resAlloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    resAlloc.descriptorPool = m_descPool;
    resAlloc.descriptorSetCount = 1;
    resAlloc.pSetLayouts = &m_resolveSetLayout;
    if (vkAllocateDescriptorSets(m_ctx.device(), &resAlloc, &m_resolveSet) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &resAlloc, &m_resolveSetTemporal[0]) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &resAlloc, &m_resolveSetTemporal[1]) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetAllocateInfo trAlloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    trAlloc.descriptorPool = m_descPool;
    trAlloc.descriptorSetCount = 1;
    trAlloc.pSetLayouts = &m_temporalSetLayout;
    if (vkAllocateDescriptorSets(m_ctx.device(), &trAlloc, &m_temporalSet[0]) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &trAlloc, &m_temporalSet[1]) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetAllocateInfo sbAlloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sbAlloc.descriptorPool = m_descPool;
    sbAlloc.descriptorSetCount = 1;
    sbAlloc.pSetLayouts = &m_ssaoBlurSetLayout;
    if (vkAllocateDescriptorSets(m_ctx.device(), &sbAlloc, &m_ssaoBlurSet) != VK_SUCCESS) {
        return false;
    }

    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = m_descPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_singleTexSetLayout;
    if (vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_hudFontSet) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_ssaoSet) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_particleFallbackSet) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_bloomDownSet) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_bloomDown2Set) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_bloomDown3Set) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_bloomUp1Set) != VK_SUCCESS ||
        vkAllocateDescriptorSets(m_ctx.device(), &allocInfo, &m_bloomBlurSet) != VK_SUCCESS) {
        return false;
    }

    return true;
}

bool ForwardRenderer::createSamplers() {
    VkSamplerCreateInfo cInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    cInfo.magFilter = VK_FILTER_LINEAR;
    cInfo.minFilter = VK_FILTER_LINEAR;
    cInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    cInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    cInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    cInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    cInfo.maxLod = 12.0f;
    if (m_ctx.deviceFeatures().samplerAnisotropy == VK_TRUE && m_quality.maxAnisotropy > 1.0f) {
        cInfo.anisotropyEnable = VK_TRUE;
        cInfo.maxAnisotropy = std::min(m_quality.maxAnisotropy, m_ctx.deviceProperties().limits.maxSamplerAnisotropy);
    }
    if (vkCreateSampler(m_ctx.device(), &cInfo, nullptr, &m_colorSampler) != VK_SUCCESS) {
        return false;
    }

    if (m_shadowSampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo sInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sInfo.magFilter = VK_FILTER_LINEAR;
        sInfo.minFilter = VK_FILTER_LINEAR;
        sInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        sInfo.compareEnable = VK_TRUE;
        sInfo.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        if (vkCreateSampler(m_ctx.device(), &sInfo, nullptr, &m_shadowSampler) != VK_SUCCESS) {
            return false;
        }
    }

    if (m_linearClampSampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo lInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        lInfo.magFilter = VK_FILTER_LINEAR;
        lInfo.minFilter = VK_FILTER_LINEAR;
        lInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        lInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        lInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        lInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        lInfo.maxLod = 12.0f;
        if (vkCreateSampler(m_ctx.device(), &lInfo, nullptr, &m_linearClampSampler) != VK_SUCCESS) {
            return false;
        }
    }

    if (m_nearestClampSampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo nInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        nInfo.magFilter = VK_FILTER_NEAREST;
        nInfo.minFilter = VK_FILTER_NEAREST;
        nInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        nInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        nInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        nInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        nInfo.maxLod = 0.0f;
        if (vkCreateSampler(m_ctx.device(), &nInfo, nullptr, &m_nearestClampSampler) != VK_SUCCESS) {
            return false;
        }
    }

    if (m_cubeSampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo cbInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        cbInfo.magFilter = VK_FILTER_LINEAR;
        cbInfo.minFilter = VK_FILTER_LINEAR;
        cbInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        cbInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        cbInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        cbInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        cbInfo.minLod = 0.0f;
        cbInfo.maxLod = 4.0f;
        if (vkCreateSampler(m_ctx.device(), &cbInfo, nullptr, &m_cubeSampler) != VK_SUCCESS) {
            return false;
        }
    }

    return true;
}

void ForwardRenderer::transitionImageLayout(VkCommandBuffer cmd, VkImage img, VkImageLayout oldLayout,
                                            VkImageLayout newLayout, VkImageAspectFlags aspect,
                                            u32 mipLevels, u32 layerCount) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = img;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.layerCount = layerCount;

    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    }

    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

bool ForwardRenderer::uploadStaticGeometry(const std::vector<Vertex>& vertices, const std::vector<u32>& indices) {
    const VkDeviceSize vbSize = vertices.size() * sizeof(Vertex);
    const VkDeviceSize ibSize = indices.size() * sizeof(u32);

    auto createGpuBuffer = [&](VkDeviceSize size, const void* srcData, VkBufferUsageFlags usage,
                               VkBuffer& outBuf, VmaAllocation& outAlloc) -> bool {
        VkBuffer stagingBuf = VK_NULL_HANDLE;
        VmaAllocation stagingAlloc = VK_NULL_HANDLE;
        VkBufferCreateInfo sbInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        sbInfo.size = size;
        sbInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo saInfo{};
        saInfo.usage = VMA_MEMORY_USAGE_AUTO;
        saInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo sRes{};
        if (vmaCreateBuffer(m_ctx.allocator(), &sbInfo, &saInfo, &stagingBuf, &stagingAlloc, &sRes) != VK_SUCCESS) {
            return false;
        }
        std::memcpy(sRes.pMappedData, srcData, size);

        VkBufferCreateInfo gbInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        gbInfo.size = size;
        gbInfo.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo gaInfo{};
        gaInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateBuffer(m_ctx.allocator(), &gbInfo, &gaInfo, &outBuf, &outAlloc, nullptr) != VK_SUCCESS) {
            vmaDestroyBuffer(m_ctx.allocator(), stagingBuf, stagingAlloc);
            return false;
        }

        VkCommandBuffer cmd = m_frames.slot(0).cmd;
        vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
        VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bInfo);
        VkBufferCopy copy{0, 0, size};
        vkCmdCopyBuffer(cmd, stagingBuf, outBuf, 1, &copy);
        vkEndCommandBuffer(cmd);

        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
        vkQueueWaitIdle(m_ctx.graphicsQueue());

        vmaDestroyBuffer(m_ctx.allocator(), stagingBuf, stagingAlloc);
        return true;
    };

    return createGpuBuffer(vbSize, vertices.data(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m_vertexBuffer, m_vertexAlloc) &&
           createGpuBuffer(ibSize, indices.data(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m_indexBuffer, m_indexAlloc);
}

bool ForwardRenderer::uploadCoreAssets(const TelemetryHud& hud) {
    ImageData fontImg;
    fontImg.width = TelemetryHud::kAtlasWidth;
    fontImg.height = TelemetryHud::kAtlasHeight;
    fontImg.format = TextureFormat::R8_UNORM;
    fontImg.pixels = hud.buildFontAtlasPixels();
    fontImg.mips = {{fontImg.width, fontImg.height, 0, static_cast<u32>(fontImg.pixels.size())}};

    auto makeSolid1x1 = [](u8 r, u8 g, u8 b, u8 a, TextureFormat fmt) -> ImageData {
        ImageData img{};
        img.width = 1;
        img.height = 1;
        img.format = fmt;
        img.pixels = {r, g, b, a};
        img.mips = {{1, 1, 0, 4}};
        return img;
    };
    const ImageData whiteImg = makeSolid1x1(255, 255, 255, 255, TextureFormat::R8G8B8A8_UNORM);
    const ImageData normImg = makeSolid1x1(128, 128, 255, 255, TextureFormat::R8G8B8A8_UNORM);
    const ImageData blackImg = makeSolid1x1(0, 0, 0, 255, TextureFormat::R8G8B8A8_UNORM);
    // Tiny procedural 16x16x6 cubemap initially so boot is instantaneous for the Loading screen
    const CubemapData quickCube = TextureLoader::makePrefilteredEnvCubemap(16);

    const size_t maxBytes = std::max({fontImg.pixels.size(), quickCube.bytes.size(), size_t(64)});
    VkBuffer stagingBuf = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VkBufferCreateInfo sbInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    sbInfo.size = maxBytes;
    sbInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo saInfo{};
    saInfo.usage = VMA_MEMORY_USAGE_AUTO;
    saInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo sRes{};
    if (vmaCreateBuffer(m_ctx.allocator(), &sbInfo, &saInfo, &stagingBuf, &stagingAlloc, &sRes) != VK_SUCCESS) {
        return false;
    }

    auto uploadImg = [&](const ImageData& imgData, GpuTexture& outTex) -> bool {
        const VkFormat vkFmt = toVkFormat(imgData.format);
        const u32 mipLevels = std::max<u32>(1u, static_cast<u32>(imgData.mips.size()));
        VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imgInfo.imageType = VK_IMAGE_TYPE_2D;
        imgInfo.format = vkFmt;
        imgInfo.extent = {imgData.width, imgData.height, 1};
        imgInfo.mipLevels = mipLevels;
        imgInfo.arrayLayers = 1;
        imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(m_ctx.allocator(), &imgInfo, &allocInfo, &outTex.image, &outTex.alloc, nullptr) != VK_SUCCESS) {
            return false;
        }
        std::memcpy(sRes.pMappedData, imgData.pixels.data(), imgData.pixels.size());
        VkBufferImageCopy reg{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {imgData.width, imgData.height, 1}};

        VkCommandBuffer cmd = m_frames.slot(0).cmd;
        vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
        VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bInfo);
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 1);
        vkCmdCopyBufferToImage(cmd, stagingBuf, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 1);
        vkEndCommandBuffer(cmd);

        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
        vkQueueWaitIdle(m_ctx.graphicsQueue());

        VkImageViewCreateInfo ivInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ivInfo.image = outTex.image;
        ivInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivInfo.format = vkFmt;
        ivInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
        return vkCreateImageView(m_ctx.device(), &ivInfo, nullptr, &outTex.view) == VK_SUCCESS;
    };

    auto uploadQuickCube = [&](const CubemapData& cube, GpuTexture& outTex) -> bool {
        const u32 mipLevels = std::max<u32>(1u, static_cast<u32>(cube.mips.size()));
        const VkFormat cubeFmt = VK_FORMAT_R16G16B16A16_SFLOAT;
        VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imgInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        imgInfo.imageType = VK_IMAGE_TYPE_2D;
        imgInfo.format = cubeFmt;
        imgInfo.extent = {cube.baseSize, cube.baseSize, 1};
        imgInfo.mipLevels = mipLevels;
        imgInfo.arrayLayers = 6;
        imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(m_ctx.allocator(), &imgInfo, &allocInfo, &outTex.image, &outTex.alloc, nullptr) != VK_SUCCESS) {
            return false;
        }
        std::memcpy(sRes.pMappedData, cube.bytes.data(), cube.bytes.size());
        std::vector<VkBufferImageCopy> regions;
        regions.reserve(static_cast<size_t>(mipLevels) * 6u);
        for (u32 m = 0; m < mipLevels; ++m) {
            for (u32 face = 0; face < 6; ++face) {
                VkBufferImageCopy r{};
                r.bufferOffset = static_cast<VkDeviceSize>(cube.mips[m].byteOffset) +
                                 static_cast<VkDeviceSize>(face) * cube.mips[m].faceByteSize;
                r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, face, 1};
                r.imageExtent = {cube.mips[m].size, cube.mips[m].size, 1};
                regions.push_back(r);
            }
        }
        VkCommandBuffer cmd = m_frames.slot(0).cmd;
        vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
        VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bInfo);
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 6);
        vkCmdCopyBufferToImage(cmd, stagingBuf, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<u32>(regions.size()), regions.data());
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 6);
        vkEndCommandBuffer(cmd);
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
        vkQueueWaitIdle(m_ctx.graphicsQueue());

        VkImageViewCreateInfo ivInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ivInfo.image = outTex.image;
        ivInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        ivInfo.format = cubeFmt;
        ivInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 6};
        return vkCreateImageView(m_ctx.device(), &ivInfo, nullptr, &outTex.view) == VK_SUCCESS;
    };

    const bool ok = uploadImg(fontImg, m_fontTexture) &&
                    uploadImg(whiteImg, m_fallbackWhite) &&
                    uploadImg(normImg, m_fallbackFlatNormal) &&
                    uploadImg(blackImg, m_fallbackBlack) &&
                    uploadQuickCube(quickCube, m_envCubemap);
    vmaDestroyBuffer(m_ctx.allocator(), stagingBuf, stagingAlloc);
    if (!ok) {
        return false;
    }

    VkDescriptorImageInfo fontImgInfo{m_linearClampSampler, m_fontTexture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet fontWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_hudFontSet, 0, 0, 1,
                                   VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &fontImgInfo, nullptr, nullptr};
    vkUpdateDescriptorSets(m_ctx.device(), 1, &fontWrite, 0, nullptr);
    return true;
}

bool ForwardRenderer::uploadSceneTexturesAndMaterials(const LoadedSceneData& sceneData) {
    // Load real Radiance .hdr sky & prefilter once into 6-face x 5-mip RGBA16F cubemap
    CubemapData envCube{};
    const bool needHdrUpload = !m_envCubemapLoaded;
    if (needHdrUpload) {
        envCube = m_platform
            ? TextureLoader::loadPrefilteredEnvCubemapFromHdr(*m_platform, "env/sky.hdr", 128, 0.678f)
            : TextureLoader::makePrefilteredEnvCubemap(64);
    }

    // Batch 2D texture uploads through a single reusable staging buffer (up to 16 MB per submit)
    // to eliminate ~105 separate vkQueueWaitIdle GPU pipeline stalls on mobile startup.
    size_t maxSingleBytes = needHdrUpload ? envCube.bytes.size() : size_t(64);
    size_t total2dBytes = 0;
    for (const ImageData& img : sceneData.textures) {
        maxSingleBytes = std::max(maxSingleBytes, img.pixels.size());
        total2dBytes += (img.pixels.size() + 15u) & ~size_t(15u);
    }
    constexpr size_t kTargetBatchBytes = 16u * 1024u * 1024u;
    const size_t stagingCapacity = std::max<size_t>(maxSingleBytes, std::min<size_t>(total2dBytes, kTargetBatchBytes));

    VkBuffer stagingBuf = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VkBufferCreateInfo sbInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    sbInfo.size = std::max<size_t>(stagingCapacity, 64u);
    sbInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VmaAllocationCreateInfo saInfo{};
    saInfo.usage = VMA_MEMORY_USAGE_AUTO;
    saInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo sRes{};
    if (vmaCreateBuffer(m_ctx.allocator(), &sbInfo, &saInfo, &stagingBuf, &stagingAlloc, &sRes) != VK_SUCCESS) {
        return false;
    }

    auto uploadTexturesBatched = [&](const std::vector<ImageData>& imgs, std::vector<GpuTexture>& outTexs) -> bool {
        outTexs.resize(imgs.size());
        size_t idx = 0;
        while (idx < imgs.size()) {
            VkCommandBuffer cmd = m_frames.slot(0).cmd;
            vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
            VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkBeginCommandBuffer(cmd, &bInfo);

            size_t usedStaging = 0;
            size_t batchStart = idx;
            std::vector<VkBufferImageCopy> regions;
            while (idx < imgs.size()) {
                const ImageData& imgData = imgs[idx];
                const size_t alignedOffset = (usedStaging + 15u) & ~size_t(15u);
                if (idx > batchStart && alignedOffset + imgData.pixels.size() > stagingCapacity) {
                    break;
                }

                GpuTexture& outTex = outTexs[idx];
                const VkFormat vkFmt = toVkFormat(imgData.format);
                const u32 mipLevels = std::max<u32>(1u, static_cast<u32>(imgData.mips.size()));

                VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
                imgInfo.imageType = VK_IMAGE_TYPE_2D;
                imgInfo.format = vkFmt;
                imgInfo.extent = {imgData.width, imgData.height, 1};
                imgInfo.mipLevels = mipLevels;
                imgInfo.arrayLayers = 1;
                imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
                imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
                imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
                imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

                VmaAllocationCreateInfo allocInfo{};
                allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
                if (vmaCreateImage(m_ctx.allocator(), &imgInfo, &allocInfo, &outTex.image, &outTex.alloc, nullptr) != VK_SUCCESS) {
                    vkEndCommandBuffer(cmd);
                    return false;
                }

                std::memcpy(static_cast<u8*>(sRes.pMappedData) + alignedOffset,
                            imgData.pixels.data(), imgData.pixels.size());
                usedStaging = alignedOffset + imgData.pixels.size();

                regions.resize(mipLevels);
                for (u32 m = 0; m < mipLevels; ++m) {
                    regions[m].bufferOffset = static_cast<VkDeviceSize>(alignedOffset) + imgData.mips[m].offset;
                    regions[m].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, 1};
                    regions[m].imageExtent = {imgData.mips[m].width, imgData.mips[m].height, 1};
                }

                transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 1);
                vkCmdCopyBufferToImage(cmd, stagingBuf, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       mipLevels, regions.data());
                transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 1);
                ++idx;
            }

            vkEndCommandBuffer(cmd);
            VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            sub.commandBufferCount = 1;
            sub.pCommandBuffers = &cmd;
            vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
            vkQueueWaitIdle(m_ctx.graphicsQueue());

            for (size_t j = batchStart; j < idx; ++j) {
                const ImageData& imgData = imgs[j];
                const u32 mipLevels = std::max<u32>(1u, static_cast<u32>(imgData.mips.size()));
                VkImageViewCreateInfo ivInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                ivInfo.image = outTexs[j].image;
                ivInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
                ivInfo.format = toVkFormat(imgData.format);
                ivInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
                if (vkCreateImageView(m_ctx.device(), &ivInfo, nullptr, &outTexs[j].view) != VK_SUCCESS) {
                    return false;
                }
            }
        }
        return true;
    };

    auto uploadCubemap = [&](const CubemapData& cube, GpuTexture& outTex) -> bool {
        const u32 mipLevels = std::max<u32>(1u, static_cast<u32>(cube.mips.size()));
        const VkFormat cubeFmt = VK_FORMAT_R16G16B16A16_SFLOAT;

        VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imgInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        imgInfo.imageType = VK_IMAGE_TYPE_2D;
        imgInfo.format = cubeFmt;
        imgInfo.extent = {cube.baseSize, cube.baseSize, 1};
        imgInfo.mipLevels = mipLevels;
        imgInfo.arrayLayers = 6;
        imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(m_ctx.allocator(), &imgInfo, &allocInfo, &outTex.image, &outTex.alloc, nullptr) != VK_SUCCESS) {
            return false;
        }

        std::memcpy(sRes.pMappedData, cube.bytes.data(), cube.bytes.size());

        std::vector<VkBufferImageCopy> regions;
        regions.reserve(static_cast<size_t>(mipLevels) * 6u);
        for (u32 m = 0; m < mipLevels; ++m) {
            const u32 dim = cube.mips[m].size;
            const u32 faceBytes = cube.mips[m].faceByteSize;
            for (u32 face = 0; face < 6; ++face) {
                VkBufferImageCopy r{};
                r.bufferOffset = static_cast<VkDeviceSize>(cube.mips[m].byteOffset) +
                                 static_cast<VkDeviceSize>(face) * faceBytes;
                r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, face, 1};
                r.imageExtent = {dim, dim, 1};
                regions.push_back(r);
            }
        }

        VkCommandBuffer cmd = m_frames.slot(0).cmd;
        vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
        VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bInfo);
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 6);
        vkCmdCopyBufferToImage(cmd, stagingBuf, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<u32>(regions.size()), regions.data());
        transitionImageLayout(cmd, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels, 6);
        vkEndCommandBuffer(cmd);

        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
        vkQueueWaitIdle(m_ctx.graphicsQueue());

        VkImageViewCreateInfo ivInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ivInfo.image = outTex.image;
        ivInfo.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        ivInfo.format = cubeFmt;
        ivInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 6};
        return vkCreateImageView(m_ctx.device(), &ivInfo, nullptr, &outTex.view) == VK_SUCCESS;
    };

    bool ok = uploadTexturesBatched(sceneData.textures, m_textures);
    if (ok && needHdrUpload) {
        destroyGpuTexture(m_envCubemap);
        if (uploadCubemap(envCube, m_envCubemap)) {
            m_envCubemapLoaded = true;
        } else {
            ok = false;
        }
    }
    vmaDestroyBuffer(m_ctx.allocator(), stagingBuf, stagingAlloc);
    if (!ok) {
        return false;
    }

    const size_t matUploadCount = std::min<size_t>(sceneData.materials.size(), kMaxSceneMaterials);
    m_materialDescs.assign(sceneData.materials.begin(), sceneData.materials.begin() + static_cast<std::ptrdiff_t>(matUploadCount));
    m_materials.resize(matUploadCount);
    for (size_t i = 0; i < matUploadCount; ++i) {
        const MaterialDesc& md = m_materialDescs[i];
        GpuMaterial& gm = m_materials[i];

        VkBufferCreateInfo bInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bInfo.size = sizeof(MaterialUniform);
        bInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        VmaAllocationCreateInfo aInfo{};
        aInfo.usage = VMA_MEMORY_USAGE_AUTO;
        aInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo res{};
        if (vmaCreateBuffer(m_ctx.allocator(), &bInfo, &aInfo, &gm.uboBuffer, &gm.uboAlloc, &res) != VK_SUCCESS) {
            return false;
        }

        // Negative occlusionStrength signals pbr_forward.frag to sample separate occlusionMap ONLY when an
        // asset has an unpacked AO texture; all packed ORM/ARM & procedural materials use single-fetch mrMap.r.
        const bool hasSeparateAo =
            (md.occlusionTexIndex >= 0) &&
            (md.occlusionTexIndex != md.mrTexIndex) &&
            (static_cast<size_t>(md.occlusionTexIndex) < sceneData.textures.size()) &&
            (sceneData.textures[static_cast<size_t>(md.occlusionTexIndex)].width > 1u);

        MaterialUniform mu;
        mu.baseColorFactor = md.baseColorFactor;
        mu.mrEmissive = {md.metallicFactor, md.roughnessFactor, md.emissiveStrength, md.alphaCutoff};
        mu.emissiveFactor = glm::vec4(md.emissiveFactor, hasSeparateAo ? -md.occlusionStrength : md.occlusionStrength);
        mu.detailParams = {static_cast<f32>(md.surfaceClass), md.detailStrength, md.edgeWear, md.grainScale};
        std::memcpy(res.pMappedData, &mu, sizeof(mu));

        VkDescriptorSetAllocateInfo dsInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsInfo.descriptorPool = m_materialDescPool;
        dsInfo.descriptorSetCount = 1;
        dsInfo.pSetLayouts = &m_materialSetLayout;
        if (vkAllocateDescriptorSets(m_ctx.device(), &dsInfo, &gm.set) != VK_SUCCESS) {
            return false;
        }

        VkDescriptorBufferInfo bufInfo{gm.uboBuffer, 0, sizeof(MaterialUniform)};
        VkWriteDescriptorSet uboWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, gm.set, 0, 0, 1,
                                      VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bufInfo, nullptr};
        vkUpdateDescriptorSets(m_ctx.device(), 1, &uboWrite, 0, nullptr);
    }

    updateMaterialDescriptors();
    return true;
}

bool ForwardRenderer::createRenderPasses() {
    // 1. Directional Shadow Depth Pass
    {
        VkAttachmentDescription depthAtt{};
        depthAtt.format = m_shadowFormat;
        depthAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depthAtt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

        VkAttachmentReference depthRef{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.pDepthStencilAttachment = &depthRef;

        VkSubpassDependency deps[2]{};
        deps[0] = {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_DEPENDENCY_BY_REGION_BIT};
        deps[1] = {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_SHADER_READ_BIT, VK_DEPENDENCY_BY_REGION_BIT};

        VkRenderPassCreateInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rpInfo.attachmentCount = 1;
        rpInfo.pAttachments = &depthAtt;
        rpInfo.subpassCount = 1;
        rpInfo.pSubpasses = &subpass;
        rpInfo.dependencyCount = 2;
        rpInfo.pDependencies = deps;
        if (vkCreateRenderPass(m_ctx.device(), &rpInfo, nullptr, &m_shadowRenderPass) != VK_SUCCESS) {
            return false;
        }
    }

    // 2a. TBDR Offscreen 3D Scene Pass (Pure Transient lazily-allocated depth with CLEAR + DONT_CARE; used when SSAO OFF)
    // 2b. Compatible Offscreen 3D Scene Pass (Depth STORE -> DEPTH_STENCIL_READ_ONLY_OPTIMAL; used when SSAO ON)
    {
        auto createOffscreenRP = [&](bool storeDepth, VkRenderPass& outRp) -> bool {
            VkAttachmentDescription atts[2]{};
            atts[0].format = m_offscreenFormat;
            atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
            atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            atts[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            atts[1].format = m_depthFormat;
            atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
            atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            atts[1].storeOp = storeDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            atts[1].finalLayout = storeDepth
                ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

            VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &colorRef;
            subpass.pDepthStencilAttachment = &depthRef;

            VkSubpassDependency deps[2]{};
            deps[0] = {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                       VK_ACCESS_SHADER_READ_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                       VK_DEPENDENCY_BY_REGION_BIT};
            deps[1] = {0, VK_SUBPASS_EXTERNAL,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           (storeDepth ? VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT : VkPipelineStageFlags(0)),
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           (storeDepth ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VkAccessFlags(0)),
                       VK_ACCESS_SHADER_READ_BIT,
                       VK_DEPENDENCY_BY_REGION_BIT};

            VkRenderPassCreateInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            rpInfo.attachmentCount = 2;
            rpInfo.pAttachments = atts;
            rpInfo.subpassCount = 1;
            rpInfo.pSubpasses = &subpass;
            rpInfo.dependencyCount = 2;
            rpInfo.pDependencies = deps;
            return vkCreateRenderPass(m_ctx.device(), &rpInfo, nullptr, &outRp) == VK_SUCCESS;
        };

        if (!createOffscreenRP(false, m_offscreenRenderPass) ||
            !createOffscreenRP(true, m_offscreenRenderPassStoreDepth)) {
            return false;
        }
    }

    // 2c. Lightweight Single-Color Post-Processing Render Passes (Half-Res SSAO, Quarter Smoke, Karis Bloom, Temporal)
    {
        auto createPostRP = [&](VkFormat fmt, VkAttachmentLoadOp loadOp, VkRenderPass& outRp) -> bool {
            VkAttachmentDescription att{};
            att.format = fmt;
            att.samples = VK_SAMPLE_COUNT_1_BIT;
            att.loadOp = loadOp;
            att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &colorRef;

            VkSubpassDependency deps[2]{};
            deps[0] = {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_SHADER_READ_BIT,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_DEPENDENCY_BY_REGION_BIT};
            deps[1] = {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_ACCESS_SHADER_READ_BIT, VK_DEPENDENCY_BY_REGION_BIT};

            VkRenderPassCreateInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            rpInfo.attachmentCount = 1;
            rpInfo.pAttachments = &att;
            rpInfo.subpassCount = 1;
            rpInfo.pSubpasses = &subpass;
            rpInfo.dependencyCount = 2;
            rpInfo.pDependencies = deps;
            return vkCreateRenderPass(m_ctx.device(), &rpInfo, nullptr, &outRp) == VK_SUCCESS;
        };

        if (!createPostRP(m_ssaoFormat, VK_ATTACHMENT_LOAD_OP_DONT_CARE, m_ssaoRenderPass) ||
            !createPostRP(m_offscreenFormat, VK_ATTACHMENT_LOAD_OP_CLEAR, m_particleQuarterRenderPass) ||
            !createPostRP(m_bloomFormat, VK_ATTACHMENT_LOAD_OP_DONT_CARE, m_bloomRenderPass) ||
            !createPostRP(m_historyFormat, VK_ATTACHMENT_LOAD_OP_DONT_CARE, m_temporalRenderPass)) {
            return false;
        }
    }

    // 3. TBDR Consolidated Swapchain Pass (Subpass 0: Upscale/Resolve/ShootBlur + preTransform, Subpass 1: HUD + preTransform)
    {
        VkAttachmentDescription colorAtt{};
        colorAtt.format = m_swapchain.format();
        colorAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAtt.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpasses[2]{};
        subpasses[0].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpasses[0].colorAttachmentCount = 1;
        subpasses[0].pColorAttachments = &colorRef;

        subpasses[1].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpasses[1].colorAttachmentCount = 1;
        subpasses[1].pColorAttachments = &colorRef;

        VkSubpassDependency deps[2]{};
        deps[0] = {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0};
        deps[1] = {0, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_DEPENDENCY_BY_REGION_BIT};

        VkRenderPassCreateInfo rpInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rpInfo.attachmentCount = 1;
        rpInfo.pAttachments = &colorAtt;
        rpInfo.subpassCount = 2;
        rpInfo.pSubpasses = subpasses;
        rpInfo.dependencyCount = 2;
        rpInfo.pDependencies = deps;
        if (vkCreateRenderPass(m_ctx.device(), &rpInfo, nullptr, &m_resolveRenderPass) != VK_SUCCESS) {
            return false;
        }
    }

    return true;
}

bool ForwardRenderer::createShadowTarget() {
    const u32 res = m_quality.shadowMapResolution;
    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = m_shadowFormat;
    imgInfo.extent = {res, res, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = kShadowCascadeCount;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    VmaAllocationCreateInfo aInfo{};
    aInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(m_ctx.allocator(), &imgInfo, &aInfo, &m_shadowTarget.image, &m_shadowTarget.alloc, nullptr) != VK_SUCCESS) {
        return false;
    }

    VkImageViewCreateInfo ivInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    ivInfo.image = m_shadowTarget.image;
    ivInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    ivInfo.format = m_shadowFormat;
    ivInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, kShadowCascadeCount};
    if (vkCreateImageView(m_ctx.device(), &ivInfo, nullptr, &m_shadowTarget.view) != VK_SUCCESS) {
        return false;
    }

    for (u32 c = 0; c < kShadowCascadeCount; ++c) {
        VkImageViewCreateInfo lvInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        lvInfo.image = m_shadowTarget.image;
        lvInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        lvInfo.format = m_shadowFormat;
        lvInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, c, 1};
        if (vkCreateImageView(m_ctx.device(), &lvInfo, nullptr, &m_shadowLayerViews[c]) != VK_SUCCESS) {
            return false;
        }

        VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fbInfo.renderPass = m_shadowRenderPass;
        fbInfo.attachmentCount = 1;
        fbInfo.pAttachments = &m_shadowLayerViews[c];
        fbInfo.width = res;
        fbInfo.height = res;
        fbInfo.layers = 1;
        if (vkCreateFramebuffer(m_ctx.device(), &fbInfo, nullptr, &m_shadowLayerFBs[c]) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}

void ForwardRenderer::destroyShadowTarget() {
    for (u32 c = 0; c < kShadowCascadeCount; ++c) {
        if (m_shadowLayerFBs[c] != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(m_ctx.device(), m_shadowLayerFBs[c], nullptr);
            m_shadowLayerFBs[c] = VK_NULL_HANDLE;
        }
        if (m_shadowLayerViews[c] != VK_NULL_HANDLE) {
            vkDestroyImageView(m_ctx.device(), m_shadowLayerViews[c], nullptr);
            m_shadowLayerViews[c] = VK_NULL_HANDLE;
        }
    }
    if (m_shadowTarget.view != VK_NULL_HANDLE) {
        vkDestroyImageView(m_ctx.device(), m_shadowTarget.view, nullptr);
        m_shadowTarget.view = VK_NULL_HANDLE;
    }
    if (m_shadowTarget.image != VK_NULL_HANDLE) {
        vmaDestroyImage(m_ctx.allocator(), m_shadowTarget.image, m_shadowTarget.alloc);
        m_shadowTarget.image = VK_NULL_HANDLE;
    }
}

bool ForwardRenderer::createSizeDependentTargets() {
    const VkExtent2D phys = m_swapchain.physicalExtent();
    const VkExtent2D logi = m_swapchain.logicalExtent();

    m_offscreenExtent.width = std::max(64u, static_cast<u32>(static_cast<f32>(logi.width) * m_quality.resolutionScale));
    m_offscreenExtent.height = std::max(64u, static_cast<u32>(static_cast<f32>(logi.height) * m_quality.resolutionScale));
    m_ssaoExtent.width = std::max(32u, m_offscreenExtent.width / 2u);
    m_ssaoExtent.height = std::max(32u, m_offscreenExtent.height / 2u);
    m_particleQuarterExtent.width = std::max(16u, m_offscreenExtent.width / 4u);
    m_particleQuarterExtent.height = std::max(16u, m_offscreenExtent.height / 4u);
    m_bloomExtent.width = std::max(16u, m_offscreenExtent.width / 4u);
    m_bloomExtent.height = std::max(16u, m_offscreenExtent.height / 4u);
    m_bloomExtent8.width = std::max(8u, m_bloomExtent.width / 2u);
    m_bloomExtent8.height = std::max(8u, m_bloomExtent.height / 2u);
    m_bloomExtent16.width = std::max(4u, m_bloomExtent.width / 4u);
    m_bloomExtent16.height = std::max(4u, m_bloomExtent.height / 4u);

    // Pure TBDR transient lazily-allocated depth when BOTH GTAO & Temporal Upscaler are OFF;
    // sampled depth store when GTAO or Temporal/Quarter-Smoke depth fade is active.
    m_offscreenDepthStored = (m_quality.ssaoEnabled || m_quality.temporalEnabled);

    VkImageCreateInfo depthInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depthInfo.imageType = VK_IMAGE_TYPE_2D;
    depthInfo.format = m_depthFormat;
    depthInfo.extent = {m_offscreenExtent.width, m_offscreenExtent.height, 1};
    depthInfo.mipLevels = 1;
    depthInfo.arrayLayers = 1;
    depthInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    depthInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    depthInfo.usage = m_offscreenDepthStored
        ? (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
        : (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT);

    VmaAllocationCreateInfo depthAllocInfo{};
    depthAllocInfo.usage = (!m_offscreenDepthStored && m_ctx.supportsLazilyAllocated())
        ? VMA_MEMORY_USAGE_GPU_LAZILY_ALLOCATED
        : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(m_ctx.allocator(), &depthInfo, &depthAllocInfo,
                       &m_transientDepth.image, &m_transientDepth.alloc, nullptr) != VK_SUCCESS) {
        depthAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(m_ctx.allocator(), &depthInfo, &depthAllocInfo,
                           &m_transientDepth.image, &m_transientDepth.alloc, nullptr) != VK_SUCCESS) {
            return false;
        }
    }

    VkImageViewCreateInfo divInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    divInfo.image = m_transientDepth.image;
    divInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    divInfo.format = m_depthFormat;
    divInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(m_ctx.device(), &divInfo, nullptr, &m_transientDepth.view) != VK_SUCCESS) {
        return false;
    }

    auto createColorTarget = [&](VkFormat fmt, VkExtent2D ext, VkRenderPass rp, GpuTexture& outTex, VkFramebuffer& outFb) -> bool {
        VkImageCreateInfo cInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        cInfo.imageType = VK_IMAGE_TYPE_2D;
        cInfo.format = fmt;
        cInfo.extent = {ext.width, ext.height, 1};
        cInfo.mipLevels = 1;
        cInfo.arrayLayers = 1;
        cInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        cInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        cInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

        VmaAllocationCreateInfo caInfo{};
        caInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        if (vmaCreateImage(m_ctx.allocator(), &cInfo, &caInfo, &outTex.image, &outTex.alloc, nullptr) != VK_SUCCESS) {
            return false;
        }

        VkImageViewCreateInfo civ{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        civ.image = outTex.image;
        civ.viewType = VK_IMAGE_VIEW_TYPE_2D;
        civ.format = fmt;
        civ.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(m_ctx.device(), &civ, nullptr, &outTex.view) != VK_SUCCESS) {
            return false;
        }

        if (rp != VK_NULL_HANDLE) {
            VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fbInfo.renderPass = rp;
            fbInfo.attachmentCount = 1;
            fbInfo.pAttachments = &outTex.view;
            fbInfo.width = ext.width;
            fbInfo.height = ext.height;
            fbInfo.layers = 1;
            if (vkCreateFramebuffer(m_ctx.device(), &fbInfo, nullptr, &outFb) != VK_SUCCESS) {
                return false;
            }
        }
        return true;
    };

    // Linear HDR Offscreen Scene Color Target + Framebuffer
    {
        VkFramebuffer dummyFb = VK_NULL_HANDLE;
        if (!createColorTarget(m_offscreenFormat, m_offscreenExtent, VK_NULL_HANDLE, m_offscreenColor, dummyFb)) {
            return false;
        }
        VkImageView offAtts[2] = {m_offscreenColor.view, m_transientDepth.view};
        VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fbInfo.renderPass = m_offscreenDepthStored ? m_offscreenRenderPassStoreDepth : m_offscreenRenderPass;
        fbInfo.attachmentCount = 2;
        fbInfo.pAttachments = offAtts;
        fbInfo.width = m_offscreenExtent.width;
        fbInfo.height = m_offscreenExtent.height;
        fbInfo.layers = 1;
        if (vkCreateFramebuffer(m_ctx.device(), &fbInfo, nullptr, &m_offscreenFB) != VK_SUCCESS) {
            return false;
        }
    }

    // Half-Res Analytical GTAO + Contact Shadows, Quarter-Res Smoke, Temporal Ping-Pong History & Karis Bloom
    if (m_quality.ssaoEnabled && m_offscreenDepthStored) {
        if (!createColorTarget(m_ssaoFormat, m_ssaoExtent, m_ssaoRenderPass, m_ssaoColor, m_ssaoFB) ||
            !createColorTarget(m_ssaoFormat, m_ssaoExtent, m_ssaoRenderPass, m_ssaoBlurColor, m_ssaoBlurFB)) {
            return false;
        }
    }
    if (m_quality.temporalEnabled) {
        if (!createColorTarget(m_offscreenFormat, m_particleQuarterExtent, m_particleQuarterRenderPass,
                               m_particleQuarterColor, m_particleQuarterFB) ||
            !createColorTarget(m_historyFormat, logi, m_temporalRenderPass, m_historyColor[0], m_historyFB[0]) ||
            !createColorTarget(m_historyFormat, logi, m_temporalRenderPass, m_historyColor[1], m_historyFB[1])) {
            return false;
        }

        // Transition temporal history ping-pong buffers out of UNDEFINED so frame 0 descriptor reads are 100% valid
        VkCommandBuffer cmd = m_frames.slot(0).cmd;
        vkResetCommandPool(m_ctx.device(), m_frames.slot(0).cmdPool, 0);
        VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bInfo);
        for (u32 hi = 0; hi < 2; ++hi) {
            transitionImageLayout(cmd, m_historyColor[hi].image, VK_IMAGE_LAYOUT_UNDEFINED,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1);
        }
        vkEndCommandBuffer(cmd);
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        vkQueueSubmit(m_ctx.graphicsQueue(), 1, &sub, VK_NULL_HANDLE);
        vkQueueWaitIdle(m_ctx.graphicsQueue());
    }
    m_hasHistory = false;
    m_historyFrameIdx = 0;
    m_temporalFrameCount = 0;

    if (m_quality.bloomEnabled) {
        if (!createColorTarget(m_bloomFormat, m_bloomExtent, m_bloomRenderPass, m_bloomA, m_bloomFB_A) ||
            !createColorTarget(m_bloomFormat, m_bloomExtent, m_bloomRenderPass, m_bloomB, m_bloomFB_B) ||
            !createColorTarget(m_bloomFormat, m_bloomExtent8, m_bloomRenderPass, m_bloomC, m_bloomFB_C) ||
            !createColorTarget(m_bloomFormat, m_bloomExtent16, m_bloomRenderPass, m_bloomD, m_bloomFB_D)) {
            return false;
        }
    }

    const u32 scCount = m_swapchain.imageCount();
    m_resolveFBs.resize(scCount, VK_NULL_HANDLE);
    m_renderFinishedSemaphores.resize(scCount, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};

    for (u32 i = 0; i < scCount; ++i) {
        VkImageView resAtt = m_swapchain.imageView(i);
        VkFramebufferCreateInfo rfbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        rfbInfo.renderPass = m_resolveRenderPass;
        rfbInfo.attachmentCount = 1;
        rfbInfo.pAttachments = &resAtt;
        rfbInfo.width = phys.width;
        rfbInfo.height = phys.height;
        rfbInfo.layers = 1;
        if (vkCreateFramebuffer(m_ctx.device(), &rfbInfo, nullptr, &m_resolveFBs[i]) != VK_SUCCESS) {
            return false;
        }
        if (vkCreateSemaphore(m_ctx.device(), &semInfo, nullptr, &m_renderFinishedSemaphores[i]) != VK_SUCCESS) {
            return false;
        }
    }

    // Update post-processing, temporal & resolve descriptor sets (safe 1x1 white/black fallbacks when disabled)
    const VkImageView whiteView = (m_fallbackWhite.view != VK_NULL_HANDLE) ? m_fallbackWhite.view : m_offscreenColor.view;
    const VkImageView blackView = (m_fallbackBlack.view != VK_NULL_HANDLE) ? m_fallbackBlack.view : whiteView;
    const VkImageView bloomView = (m_quality.bloomEnabled && m_bloomB.view != VK_NULL_HANDLE) ? m_bloomB.view : blackView;
    const VkImageView ssaoView = (m_quality.ssaoEnabled && m_ssaoBlurColor.view != VK_NULL_HANDLE) ? m_ssaoBlurColor.view : whiteView;

    {
        VkDescriptorImageInfo fbInfo{m_nearestClampSampler, whiteView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet fbWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_particleFallbackSet, 0, 0, 1,
                                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &fbInfo, nullptr, nullptr};
        vkUpdateDescriptorSets(m_ctx.device(), 1, &fbWrite, 0, nullptr);
    }

    auto writeResolveSet = [&](VkDescriptorSet dstSet, VkImageView sceneView) {
        VkDescriptorImageInfo imgs[3] = {
            {m_linearClampSampler, sceneView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_linearClampSampler, bloomView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {m_linearClampSampler, ssaoView,  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        };
        VkWriteDescriptorSet writes[3]{};
        for (u32 b = 0; b < 3; ++b) {
            writes[b] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dstSet, b, 0, 1,
                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imgs[b], nullptr, nullptr};
        }
        vkUpdateDescriptorSets(m_ctx.device(), 3, writes, 0, nullptr);
    };
    writeResolveSet(m_resolveSet, m_offscreenColor.view);

    if (m_quality.temporalEnabled && m_historyColor[0].view != VK_NULL_HANDLE) {
        writeResolveSet(m_resolveSetTemporal[0], m_historyColor[0].view);
        writeResolveSet(m_resolveSetTemporal[1], m_historyColor[1].view);

        VkDescriptorImageInfo depthInfo{m_nearestClampSampler, m_transientDepth.view,
                                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        for (u32 ti = 0; ti < 2; ++ti) {
            VkDescriptorImageInfo tImgs[4] = {
                {m_linearClampSampler, m_offscreenColor.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                depthInfo,
                {m_linearClampSampler, m_historyColor[1u - ti].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {m_linearClampSampler, m_particleQuarterColor.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            };
            VkWriteDescriptorSet tWrites[4]{};
            for (u32 b = 0; b < 4; ++b) {
                tWrites[b] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_temporalSet[ti], b, 0, 1,
                              VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &tImgs[b], nullptr, nullptr};
            }
            vkUpdateDescriptorSets(m_ctx.device(), 4, tWrites, 0, nullptr);
        }
    }

    if (m_offscreenDepthStored) {
        VkDescriptorImageInfo depthSample{m_nearestClampSampler, m_transientDepth.view,
                                          VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet ssaoDepthWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_ssaoSet, 0, 0, 1,
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthSample, nullptr, nullptr};
        vkUpdateDescriptorSets(m_ctx.device(), 1, &ssaoDepthWrite, 0, nullptr);

        if (m_quality.ssaoEnabled && m_ssaoColor.view != VK_NULL_HANDLE) {
            VkDescriptorImageInfo rawSsaoSample{m_linearClampSampler, m_ssaoColor.view,
                                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet blurWrites[2]{
                {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_ssaoBlurSet, 0, 0, 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &rawSsaoSample, nullptr, nullptr},
                {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_ssaoBlurSet, 1, 0, 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthSample, nullptr, nullptr},
            };
            vkUpdateDescriptorSets(m_ctx.device(), 2, blurWrites, 0, nullptr);
        }
    }

    if (m_quality.bloomEnabled && m_bloomA.view != VK_NULL_HANDLE) {
        VkDescriptorImageInfo bdImg{m_linearClampSampler, m_offscreenColor.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo bd2Img{m_linearClampSampler, m_bloomA.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo bd3Img{m_linearClampSampler, m_bloomC.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo bu1Img{m_linearClampSampler, m_bloomD.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo bbImg{m_linearClampSampler, m_bloomA.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet bWrites[5]{
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_bloomDownSet, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bdImg, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_bloomDown2Set, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bd2Img, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_bloomDown3Set, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bd3Img, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_bloomUp1Set, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bu1Img, nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_bloomBlurSet, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bbImg, nullptr, nullptr},
        };
        vkUpdateDescriptorSets(m_ctx.device(), 5, bWrites, 0, nullptr);
    }

    return true;
}

void ForwardRenderer::destroySizeDependentTargets() {
    for (VkSemaphore sem : m_renderFinishedSemaphores) {
        if (sem != VK_NULL_HANDLE) {
            vkDestroySemaphore(m_ctx.device(), sem, nullptr);
        }
    }
    m_renderFinishedSemaphores.clear();

    for (VkFramebuffer fb : m_resolveFBs) {
        if (fb != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(m_ctx.device(), fb, nullptr);
        }
    }
    m_resolveFBs.clear();

    auto destroyFb = [&](VkFramebuffer& fb) {
        if (fb != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(m_ctx.device(), fb, nullptr);
            fb = VK_NULL_HANDLE;
        }
    };
    auto destroyImg = [&](GpuTexture& t) {
        if (t.view != VK_NULL_HANDLE) {
            vkDestroyImageView(m_ctx.device(), t.view, nullptr);
            t.view = VK_NULL_HANDLE;
        }
        if (t.image != VK_NULL_HANDLE) {
            vmaDestroyImage(m_ctx.allocator(), t.image, t.alloc);
            t.image = VK_NULL_HANDLE;
        }
    };

    destroyFb(m_historyFB[1]);
    destroyFb(m_historyFB[0]);
    destroyImg(m_historyColor[1]);
    destroyImg(m_historyColor[0]);
    destroyFb(m_particleQuarterFB);
    destroyImg(m_particleQuarterColor);

    destroyFb(m_bloomFB_D);
    destroyFb(m_bloomFB_C);
    destroyFb(m_bloomFB_B);
    destroyFb(m_bloomFB_A);
    destroyImg(m_bloomD);
    destroyImg(m_bloomC);
    destroyImg(m_bloomB);
    destroyImg(m_bloomA);

    destroyFb(m_ssaoBlurFB);
    destroyFb(m_ssaoFB);
    destroyImg(m_ssaoBlurColor);
    destroyImg(m_ssaoColor);

    destroyFb(m_offscreenFB);
    destroyImg(m_offscreenColor);
    destroyImg(m_transientDepth);
}

void ForwardRenderer::recreateSwapchain() {
    m_framebufferResized = false;
    vkDeviceWaitIdle(m_ctx.device());
    destroySizeDependentTargets();
    m_swapchain.destroy(m_ctx);
    m_swapchain.create(m_ctx, m_platform->getWindowExtent(), m_preferFifo);
    createSizeDependentTargets();
    if (m_platform) {
        const VkExtent2D phys = m_swapchain.physicalExtent();
        const VkExtent2D logi = m_swapchain.logicalExtent();
        m_platform->logInfo("Swapchain", "Recreated: phys=%ux%u logi=%ux%u images=%u mode=%s preTransform=0x%x",
                            phys.width, phys.height, logi.width, logi.height,
                            m_swapchain.imageCount(), presentModeName(m_swapchain.presentMode()),
                            static_cast<u32>(m_swapchain.preTransform()));
    }
}

void ForwardRenderer::updateGlobalDescriptorSets() {
    for (u32 i = 0; i < kFramesInFlight; ++i) {
        const FrameSlot& s = m_frames.slot(i);
        VkDescriptorBufferInfo uboInfo{s.frameUboBuffer, 0, sizeof(GPUFrameUBO)};
        VkDescriptorBufferInfo ssboInfo{s.instanceSsboBuffer, 0, sizeof(GPUInstanceData) * kMaxVisibleInstances};
        VkDescriptorImageInfo shadowInfo{m_shadowSampler, m_shadowTarget.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo cubeInfo{m_cubeSampler, m_envCubemap.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorBufferInfo bonesInfo{s.bonePaletteBuffer, 0, sizeof(f32) * 16 * kMaxBonePaletteMatrices};
        VkDescriptorBufferInfo lightsInfo{s.lightSsboBuffer, 0, sizeof(GPUPointLight) * kMaxDynamicLights};

        VkWriteDescriptorSet writes[6]{};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uboInfo, nullptr};
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &ssboInfo, nullptr};
        writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadowInfo, nullptr, nullptr};
        writes[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &cubeInfo, nullptr, nullptr};
        writes[4] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 4, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bonesInfo, nullptr};
        writes[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.globalSet, 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lightsInfo, nullptr};
        vkUpdateDescriptorSets(m_ctx.device(), 6, writes, 0, nullptr);
    }
}

bool ForwardRenderer::loadShaderModule(const PlatformServices& platform, const char* path, VkShaderModule& outMod) {
    std::vector<u8> code;
    if (!platform.readBinaryAsset(path, code) || code.empty() || (code.size() % 4) != 0) {
        platform.logError("Renderer", "Failed to load SPIR-V shader: %s", path);
        return false;
    }
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const u32*>(code.data());
    return vkCreateShaderModule(m_ctx.device(), &info, nullptr, &outMod) == VK_SUCCESS;
}

bool ForwardRenderer::createPipelines(const PlatformServices& platform) {
    {
        VkPushConstantRange shadowPC{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_globalSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &shadowPC;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_shadowPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkDescriptorSetLayout sets[2] = {m_globalSetLayout, m_materialSetLayout};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 2;
        info.pSetLayouts = sets;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_pbrPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_globalSetLayout;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_tracerPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkDescriptorSetLayout sets[2] = {m_globalSetLayout, m_singleTexSetLayout};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 2;
        info.pSetLayouts = sets;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_particlePipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4) + sizeof(glm::vec4) * 3};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_singleTexSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_ssaoPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_ssaoBlurSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_ssaoBlurPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec4) * 2};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_singleTexSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_bloomPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4) + sizeof(glm::vec4) * 2};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_temporalSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_temporalPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4) + sizeof(glm::vec4) * 4};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_resolveSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_resolvePipeLayout) != VK_SUCCESS) {
            return false;
        }
    }
    {
        VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) + sizeof(glm::vec4)};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 1;
        info.pSetLayouts = &m_singleTexSetLayout;
        info.pushConstantRangeCount = 1;
        info.pPushConstantRanges = &pc;
        if (vkCreatePipelineLayout(m_ctx.device(), &info, nullptr, &m_hudPipeLayout) != VK_SUCCESS) {
            return false;
        }
    }

    VkShaderModule shadowVert = VK_NULL_HANDLE;
    VkShaderModule pbrVert = VK_NULL_HANDLE, pbrFrag = VK_NULL_HANDLE;
    VkShaderModule skyVert = VK_NULL_HANDLE, skyFrag = VK_NULL_HANDLE;
    VkShaderModule tracerVert = VK_NULL_HANDLE, tracerFrag = VK_NULL_HANDLE;
    VkShaderModule partVert = VK_NULL_HANDLE, partFrag = VK_NULL_HANDLE;
    VkShaderModule fsVert = VK_NULL_HANDLE;
    VkShaderModule ssaoFrag = VK_NULL_HANDLE;
    VkShaderModule ssaoBlurFrag = VK_NULL_HANDLE;
    VkShaderModule bloomDownFrag = VK_NULL_HANDLE, bloomBlurFrag = VK_NULL_HANDLE;
    VkShaderModule temporalFrag = VK_NULL_HANDLE;
    VkShaderModule resVert = VK_NULL_HANDLE, resFrag = VK_NULL_HANDLE;
    VkShaderModule hudVert = VK_NULL_HANDLE, hudFrag = VK_NULL_HANDLE;

    if (!loadShaderModule(platform, "shaders/shadow.vert.spv", shadowVert) ||
        !loadShaderModule(platform, "shaders/pbr_forward.vert.spv", pbrVert) ||
        !loadShaderModule(platform, "shaders/pbr_forward.frag.spv", pbrFrag) ||
        !loadShaderModule(platform, "shaders/skybox.vert.spv", skyVert) ||
        !loadShaderModule(platform, "shaders/skybox.frag.spv", skyFrag) ||
        !loadShaderModule(platform, "shaders/tracer.vert.spv", tracerVert) ||
        !loadShaderModule(platform, "shaders/tracer.frag.spv", tracerFrag) ||
        !loadShaderModule(platform, "shaders/particle.vert.spv", partVert) ||
        !loadShaderModule(platform, "shaders/particle.frag.spv", partFrag) ||
        !loadShaderModule(platform, "shaders/fullscreen.vert.spv", fsVert) ||
        !loadShaderModule(platform, "shaders/ssao.frag.spv", ssaoFrag) ||
        !loadShaderModule(platform, "shaders/ssao_blur.frag.spv", ssaoBlurFrag) ||
        !loadShaderModule(platform, "shaders/bloom_down.frag.spv", bloomDownFrag) ||
        !loadShaderModule(platform, "shaders/bloom_blur.frag.spv", bloomBlurFrag) ||
        !loadShaderModule(platform, "shaders/temporal_resolve.frag.spv", temporalFrag) ||
        !loadShaderModule(platform, "shaders/resolve.vert.spv", resVert) ||
        !loadShaderModule(platform, "shaders/resolve.frag.spv", resFrag) ||
        !loadShaderModule(platform, "shaders/hud.vert.spv", hudVert) ||
        !loadShaderModule(platform, "shaders/hud.frag.spv", hudFrag)) {
        return false;
    }

    const VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynInfo{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynInfo.dynamicStateCount = 2;
    dynInfo.pDynamicStates = dynStates;

    VkPipelineViewportStateCreateInfo vpState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vpState.viewportCount = 1;
    vpState.scissorCount = 1;

    VkPipelineMultisampleStateCreateInfo msInfo{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    msInfo.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineInputAssemblyStateCreateInfo iaInfo{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    iaInfo.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    // 1. Shadow pipeline (supports GPU-skinned bots & rigid casters with calibrated slope-scaled bias)
    {
        VkVertexInputBindingDescription bind{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[3] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(Vertex, pos)},
            {5, 0, VK_FORMAT_R16G16B16A16_UINT,   offsetof(Vertex, joints)},
            {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, weights)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_BACK_BIT;
        rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rast.depthBiasEnable = VK_TRUE;
        rast.depthBiasConstantFactor = 0.65f;
        rast.depthBiasSlopeFactor = 1.25f;
        rast.lineWidth = 1.0f;

        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        stage.module = shadowVert;
        stage.pName = "main";

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 1;
        gp.pStages = &stage;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pDepthStencilState = &ds;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_shadowPipeLayout;
        gp.renderPass = m_shadowRenderPass;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_shadowPipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 2. PBR Forward pipeline (5 vertex attributes including uv1)
    {
        VkVertexInputBindingDescription bind{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[7] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(Vertex, pos)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(Vertex, normal)},
            {2, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(Vertex, uv0)},
            {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)},
            {4, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(Vertex, uv1)},
            {5, 0, VK_FORMAT_R16G16B16A16_UINT,   offsetof(Vertex, joints)},
            {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, weights)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 7;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_BACK_BIT;
        rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rast.lineWidth = 1.0f;

        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, pbrVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, pbrFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_pbrPipeLayout;
        gp.renderPass = m_offscreenRenderPass;
        gp.subpass = 0;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_pbrOffscreenPipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 2b. Procedural Tactical Skybox pipeline (early-Z at depth=1.0, no depth write)
    {
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;

        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_FALSE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, skyVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, skyFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_tracerPipeLayout;
        gp.renderPass = m_offscreenRenderPass;
        gp.subpass = 0;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_skyOffscreenPipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 3. Tracer / Impact Spark / Muzzle Flash pipeline (additive-alpha blended, depth-tested, no depth write)
    {
        VkVertexInputBindingDescription bind{0, sizeof(TracerVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[4] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(TracerVertex, pos)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(TracerVertex, uv)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(TracerVertex, color)},
            {3, 0, VK_FORMAT_R32_SFLOAT,          offsetof(TracerVertex, mode)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 4;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;

        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_FALSE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.blendEnable = VK_TRUE;
        blendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.colorBlendOp = VK_BLEND_OP_ADD;
        blendAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAtt.colorWriteMask = 0xF;

        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, tracerVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, tracerFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_tracerPipeLayout;
        gp.renderPass = m_offscreenRenderPass;
        gp.subpass = 0;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_tracerOffscreenPipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 3b. Particle / Gunsmoke / Bullet-Hole Decal pipeline (alpha-blended, depth-tested, no depth write)
    {
        VkVertexInputBindingDescription bind{0, sizeof(ParticleVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[4] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT,    offsetof(ParticleVertex, pos)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(ParticleVertex, uv)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ParticleVertex, color)},
            {3, 0, VK_FORMAT_R32_SFLOAT,          offsetof(ParticleVertex, mode)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 4;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;

        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_FALSE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.blendEnable = VK_TRUE;
        blendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.colorBlendOp = VK_BLEND_OP_ADD;
        blendAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAtt.colorWriteMask = 0xF;

        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, partVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, partFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_particlePipeLayout;
        gp.renderPass = m_offscreenRenderPass;
        gp.subpass = 0;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_particleOffscreenPipeline) != VK_SUCCESS) {
            return false;
        }

        // Quarter-Resolution Smoke / Fireball pipeline (16x fillrate reduction vs full-res Warzone Mobile spike)
        ds.depthTestEnable = VK_FALSE;
        ds.depthWriteEnable = VK_FALSE;
        gp.renderPass = m_particleQuarterRenderPass;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_particleQuarterPipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 3c. Post-Processing Fullscreen Pipelines (Half-Res SSAO, Quarter-Res Bloom Downsample & Kawase Blur)
    {
        auto createFsPostPipe = [&](VkShaderModule fragMod, VkPipelineLayout layout, VkRenderPass rp, VkPipeline& outPipe) -> bool {
            VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            rast.polygonMode = VK_POLYGON_MODE_FILL;
            rast.cullMode = VK_CULL_MODE_NONE;
            rast.lineWidth = 1.0f;

            VkPipelineColorBlendAttachmentState blendAtt{};
            blendAtt.colorWriteMask = 0xF;
            VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            cb.attachmentCount = 1;
            cb.pAttachments = &blendAtt;

            VkPipelineShaderStageCreateInfo stages[2]{};
            stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, fsVert, "main", nullptr};
            stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragMod, "main", nullptr};

            VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            gp.stageCount = 2;
            gp.pStages = stages;
            gp.pVertexInputState = &vi;
            gp.pInputAssemblyState = &iaInfo;
            gp.pViewportState = &vpState;
            gp.pRasterizationState = &rast;
            gp.pMultisampleState = &msInfo;
            gp.pColorBlendState = &cb;
            gp.pDynamicState = &dynInfo;
            gp.layout = layout;
            gp.renderPass = rp;
            gp.subpass = 0;
            return vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &outPipe) == VK_SUCCESS;
        };

        if (!createFsPostPipe(ssaoFrag, m_ssaoPipeLayout, m_ssaoRenderPass, m_ssaoPipeline) ||
            !createFsPostPipe(ssaoBlurFrag, m_ssaoBlurPipeLayout, m_ssaoRenderPass, m_ssaoBlurPipeline) ||
            !createFsPostPipe(bloomDownFrag, m_bloomPipeLayout, m_bloomRenderPass, m_bloomDownPipeline) ||
            !createFsPostPipe(bloomBlurFrag, m_bloomPipeLayout, m_bloomRenderPass, m_bloomBlurPipeline) ||
            !createFsPostPipe(temporalFrag, m_temporalPipeLayout, m_temporalRenderPass, m_temporalPipeline)) {
            return false;
        }
    }

    // 4. Resolve fullscreen triangle pipeline (Subpass 0 of m_resolveRenderPass: FXAA + SSAO + Bloom + ACES + Grade)
    {
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, resVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, resFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_resolvePipeLayout;
        gp.renderPass = m_resolveRenderPass;
        gp.subpass = 0;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_resolvePipeline) != VK_SUCCESS) {
            return false;
        }
    }

    // 5. HUD pipeline (Subpass 1 of m_resolveRenderPass — stays in on-chip tile memory, untouched by FXAA/Bloom/Grade!)
    {
        VkVertexInputBindingDescription bind{0, sizeof(HudVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[3] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(HudVertex, posPx)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT,       offsetof(HudVertex, uv)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(HudVertex, color)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bind;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;

        VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;

        VkPipelineColorBlendAttachmentState blendAtt{};
        blendAtt.blendEnable = VK_TRUE;
        blendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.colorBlendOp = VK_BLEND_OP_ADD;
        blendAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAtt.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAtt.colorWriteMask = 0xF;

        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &blendAtt;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, hudVert, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, hudFrag, "main", nullptr};

        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState = &vpState;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState = &msInfo;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dynInfo;
        gp.layout = m_hudPipeLayout;
        gp.renderPass = m_resolveRenderPass;
        gp.subpass = 1;
        if (vkCreateGraphicsPipelines(m_ctx.device(), m_pipelineCache.handle(), 1, &gp, nullptr, &m_hudResolvePipeline) != VK_SUCCESS) {
            return false;
        }
    }

    vkDestroyShaderModule(m_ctx.device(), shadowVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), pbrVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), pbrFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), skyVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), skyFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), tracerVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), tracerFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), partVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), partFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), fsVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), ssaoFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), ssaoBlurFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), bloomDownFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), bloomBlurFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), temporalFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), resVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), resFrag, nullptr);
    vkDestroyShaderModule(m_ctx.device(), hudVert, nullptr);
    vkDestroyShaderModule(m_ctx.device(), hudFrag, nullptr);

    // Persist compiled Mali/Adreno pipeline binaries right after boot build so unexpected Android kills keep warm cache
    m_pipelineCache.save(m_ctx.device(), platform, "pipeline_cache.bin");
    return true;
}

void ForwardRenderer::renderFrame(const FpsController& fps,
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
                                  bool isAndroid) {
    if (m_framebufferResized) {
        recreateSwapchain();
    }

    FrameSlot& frame = m_frames.slot(m_frameIndex);
    vkWaitForFences(m_ctx.device(), 1, &frame.inFlight, VK_TRUE, UINT64_MAX);

    u32 imageIndex = 0;
    VkResult acq = vkAcquireNextImageKHR(m_ctx.device(), m_swapchain.handle(), UINT64_MAX,
                                         frame.imageAvailable, VK_NULL_HANDLE, &imageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return;
    }

    vkResetFences(m_ctx.device(), 1, &frame.inFlight);

    const VkExtent2D phys = m_swapchain.physicalExtent();
    const VkExtent2D logi = m_swapchain.logicalExtent();

    const f32 aspect = static_cast<f32>(logi.width) / std::max(1.0f, static_cast<f32>(logi.height));
    const f32 activeFovDeg = combat.useCameraOverride ? combat.overrideFovDeg : fps.currentFovDegrees();
    glm::mat4 proj = glm::perspective(glm::radians(activeFovDeg), aspect, 0.10f, 560.0f);
    proj[1][1] *= -1.0f;

    glm::vec3 eyePos = fps.eyePosition();
    glm::vec3 camForward = fps.forwardDir();
    glm::mat4 view = fps.viewMatrix();
    if (combat.useCameraOverride) {
        eyePos = combat.overrideCamPos;
        const glm::vec3 d = combat.overrideCamTarget - combat.overrideCamPos;
        camForward = (glm::dot(d, d) > 1e-6f) ? glm::normalize(d) : glm::vec3(0.0f, -0.25f, -1.0f);
        view = glm::lookAt(eyePos, combat.overrideCamTarget, glm::vec3(0.0f, 1.0f, 0.0f));
    }

    const bool drawWorld3D = m_sceneReady && (combat.screen != AppScreen::Loading);
    const bool useTemporal = drawWorld3D && m_quality.temporalEnabled &&
                             (m_historyFB[0] != VK_NULL_HANDLE) && (m_historyFB[1] != VK_NULL_HANDLE);

    f32 jitterUvX = 0.0f;
    f32 jitterUvY = 0.0f;
    const glm::mat4 unjitteredProj = proj;
    const glm::mat4 unjitteredVP = unjitteredProj * view;
    if (useTemporal) {
        const u32 haltonIdx = (m_temporalFrameCount % 8u) + 1u;
        const f32 jxPx = haltonSeq(haltonIdx, 2u) - 0.5f;
        const f32 jyPx = haltonSeq(haltonIdx, 3u) - 0.5f;
        jitterUvX = jxPx / static_cast<f32>(std::max(1u, m_offscreenExtent.width));
        jitterUvY = jyPx / static_cast<f32>(std::max(1u, m_offscreenExtent.height));
        proj[2][0] += jitterUvX * 2.0f;
        proj[2][1] += jitterUvY * 2.0f;
    }

    const glm::mat4 viewProj = proj * view;
    const glm::mat4 vmViewProj = viewmodel.weaponViewProjMatrix(fps, aspect);
    const glm::mat4 invViewProj = glm::inverse(viewProj);
    const glm::mat4 unjitteredInvVP = glm::inverse(unjitteredVP);

    // Bright coastal midday sun (~55 deg elevation, Rebirth Island / DRYDOCK-7 style) 2-cascade CSM
    const glm::vec3 sunDir = m_coastalLighting.hasOverride
        ? glm::normalize(m_coastalLighting.sunDir)
        : glm::normalize(glm::vec3(0.42f, 0.82f, 0.39f));
    auto computeShadowCascade = [&](f32 halfExtent, f32 forwardOffset) -> glm::mat4 {
        const glm::vec3 rawFocus = eyePos + camForward * forwardOffset;
        const f32 shadowTexelWorld = (halfExtent * 2.0f) / static_cast<f32>(std::max(1u, m_quality.shadowMapResolution));
        const glm::mat4 baseLightView = glm::lookAt(sunDir * 85.0f, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        glm::vec4 focusLS = baseLightView * glm::vec4(rawFocus, 1.0f);
        focusLS.x = std::floor(focusLS.x / shadowTexelWorld) * shadowTexelWorld;
        focusLS.y = std::floor(focusLS.y / shadowTexelWorld) * shadowTexelWorld;
        const glm::vec3 snappedFocus = glm::vec3(glm::inverse(baseLightView) * focusLS);

        const glm::mat4 lv = glm::lookAt(snappedFocus + sunDir * 85.0f, snappedFocus, glm::vec3(0.0f, 1.0f, 0.0f));
        glm::mat4 lp = glm::ortho(-halfExtent, halfExtent, -halfExtent, halfExtent, 2.0f, 190.0f);
        lp[1][1] *= -1.0f;
        return lp * lv;
    };

    constexpr f32 kShadowHalfExtentNear = 18.0f;
    constexpr f32 kShadowHalfExtentFar = 78.0f;
    constexpr f32 kCascadeSplitDist = 17.5f;
    const glm::mat4 lightViewProj = computeShadowCascade(kShadowHalfExtentNear, 10.0f);
    const glm::mat4 lightViewProjFar = computeShadowCascade(kShadowHalfExtentFar, 36.0f);

    m_drawBatches.clear();
    m_viewmodelBatches.clear();
    m_shadowBatches.clear();
    m_shadowFarBatches.clear();

    u32 gpuInstCount = 0;
    u32 culledCount = 0;
    u32 hlodSwapped = 0;
    u32 tracerVertCount = 0;
    u32 decalVertCount = 0;
    u32 particleVertCount = 0;

    if (drawWorld3D) {
        const std::array<glm::vec4, 6> frustum = extractFrustumPlanes(viewProj);
        const std::array<glm::vec4, 6> shadowFrustumNear = extractFrustumPlanes(lightViewProj);
        const std::array<glm::vec4, 6> shadowFrustumFar = extractFrustumPlanes(lightViewProjFar);

        GPUInstanceData* gpuInstances = static_cast<GPUInstanceData*>(frame.instanceSsboMapped);

        // 1. Static 10m x 10m Spatial Grid camera frustum culling + >95m HLOD cluster proxy swap (zero alloc)
        m_culler.cullCamera(frustum, eyePos, SpatialCuller::kDefaultHlodDistanceMeters,
                            m_visibleWorldIndices, m_visibleProxyIndices, culledCount, hlodSwapped);

        if (m_visibleWorldIndices.size() > 1) {
            std::sort(m_visibleWorldIndices.data(),
                      m_visibleWorldIndices.data() + m_visibleWorldIndices.size());
        }

        auto appendMainBatch = [&](const glm::mat4& model, u32 subIdx, u32 matIdx, bool useLm, u32 boneFlag = 0u) noexcept {
            if (gpuInstCount >= kMaxVisibleInstances || subIdx >= m_submeshes.size()) {
                return;
            }
            const u32 slotIdx = gpuInstCount++;
            std::memcpy(gpuInstances[slotIdx].model, &model[0][0], sizeof(f32) * 16);
            gpuInstances[slotIdx].materialAndFlags[0] = matIdx;
            gpuInstances[slotIdx].materialAndFlags[1] = useLm ? 1u : 0u;
            gpuInstances[slotIdx].materialAndFlags[2] = 0;
            gpuInstances[slotIdx].materialAndFlags[3] = boneFlag;

            const MeshSubmesh& sub = m_submeshes[subIdx];
            if (boneFlag == 0u &&
                !m_drawBatches.empty() &&
                m_drawBatches[m_drawBatches.size() - 1].firstIndex == sub.firstIndex &&
                m_drawBatches[m_drawBatches.size() - 1].vertexOffset == sub.vertexOffset &&
                m_drawBatches[m_drawBatches.size() - 1].materialIndex == matIdx &&
                m_drawBatches[m_drawBatches.size() - 1].firstInstance + m_drawBatches[m_drawBatches.size() - 1].instanceCount == slotIdx) {
                m_drawBatches[m_drawBatches.size() - 1].instanceCount += 1;
            } else {
                m_drawBatches.push_back({sub.firstIndex, sub.indexCount, sub.vertexOffset, matIdx, slotIdx, 1});
            }
        };

        auto appendShadowBatch = [&](FixedFrameBuffer<BatchCmd>& targetBatches,
                                     const glm::mat4& model, u32 subIdx, u32 matIdx, u32 boneFlag = 0u) noexcept {
            if (gpuInstCount >= kMaxVisibleInstances || subIdx >= m_submeshes.size()) {
                return;
            }
            const u32 slotIdx = gpuInstCount++;
            std::memcpy(gpuInstances[slotIdx].model, &model[0][0], sizeof(f32) * 16);
            gpuInstances[slotIdx].materialAndFlags[0] = matIdx;
            gpuInstances[slotIdx].materialAndFlags[1] = 0;
            gpuInstances[slotIdx].materialAndFlags[2] = 0;
            gpuInstances[slotIdx].materialAndFlags[3] = boneFlag;

            const MeshSubmesh& sub = m_submeshes[subIdx];
            if (boneFlag == 0u &&
                !targetBatches.empty() &&
                targetBatches[targetBatches.size() - 1].firstIndex == sub.firstIndex &&
                targetBatches[targetBatches.size() - 1].vertexOffset == sub.vertexOffset &&
                targetBatches[targetBatches.size() - 1].materialIndex == matIdx &&
                targetBatches[targetBatches.size() - 1].firstInstance + targetBatches[targetBatches.size() - 1].instanceCount == slotIdx) {
                targetBatches[targetBatches.size() - 1].instanceCount += 1;
            } else {
                targetBatches.push_back({sub.firstIndex, sub.indexCount, sub.vertexOffset, matIdx, slotIdx, 1});
            }
        };

        for (size_t k = 0; k < m_visibleWorldIndices.size(); ++k) {
            const SceneInstance& inst = m_worldInstances[m_visibleWorldIndices[k]];
            appendMainBatch(inst.model, inst.submeshIndex, inst.materialIndex, inst.useLightmap);
        }

        // Swapped >95m HLOD building proxy draws
        for (size_t k = 0; k < m_visibleProxyIndices.size(); ++k) {
            const u32 pIdx = m_visibleProxyIndices[k];
            if (pIdx < m_hlodProxies.size()) {
                const SceneInstance& proxy = m_hlodProxies[pIdx];
                appendMainBatch(proxy.model, proxy.submeshIndex, proxy.materialIndex, proxy.useLightmap);
            }
        }

        // 2. Dynamic AI tactical operators (GPU-skinned or articulated fallback, frustum-culled)
        const u32 botPartCount = bots.renderPartCount();
        const BotRenderPart* botParts = bots.renderParts();
        for (u32 p = 0; p < botPartCount; ++p) {
            const BotRenderPart& bp = botParts[p];
            if (aabbInFrustum(bp.worldBounds, frustum)) {
                appendMainBatch(bp.model, bp.submeshIndex, bp.materialIndex, false, bp.boneOffsetPlusOne);
            }
        }

        // 2b. Delta Force Firing Range articulated silhouette targets, Lv.0-6 ballistic armor & spray marks
        if (range.isEnabled() && m_rangeMeshes.valid) {
            const auto& targets = range.targets();
            for (const auto& t : targets) {
                const glm::mat4 baseM = glm::translate(glm::mat4(1.0f), t.pos);
                // Base stand (ground) or overhead gantry trolley (moving rail)
                if (t.isRailTarget) {
                    appendMainBatch(baseM, m_rangeMeshes.trolleySub, m_rangeMeshes.trolleyMat, false);
                } else {
                    appendMainBatch(baseM, m_rangeMeshes.standSub, m_rangeMeshes.standMat, false);
                }
                // Articulated silhouette tips back around bottom hinge (y = 0) on hit recoil / knockdown
                const glm::mat4 hingeM = glm::rotate(baseM, -t.tiltAngleRad, glm::vec3(1.0f, 0.0f, 0.0f));
                appendMainBatch(hingeM, m_rangeMeshes.bodySub, m_rangeMeshes.bodyMat, false);
                appendMainBatch(hingeM, m_rangeMeshes.headSub, m_rangeMeshes.headMat, false);
                appendMainBatch(hingeM, m_rangeMeshes.bullseyeSub, m_rangeMeshes.bullseyeMat, false);

                if (t.armorTier > 0u && t.armorTier <= FiringRangeSystem::kMaxArmorTier && t.armorHp > 0.0f) {
                    appendMainBatch(hingeM, m_rangeMeshes.armorVestSub, m_rangeMeshes.armorTierMat[t.armorTier], false);
                }
                if (t.drillTarget && !t.knockedDown) {
                    appendMainBatch(hingeM, m_rangeMeshes.drillGlowSub, m_rangeMeshes.drillGlowMat, false);
                }
            }

            // Persistent bullet impact marks on the 10m white Spray-Pattern / Recoil Testing Board
            const auto& marks = range.sprayMarks();
            for (const auto& mk : marks) {
                if (!mk.active) continue;
                const glm::mat4 mm = glm::translate(glm::mat4(1.0f), mk.worldPos);
                appendMainBatch(mm, m_rangeMeshes.sprayMarkSub, m_rangeMeshes.sprayMarkMat, false);
            }
        }

        // 3. Spatial-grid directional shadow caster batches for Cascade 0 (near) & Cascade 1 (far)
        auto populateCascade = [&](const std::array<glm::vec4, 6>& sFrustum, FixedFrameBuffer<BatchCmd>& outBatches) {
            m_culler.cullShadow(sFrustum, m_visibleShadowIndices);
            if (m_visibleShadowIndices.size() > 1) {
                std::sort(m_visibleShadowIndices.data(),
                          m_visibleShadowIndices.data() + m_visibleShadowIndices.size());
            }
            for (size_t k = 0; k < m_visibleShadowIndices.size(); ++k) {
                const SceneInstance& inst = m_worldInstances[m_visibleShadowIndices[k]];
                appendShadowBatch(outBatches, inst.model, inst.submeshIndex, inst.materialIndex);
            }
            for (u32 p = 0; p < botPartCount; ++p) {
                const BotRenderPart& bp = botParts[p];
                if (aabbInFrustum(bp.worldBounds, sFrustum)) {
                    appendShadowBatch(outBatches, bp.model, bp.submeshIndex, bp.materialIndex, bp.boneOffsetPlusOne);
                }
            }
            if (range.isEnabled() && m_rangeMeshes.valid) {
                for (const auto& t : range.targets()) {
                    const glm::mat4 baseM = glm::translate(glm::mat4(1.0f), t.pos);
                    const glm::mat4 hingeM = glm::rotate(baseM, -t.tiltAngleRad, glm::vec3(1.0f, 0.0f, 0.0f));
                    appendShadowBatch(outBatches, hingeM, m_rangeMeshes.bodySub, m_rangeMeshes.bodyMat);
                    appendShadowBatch(outBatches, hingeM, m_rangeMeshes.headSub, m_rangeMeshes.headMat);
                }
            }
        };
        populateCascade(shadowFrustumNear, m_shadowBatches);
        populateCascade(shadowFrustumFar, m_shadowFarBatches);

        // 4. Instanced 3D ejecting brass shell casings (combat only)
        if (combat.screen == AppScreen::Playing && m_hasShellMesh && physics.shellCount() > 0 && gpuInstCount < kMaxVisibleInstances) {
            const u32 shCnt = physics.shellCount();
            const EjectedShell* shells = physics.shells();
            const MeshSubmesh& sub = m_submeshes[m_shellSubmeshIndex];
            const u32 batchStart = gpuInstCount;
            u32 spawned = 0;
            for (u32 i = 0; i < shCnt && gpuInstCount < kMaxVisibleInstances; ++i) {
                const EjectedShell& sh = shells[i];
                glm::mat4 sm = glm::translate(glm::mat4(1.0f), sh.pos);
                sm = glm::rotate(sm, sh.rotEuler.y, {0.0f, 1.0f, 0.0f});
                sm = glm::rotate(sm, sh.rotEuler.x, {1.0f, 0.0f, 0.0f});
                sm = glm::rotate(sm, sh.rotEuler.z, {0.0f, 0.0f, 1.0f});
                const u32 slotIdx = gpuInstCount++;
                std::memcpy(gpuInstances[slotIdx].model, &sm[0][0], sizeof(f32) * 16);
                gpuInstances[slotIdx].materialAndFlags[0] = m_shellMaterialIndex;
                gpuInstances[slotIdx].materialAndFlags[1] = 0;
                gpuInstances[slotIdx].materialAndFlags[2] = 0;
                gpuInstances[slotIdx].materialAndFlags[3] = 0;
                ++spawned;
            }
            if (spawned > 0) {
                m_drawBatches.push_back({sub.firstIndex, sub.indexCount, sub.vertexOffset, m_shellMaterialIndex, batchStart, spawned});
            }
        }

        // 5. Dedicated 1P weapon viewmodel batches for active weapon slot (Playing state only; hidden inside full sniper scope lens)
        if (combat.screen == AppScreen::Playing && viewmodel.sniperScopeBlend() < 0.85f) {
            const u32 activeSlot = std::min(viewmodel.activeSlot(), LoadedSceneData::kMaxWeaponSlots - 1u);
            const auto& activeParts = m_weaponSlotParts[activeSlot];
            if (!activeParts.empty()) {
                const glm::mat4 weaponRoot = viewmodel.weaponRootMatrix(fps);
                const bool useNodeAnim = viewmodel.hasExternalNodeAnim();
                const glm::mat4 fitMat = viewmodel.fitTransform();
                const SkeletalAnimator& anim = viewmodel.activeAnimator();
                const bool slotHasSkin = viewmodel.hasExternalSkin();
                for (const SceneInstance& part : activeParts) {
                    if (gpuInstCount >= kMaxVisibleInstances) {
                        break;
                    }
                    if (useNodeAnim && part.rigNodeIndex >= 0) {
                        const glm::vec3 sc = anim.nodeScale(part.rigNodeIndex);
                        if (sc.x < 1e-4f || sc.y < 1e-4f || sc.z < 1e-4f) {
                            continue;
                        }
                    }
                    const MeshSubmesh& sub = m_submeshes[part.submeshIndex];
                    glm::mat4 model(1.0f);
                    if (useNodeAnim && part.rigNodeIndex >= 0) {
                        if (part.isSkinned) {
                            // GPU vertex skinning outputs mesh-local coordinates; place mesh node via animated nodeGlobalMatrix
                            model = weaponRoot * fitMat * anim.nodeGlobalMatrix(part.rigNodeIndex);
                        } else {
                            // Rigid node-animated or attachment mesh: animated nodeGlobalMatrix replaces static part.model
                            model = weaponRoot * fitMat * anim.nodeGlobalMatrix(part.rigNodeIndex);
                        }
                    } else if (useNodeAnim) {
                        model = weaponRoot * viewmodel.attachedRootDeltaMatrix() * viewmodel.partLocalTransform(part.partRole) * part.model;
                    } else {
                        model = weaponRoot * viewmodel.partLocalTransform(part.partRole) * part.model;
                    }
                    const u32 slotIdx = gpuInstCount++;
                    std::memcpy(gpuInstances[slotIdx].model, &model[0][0], sizeof(f32) * 16);
                    gpuInstances[slotIdx].materialAndFlags[0] = part.materialIndex;
                    gpuInstances[slotIdx].materialAndFlags[1] = 0;
                    gpuInstances[slotIdx].materialAndFlags[2] = 1; // isViewmodel
                    gpuInstances[slotIdx].materialAndFlags[3] = (part.isSkinned && slotHasSkin) ? 1u : 0u;
                    m_viewmodelBatches.push_back({sub.firstIndex, sub.indexCount, sub.vertexOffset, part.materialIndex, slotIdx, 1});
                }

                // Draw unified Master First-Person Arms using Two-Bone IK bone slot 17 (zero lag, identical gloves/sleeves on every gun)
                if (viewmodel.hasMasterArms() && !m_masterArmsParts.empty()) {
                    const glm::mat4 armsWorldModel = glm::inverse(fps.viewMatrix()) * m_masterArmsToViewmodel;
                    constexpr u32 kMasterArmsBoneFlag = 1u + 17u * kBonesPerCharacter;
                    for (const SceneInstance& armPart : m_masterArmsParts) {
                        if (gpuInstCount >= kMaxVisibleInstances) break;
                        const MeshSubmesh& sub = m_submeshes[armPart.submeshIndex];
                        const u32 slotIdx = gpuInstCount++;
                        std::memcpy(gpuInstances[slotIdx].model, &armsWorldModel[0][0], sizeof(f32) * 16);
                        gpuInstances[slotIdx].materialAndFlags[0] = armPart.materialIndex;
                        gpuInstances[slotIdx].materialAndFlags[1] = 0;
                        gpuInstances[slotIdx].materialAndFlags[2] = 1; // isViewmodel
                        gpuInstances[slotIdx].materialAndFlags[3] = kMasterArmsBoneFlag;
                        m_viewmodelBatches.push_back({sub.firstIndex, sub.indexCount, sub.vertexOffset, armPart.materialIndex, slotIdx, 1});
                    }
                }
            }
        }

        // Copy zero-allocation tracer/spark/flash vertices + append 3D Safe Zone Energy Wall & Loot Beacons
        if (combat.screen == AppScreen::Playing) {
            constexpr u32 kMaxTracerCap = static_cast<u32>(PhysicsWorld::kMaxTracerVertices);
            tracerVertCount = std::min(physics.effectVertexCount(), kMaxTracerCap);
            TracerVertex* tracerDst = static_cast<TracerVertex*>(frame.tracerVertexMapped);
            if (tracerVertCount > 0) {
                std::memcpy(tracerDst, physics.effectVertices(), tracerVertCount * sizeof(TracerVertex));
            }
            if (tracerVertCount < kMaxTracerCap) {
                tracerVertCount += br.append3DOverlayVertices(tracerDst + tracerVertCount, kMaxTracerCap - tracerVertCount, timeSec);
            }

            decalVertCount = std::min(physics.decalVertexCount(), static_cast<u32>(PhysicsWorld::kMaxDecalVertices));
            particleVertCount = std::min(physics.particleVertexCount(), static_cast<u32>(PhysicsWorld::kMaxParticleVertices));
            ParticleVertex* pDst = static_cast<ParticleVertex*>(frame.particleVertexMapped);
            if (decalVertCount > 0) {
                std::memcpy(pDst, physics.decalVertices(), decalVertCount * sizeof(ParticleVertex));
            }
            if (particleVertCount > 0) {
                std::memcpy(pDst + decalVertCount, physics.particleVertices(), particleVertCount * sizeof(ParticleVertex));
            }
        }
    }

    // Populate dynamic point/spot lights into LightBuffer SSBO (muzzle flash, explosions, bot gunfire, loot beacons)
    u32 activeLightCount = 0;
    GPUPointLight* lightDst = static_cast<GPUPointLight*>(frame.lightSsboMapped);
    auto pushLight = [&](glm::vec3 pos, f32 radius, glm::vec3 color, f32 intensity,
                         glm::vec3 spotDir = {0.0f, -1.0f, 0.0f}, f32 cosOuter = -2.0f) noexcept {
        if (activeLightCount >= kMaxDynamicLights || intensity <= 0.01f) {
            return;
        }
        GPUPointLight& gl = lightDst[activeLightCount++];
        gl.posRadius[0] = pos.x; gl.posRadius[1] = pos.y; gl.posRadius[2] = pos.z; gl.posRadius[3] = radius;
        gl.colorIntensity[0] = color.r; gl.colorIntensity[1] = color.g; gl.colorIntensity[2] = color.b; gl.colorIntensity[3] = intensity;
        gl.dirCone[0] = spotDir.x; gl.dirCone[1] = spotDir.y; gl.dirCone[2] = spotDir.z; gl.dirCone[3] = cosOuter;
    };

    const f32 flash = (combat.screen == AppScreen::Playing) ? viewmodel.muzzleFlashIntensity() : 0.0f;
    const glm::vec3 muzzlePos = viewmodel.muzzleWorldPos(fps) + fps.forwardDir() * 0.14f;
    if (drawWorld3D && flash > 0.02f) {
        // High-intensity 1-2 frame orange-yellow dynamic point light illuminating weapon barrel & nearby geometry
        pushLight(muzzlePos, 9.5f, {1.00f, 0.78f, 0.30f}, flash * 18.0f);
    }
    if (drawWorld3D) {
        const u32 dynCnt = physics.dynamicLightCount();
        const DynamicLightDesc* dynLights = physics.dynamicLights();
        for (u32 li = 0; li < dynCnt && activeLightCount < kMaxDynamicLights; ++li) {
            const DynamicLightDesc& dl = dynLights[li];
            pushLight(dl.pos, dl.radius, dl.color, dl.intensity, dl.spotDir, dl.cosOuterCone);
        }
    }

    // Smooth indoor/outdoor eye-adaptation auto-exposure (zero allocations, 2 cheap sky/sun probes)
    const f32 frameDt = (m_prevTimeSec > 0.0f) ? std::clamp(timeSec - m_prevTimeSec, 0.001f, 0.10f) : 0.016f;
    m_prevTimeSec = timeSec;
    f32 indoorFactor = 0.0f;
    if (drawWorld3D && combat.screen == AppScreen::Playing) {
        const bool skyOpen = physics.castLineOfSight(eyePos, eyePos + glm::vec3(0.0f, 14.0f, 0.0f));
        const bool sunVisible = physics.castLineOfSight(eyePos, eyePos + sunDir * 24.0f);
        indoorFactor = (!skyOpen && !sunVisible) ? 1.0f : ((!skyOpen || !sunVisible) ? 0.45f : 0.0f);
        const f32 targetExposure = glm::mix(1.16f, 1.54f, indoorFactor);
        const f32 adaptRate = (targetExposure > m_autoExposure) ? 2.1f : 3.4f;
        m_autoExposure = glm::mix(m_autoExposure, targetExposure, 1.0f - std::exp(-adaptRate * frameDt));
    } else {
        m_autoExposure = 1.18f;
    }

    GPUFrameUBO ubo{};
    std::memcpy(ubo.viewProj, &viewProj[0][0], sizeof(f32) * 16);
    std::memcpy(ubo.viewmodelViewProj, &vmViewProj[0][0], sizeof(f32) * 16);
    std::memcpy(ubo.invViewProj, &invViewProj[0][0], sizeof(f32) * 16);
    const glm::mat4 pbrPreRot(1.0f);
    std::memcpy(ubo.preTransform, &pbrPreRot[0][0], sizeof(f32) * 16);
    std::memcpy(ubo.lightViewProj, &lightViewProj[0][0], sizeof(f32) * 16);
    std::memcpy(ubo.lightViewProjFar, &lightViewProjFar[0][0], sizeof(f32) * 16);

    ubo.cameraPos[0] = eyePos.x; ubo.cameraPos[1] = eyePos.y; ubo.cameraPos[2] = eyePos.z; ubo.cameraPos[3] = timeSec;
    if (m_coastalLighting.hasOverride) {
        ubo.sunDir[0] = sunDir.x; ubo.sunDir[1] = sunDir.y; ubo.sunDir[2] = sunDir.z;
        ubo.sunDir[3] = m_coastalLighting.sunIntensity;

        ubo.sunColor[0] = m_coastalLighting.sunColor.r;
        ubo.sunColor[1] = m_coastalLighting.sunColor.g;
        ubo.sunColor[2] = m_coastalLighting.sunColor.b;
        ubo.sunColor[3] = glm::mix(m_coastalLighting.ambientIntensity + 0.14f,
                                   m_coastalLighting.ambientIntensity + 0.32f, indoorFactor);

        ubo.shCoeffs[0][0] = m_coastalLighting.skyHemisphere.r;
        ubo.shCoeffs[0][1] = m_coastalLighting.skyHemisphere.g;
        ubo.shCoeffs[0][2] = m_coastalLighting.skyHemisphere.b;
        ubo.shCoeffs[0][3] = 1.0f;
        ubo.shCoeffs[1][0] = m_coastalLighting.groundHemisphere.r * 0.65f;
        ubo.shCoeffs[1][1] = m_coastalLighting.groundHemisphere.g * 0.65f;
        ubo.shCoeffs[1][2] = m_coastalLighting.groundHemisphere.b * 0.65f;
        ubo.shCoeffs[1][3] = 1.0f;
        ubo.shCoeffs[2][0] = glm::mix(m_coastalLighting.skyHemisphere.r, m_coastalLighting.fogColor.r, 0.55f);
        ubo.shCoeffs[2][1] = glm::mix(m_coastalLighting.skyHemisphere.g, m_coastalLighting.fogColor.g, 0.55f);
        ubo.shCoeffs[2][2] = glm::mix(m_coastalLighting.skyHemisphere.b, m_coastalLighting.fogColor.b, 0.55f);
        ubo.shCoeffs[2][3] = 1.0f;
        ubo.shCoeffs[3][0] = m_coastalLighting.fogColor.r;
        ubo.shCoeffs[3][1] = m_coastalLighting.fogColor.g;
        ubo.shCoeffs[3][2] = m_coastalLighting.fogColor.b;
        ubo.shCoeffs[3][3] = m_coastalLighting.fogDensity;
    } else {
        ubo.sunDir[0] = sunDir.x; ubo.sunDir[1] = sunDir.y; ubo.sunDir[2] = sunDir.z; ubo.sunDir[3] = 5.15f;

        ubo.sunColor[0] = 1.00f;
        ubo.sunColor[1] = 0.96f;
        ubo.sunColor[2] = 0.89f;
        ubo.sunColor[3] = glm::mix(0.92f, 1.10f, indoorFactor); // Cool interior ambient lift when under cover

        // Coastal midday SH sky/ground/horizon/haze palette (azure sky + sunlit concrete bounce + coastal sea mist)
        ubo.shCoeffs[0][0] = 0.22f; ubo.shCoeffs[0][1] = 0.56f; ubo.shCoeffs[0][2] = 0.96f; ubo.shCoeffs[0][3] = 1.0f;
        ubo.shCoeffs[1][0] = 0.24f; ubo.shCoeffs[1][1] = 0.23f; ubo.shCoeffs[1][2] = 0.20f; ubo.shCoeffs[1][3] = 1.0f;
        ubo.shCoeffs[2][0] = 0.52f; ubo.shCoeffs[2][1] = 0.72f; ubo.shCoeffs[2][2] = 0.90f; ubo.shCoeffs[2][3] = 1.0f;
        ubo.shCoeffs[3][0] = 0.58f; ubo.shCoeffs[3][1] = 0.76f; ubo.shCoeffs[3][2] = 0.92f; ubo.shCoeffs[3][3] = 1.0f;
    }

    const glm::vec3 zh3Axis = glm::normalize(sunDir * 0.65f + glm::vec3(0.0f, 0.75f, 0.0f));
    ubo.shZH3[0] = zh3Axis.x;
    ubo.shZH3[1] = zh3Axis.y;
    ubo.shZH3[2] = zh3Axis.z;
    ubo.shZH3[3] = 0.58f;

    std::memcpy(ubo.prevViewProj, &m_prevUnjitteredVP[0][0], sizeof(f32) * 16);
    std::memcpy(ubo.unjitteredInvViewProj, &unjitteredInvVP[0][0], sizeof(f32) * 16);
    const f32 swayPx = (combat.screen == AppScreen::Playing) ? (viewmodel.swayX() * 1.4f) : 0.0f;
    const f32 swayPy = (combat.screen == AppScreen::Playing) ? (viewmodel.swayY() * 1.4f) : 0.0f;
    ubo.temporalParams[0] = jitterUvX;
    ubo.temporalParams[1] = jitterUvY;
    ubo.temporalParams[2] = swayPx;
    ubo.temporalParams[3] = swayPy;

    ubo.shadowParams[0] = 1.0f / static_cast<f32>(m_quality.shadowMapResolution);
    ubo.shadowParams[1] = 0.0010f;
    ubo.shadowParams[2] = 0.016f;
    ubo.shadowParams[3] = kCascadeSplitDist;

    ubo.muzzleLightPosRadius[0] = muzzlePos.x;
    ubo.muzzleLightPosRadius[1] = muzzlePos.y;
    ubo.muzzleLightPosRadius[2] = muzzlePos.z;
    ubo.muzzleLightPosRadius[3] = 9.5f;
    if (flash > 0.02f) {
        ubo.muzzleLightColorInt[0] = 1.00f;
        ubo.muzzleLightColorInt[1] = 0.78f;
        ubo.muzzleLightColorInt[2] = 0.30f;
        ubo.muzzleLightColorInt[3] = flash * 18.0f;
    } else {
        ubo.muzzleLightColorInt[0] = 0.0f;
        ubo.muzzleLightColorInt[1] = 0.0f;
        ubo.muzzleLightColorInt[2] = 0.0f;
        ubo.muzzleLightColorInt[3] = 0.0f;
    }
    ubo.inspectParams[0] = (combat.screen == AppScreen::Playing) ? viewmodel.inspectDofIntensity() : 0.0f;
    ubo.inspectParams[1] = ubo.inspectParams[0];
    ubo.inspectParams[2] = combat.flashbangBlind;
    ubo.inspectParams[3] = br.isPlayerInStorm() ? 1.0f : 0.0f;
    ubo.lightingFlags[0] = activeLightCount;
    ubo.lightingFlags[1] = kShadowCascadeCount;
    ubo.lightingFlags[2] = (useTemporal && m_hasHistory) ? 1u : 0u;
    ubo.lightingFlags[3] = m_temporalFrameCount & 1u;
    std::memcpy(frame.frameUboMapped, &ubo, sizeof(ubo));

    // Upload multi-character skinning palette: slot 0 = 1P viewmodel, slots 1..N = active AI operators
    {
        glm::mat4* paletteDst = static_cast<glm::mat4*>(frame.bonePaletteMapped);
        const auto& vmMats = viewmodel.activeSkinMatrices();
        std::memcpy(paletteDst, vmMats.data(), sizeof(glm::mat4) * kBonesPerCharacter);
        const u32 botSlots = std::min(bots.skinBoneSlotCount(), kMaxSkinnedCharacters - 1u);
        if (botSlots > 0u) {
            std::memcpy(paletteDst + kBonesPerCharacter,
                        bots.skinBoneMatrices(),
                        sizeof(glm::mat4) * kBonesPerCharacter * botSlots);
        }
        // Upload multi-character skinning palette: slot 0 = 1P weapon, slots 1..16 = bots, slot 17 = Master FP Arms IK
        if (viewmodel.hasMasterArms() && (17u < kMaxSkinnedCharacters)) {
            const auto& armMats = viewmodel.masterArmsSkinMatrices();
            std::memcpy(paletteDst + 17u * kBonesPerCharacter,
                        armMats.data(),
                        sizeof(glm::mat4) * kBonesPerCharacter);
        }
    }

    const HitConfirmEvent& hc = bots.hitConfirm();

    TelemetrySnapshot snap;
    snap.screen = combat.screen;
    snap.loadProgress = combat.loadProgress;
    snap.loadStageText = combat.loadStageText;
    snap.loadReady = combat.loadReady;
    snap.selectedMapId = combat.selectedMapId;
    snap.loadedMapId = combat.loadedMapId;
    snap.primaryWeaponName = viewmodel.loadoutWeaponName(0u);
    snap.secondaryWeaponName = viewmodel.loadoutWeaponName(1u);
    snap.primaryWeaponId = viewmodel.loadoutWeaponId(0u);
    snap.secondaryWeaponId = viewmodel.loadoutWeaponId(1u);
    snap.primaryMagAmmo = viewmodel.loadoutMagAmmo(0u);
    snap.primaryReserveAmmo = viewmodel.loadoutReserveAmmo(0u);
    snap.secondaryMagAmmo = viewmodel.loadoutMagAmmo(1u);
    snap.secondaryReserveAmmo = viewmodel.loadoutReserveAmmo(1u);
    snap.frontendFlashBtn = combat.frontendFlashBtn;
    snap.frontendFlashTimer = combat.frontendFlashTimer;

    snap.fps = fpsValue;
    snap.frameTimeMs = frameTimeMs;
    snap.drawCalls = m_lastDrawCalls;
    snap.culledObjects = m_lastCulledCount;
    snap.hlodSwappedClusters = m_lastHlodSwapped;
    snap.totalObjects = static_cast<u32>(m_worldInstances.size());
    snap.resolutionScale = m_quality.resolutionScale;
    snap.qualityName = m_quality.displayLabel();
    snap.gpuName = m_ctx.deviceName();
    snap.physicsBodies = physics.bodyCount();
    snap.lastHitDist = physics.lastHitDistance();
    snap.audioStatus = audioStatus;
    snap.mapName = m_loadedMapName.c_str();
    snap.weaponName = viewmodel.activeWeaponName();
    snap.weaponSlot = viewmodel.activeLoadoutSlot();
    snap.magAmmo = viewmodel.magAmmo();
    snap.magCapacity = viewmodel.magCapacity();
    snap.reserveAmmo = viewmodel.reserveAmmo();
    snap.reloadProgress = viewmodel.reloadProgress();
    snap.reloading = viewmodel.isReloading();
    snap.fireFlash = combat.fireFlash;
    snap.reloadFlash = combat.reloadFlash;
    snap.swapFlash = combat.swapFlash;
    snap.inspectFlash = combat.inspectFlash;
    snap.qualityFlash = combat.qualityFlash;
    snap.inspecting = viewmodel.isInspecting();
    snap.adsBlend = viewmodel.adsBlend();
    snap.sniperScopeBlend = viewmodel.sniperScopeBlend();
    snap.moveSpeedNorm = fps.speedNormalized();
    snap.recoilBloom = viewmodel.recoilBloom();
    snap.isCrouchingOrSliding = fps.isCrouching() || fps.isSliding();
    snap.isTacSprinting = fps.isTacSprinting();
    snap.isProne = fps.isProne();
    snap.isDiving = fps.isDiving();
    snap.isMantling = fps.isMantling();
    snap.tacSprintStamina = fps.tacSprintStaminaNormalized();
    snap.isPlating = viewmodel.isPlating();
    snap.plateProgress = viewmodel.plateProgress();
    snap.armorPlatesReserve = combat.armorPlatesReserve;
    snap.fragCount = combat.fragCount;
    snap.smokeCount = combat.smokeCount;
    snap.flashCount = combat.flashCount;
    snap.fragFlash = combat.fragFlash;
    snap.plateFlash = combat.plateFlash;
    snap.astcActive = m_ctx.supportsAstcLdr();
    snap.isAndroid = isAndroid;
    snap.telemetryExpanded = combat.telemetryExpanded;
    snap.playerHealth = combat.playerHealth;
    snap.playerMaxHealth = combat.playerMaxHealth;
    snap.playerKills = bots.playerKills();
    snap.aliveBots = bots.aliveBotCount();
    snap.totalBots = bots.activeBotSlotCount();
    snap.hitMarkerAlpha = (hc.active && hc.duration > 1e-4f) ? std::clamp(hc.timer / hc.duration, 0.0f, 1.0f) : 0.0f;
    snap.hitMarkerCritical = hc.active && (hc.zone == HitZone::Head || hc.lethal);
    snap.hitMarkerLethal = hc.active && hc.lethal;
    snap.hitMarkerArmorBreak = combat.hitMarkerArmorBreak;
    snap.xpPopups = combat.xpPopups;
    snap.xpPopupCount = combat.xpPopupCount;
    snap.killFeed = bots.killFeed();
    snap.killFeedCount = bots.killFeedCapacity();
    snap.timeSec = timeSec;
    snap.damageArcs = combat.damageArcs;
    snap.damageArcCount = combat.damageArcCount;
    const glm::vec3 fwdDir = fps.forwardDir();
    const glm::vec3 rightDir = fps.rightDir();
    const f32 fwdLen = std::hypot(fwdDir.x, fwdDir.z);
    const f32 rightLen = std::hypot(rightDir.x, rightDir.z);
    snap.playerFwdXZ = (fwdLen > 1e-4f) ? glm::vec2(fwdDir.x / fwdLen, fwdDir.z / fwdLen) : glm::vec2(0.0f, -1.0f);
    snap.playerRightXZ = (rightLen > 1e-4f) ? glm::vec2(rightDir.x / rightLen, rightDir.z / rightLen) : glm::vec2(1.0f, 0.0f);
    snap.temperedPerkEnabled = combat.temperedPerkEnabled;
    snap.damageIndicatorMode = combat.damageIndicatorMode;
    snap.armorBrokenBannerAlpha = combat.armorBrokenBannerAlpha;
    snap.hudToastText = combat.hudToastText;
    snap.hudToastAlpha = combat.hudToastAlpha;
    snap.settingsOpen = combat.settingsOpen;
    snap.qualityProfile = m_quality;
    snap.settingsFlashRow = combat.settingsFlashRow;
    snap.settingsFlashTimer = combat.settingsFlashTimer;
    snap.armoryOpen = combat.armoryOpen;
    snap.armoryTargetSlot = combat.armoryTargetSlot;
    snap.armoryClassFilter = combat.armoryClassFilter;
    snap.armoryFlashWeapon = combat.armoryFlashWeapon;
    snap.armoryFlashTimer = combat.armoryFlashTimer;
    snap.pingFlash = combat.pingFlash;
    snap.uavFlash = combat.uavFlash;
    snap.uavSweepActive = combat.uavSweepActive;
    snap.playerCash = combat.playerCash;
    snap.hudConfig = combat.hudConfig;
    snap.hudEditorOpen = combat.hudEditorOpen;
    snap.hudEditorSelected = combat.hudEditorSelected;
    snap.hudEditorDragging = combat.hudEditorDragging;
    const f32 playerYawRad = std::atan2(-fwdDir.x, -fwdDir.z);
    br.fillHudState(physics.characterPosition(), playerYawRad, combat.playerArmor, combat.playerMaxArmor, snap.br);
    snap.firingRangeActive = range.isEnabled();
    snap.range = range.telemetry();
    snap.rangePopups = range.popups().data();
    snap.rangePopupCount = FiringRangeSystem::kMaxHitPopups;
    snap.viewProj = viewProj;
    hud.buildFrame(snap, input);

    const u32 hudVertCount = std::min(hud.vertexCount(), kMaxHudVertices);
    const u32 hudIdxCount = std::min(hud.indexCount(), kMaxHudIndices);
    if (hudVertCount > 0 && hudIdxCount > 0) {
        std::memcpy(frame.hudVertexMapped, hud.vertices(), hudVertCount * sizeof(HudVertex));
        std::memcpy(frame.hudIndexMapped, hud.indices(), hudIdxCount * sizeof(u16));
    }

    vkResetCommandPool(m_ctx.device(), frame.cmdPool, 0);
    VkCommandBuffer cmd = frame.cmd;
    VkCommandBufferBeginInfo bInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bInfo);

    u32 drawCallsThisFrame = 0;

    // Pass 1: 2-Cascade Directional Shadow Maps (skipped on Loading Screen)
    if (drawWorld3D) {
        const VkDeviceSize vbOffset = 0;
        auto renderCascade = [&](u32 cascadeIdx, const glm::mat4& cascadeVP, const FixedFrameBuffer<BatchCmd>& batches) {
            VkClearValue clearDepth{};
            clearDepth.depthStencil = {1.0f, 0};
            VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = m_shadowRenderPass;
            rpBegin.framebuffer = m_shadowLayerFBs[cascadeIdx];
            rpBegin.renderArea = {{0, 0}, {m_quality.shadowMapResolution, m_quality.shadowMapResolution}};
            rpBegin.clearValueCount = 1;
            rpBegin.pClearValues = &clearDepth;

            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp{0.0f, 0.0f, static_cast<f32>(m_quality.shadowMapResolution), static_cast<f32>(m_quality.shadowMapResolution), 0.0f, 1.0f};
            VkRect2D sc{{0, 0}, {m_quality.shadowMapResolution, m_quality.shadowMapResolution}};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_shadowPipeLayout, 0, 1, &frame.globalSet, 0, nullptr);
            vkCmdPushConstants(cmd, m_shadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &cascadeVP[0][0]);

            vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertexBuffer, &vbOffset);
            vkCmdBindIndexBuffer(cmd, m_indexBuffer, 0, VK_INDEX_TYPE_UINT32);

            for (u32 b = 0; b < static_cast<u32>(batches.size()); ++b) {
                const BatchCmd& bc = batches[b];
                vkCmdDrawIndexed(cmd, bc.indexCount, bc.instanceCount, bc.firstIndex, bc.vertexOffset, bc.firstInstance);
                ++drawCallsThisFrame;
            }
            vkCmdEndRenderPass(cmd);
        };

        renderCascade(0u, lightViewProj, m_shadowBatches);
        renderCascade(1u, lightViewProjFar, m_shadowFarBatches);
    }

    auto recordBatches = [&](VkCommandBuffer c, const FixedFrameBuffer<BatchCmd>& batches) {
        if (batches.empty()) {
            return;
        }
        const VkDeviceSize vbOffset = 0;
        vkCmdBindVertexBuffers(c, 0, 1, &m_vertexBuffer, &vbOffset);
        vkCmdBindIndexBuffer(c, m_indexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pbrPipeLayout, 0, 1, &frame.globalSet, 0, nullptr);

        u32 boundMat = UINT32_MAX;
        for (u32 b = 0; b < static_cast<u32>(batches.size()); ++b) {
            const BatchCmd& bc = batches[b];
            if (bc.materialIndex != boundMat && bc.materialIndex < m_materials.size()) {
                boundMat = bc.materialIndex;
                vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pbrPipeLayout, 1, 1, &m_materials[boundMat].set, 0, nullptr);
            }
            vkCmdDrawIndexed(c, bc.indexCount, bc.instanceCount, bc.firstIndex, bc.vertexOffset, bc.firstInstance);
            ++drawCallsThisFrame;
        }
    };

    // Pass 2: Offscreen Scaled Linear-HDR 3D Scene (clears cleanly when !drawWorld3D for Loading screen)
    {
        VkClearValue clears[2]{};
        clears[0].color = drawWorld3D
            ? VkClearColorValue{{0.16f, 0.22f, 0.30f, 1.0f}}
            : VkClearColorValue{{0.02f, 0.04f, 0.07f, 1.0f}};
        clears[1].depthStencil = {1.0f, 0};

        VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rpBegin.renderPass = m_offscreenDepthStored ? m_offscreenRenderPassStoreDepth : m_offscreenRenderPass;
        rpBegin.framebuffer = m_offscreenFB;
        rpBegin.renderArea = {{0, 0}, m_offscreenExtent};
        rpBegin.clearValueCount = 2;
        rpBegin.pClearValues = clears;

        vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

        if (drawWorld3D) {
            // On mobile TBDR (Balanced/Low 60 FPS with transient depth), render world in full [0.0, 1.0] depth,
            // then clear depth in on-chip tile memory before rendering the 60-deg FOV 1P weapon pass.
            // When SSAO stores world depth (Ultra), isolate world [0.10, 1.0] vs viewmodel [0.0, 0.08] so SSAO
            // samples clean world depth without projecting wall occlusion onto the weapon.
            const f32 worldMinDepth = m_offscreenDepthStored ? 0.10f : 0.0f;
            VkViewport worldVp{0.0f, 0.0f, static_cast<f32>(m_offscreenExtent.width), static_cast<f32>(m_offscreenExtent.height), worldMinDepth, 1.0f};
            VkRect2D sc{{0, 0}, m_offscreenExtent};
            vkCmdSetViewport(cmd, 0, 1, &worldVp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            // 1. Static batched world geometry + scanned props + bots + ejecting brass shells
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pbrOffscreenPipeline);
            recordBatches(cmd, m_drawBatches);

            // 2. Real HDRI Panoramic Skybox (early-Z rejects occluded pixels at depth=1.0)
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_skyOffscreenPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tracerPipeLayout, 0, 1, &frame.globalSet, 0, nullptr);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++drawCallsThisFrame;

            // 3. Full-res bullet-hole decals (+ inline smoke ONLY if temporal quarter-res path is off on Low tier)
            const u32 pass2ParticleVerts = useTemporal ? decalVertCount : (decalVertCount + particleVertCount);
            if (pass2ParticleVerts > 0) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_particleOffscreenPipeline);
                VkDescriptorSet pSets[2] = {frame.globalSet, m_particleFallbackSet};
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_particlePipeLayout, 0, 2, pSets, 0, nullptr);
                const VkDeviceSize vbOffset = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &frame.particleVertexBuffer, &vbOffset);
                vkCmdDraw(cmd, pass2ParticleVerts, 1, 0, 0);
                ++drawCallsThisFrame;
            }

            // 4. Bullet tracers, sparks & crossed-quad muzzle flash
            if (tracerVertCount > 0) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tracerOffscreenPipeline);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_tracerPipeLayout, 0, 1, &frame.globalSet, 0, nullptr);
                const VkDeviceSize vbOffset = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &frame.tracerVertexBuffer, &vbOffset);
                vkCmdDraw(cmd, tracerVertCount, 1, 0, 0);
                ++drawCallsThisFrame;
            }

            // 5. Dedicated 1P weapon viewmodel + holographic optic + gloved hands (60-deg FOV, zero wall clipping)
            if (!m_viewmodelBatches.empty()) {
                if (!m_offscreenDepthStored) {
                    // On-chip TBDR tile depth clear -> full [0.0, 1.0] 24-bit depth precision for the weapon
                    VkClearAttachment depthClear{};
                    depthClear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                    depthClear.clearValue.depthStencil = {1.0f, 0};
                    VkClearRect clearRect{};
                    clearRect.rect = {{0, 0}, m_offscreenExtent};
                    clearRect.baseArrayLayer = 0;
                    clearRect.layerCount = 1;
                    vkCmdClearAttachments(cmd, 1, &depthClear, 1, &clearRect);
                }
                const f32 vmMaxDepth = m_offscreenDepthStored ? 0.08f : 1.0f;
                VkViewport vmVp{0.0f, 0.0f, static_cast<f32>(m_offscreenExtent.width), static_cast<f32>(m_offscreenExtent.height), 0.0f, vmMaxDepth};
                vkCmdSetViewport(cmd, 0, 1, &vmVp);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pbrOffscreenPipeline);
                recordBatches(cmd, m_viewmodelBatches);
            }
        }

        vkCmdEndRenderPass(cmd);
    }

    // Pass 2a: Quarter-Resolution Volumetric Smoke & Fireballs (16x fillrate savings vs full-res mobile spike)
    if (useTemporal && m_particleQuarterFB != VK_NULL_HANDLE) {
        VkClearValue clearZero{};
        clearZero.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rpBegin.renderPass = m_particleQuarterRenderPass;
        rpBegin.framebuffer = m_particleQuarterFB;
        rpBegin.renderArea = {{0, 0}, m_particleQuarterExtent};
        rpBegin.clearValueCount = 1;
        rpBegin.pClearValues = &clearZero;

        vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
        if (particleVertCount > 0) {
            VkViewport vp{0.0f, 0.0f, static_cast<f32>(m_particleQuarterExtent.width),
                         static_cast<f32>(m_particleQuarterExtent.height), 0.0f, 1.0f};
            VkRect2D sc{{0, 0}, m_particleQuarterExtent};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_particleQuarterPipeline);
            VkDescriptorSet pSets[2] = {frame.globalSet, m_offscreenDepthStored ? m_ssaoSet : m_particleFallbackSet};
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_particlePipeLayout, 0, 2, pSets, 0, nullptr);
            const VkDeviceSize vbOffset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &frame.particleVertexBuffer, &vbOffset);
            vkCmdDraw(cmd, particleVertCount, 1, decalVertCount, 0);
            ++drawCallsThisFrame;
        }
        vkCmdEndRenderPass(cmd);
    }

    // Pass 2b: Half-Resolution Analytical GTAO + 4-Step Screen-Space Contact Shadows + Bilateral Blur
    if (drawWorld3D && m_quality.ssaoEnabled && m_offscreenDepthStored &&
        m_ssaoFB != VK_NULL_HANDLE && m_ssaoBlurFB != VK_NULL_HANDLE) {
        VkViewport vp{0.0f, 0.0f, static_cast<f32>(m_ssaoExtent.width), static_cast<f32>(m_ssaoExtent.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, m_ssaoExtent};
        const glm::vec3 sunViewDir = glm::normalize(glm::mat3(view) * sunDir);

        {
            VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = m_ssaoRenderPass;
            rpBegin.framebuffer = m_ssaoFB;
            rpBegin.renderArea = {{0, 0}, m_ssaoExtent};
            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoPipeLayout, 0, 1, &m_ssaoSet, 0, nullptr);
            struct {
                glm::mat4 invProj;
                glm::vec4 texelParams;
                glm::vec4 aoParams;
                glm::vec4 sunView;
            } ssaoPc{
                glm::inverse(unjitteredProj),
                {1.0f / static_cast<f32>(m_offscreenExtent.width), 1.0f / static_cast<f32>(m_offscreenExtent.height), 0.10f, 1.0f},
                {1.15f, 56.0f, 1.35f, 0.65f},
                {sunViewDir.x, sunViewDir.y, sunViewDir.z, 0.85f}
            };
            vkCmdPushConstants(cmd, m_ssaoPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ssaoPc), &ssaoPc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++drawCallsThisFrame;
            vkCmdEndRenderPass(cmd);
        }

        // Cross-bilateral spatial blur eliminates IGN speckle while keeping crisp silhouettes
        {
            VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = m_ssaoRenderPass;
            rpBegin.framebuffer = m_ssaoBlurFB;
            rpBegin.renderArea = {{0, 0}, m_ssaoExtent};
            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoBlurPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_ssaoBlurPipeLayout, 0, 1, &m_ssaoBlurSet, 0, nullptr);
            glm::vec4 blurPc{
                1.0f / static_cast<f32>(m_ssaoExtent.width),
                1.0f / static_cast<f32>(m_ssaoExtent.height),
                160.0f,
                0.0f
            };
            vkCmdPushConstants(cmd, m_ssaoBlurPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(blurPc), &blurPc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++drawCallsThisFrame;
            vkCmdEndRenderPass(cmd);
        }
    }

    // Pass 2c: 5-Step Multi-Mip Karis-Weighted Kawase HDR Bloom Pyramid (1/4 -> 1/8 -> 1/16 -> 1/4 -> 1/4)
    if (drawWorld3D && m_quality.bloomEnabled &&
        m_bloomFB_A != VK_NULL_HANDLE && m_bloomFB_B != VK_NULL_HANDLE &&
        m_bloomFB_C != VK_NULL_HANDLE && m_bloomFB_D != VK_NULL_HANDLE) {
        auto runKawase = [&](VkFramebuffer fb, VkExtent2D dstExt, VkDescriptorSet srcSet,
                             VkExtent2D srcExt, f32 spread, f32 gain) {
            VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = m_bloomRenderPass;
            rpBegin.framebuffer = fb;
            rpBegin.renderArea = {{0, 0}, dstExt};
            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp{0.0f, 0.0f, static_cast<f32>(dstExt.width), static_cast<f32>(dstExt.height), 0.0f, 1.0f};
            VkRect2D sc{{0, 0}, dstExt};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_bloomBlurPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_bloomPipeLayout, 0, 1, &srcSet, 0, nullptr);
            struct {
                glm::vec4 invSrcSize;
                glm::vec4 blurParams;
            } bbPc{
                {1.0f / static_cast<f32>(srcExt.width), 1.0f / static_cast<f32>(srcExt.height), spread, 0.0f},
                {gain, 0.0f, 0.0f, 0.0f}
            };
            vkCmdPushConstants(cmd, m_bloomPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(bbPc), &bbPc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++drawCallsThisFrame;
            vkCmdEndRenderPass(cmd);
        };

        // 1. Soft-knee Karis HDR prefilter & downsample (offscreenColor -> bloomA @ 1/4)
        {
            VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rpBegin.renderPass = m_bloomRenderPass;
            rpBegin.framebuffer = m_bloomFB_A;
            rpBegin.renderArea = {{0, 0}, m_bloomExtent};
            vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport bVp{0.0f, 0.0f, static_cast<f32>(m_bloomExtent.width), static_cast<f32>(m_bloomExtent.height), 0.0f, 1.0f};
            VkRect2D bSc{{0, 0}, m_bloomExtent};
            vkCmdSetViewport(cmd, 0, 1, &bVp);
            vkCmdSetScissor(cmd, 0, 1, &bSc);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_bloomDownPipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_bloomPipeLayout, 0, 1, &m_bloomDownSet, 0, nullptr);
            struct {
                glm::vec4 invSrcSize;
                glm::vec4 threshParams;
            } bdPc{
                {1.0f / static_cast<f32>(m_offscreenExtent.width), 1.0f / static_cast<f32>(m_offscreenExtent.height), 0.0f, 0.0f},
                {1.22f, 0.48f, 10.0f, 0.0f}
            };
            vkCmdPushConstants(cmd, m_bloomPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(bdPc), &bdPc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++drawCallsThisFrame;
            vkCmdEndRenderPass(cmd);
        }

        // 2..5. Progressive downsample -> wide upsample pyramid
        runKawase(m_bloomFB_C, m_bloomExtent8,  m_bloomDown2Set, m_bloomExtent,   1.25f, 1.00f);
        runKawase(m_bloomFB_D, m_bloomExtent16, m_bloomDown3Set, m_bloomExtent8,  1.35f, 1.00f);
        runKawase(m_bloomFB_A, m_bloomExtent,   m_bloomUp1Set,   m_bloomExtent16, 1.65f, 1.05f);
        runKawase(m_bloomFB_B, m_bloomExtent,   m_bloomBlurSet,  m_bloomExtent,   1.15f, 1.12f);
    }

    // Pass 2d: Arm ASR / Filmic TU2X Temporal Upscaler (5-Tap Catmull-Rom + Lottes Clamp + Quarter Smoke Composite)
    if (useTemporal) {
        VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rpBegin.renderPass = m_temporalRenderPass;
        rpBegin.framebuffer = m_historyFB[m_historyFrameIdx];
        rpBegin.renderArea = {{0, 0}, logi};
        vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport vp{0.0f, 0.0f, static_cast<f32>(logi.width), static_cast<f32>(logi.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, logi};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_temporalPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_temporalPipeLayout, 0, 1,
                                &m_temporalSet[m_historyFrameIdx], 0, nullptr);
        struct {
            glm::mat4 currToPrev;
            glm::vec4 invCurrSize;
            glm::vec4 params;
        } tempPc{
            m_prevUnjitteredVP * unjitteredInvVP,
            {
                1.0f / static_cast<f32>(m_offscreenExtent.width),
                1.0f / static_cast<f32>(m_offscreenExtent.height),
                -jitterUvX,
                -jitterUvY
            },
            {
                m_hasHistory ? 1.0f : 0.0f,
                m_offscreenDepthStored ? 0.10f : 0.0f,
                1.0f / static_cast<f32>(std::max(1u, logi.width)),
                1.0f / static_cast<f32>(std::max(1u, logi.height))
            }
        };
        vkCmdPushConstants(cmd, m_temporalPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(tempPc), &tempPc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        ++drawCallsThisFrame;
        vkCmdEndRenderPass(cmd);
    }

    // Pass 3: TBDR Consolidated Resolve (Subpass 0: RCAS/FXAA + GTAO/SSS + Bloom + Lifted IW9 ACES) + Native-Res HUD (Subpass 1)
    {
        const VkExtent2D sceneSrcExt = useTemporal ? logi : m_offscreenExtent;
        const VkDescriptorSet activeResolveSet = useTemporal ? m_resolveSetTemporal[m_historyFrameIdx] : m_resolveSet;

        VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rpBegin.renderPass = m_resolveRenderPass;
        rpBegin.framebuffer = m_resolveFBs[imageIndex];
        rpBegin.renderArea = {{0, 0}, phys};

        vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{0.0f, 0.0f, static_cast<f32>(phys.width), static_cast<f32>(phys.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, phys};
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_resolvePipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_resolvePipeLayout, 0, 1, &activeResolveSet, 0, nullptr);
        const f32 resolveFlags = ((drawWorld3D && m_quality.fxaaEnabled) ? 1.0f : 0.0f) +
                                 ((drawWorld3D && m_quality.colorGradeEnabled) ? 2.0f : 0.0f);
        const f32 scopeBlend = (combat.screen == AppScreen::Playing) ? viewmodel.sniperScopeBlend() : 0.0f;
        const f32 rotBlurX = (combat.screen == AppScreen::Playing) ? std::clamp(fps.angularTurnVelocity() * 0.85f, -1.0f, 1.0f) : 0.0f;
        const f32 adsBlend = (combat.screen == AppScreen::Playing) ? viewmodel.adsBlend() : 0.0f;
        struct {
            glm::mat4 preTransform;
            glm::vec4 params;
            glm::vec4 postParams;
            glm::vec4 invSceneSize;
            glm::vec4 extraParams;
        } resPc{
            m_swapchain.preRotationMatrix(),
            {
                m_swapchain.isSrgb() ? 0.0f : 1.0f,
                (combat.screen == AppScreen::Playing) ? viewmodel.shootBlurIntensity() : 0.0f,
                (combat.screen == AppScreen::Playing) ? combat.damageVignetteIntensity : 0.0f,
                combat.damageVignetteAngleRad
            },
            {
                resolveFlags,
                (drawWorld3D && m_quality.bloomEnabled) ? 0.25f : 0.0f,
                (drawWorld3D && m_quality.ssaoEnabled && m_offscreenDepthStored) ? 0.70f : 0.0f,
                (scopeBlend > 0.01f) ? swayPx : rotBlurX
            },
            {
                1.0f / static_cast<f32>(sceneSrcExt.width),
                1.0f / static_cast<f32>(sceneSrcExt.height),
                m_autoExposure,
                (scopeBlend > 0.01f) ? swayPy : adsBlend
            },
            {
                (combat.screen == AppScreen::Playing) ? viewmodel.inspectDofIntensity() : 0.0f,
                scopeBlend,
                (combat.screen == AppScreen::Playing)
                    ? std::clamp(viewmodel.shootBlurIntensity() * 0.45f + combat.damageVignetteIntensity * 0.65f, 0.0f, 1.0f)
                    : 0.0f,
                (combat.screen == AppScreen::Playing) ? combat.flashbangBlind : 0.0f
            }
        };
        static_assert(sizeof(resPc) == 128, "ResolvePush must remain <= 128 bytes for Vulkan 1.1 TBDR GPUs");
        vkCmdPushConstants(cmd, m_resolvePipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(resPc), &resPc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        ++drawCallsThisFrame;

        vkCmdNextSubpass(cmd, VK_SUBPASS_CONTENTS_INLINE);

        if (hudIdxCount > 0) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_hudResolvePipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_hudPipeLayout, 0, 1, &m_hudFontSet, 0, nullptr);
            struct {
                glm::mat4 preTransform;
                glm::vec4 screenSize;
            } hudPc{m_swapchain.preRotationMatrix(), {static_cast<f32>(logi.width), static_cast<f32>(logi.height), 0.0f, 0.0f}};
            vkCmdPushConstants(cmd, m_hudPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(hudPc), &hudPc);

            const VkDeviceSize vbOffset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &frame.hudVertexBuffer, &vbOffset);
            vkCmdBindIndexBuffer(cmd, frame.hudIndexBuffer, 0, VK_INDEX_TYPE_UINT16);
            vkCmdDrawIndexed(cmd, hudIdxCount, 1, 0, 0, 0);
            ++drawCallsThisFrame;
        }

        vkCmdEndRenderPass(cmd);
    }

    vkEndCommandBuffer(cmd);

    m_lastDrawCalls = drawCallsThisFrame;
    m_lastCulledCount = culledCount;
    m_lastHlodSwapped = hlodSwapped;

    m_prevUnjitteredVP = unjitteredVP;
    m_hasHistory = useTemporal;
    if (useTemporal) {
        m_historyFrameIdx = 1u - m_historyFrameIdx;
        ++m_temporalFrameCount;
    }

    const VkSemaphore renderDoneSem = m_renderFinishedSemaphores[imageIndex];
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &frame.imageAvailable;
    submitInfo.pWaitDstStageMask = &waitStage;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderDoneSem;
    vkQueueSubmit(m_ctx.graphicsQueue(), 1, &submitInfo, frame.inFlight);

    VkSwapchainKHR scHandle = m_swapchain.handle();
    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderDoneSem;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &scHandle;
    presentInfo.pImageIndices = &imageIndex;
    VkResult pres = vkQueuePresentKHR(m_ctx.graphicsQueue(), &presentInfo);

    if (acq == VK_SUBOPTIMAL_KHR || pres == VK_ERROR_OUT_OF_DATE_KHR ||
        pres == VK_SUBOPTIMAL_KHR || m_framebufferResized) {
        recreateSwapchain();
    }

    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
}

} // namespace g68
