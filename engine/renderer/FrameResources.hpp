#pragma once

#include "engine/core/Types.hpp"
#include "engine/renderer/VulkanContext.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include <array>

namespace g68 {

static constexpr u32 kFramesInFlight = 2;
static constexpr u32 kMaxVisibleInstances = 4096;
static constexpr u32 kMaxHudVertices = 24576;
static constexpr u32 kMaxHudIndices = 36864;
static constexpr u32 kMaxDynamicLights = 64;
static constexpr u32 kMaxSkinnedCharacters = 24;
static constexpr u32 kBonesPerCharacter = 64;
static constexpr u32 kMaxBonePaletteMatrices = kMaxSkinnedCharacters * kBonesPerCharacter;

struct GPUFrameUBO {
    f32 viewProj[16];
    f32 preTransform[16];
    f32 lightViewProj[16];      // Cascade 0 (near high-res 0..18m)
    f32 lightViewProjFar[16];   // Cascade 1 (mid/far 0..85m)
    f32 cameraPos[4];           // xyz = pos, w = time
    f32 sunDir[4];              // xyz = normalized dir toward sun, w = intensity
    f32 sunColor[4];            // rgb = sun tint, w = ambient exposure
    f32 shCoeffs[4][4];         // 0=sky, 1=ground, 2=horizon, 3=fog
    f32 shadowParams[4];        // x = invShadowRes, y = minBias, z = normalBias, w = cascadeSplitDist
    f32 muzzleLightPosRadius[4];
    f32 muzzleLightColorInt[4];
    f32 viewmodelViewProj[16];
    f32 invViewProj[16];
    f32 inspectParams[4];       // x = inspectBlend, y = closeUpDetailBoost, z = flashbangBlind, w = stormIntensity
    u32 lightingFlags[4];       // x = activeLightCount, y = csmCascadeCount, z = hasHistory, w = frameParity
    f32 prevViewProj[16];
    f32 unjitteredInvViewProj[16];
    f32 shZH3[4];               // xyz = normalized dominant SH luminance axis q, w = k2 strength
    f32 temporalParams[4];      // xy = jitterUV, zw = scopeParallaxXY
};

struct GPUPointLight {
    f32 posRadius[4];      // xyz = world pos, w = radiusMeters
    f32 colorIntensity[4]; // rgb = linear color, w = intensity
    f32 dirCone[4];        // xyz = normalized spot dir, w = cosOuterCone (<= -1.5 = omni)
};

struct GPUInstanceData {
    f32 model[16];
    u32 materialAndFlags[4]; // x = materialIndex, y = useLightmap, z = isViewmodel, w = boneOffsetPlusOne (0 = rigid)
};

struct FrameSlot {
    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;

    VkBuffer frameUboBuffer = VK_NULL_HANDLE;
    VmaAllocation frameUboAlloc = VK_NULL_HANDLE;
    void* frameUboMapped = nullptr;

    VkBuffer bonePaletteBuffer = VK_NULL_HANDLE;
    VmaAllocation bonePaletteAlloc = VK_NULL_HANDLE;
    void* bonePaletteMapped = nullptr;

    VkBuffer lightSsboBuffer = VK_NULL_HANDLE;
    VmaAllocation lightSsboAlloc = VK_NULL_HANDLE;
    void* lightSsboMapped = nullptr;

    VkBuffer instanceSsboBuffer = VK_NULL_HANDLE;
    VmaAllocation instanceSsboAlloc = VK_NULL_HANDLE;
    void* instanceSsboMapped = nullptr;

    VkBuffer hudVertexBuffer = VK_NULL_HANDLE;
    VmaAllocation hudVertexAlloc = VK_NULL_HANDLE;
    void* hudVertexMapped = nullptr;

    VkBuffer hudIndexBuffer = VK_NULL_HANDLE;
    VmaAllocation hudIndexAlloc = VK_NULL_HANDLE;
    void* hudIndexMapped = nullptr;

    VkBuffer tracerVertexBuffer = VK_NULL_HANDLE;
    VmaAllocation tracerVertexAlloc = VK_NULL_HANDLE;
    void* tracerVertexMapped = nullptr;

    VkBuffer particleVertexBuffer = VK_NULL_HANDLE;
    VmaAllocation particleVertexAlloc = VK_NULL_HANDLE;
    void* particleVertexMapped = nullptr;

    VkDescriptorSet globalSet = VK_NULL_HANDLE;
};

class FrameResources {
public:
    bool init(const VulkanContext& ctx, VkDescriptorSetLayout globalLayout, VkDescriptorPool pool);
    void destroy(const VulkanContext& ctx);

    FrameSlot& slot(u32 index) noexcept { return m_slots[index]; }
    const FrameSlot& slot(u32 index) const noexcept { return m_slots[index]; }

private:
    bool createMappedBuffer(const VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                            VkBuffer& outBuf, VmaAllocation& outAlloc, void*& outMapped);

    std::array<FrameSlot, kFramesInFlight> m_slots{};
};

} // namespace g68
