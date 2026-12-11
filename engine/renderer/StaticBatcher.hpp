#pragma once

#include "engine/core/Types.hpp"
#include "engine/assets/GltfLoader.hpp"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace g68 {

struct StaticBatchStats {
    u32 originalInstances = 0;
    u32 batchedInstances = 0;
    u32 mergedGroups = 0;
    u32 mergedSourceInstances = 0;
};

class StaticBatcher {
public:
    static constexpr f32 kDefaultChunkSizeMeters = 24.0f;
    static constexpr u32 kMaxVerticesPerBatch = 32768u;
    static constexpr u32 kMaxSourceVertsToMerge = 1536u;

    // Merges static world instances sharing (material, lightmap, shadow, HLOD cluster, spatial chunk)
    // into shared world-space VBO chunks so walls, roofs, fences, and low/mid-poly props render in a
    // fraction of draw calls while preserving tight CPU frustum culling and all non-world submeshes.
    static StaticBatchStats buildMergedStaticWorld(const std::vector<Vertex>& srcVertices,
                                                   const std::vector<u32>& srcIndices,
                                                   const std::vector<MeshSubmesh>& srcSubmeshes,
                                                   const std::vector<SceneInstance>& srcWorldInstances,
                                                   std::vector<Vertex>& outVertices,
                                                   std::vector<u32>& outIndices,
                                                   std::vector<MeshSubmesh>& outSubmeshes,
                                                   std::vector<SceneInstance>& outWorldInstances,
                                                   f32 chunkSizeMeters = kDefaultChunkSizeMeters) {
        StaticBatchStats stats{};
        stats.originalInstances = static_cast<u32>(srcWorldInstances.size());

        outVertices = srcVertices;
        outIndices = srcIndices;
        outSubmeshes = srcSubmeshes;
        outWorldInstances.clear();
        outWorldInstances.reserve(srcWorldInstances.size());

        if (srcWorldInstances.empty() || srcVertices.empty() || srcIndices.empty() || srcSubmeshes.empty()) {
            outWorldInstances = srcWorldInstances;
            stats.batchedInstances = static_cast<u32>(outWorldInstances.size());
            return stats;
        }

        const f32 safeChunk = std::max(chunkSizeMeters, 4.0f);
        const f32 maxMergeSpan = safeChunk * 1.5f;

        struct GroupKey {
            u32 materialIndex;
            u32 hlodClusterId;
            i32 chunkX;
            i32 chunkZ;
            u8 flags; // bit0 = useLightmap, bit1 = castsShadow

            bool operator==(const GroupKey& o) const noexcept {
                return materialIndex == o.materialIndex &&
                       hlodClusterId == o.hlodClusterId &&
                       chunkX == o.chunkX &&
                       chunkZ == o.chunkZ &&
                       flags == o.flags;
            }
        };

        struct GroupKeyHash {
            size_t operator()(const GroupKey& k) const noexcept {
                uint64_t h = static_cast<uint64_t>(k.materialIndex) * 0x9E3779B97F4A7C15ULL;
                h ^= static_cast<uint64_t>(k.hlodClusterId) + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
                h ^= static_cast<uint64_t>(static_cast<uint32_t>(k.chunkX)) + 0x517CC1B727220A95ULL + (h << 6) + (h >> 2);
                h ^= static_cast<uint64_t>(static_cast<uint32_t>(k.chunkZ)) + 0x94D049BB133111EBULL + (h << 6) + (h >> 2);
                h ^= static_cast<uint64_t>(k.flags) << 17;
                return static_cast<size_t>(h);
            }
        };

        std::unordered_map<GroupKey, std::vector<u32>, GroupKeyHash> groups;
        groups.reserve(srcWorldInstances.size() / 2u + 16u);

        for (u32 idx = 0; idx < static_cast<u32>(srcWorldInstances.size()); ++idx) {
            const SceneInstance& inst = srcWorldInstances[idx];
            if (inst.isViewmodel || inst.isHlodProxy || inst.submeshIndex >= srcSubmeshes.size()) {
                outWorldInstances.push_back(inst);
                continue;
            }
            const MeshSubmesh& sub = srcSubmeshes[inst.submeshIndex];
            if (sub.indexCount == 0 ||
                static_cast<size_t>(sub.firstIndex) + static_cast<size_t>(sub.indexCount) > srcIndices.size()) {
                outWorldInstances.push_back(inst);
                continue;
            }

            // Keep oversized terrain slabs / giant walls standalone so chunk AABBs stay tight for culling
            const f32 spanX = inst.worldBounds.max[0] - inst.worldBounds.min[0];
            const f32 spanZ = inst.worldBounds.max[2] - inst.worldBounds.min[2];
            if (spanX > maxMergeSpan || spanZ > maxMergeSpan) {
                outWorldInstances.push_back(inst);
                continue;
            }

            // Skip merging high-poly repeated meshes (let GPU instancing handle them without duplicating VRAM)
            if (sub.indexCount > kMaxSourceVertsToMerge * 3u) {
                outWorldInstances.push_back(inst);
                continue;
            }

            // Reject degenerate transforms
            const glm::mat3 upper3(inst.model);
            if (std::abs(glm::determinant(upper3)) < 1e-7f) {
                outWorldInstances.push_back(inst);
                continue;
            }

            const f32 cx = 0.5f * (inst.worldBounds.min[0] + inst.worldBounds.max[0]);
            const f32 cz = 0.5f * (inst.worldBounds.min[2] + inst.worldBounds.max[2]);
            GroupKey key{};
            key.materialIndex = inst.materialIndex;
            key.hlodClusterId = inst.hlodClusterId;
            key.chunkX = static_cast<i32>(std::floor(cx / safeChunk));
            key.chunkZ = static_cast<i32>(std::floor(cz / safeChunk));
            key.flags = static_cast<u8>((inst.useLightmap ? 1u : 0u) | (inst.castsShadow ? 2u : 0u));

            groups[key].push_back(idx);
        }

        // Scratch map reused across instances to deduplicate vertices within each instance copy
        std::unordered_map<u32, u32> localVertRemap;
        localVertRemap.reserve(256u);

        for (auto& [key, instList] : groups) {
            if (instList.size() < 2u) {
                outWorldInstances.push_back(srcWorldInstances[instList[0]]);
                continue;
            }

            // Emit one or more merged chunk submeshes respecting kMaxVerticesPerBatch
            size_t cursor = 0;
            while (cursor < instList.size()) {
                const i32 batchVertexOffset = static_cast<i32>(outVertices.size());
                const u32 batchFirstIndex = static_cast<u32>(outIndices.size());
                u32 batchLocalVertCount = 0;
                u32 mergedInThisChunk = 0;

                AABB mergedBounds{
                    { std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max() },
                    { std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest() }
                };

                while (cursor < instList.size()) {
                    const SceneInstance& inst = srcWorldInstances[instList[cursor]];
                    const MeshSubmesh& sub = srcSubmeshes[inst.submeshIndex];

                    // Count unique vertices needed by this instance before committing
                    localVertRemap.clear();
                    bool validIndices = true;
                    for (u32 k = 0; k < sub.indexCount; ++k) {
                        const i64 absIdx = static_cast<i64>(srcIndices[sub.firstIndex + k]) +
                                           static_cast<i64>(sub.vertexOffset);
                        if (absIdx < 0 || static_cast<size_t>(absIdx) >= srcVertices.size()) {
                            validIndices = false;
                            break;
                        }
                        const u32 vIdx = static_cast<u32>(absIdx);
                        if (localVertRemap.find(vIdx) == localVertRemap.end()) {
                            const u32 localIdx = batchLocalVertCount + static_cast<u32>(localVertRemap.size());
                            localVertRemap.emplace(vIdx, localIdx);
                        }
                    }

                    if (!validIndices || localVertRemap.empty()) {
                        outWorldInstances.push_back(inst);
                        ++cursor;
                        continue;
                    }

                    const u32 neededVerts = static_cast<u32>(localVertRemap.size());
                    if (mergedInThisChunk > 0 && (batchLocalVertCount + neededVerts) > kMaxVerticesPerBatch) {
                        break; // Finish current batch and start a fresh one
                    }

                    const glm::mat3 upper3(inst.model);
                    const f32 det = glm::determinant(upper3);
                    const glm::mat3 normalMat = glm::transpose(glm::inverse(upper3));
                    const bool flipWinding = (det < 0.0f);

                    const size_t dstVertStart = outVertices.size();
                    outVertices.resize(dstVertStart + neededVerts);

                    for (const auto& [srcVIdx, localIdx] : localVertRemap) {
                        const Vertex& sv = srcVertices[srcVIdx];
                        Vertex dv{};
                        dv.pos = glm::vec3(inst.model * glm::vec4(sv.pos, 1.0f));

                        glm::vec3 wn = normalMat * sv.normal;
                        const f32 nLen = glm::length(wn);
                        dv.normal = (nLen > 1e-6f) ? (wn / nLen) : glm::vec3(0.0f, 1.0f, 0.0f);

                        glm::vec3 wt = upper3 * glm::vec3(sv.tangent.x, sv.tangent.y, sv.tangent.z);
                        wt = wt - dv.normal * glm::dot(dv.normal, wt);
                        const f32 tLen = glm::length(wt);
                        if (tLen > 1e-6f) {
                            wt /= tLen;
                        } else {
                            // Construct deterministic fallback tangent orthogonal to normal
                            const glm::vec3 up = (std::abs(dv.normal.y) < 0.99f)
                                ? glm::vec3(0.0f, 1.0f, 0.0f)
                                : glm::vec3(1.0f, 0.0f, 0.0f);
                            wt = glm::normalize(glm::cross(up, dv.normal));
                        }
                        dv.tangent = glm::vec4(wt, flipWinding ? -sv.tangent.w : sv.tangent.w);
                        dv.uv0 = sv.uv0;
                        dv.uv1 = sv.uv1;

                        const u32 slot = localIdx - batchLocalVertCount;
                        outVertices[dstVertStart + slot] = dv;

                        mergedBounds.min[0] = std::min(mergedBounds.min[0], dv.pos.x);
                        mergedBounds.min[1] = std::min(mergedBounds.min[1], dv.pos.y);
                        mergedBounds.min[2] = std::min(mergedBounds.min[2], dv.pos.z);
                        mergedBounds.max[0] = std::max(mergedBounds.max[0], dv.pos.x);
                        mergedBounds.max[1] = std::max(mergedBounds.max[1], dv.pos.y);
                        mergedBounds.max[2] = std::max(mergedBounds.max[2], dv.pos.z);
                    }

                    // Append remapped triangle indices
                    const u32 triCount = sub.indexCount / 3u;
                    outIndices.reserve(outIndices.size() + sub.indexCount);
                    for (u32 t = 0; t < triCount; ++t) {
                        const u32 a = static_cast<u32>(static_cast<i64>(srcIndices[sub.firstIndex + t * 3u + 0u]) + sub.vertexOffset);
                        const u32 b = static_cast<u32>(static_cast<i64>(srcIndices[sub.firstIndex + t * 3u + 1u]) + sub.vertexOffset);
                        const u32 c = static_cast<u32>(static_cast<i64>(srcIndices[sub.firstIndex + t * 3u + 2u]) + sub.vertexOffset);
                        outIndices.push_back(localVertRemap[a]);
                        if (flipWinding) {
                            outIndices.push_back(localVertRemap[c]);
                            outIndices.push_back(localVertRemap[b]);
                        } else {
                            outIndices.push_back(localVertRemap[b]);
                            outIndices.push_back(localVertRemap[c]);
                        }
                    }

                    batchLocalVertCount += neededVerts;
                    ++mergedInThisChunk;
                    ++cursor;
                }

                if (mergedInThisChunk > 0) {
                    const u32 batchIndexCount = static_cast<u32>(outIndices.size()) - batchFirstIndex;
                    MeshSubmesh mergedSub{};
                    mergedSub.firstIndex = batchFirstIndex;
                    mergedSub.indexCount = batchIndexCount;
                    mergedSub.vertexOffset = batchVertexOffset;
                    mergedSub.materialIndex = key.materialIndex;
                    mergedSub.localBounds = mergedBounds;

                    const u32 mergedSubIdx = static_cast<u32>(outSubmeshes.size());
                    outSubmeshes.push_back(mergedSub);

                    SceneInstance mergedInst{};
                    mergedInst.model = glm::mat4(1.0f);
                    mergedInst.submeshIndex = mergedSubIdx;
                    mergedInst.materialIndex = key.materialIndex;
                    mergedInst.worldBounds = mergedBounds;
                    mergedInst.castsShadow = (key.flags & 2u) != 0u;
                    mergedInst.useLightmap = (key.flags & 1u) != 0u;
                    mergedInst.isViewmodel = false;
                    mergedInst.hlodClusterId = key.hlodClusterId;
                    mergedInst.isHlodProxy = false;
                    outWorldInstances.push_back(mergedInst);

                    ++stats.mergedGroups;
                    stats.mergedSourceInstances += mergedInThisChunk;
                }
            }
        }

        stats.batchedInstances = static_cast<u32>(outWorldInstances.size());
        return stats;
    }
};

} // namespace g68
