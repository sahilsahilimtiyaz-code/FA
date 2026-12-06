#include "engine/renderer/SpatialCuller.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace g68 {

bool SpatialCuller::aabbInsideFrustum(const AABB& b, const std::array<glm::vec4, 6>& planes) noexcept {
    for (const glm::vec4& p : planes) {
        const f32 px = (p.x >= 0.0f) ? b.max[0] : b.min[0];
        const f32 py = (p.y >= 0.0f) ? b.max[1] : b.min[1];
        const f32 pz = (p.z >= 0.0f) ? b.max[2] : b.min[2];
        if (p.x * px + p.y * py + p.z * pz + p.w < 0.0f) {
            return false;
        }
    }
    return true;
}

void SpatialCuller::build(const std::vector<SceneInstance>& worldInstances,
                          const std::vector<SceneInstance>& hlodProxies,
                          const std::vector<HlodCluster>& hlodClusters) {
    m_cells.clear();
    m_cellInstanceIndices.clear();
    m_globalInstanceIndices.clear();
    m_instanceBounds.clear();
    m_instanceClusterIds.clear();
    m_instanceCastsShadow.clear();
    m_clusters = hlodClusters;
    m_clusterCenters.clear();

    m_totalWorldInstances = static_cast<u32>(worldInstances.size());
    m_totalProxies = static_cast<u32>(hlodProxies.size());

    m_instanceBounds.resize(m_totalWorldInstances);
    m_instanceClusterIds.resize(m_totalWorldInstances);
    m_instanceCastsShadow.resize(m_totalWorldInstances);
    m_visitStamps.assign(m_totalWorldInstances, 0u);
    m_clusterProxyStamps.assign(m_clusters.size(), 0u);
    m_stampCounter = 1u;

    m_clusterCenters.reserve(m_clusters.size());
    for (const HlodCluster& cl : m_clusters) {
        m_clusterCenters.emplace_back(
            0.5f * (cl.bounds.min[0] + cl.bounds.max[0]),
            0.5f * (cl.bounds.min[1] + cl.bounds.max[1]),
            0.5f * (cl.bounds.min[2] + cl.bounds.max[2]));
    }

    if (worldInstances.empty()) {
        return;
    }

    f32 minX = std::numeric_limits<f32>::max();
    f32 minZ = std::numeric_limits<f32>::max();
    f32 maxX = std::numeric_limits<f32>::lowest();
    f32 maxZ = std::numeric_limits<f32>::lowest();

    for (u32 i = 0; i < m_totalWorldInstances; ++i) {
        const SceneInstance& inst = worldInstances[i];
        m_instanceBounds[i] = inst.worldBounds;
        m_instanceClusterIds[i] = inst.hlodClusterId;
        m_instanceCastsShadow[i] = inst.castsShadow ? 1u : 0u;
        minX = std::min(minX, inst.worldBounds.min[0]);
        minZ = std::min(minZ, inst.worldBounds.min[2]);
        maxX = std::max(maxX, inst.worldBounds.max[0]);
        maxZ = std::max(maxZ, inst.worldBounds.max[2]);
    }

    // Dynamically size XZ grid cells so both compact arenas and 320m+ Battle Royale islands fit cleanly
    const f32 spanX = std::max(maxX - minX, 1.0f);
    const f32 spanZ = std::max(maxZ - minZ, 1.0f);
    const f32 cellSize = std::max(kCellSizeMeters, std::ceil(std::max(spanX, spanZ) / 36.0f));
    const i32 gxCount = std::clamp(static_cast<i32>(std::ceil(spanX / cellSize)) + 1, 1, 48);
    const i32 gzCount = std::clamp(static_cast<i32>(std::ceil(spanZ / cellSize)) + 1, 1, 48);
    const size_t totalBuckets = static_cast<size_t>(gxCount) * static_cast<size_t>(gzCount);

    std::vector<std::vector<u32>> tempBuckets(totalBuckets);

    for (u32 i = 0; i < m_totalWorldInstances; ++i) {
        const AABB& b = m_instanceBounds[i];
        const i32 cx0 = std::clamp(static_cast<i32>(std::floor((b.min[0] - minX) / cellSize)), 0, gxCount - 1);
        const i32 cx1 = std::clamp(static_cast<i32>(std::floor((b.max[0] - minX) / cellSize)), 0, gxCount - 1);
        const i32 cz0 = std::clamp(static_cast<i32>(std::floor((b.min[2] - minZ) / cellSize)), 0, gzCount - 1);
        const i32 cz1 = std::clamp(static_cast<i32>(std::floor((b.max[2] - minZ) / cellSize)), 0, gzCount - 1);

        const i32 spannedCells = (cx1 - cx0 + 1) * (cz1 - cz0 + 1);
        if (spannedCells > 16) {
            m_globalInstanceIndices.push_back(i);
            continue;
        }
        for (i32 cz = cz0; cz <= cz1; ++cz) {
            for (i32 cx = cx0; cx <= cx1; ++cx) {
                tempBuckets[static_cast<size_t>(cz) * static_cast<size_t>(gxCount) + static_cast<size_t>(cx)].push_back(i);
            }
        }
    }

    // Pack only non-empty cells with tight enclosing AABBs into contiguous flat arrays
    m_cells.reserve(totalBuckets);
    for (size_t bIdx = 0; bIdx < totalBuckets; ++bIdx) {
        const auto& list = tempBuckets[bIdx];
        if (list.empty()) {
            continue;
        }
        GridCell cell{};
        cell.firstIndex = static_cast<u32>(m_cellInstanceIndices.size());
        cell.indexCount = static_cast<u32>(list.size());
        cell.bounds = {
            { std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max() },
            { std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest() }
        };
        for (u32 instIdx : list) {
            const AABB& ib = m_instanceBounds[instIdx];
            for (int k = 0; k < 3; ++k) {
                cell.bounds.min[k] = std::min(cell.bounds.min[k], ib.min[k]);
                cell.bounds.max[k] = std::max(cell.bounds.max[k], ib.max[k]);
            }
            m_cellInstanceIndices.push_back(instIdx);
        }
        m_cells.push_back(cell);
    }
}

void SpatialCuller::cullCamera(const std::array<glm::vec4, 6>& frustumPlanes,
                               glm::vec3 cameraPos,
                               f32 hlodDistance,
                               FixedFrameBuffer<u32>& outVisibleWorldIndices,
                               FixedFrameBuffer<u32>& outVisibleProxyIndices,
                               u32& outCulledCount,
                               u32& outHlodSwappedClusters) const noexcept {
    outVisibleWorldIndices.clear();
    outVisibleProxyIndices.clear();
    outCulledCount = 0;
    outHlodSwappedClusters = 0;

    if (m_totalWorldInstances == 0) {
        return;
    }

    if (++m_stampCounter == 0u) {
        std::fill(m_visitStamps.begin(), m_visitStamps.end(), 0u);
        std::fill(m_clusterProxyStamps.begin(), m_clusterProxyStamps.end(), 0u);
        m_stampCounter = 1u;
    }
    const u32 stamp = m_stampCounter;
    const f32 hlodDistSq = hlodDistance * hlodDistance;

    auto testInstance = [&](u32 instIdx) noexcept {
        if (m_visitStamps[instIdx] == stamp) {
            return;
        }
        m_visitStamps[instIdx] = stamp;

        const u32 clusterId = m_instanceClusterIds[instIdx];
        if (clusterId != UINT32_MAX && clusterId < m_clusters.size()) {
            const glm::vec3 d = m_clusterCenters[clusterId] - cameraPos;
            if (glm::dot(d, d) > hlodDistSq) {
                // Swap entire distant building cluster to its single HLOD proxy draw
                if (m_clusterProxyStamps[clusterId] != stamp) {
                    m_clusterProxyStamps[clusterId] = stamp;
                    const HlodCluster& cl = m_clusters[clusterId];
                    if (cl.proxyInstanceIndex < m_totalProxies &&
                        aabbInsideFrustum(cl.bounds, frustumPlanes)) {
                        outVisibleProxyIndices.push_back(cl.proxyInstanceIndex);
                        ++outHlodSwappedClusters;
                    }
                }
                return;
            }
        }

        if (aabbInsideFrustum(m_instanceBounds[instIdx], frustumPlanes)) {
            outVisibleWorldIndices.push_back(instIdx);
        }
    };

    // 1. Oversized global instances (ground slab, etc.)
    for (u32 instIdx : m_globalInstanceIndices) {
        testInstance(instIdx);
    }

    // 2. Coarse 8m x 8m cell-level frustum rejection
    for (const GridCell& cell : m_cells) {
        if (!aabbInsideFrustum(cell.bounds, frustumPlanes)) {
            continue;
        }
        const u32 end = cell.firstIndex + cell.indexCount;
        for (u32 k = cell.firstIndex; k < end; ++k) {
            testInstance(m_cellInstanceIndices[k]);
        }
    }

    const u32 renderedCount = static_cast<u32>(outVisibleWorldIndices.size());
    outCulledCount = (m_totalWorldInstances > renderedCount) ? (m_totalWorldInstances - renderedCount) : 0u;
}

void SpatialCuller::cullShadow(const std::array<glm::vec4, 6>& shadowFrustum,
                               FixedFrameBuffer<u32>& outShadowWorldIndices) const noexcept {
    outShadowWorldIndices.clear();
    if (m_totalWorldInstances == 0) {
        return;
    }

    if (++m_stampCounter == 0u) {
        std::fill(m_visitStamps.begin(), m_visitStamps.end(), 0u);
        std::fill(m_clusterProxyStamps.begin(), m_clusterProxyStamps.end(), 0u);
        m_stampCounter = 1u;
    }
    const u32 stamp = m_stampCounter;

    auto testShadowInst = [&](u32 instIdx) noexcept {
        if (m_visitStamps[instIdx] == stamp) {
            return;
        }
        m_visitStamps[instIdx] = stamp;
        if (!m_instanceCastsShadow[instIdx]) {
            return;
        }
        if (aabbInsideFrustum(m_instanceBounds[instIdx], shadowFrustum)) {
            outShadowWorldIndices.push_back(instIdx);
        }
    };

    for (u32 instIdx : m_globalInstanceIndices) {
        testShadowInst(instIdx);
    }

    for (const GridCell& cell : m_cells) {
        if (!aabbInsideFrustum(cell.bounds, shadowFrustum)) {
            continue;
        }
        const u32 end = cell.firstIndex + cell.indexCount;
        for (u32 k = cell.firstIndex; k < end; ++k) {
            testShadowInst(m_cellInstanceIndices[k]);
        }
    }
}

} // namespace g68
