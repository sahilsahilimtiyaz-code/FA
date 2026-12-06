#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/LinearArena.hpp"
#include "engine/assets/GltfLoader.hpp"
#include "engine/assets/MapLoader.hpp"
#include <glm/glm.hpp>
#include <array>
#include <vector>

namespace g68 {

class SpatialCuller {
public:
    static constexpr f32 kCellSizeMeters = 10.0f;
    static constexpr f32 kDefaultHlodDistanceMeters = 95.0f;

    struct GridCell {
        AABB bounds{};
        u32 firstIndex = 0;
        u32 indexCount = 0;
    };

    // Builds the static 8m x 8m XZ spatial grid once at map load time.
    void build(const std::vector<SceneInstance>& worldInstances,
               const std::vector<SceneInstance>& hlodProxies,
               const std::vector<HlodCluster>& hlodClusters);

    // Zero-allocation per-frame camera frustum cull + HLOD >65m cluster swap.
    void cullCamera(const std::array<glm::vec4, 6>& frustumPlanes,
                    glm::vec3 cameraPos,
                    f32 hlodDistance,
                    FixedFrameBuffer<u32>& outVisibleWorldIndices,
                    FixedFrameBuffer<u32>& outVisibleProxyIndices,
                    u32& outCulledCount,
                    u32& outHlodSwappedClusters) const noexcept;

    // Zero-allocation per-frame shadow cascade culling.
    void cullShadow(const std::array<glm::vec4, 6>& shadowFrustum,
                    FixedFrameBuffer<u32>& outShadowWorldIndices) const noexcept;

    u32 totalWorldInstances() const noexcept { return m_totalWorldInstances; }
    u32 cellCount() const noexcept { return static_cast<u32>(m_cells.size()); }

private:
    static bool aabbInsideFrustum(const AABB& b, const std::array<glm::vec4, 6>& planes) noexcept;

    std::vector<GridCell> m_cells;
    std::vector<u32> m_cellInstanceIndices;
    std::vector<u32> m_globalInstanceIndices; // Oversized instances spanning > 12 cells (e.g., ground slab)

    // Flat per-instance cached metadata for cache-friendly inner loop
    std::vector<AABB> m_instanceBounds;
    std::vector<u32> m_instanceClusterIds;
    std::vector<u8> m_instanceCastsShadow;

    // HLOD clusters
    std::vector<HlodCluster> m_clusters;
    std::vector<glm::vec3> m_clusterCenters;

    // Pre-allocated stamp buffers for O(1) zero-alloc deduplication across overlapping cells
    mutable std::vector<u32> m_visitStamps;
    mutable std::vector<u32> m_clusterProxyStamps;
    mutable u32 m_stampCounter = 1;

    u32 m_totalWorldInstances = 0;
    u32 m_totalProxies = 0;
};

} // namespace g68
