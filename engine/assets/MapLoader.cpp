#include "engine/assets/MapLoader.hpp"
#include "engine/assets/TextureLoader.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>

namespace g68 {

namespace {

// Lightweight zero-dependency helpers for reading optional map_manifest.json sidecars
size_t findJsonKey(const std::string& s, const char* key, size_t from = 0) {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t pos = s.find(needle, from);
    if (pos == std::string::npos) {
        return std::string::npos;
    }
    const size_t colon = s.find(':', pos + needle.size());
    return (colon == std::string::npos) ? std::string::npos : colon + 1;
}

bool parseFloatAt(const std::string& s, size_t& idx, f32& outVal) {
    while (idx < s.size() && (std::isspace(static_cast<unsigned char>(s[idx])) || s[idx] == ',' || s[idx] == ':')) {
        ++idx;
    }
    if (idx >= s.size()) {
        return false;
    }
    char* endPtr = nullptr;
    const f32 v = std::strtof(s.c_str() + idx, &endPtr);
    if (endPtr == s.c_str() + idx) {
        return false;
    }
    idx = static_cast<size_t>(endPtr - s.c_str());
    outVal = v;
    return true;
}

bool parseVec3At(const std::string& s, size_t& idx, glm::vec3& outVec) {
    const size_t open = s.find('[', idx);
    if (open == std::string::npos) {
        return false;
    }
    size_t cur = open + 1;
    f32 x = 0.0f, y = 0.0f, z = 0.0f;
    if (!parseFloatAt(s, cur, x) || !parseFloatAt(s, cur, y) || !parseFloatAt(s, cur, z)) {
        return false;
    }
    const size_t close = s.find(']', cur);
    if (close == std::string::npos) {
        return false;
    }
    idx = close + 1;
    outVec = {x, y, z};
    return true;
}

void parseVec3Array(const std::string& s, const char* key, std::vector<glm::vec3>& outList) {
    size_t pos = findJsonKey(s, key);
    if (pos == std::string::npos) {
        return;
    }
    const size_t arrStart = s.find('[', pos);
    if (arrStart == std::string::npos) {
        return;
    }
    // Find matching closing bracket
    int depth = 0;
    size_t arrEnd = arrStart;
    for (size_t i = arrStart; i < s.size(); ++i) {
        if (s[i] == '[') ++depth;
        else if (s[i] == ']') {
            --depth;
            if (depth == 0) {
                arrEnd = i;
                break;
            }
        }
    }
    size_t cur = arrStart + 1;
    while (cur < arrEnd) {
        const size_t nextVec = s.find('[', cur);
        if (nextVec == std::string::npos || nextVec >= arrEnd) {
            break;
        }
        glm::vec3 v{0.0f};
        cur = nextVec;
        if (parseVec3At(s, cur, v)) {
            outList.push_back(v);
        } else {
            break;
        }
    }
}

void parseStringKey(const std::string& s, const char* key, std::string& outStr) {
    const size_t pos = findJsonKey(s, key);
    if (pos == std::string::npos) {
        return;
    }
    const size_t q1 = s.find('"', pos);
    if (q1 == std::string::npos) {
        return;
    }
    const size_t q2 = s.find('"', q1 + 1);
    if (q2 == std::string::npos) {
        return;
    }
    outStr = s.substr(q1 + 1, q2 - q1 - 1);
}

// Geometry helpers for procedural 3-lane urban district
struct MapBuilder {
    LoadedSceneData& scene;
    i32 lightmapTexIdx = -1;

    u32 addMaterial(glm::vec4 baseColor,
                    f32 metallic,
                    f32 roughness,
                    i32 albedoTex = -1,
                    i32 normalTex = -1,
                    i32 mrTex = -1,
                    i32 occlusionTex = -1,
                    glm::vec3 emissive = {0.0f, 0.0f, 0.0f},
                    f32 emissiveStrength = 1.0f,
                    bool useLightmap = true) {
        MaterialDesc m{};
        m.baseColorFactor = baseColor;
        m.metallicFactor = metallic;
        m.roughnessFactor = roughness;
        m.albedoTexIndex = albedoTex;
        m.normalTexIndex = normalTex;
        m.mrTexIndex = mrTex;
        m.occlusionTexIndex = occlusionTex;
        m.occlusionStrength = (occlusionTex >= 0) ? 0.92f : 1.0f;
        m.emissiveFactor = emissive;
        m.emissiveStrength = emissiveStrength;
        m.emissiveTexIndex = (glm::dot(emissive, emissive) > 1e-4f) ? 0 : 2;
        m.lightmapTexIndex = useLightmap ? lightmapTexIdx : -1;
        m.surfaceClass = 0;
        m.detailStrength = 0.0f;
        scene.materials.push_back(m);
        return static_cast<u32>(scene.materials.size() - 1);
    }

    // Adds a world-space textured box submesh + instance + optional Jolt collision triangles
    u32 addBox(glm::vec3 minP,
               glm::vec3 maxP,
               u32 matIdx,
               SurfaceMaterial surface,
               bool addCollision,
               bool castsShadow = true,
               u32 hlodClusterId = UINT32_MAX,
               bool asHlodProxy = false,
               f32 uvTileMeters = 2.0f) {
        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());

        const glm::vec3 sz = maxP - minP;
        const f32 sx = std::max(sz.x, 0.01f);
        const f32 sy = std::max(sz.y, 0.01f);
        const f32 szz = std::max(sz.z, 0.01f);

        auto lmUv = [](glm::vec3 p) -> glm::vec2 {
            return glm::vec2(
                std::clamp((p.x + 44.0f) / 88.0f, 0.02f, 0.98f),
                std::clamp((p.z + 44.0f) / 88.0f, 0.02f, 0.98f));
        };

        auto emitFace = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3,
                            glm::vec3 n, glm::vec4 tang, f32 uScale, f32 vScale) {
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, tang, lmUv(p0)});
            scene.vertices.push_back({p1, n, {uScale, 0.0f}, tang, lmUv(p1)});
            scene.vertices.push_back({p2, n, {uScale, vScale}, tang, lmUv(p2)});
            scene.vertices.push_back({p3, n, {0.0f, vScale}, tang, lmUv(p3)});

            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 1);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 3);

            if (addCollision) {
                scene.collisionTriangles.push_back({p0, p1, p2, surface});
                scene.collisionTriangles.push_back({p0, p2, p3, surface});
            }
        };

        const f32 x0 = minP.x, y0 = minP.y, z0 = minP.z;
        const f32 x1 = maxP.x, y1 = maxP.y, z1 = maxP.z;
        const f32 invTile = 1.0f / std::max(uvTileMeters, 0.25f);

        // +Y Top
        emitFace({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0},
                 {0, 1, 0}, {1, 0, 0, 1}, sx * invTile, szz * invTile);
        // -Y Bottom
        emitFace({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
                 {0, -1, 0}, {1, 0, 0, 1}, sx * invTile, szz * invTile);
        // +Z Front
        emitFace({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
                 {0, 0, 1}, {1, 0, 0, 1}, sx * invTile, sy * invTile);
        // -Z Back
        emitFace({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0},
                 {0, 0, -1}, {-1, 0, 0, 1}, sx * invTile, sy * invTile);
        // +X Right
        emitFace({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1},
                 {1, 0, 0}, {0, 0, -1, 1}, szz * invTile, sy * invTile);
        // -X Left
        emitFace({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0},
                 {-1, 0, 0}, {0, 0, 1, 1}, szz * invTile, sy * invTile);

        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(scene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds = {{x0, y0, z0}, {x1, y1, z1}};
        const u32 subIdx = static_cast<u32>(scene.submeshes.size());
        scene.submeshes.push_back(sub);

        SceneInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = sub.localBounds;
        inst.castsShadow = castsShadow;
        inst.useLightmap = (lightmapTexIdx >= 0);
        inst.isViewmodel = false;
        inst.hlodClusterId = hlodClusterId;
        inst.isHlodProxy = asHlodProxy;

        if (asHlodProxy) {
            const u32 proxyIdx = static_cast<u32>(scene.hlodProxies.size());
            scene.hlodProxies.push_back(inst);
            return proxyIdx;
        }
        const u32 instIdx = static_cast<u32>(scene.instances.size());
        scene.instances.push_back(inst);
        return instIdx;
    }

    // Adds a walkable sloped wedge ramp ascending from zStart (yBottom) to zEnd (yTop)
    void addRampZ(f32 x0, f32 x1, f32 zLow, f32 zHigh, f32 yBottom, f32 yTop,
                  u32 matIdx, SurfaceMaterial surface) {
        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());

        auto lmUv = [](glm::vec3 p) -> glm::vec2 {
            return glm::vec2(
                std::clamp((p.x + 44.0f) / 88.0f, 0.02f, 0.98f),
                std::clamp((p.z + 44.0f) / 88.0f, 0.02f, 0.98f));
        };

        auto emitQuad = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3) {
            const glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p2 - p0));
            const glm::vec3 t = glm::normalize(p1 - p0);
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            const f32 uLen = glm::length(p1 - p0) * 0.5f;
            const f32 vLen = glm::length(p3 - p0) * 0.5f;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, {t, 1.0f}, lmUv(p0)});
            scene.vertices.push_back({p1, n, {uLen, 0.0f}, {t, 1.0f}, lmUv(p1)});
            scene.vertices.push_back({p2, n, {uLen, vLen}, {t, 1.0f}, lmUv(p2)});
            scene.vertices.push_back({p3, n, {0.0f, vLen}, {t, 1.0f}, lmUv(p3)});
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 1);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 3);
            scene.collisionTriangles.push_back({p0, p1, p2, surface});
            scene.collisionTriangles.push_back({p0, p2, p3, surface});
        };

        auto emitTri = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2) {
            const glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p2 - p0));
            const glm::vec3 t = glm::normalize(p1 - p0);
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, {t, 1.0f}, lmUv(p0)});
            scene.vertices.push_back({p1, n, {2.0f, 0.0f}, {t, 1.0f}, lmUv(p1)});
            scene.vertices.push_back({p2, n, {2.0f, 1.5f}, {t, 1.0f}, lmUv(p2)});
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 1);
            scene.indices.push_back(v0 + 2);
            scene.collisionTriangles.push_back({p0, p1, p2, surface});
        };

        // Determine orientation: zLow can be > zHigh (ascending toward -Z) or < zHigh (ascending toward +Z)
        const glm::vec3 a0{x0, yBottom, zLow};
        const glm::vec3 a1{x1, yBottom, zLow};
        const glm::vec3 b0{x0, yTop, zHigh};
        const glm::vec3 b1{x1, yTop, zHigh};
        const glm::vec3 c0{x0, yBottom, zHigh};
        const glm::vec3 c1{x1, yBottom, zHigh};

        if (zLow > zHigh) {
            // Ascending toward -Z: top slope faces +Y/+Z
            emitQuad(a0, a1, b1, b0);
            // Back vertical face at zHigh (-Z)
            emitQuad(c1, c0, b0, b1);
            // Sides
            emitTri(a0, b0, c0);
            emitTri(a1, c1, b1);
        } else {
            // Ascending toward +Z: top slope faces +Y/-Z
            emitQuad(a1, a0, b0, b1);
            // Back vertical face at zHigh (+Z)
            emitQuad(c0, c1, b1, b0);
            // Sides
            emitTri(a0, c0, b0);
            emitTri(a1, b1, c1);
        }

        const f32 zMin = std::min(zLow, zHigh);
        const f32 zMax = std::max(zLow, zHigh);
        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(scene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds = {{x0, yBottom, zMin}, {x1, yTop, zMax}};
        const u32 subIdx = static_cast<u32>(scene.submeshes.size());
        scene.submeshes.push_back(sub);

        SceneInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = sub.localBounds;
        inst.castsShadow = true;
        inst.useLightmap = (lightmapTexIdx >= 0);
        scene.instances.push_back(inst);
    }

    // Builds a procedural tiled texture (concrete/asphalt/wood/metal/dirt)
    i32 makeSurfaceTexture(u32 texSize, SurfaceMaterial type, glm::u8vec3 baseRgb, i32 grainAmp) {
        ImageData img{};
        img.width = texSize;
        img.height = texSize;
        img.format = TextureFormat::R8G8B8A8_SRGB;
        img.pixels.resize(static_cast<size_t>(texSize) * texSize * 4);

        auto hash2 = [](u32 x, u32 y) -> u32 {
            u32 h = x * 374761393u + y * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return h ^ (h >> 16);
        };

        for (u32 y = 0; y < texSize; ++y) {
            for (u32 x = 0; x < texSize; ++x) {
                const i32 rnd = static_cast<i32>(hash2(x, y) % static_cast<u32>(grainAmp * 2 + 1)) - grainAmp;
                i32 mod = rnd;

                if (type == SurfaceMaterial::Concrete) {
                    // Subtle panel seams & trowel blotches
                    if (x == 0 || y == 0 || x == texSize / 2 || y == texSize / 2) {
                        mod -= 24;
                    }
                    const i32 coarse = static_cast<i32>(hash2(x / 8, y / 8) % 19u) - 9;
                    mod += coarse;
                } else if (type == SurfaceMaterial::Metal) {
                    // Corrugated steel ribs & subtle brushed scratches
                    const f32 rib = std::sin(static_cast<f32>(x) / static_cast<f32>(texSize) * 6.2831853f * 6.0f);
                    mod += static_cast<i32>(rib * 16.0f);
                    if (y % 32 == 0) mod -= 12;
                } else if (type == SurfaceMaterial::Wood) {
                    // Horizontal crate planks & wood grain fibers
                    const f32 grain = std::sin(static_cast<f32>(y) * 0.65f +
                                               static_cast<f32>(hash2(x / 4, y / 16) % 10u) * 0.4f);
                    mod += static_cast<i32>(grain * 14.0f);
                    if (y % 32 == 0 || y % 32 == 1) mod -= 32;
                    if (x < 4 || x >= texSize - 4) mod -= 18;
                } else if (type == SurfaceMaterial::Dirt) {
                    // Clumpy soil pebbles
                    const i32 clump = static_cast<i32>(hash2(x / 4, y / 4) % 29u) - 14;
                    mod += clump;
                }

                const size_t idx = (static_cast<size_t>(y) * texSize + x) * 4;
                img.pixels[idx + 0] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.r) + mod, 12, 245));
                img.pixels[idx + 1] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.g) + mod, 12, 245));
                img.pixels[idx + 2] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.b) + mod, 12, 245));
                img.pixels[idx + 3] = 255;
            }
        }
        TextureLoader::generateRgba8Mips(img);
        scene.textures.push_back(std::move(img));
        return static_cast<i32>(scene.textures.size() - 1);
    }

    // Builds an HLOD-clustered architectural building block (facade + parapet + rooftop vents + ledges)
    // and registers a single low-poly HLOD proxy box for >65m swapping.
    void addBuildingCluster(glm::vec3 minP,
                            glm::vec3 maxP,
                            u32 wallMat,
                            u32 trimMat,
                            u32 metalMat,
                            u32 glassMat,
                            MapManifest& manifest) {
        const u32 clusterId = static_cast<u32>(manifest.hlodClusters.size());

        // Main structural volume (collidable)
        addBox(minP, maxP, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);

        // Concrete rooftop parapet lip
        const f32 pH = 0.75f;
        const f32 pW = 0.55f;
        addBox({minP.x - 0.15f, maxP.y, minP.z - 0.15f}, {maxP.x + 0.15f, maxP.y + pH, minP.z + pW},
               trimMat, SurfaceMaterial::Concrete, false, true, clusterId, false, 2.5f);
        addBox({minP.x - 0.15f, maxP.y, maxP.z - pW}, {maxP.x + 0.15f, maxP.y + pH, maxP.z + 0.15f},
               trimMat, SurfaceMaterial::Concrete, false, true, clusterId, false, 2.5f);

        // Mid-floor concrete cornice band
        const f32 midY = minP.y + (maxP.y - minP.y) * 0.52f;
        addBox({minP.x - 0.18f, midY, minP.z - 0.18f}, {maxP.x + 0.18f, midY + 0.35f, maxP.z + 0.18f},
               trimMat, SurfaceMaterial::Concrete, false, true, clusterId, false, 3.0f);

        // Dark recessed architectural window strips (decorative, no extra physics triangles)
        const f32 winY0 = midY + 0.85f;
        const f32 winY1 = std::min(maxP.y - 0.8f, winY0 + 1.85f);
        if (winY1 > winY0 + 0.5f) {
            addBox({minP.x + 1.2f, winY0, minP.z - 0.08f}, {maxP.x - 1.2f, winY1, maxP.z + 0.08f},
                   glassMat, SurfaceMaterial::Metal, false, false, clusterId, false, 2.0f);
            addBox({minP.x - 0.08f, winY0, minP.z + 1.2f}, {maxP.x + 0.08f, winY1, maxP.z - 1.2f},
                   glassMat, SurfaceMaterial::Metal, false, false, clusterId, false, 2.0f);
        }

        // Rooftop steel HVAC unit
        const glm::vec3 center = (minP + maxP) * 0.5f;
        const f32 hx = std::min(1.6f, (maxP.x - minP.x) * 0.25f);
        const f32 hz = std::min(1.4f, (maxP.z - minP.z) * 0.25f);
        addBox({center.x - hx, maxP.y, center.z - hz}, {center.x + hx, maxP.y + 1.35f, center.z + hz},
               metalMat, SurfaceMaterial::Metal, false, true, clusterId, false, 1.5f);

        // Single merged HLOD proxy draw for > 65m distance
        const glm::vec3 proxyMin{minP.x - 0.18f, minP.y, minP.z - 0.18f};
        const glm::vec3 proxyMax{maxP.x + 0.18f, maxP.y + pH, maxP.z + 0.18f};
        const u32 proxyIdx = addBox(proxyMin, proxyMax, wallMat, SurfaceMaterial::Concrete,
                                    false, true, clusterId, true, 4.0f);

        HlodCluster cluster{};
        cluster.bounds = {{proxyMin.x, proxyMin.y, proxyMin.z}, {proxyMax.x, proxyMax.y + 0.6f, proxyMax.z}};
        cluster.proxyInstanceIndex = proxyIdx;
        manifest.hlodClusters.push_back(cluster);
    }
};

} // namespace

bool MapLoader::parseManifestJson(const std::string& jsonText, MapManifest& outManifest) {
    if (jsonText.empty()) {
        return false;
    }

    size_t pos = findJsonKey(jsonText, "playerSpawn");
    if (pos != std::string::npos) {
        parseVec3At(jsonText, pos, outManifest.playerSpawn);
    }

    pos = findJsonKey(jsonText, "playerSpawnYaw");
    if (pos != std::string::npos) {
        parseFloatAt(jsonText, pos, outManifest.playerSpawnYaw);
    }

    std::vector<glm::vec3> parsedBotSpawns;
    parseVec3Array(jsonText, "botSpawns", parsedBotSpawns);
    if (!parsedBotSpawns.empty()) {
        outManifest.botSpawns = std::move(parsedBotSpawns);
    }

    std::vector<glm::vec3> parsedWaypoints;
    parseVec3Array(jsonText, "patrolWaypoints", parsedWaypoints);
    if (!parsedWaypoints.empty()) {
        outManifest.patrolWaypoints = std::move(parsedWaypoints);
    }

    // Optional coverNodes: [ { "pos": [x,y,z], "normal": [x,y,z], "height": 1.2 }, ... ]
    const size_t coverKey = findJsonKey(jsonText, "coverNodes");
    if (coverKey != std::string::npos) {
        const size_t arrStart = jsonText.find('[', coverKey);
        if (arrStart != std::string::npos) {
            size_t cur = arrStart + 1;
            std::vector<CoverNode> parsedCover;
            while (cur < jsonText.size()) {
                const size_t objStart = jsonText.find('{', cur);
                const size_t arrClose = jsonText.find(']', cur);
                if (objStart == std::string::npos || (arrClose != std::string::npos && arrClose < objStart)) {
                    break;
                }
                const size_t objEnd = jsonText.find('}', objStart);
                if (objEnd == std::string::npos) {
                    break;
                }
                const std::string slice = jsonText.substr(objStart, objEnd - objStart + 1);
                CoverNode node{};
                size_t pPos = findJsonKey(slice, "pos");
                size_t nPos = findJsonKey(slice, "normal");
                size_t hPos = findJsonKey(slice, "height");
                if (pPos != std::string::npos && parseVec3At(slice, pPos, node.pos)) {
                    if (nPos != std::string::npos) {
                        parseVec3At(slice, nPos, node.coverNormal);
                        if (glm::dot(node.coverNormal, node.coverNormal) > 1e-4f) {
                            node.coverNormal = glm::normalize(node.coverNormal);
                        }
                    }
                    if (hPos != std::string::npos) {
                        parseFloatAt(slice, hPos, node.height);
                    }
                    parsedCover.push_back(node);
                }
                cur = objEnd + 1;
            }
            if (!parsedCover.empty()) {
                outManifest.coverNodes = std::move(parsedCover);
            }
        }
    }

    parseStringKey(jsonText, "lightmapPath", outManifest.lightmapPath);
    return true;
}

void MapLoader::populateDefaultUrbanManifest(MapManifest& outManifest) {
    outManifest.playerSpawn = {0.0f, 0.0f, 26.0f};
    outManifest.playerSpawnYaw = 0.0f;

    // 10 tactical bot spawns across all 3 lanes, north plaza, underpass, and overwatch catwalk
    outManifest.botSpawns = {
        {  0.0f, 0.0f, -15.0f }, // North Courtyard
        { -9.5f, 0.0f,  -8.0f }, // Center-West Flank
        {  9.5f, 0.0f,  -8.0f }, // Center-East Flank
        {-24.0f, 0.0f, -10.0f }, // West Alley North
        { 24.0f, 0.0f, -10.0f }, // East Alley North
        {-23.5f, 0.0f,   8.0f }, // West Alley Mid
        { 23.5f, 0.0f,   8.0f }, // East Alley Mid
        { -7.5f, 0.0f, -28.0f }, // Indoor Underpass West
        {  7.5f, 0.0f, -28.0f }, // Indoor Underpass East
        {  0.0f, 4.3f, -20.0f }, // Elevated Overwatch Catwalk
    };

    // 14 tactical cover nodes (position behind chest-high cover + normal facing the threat)
    outManifest.coverNodes = {
        { { -5.2f, 0.0f,  10.8f }, { 0.0f, 0.0f, -1.0f }, 1.25f }, // South-West courtyard Jersey barrier
        { {  5.2f, 0.0f,  10.8f }, { 0.0f, 0.0f, -1.0f }, 1.25f }, // South-East courtyard Jersey barrier
        { {  0.0f, 0.0f,  -4.6f }, { 0.0f, 0.0f,  1.0f }, 1.20f }, // North side of central fountain planter
        { {  0.0f, 0.0f,   4.6f }, { 0.0f, 0.0f, -1.0f }, 1.20f }, // South side of central fountain planter
        { { -7.6f, 0.0f,  -3.2f }, { 0.8f, 0.0f,  0.6f }, 1.30f }, // West courtyard wood pallet stack
        { {  7.6f, 0.0f,  -3.2f }, {-0.8f, 0.0f,  0.6f }, 1.30f }, // East courtyard wood pallet stack
        { { -5.5f, 0.0f, -13.2f }, { 0.0f, 0.0f,  1.0f }, 1.25f }, // North-West concrete barrier
        { {  5.5f, 0.0f, -13.2f }, { 0.0f, 0.0f,  1.0f }, 1.25f }, // North-East concrete barrier
        { {-22.0f, 0.0f,  -3.5f }, { 0.0f, 0.0f,  1.0f }, 1.35f }, // West alley steel container cover
        { {-25.5f, 0.0f,   9.5f }, { 0.0f, 0.0f,  1.0f }, 1.25f }, // West alley wood crate cover
        { { 22.0f, 0.0f,  -3.5f }, { 0.0f, 0.0f,  1.0f }, 1.35f }, // East alley steel container cover
        { { 25.5f, 0.0f,   9.5f }, { 0.0f, 0.0f,  1.0f }, 1.25f }, // East alley wood crate cover
        { { -8.0f, 0.0f, -26.5f }, { 0.0f, 0.0f,  1.0f }, 1.40f }, // Underpass West concrete column
        { {  8.0f, 0.0f, -26.5f }, { 0.0f, 0.0f,  1.0f }, 1.40f }, // Underpass East concrete column
    };

    // 16 patrol waypoints linking Center Courtyard, West Alley, East Alley, and North Underpass
    outManifest.patrolWaypoints = {
        {  0.0f, 0.0f,  15.0f },
        { -8.5f, 0.0f,  14.0f },
        {  8.5f, 0.0f,  14.0f },
        { -9.0f, 0.0f,   0.0f },
        {  9.0f, 0.0f,   0.0f },
        { -8.5f, 0.0f, -14.0f },
        {  8.5f, 0.0f, -14.0f },
        {  0.0f, 0.0f, -16.5f },
        {-24.0f, 0.0f,  15.5f },
        {-24.0f, 0.0f,   0.0f },
        {-24.0f, 0.0f, -15.5f },
        { 24.0f, 0.0f,  15.5f },
        { 24.0f, 0.0f,   0.0f },
        { 24.0f, 0.0f, -15.5f },
        {-12.0f, 0.0f, -28.0f },
        { 12.0f, 0.0f, -28.0f },
    };
}

void MapLoader::buildProceduralUrbanDistrict(const PlatformServices& platform,
                                             bool astcSupported,
                                             i32 lightmapTexIdx,
                                             LoadedSceneData& outScene,
                                             MapManifest& outManifest) {
    outScene.loadedMapName = "URBAN_DISTRICT_PBR";
    MapBuilder b{outScene, lightmapTexIdx};

    // Helper to load a real Poly Haven CC0 photoscanned PBR set (diffuse, normal GL, ARM / roughness / AO)
    struct PbrSet {
        i32 albedo = -1;
        i32 normal = -1;
        i32 mr = -1;
        i32 ao = -1;
        bool loaded = false;
    };
    auto loadPbrSet = [&](const std::string& folder) -> PbrSet {
        PbrSet set{};
        ImageData img{};
        if (TextureLoader::loadFromAsset(platform, folder + "/diffuse.jpg", true, astcSupported, img)) {
            outScene.textures.push_back(std::move(img));
            set.albedo = static_cast<i32>(outScene.textures.size() - 1);
            set.loaded = true;
        }
        img = ImageData{};
        if (TextureLoader::loadFromAsset(platform, folder + "/normal.jpg", false, astcSupported, img)) {
            outScene.textures.push_back(std::move(img));
            set.normal = static_cast<i32>(outScene.textures.size() - 1);
        }
        // Poly Haven ARM packs R = AO, G = Roughness, B = Metallic (exact match for glTF mrMap + occlusionMap)
        img = ImageData{};
        if (TextureLoader::loadFromAsset(platform, folder + "/arm.jpg", false, astcSupported, img)) {
            outScene.textures.push_back(std::move(img));
            set.mr = static_cast<i32>(outScene.textures.size() - 1);
            set.ao = set.mr;
        } else {
            img = ImageData{};
            if (TextureLoader::loadFromAsset(platform, folder + "/roughness.jpg", false, astcSupported, img)) {
                outScene.textures.push_back(std::move(img));
                set.mr = static_cast<i32>(outScene.textures.size() - 1);
            }
            img = ImageData{};
            if (TextureLoader::loadFromAsset(platform, folder + "/ao.jpg", false, astcSupported, img)) {
                outScene.textures.push_back(std::move(img));
                set.ao = static_cast<i32>(outScene.textures.size() - 1);
            }
        }
        return set;
    };

    const PbrSet pbrAsphalt  = loadPbrSet("textures/world/asphalt");
    const PbrSet pbrConcrete = loadPbrSet("textures/world/concrete");
    const PbrSet pbrBrick    = loadPbrSet("textures/world/brick");
    const PbrSet pbrMetal    = loadPbrSet("textures/world/metal");

    // Fallback procedural textures only if any photoscanned set is absent, plus wood/dirt accents
    const i32 fbAsphalt  = pbrAsphalt.loaded  ? pbrAsphalt.albedo  : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {56, 58, 62}, 14);
    const i32 fbConcrete = pbrConcrete.loaded ? pbrConcrete.albedo : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {158, 154, 146}, 12);
    const i32 fbBrick    = pbrBrick.loaded    ? pbrBrick.albedo    : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {152, 114, 96}, 12);
    const i32 fbMetal    = pbrMetal.loaded    ? pbrMetal.albedo    : b.makeSurfaceTexture(128, SurfaceMaterial::Metal, {88, 94, 102}, 10);
    const i32 woodTex    = b.makeSurfaceTexture(128, SurfaceMaterial::Wood, {148, 114, 76}, 11);
    const i32 dirtTex    = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt, {104, 84, 62}, 16);

    // Photoscanned PBR world materials (ARM drives roughness/AO/metallic directly when loaded)
    const u32 matAsphalt   = b.addMaterial({0.90f, 0.91f, 0.94f, 1.0f}, 0.02f, pbrAsphalt.mr >= 0 ? 1.0f : 0.88f,
                                           fbAsphalt, pbrAsphalt.normal, pbrAsphalt.mr, pbrAsphalt.ao);
    const u32 matConcrete  = b.addMaterial({0.95f, 0.94f, 0.92f, 1.0f}, 0.02f, pbrConcrete.mr >= 0 ? 1.0f : 0.86f,
                                           fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matFacadeA   = b.addMaterial({0.98f, 0.94f, 0.90f, 1.0f}, 0.02f, pbrBrick.mr >= 0 ? 1.0f : 0.84f,
                                           fbBrick, pbrBrick.normal, pbrBrick.mr, pbrBrick.ao);
    const u32 matFacadeB   = b.addMaterial({0.84f, 0.87f, 0.90f, 1.0f}, 0.03f, pbrConcrete.mr >= 0 ? 1.0f : 0.84f,
                                           fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matMetalOlv  = b.addMaterial({0.66f, 0.74f, 0.62f, 1.0f}, pbrMetal.mr >= 0 ? 0.95f : 0.74f, pbrMetal.mr >= 0 ? 0.92f : 0.42f,
                                           fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matMetalRust = b.addMaterial({0.96f, 0.92f, 0.90f, 1.0f}, pbrMetal.mr >= 0 ? 0.95f : 0.70f, pbrMetal.mr >= 0 ? 0.95f : 0.48f,
                                           fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matSteel     = b.addMaterial({0.78f, 0.82f, 0.86f, 1.0f}, pbrMetal.mr >= 0 ? 1.0f : 0.84f, pbrMetal.mr >= 0 ? 0.82f : 0.34f,
                                           fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matWood      = b.addMaterial({0.94f, 0.90f, 0.84f, 1.0f}, 0.02f, 0.84f, woodTex, pbrConcrete.normal);
    const u32 matDirt      = b.addMaterial({0.92f, 0.88f, 0.82f, 1.0f}, 0.01f, 0.95f, dirtTex, pbrAsphalt.normal);
    const u32 matGlass     = b.addMaterial({0.08f, 0.11f, 0.15f, 1.0f}, 0.92f, 0.12f, -1, -1, -1, -1, {0.0f, 0.0f, 0.0f}, 1.0f, false);
    const u32 matLight     = b.addMaterial({1.0f, 0.94f, 0.82f, 1.0f}, 0.0f, 0.20f, -1, -1, -1, -1, {1.0f, 0.84f, 0.56f}, 5.5f, false);

    // -------------------------------------------------------------------------
    // 1. Ground plane: Photoscanned cracked asphalt roads
    //    + raised weathered concrete central courtyard plaza
    // -------------------------------------------------------------------------
    b.addBox({-42.0f, -0.40f, -42.0f}, {42.0f, 0.0f, 42.0f}, matAsphalt, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 4.2f);
    // Raised subtle curb plaza tile in the center courtyard (flush 0.04m curb so player walks seamlessly)
    b.addBox({-12.5f, 0.0f, -18.0f}, {12.5f, 0.04f, 22.0f}, matConcrete, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 3.4f);

    // -------------------------------------------------------------------------
    // 2. Center Courtyard: Planter Dirt Bed, Monument & Fortifications
    // -------------------------------------------------------------------------
    b.addBox({-3.6f, 0.0f, -3.2f}, {3.6f, 1.15f, -2.5f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({-3.6f, 0.0f,  2.5f}, {3.6f, 1.15f,  3.2f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({-3.6f, 0.0f, -2.5f}, {-2.9f, 1.15f, 2.5f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({ 2.9f, 0.0f, -2.5f}, { 3.6f, 1.15f, 2.5f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({-2.9f, 0.0f, -2.5f}, { 2.9f, 0.88f, 2.5f}, matDirt, SurfaceMaterial::Dirt, true, true, UINT32_MAX, false, 2.2f);
    // Central weathered concrete obelisk monument on the planter
    b.addBox({-1.1f, 0.88f, -1.1f}, {1.1f, 3.4f, 1.1f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 2.8f);

    // Tactical wooden supply crate stacks flanking center courtyard
    b.addBox({-9.2f, 0.0f, -4.4f}, {-6.4f, 1.32f, -2.4f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.6f);
    b.addBox({-8.8f, 1.32f, -4.1f}, {-7.1f, 2.25f, -2.7f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.4f);
    b.addBox({ 6.4f, 0.0f, -4.4f}, { 9.2f, 1.32f, -2.4f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.6f);
    b.addBox({ 7.1f, 1.32f, -4.1f}, { 8.8f, 2.25f, -2.7f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.4f);

    // Sandbag / dirt fortification berms near south spawn flanks
    b.addBox({-10.5f, 0.0f, 18.0f}, {-6.2f, 1.10f, 19.6f}, matDirt, SurfaceMaterial::Dirt, true, true, UINT32_MAX, false, 1.8f);
    b.addBox({  6.2f, 0.0f, 18.0f}, {10.5f, 1.10f, 19.6f}, matDirt, SurfaceMaterial::Dirt, true, true, UINT32_MAX, false, 1.8f);

    // -------------------------------------------------------------------------
    // 3. Lane Dividers (Brick & Concrete Urban Walls with 3 Breezeways)
    // -------------------------------------------------------------------------
    b.addBox({-16.2f, 0.0f,   3.4f}, {-13.0f, 5.4f,  11.8f}, matFacadeA, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({-16.2f, 0.0f, -11.8f}, {-13.0f, 5.4f,  -3.4f}, matFacadeA, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({ 13.0f, 0.0f,   3.4f}, { 16.2f, 5.4f,  11.8f}, matFacadeB, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({ 13.0f, 0.0f, -11.8f}, { 16.2f, 5.4f,  -3.4f}, matFacadeB, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);

    // -------------------------------------------------------------------------
    // 4. West & East Flanking Alleys: Corrugated Metal Containers & Barricades
    // -------------------------------------------------------------------------
    b.addBox({-23.4f, 0.0f,  -9.2f}, {-20.4f, 2.75f,  -2.2f}, matMetalOlv, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.6f);
    b.addBox({-29.8f, 0.0f,   2.2f}, {-26.8f, 2.75f,   8.8f}, matMetalRust, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.6f);
    b.addBox({-26.6f, 0.0f,  10.2f}, {-23.8f, 1.32f,  12.4f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.5f);

    b.addBox({ 20.4f, 0.0f,  -9.2f}, { 23.4f, 2.75f,  -2.2f}, matMetalRust, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.6f);
    b.addBox({ 26.8f, 0.0f,   2.2f}, { 29.8f, 2.75f,   8.8f}, matMetalOlv, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.6f);
    b.addBox({ 23.8f, 0.0f,  10.2f}, { 26.6f, 1.32f,  12.4f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.5f);

    // -------------------------------------------------------------------------
    // 5. Elevated Overwatch Catwalk (y = 4.2m) + Steel Railings + Concrete Ramps
    // -------------------------------------------------------------------------
    const f32 catY = 4.2f;
    b.addBox({-16.2f, catY - 0.30f, -21.8f}, {16.2f, catY, -18.2f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.4f);
    b.addBox({-12.4f, 0.0f, -21.6f}, {-11.7f, catY - 0.30f, -20.9f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);
    b.addBox({ 11.7f, 0.0f, -21.6f}, { 12.4f, catY - 0.30f, -20.9f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);
    b.addBox({-11.5f, catY, -18.45f}, {-2.6f, catY + 1.05f, -18.20f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);
    b.addBox({  2.6f, catY, -18.45f}, {11.5f, catY + 1.05f, -18.20f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);
    b.addBox({ -2.6f, catY, -21.80f}, { 2.6f, catY + 1.05f, -21.55f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);

    b.addBox({-19.2f, catY - 0.30f, -21.8f}, {-16.2f, catY, -14.8f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.4f);
    b.addBox({ 16.2f, catY - 0.30f, -21.8f}, { 19.2f, catY, -14.8f}, matSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.4f);

    b.addRampZ(-19.2f, -16.4f, -3.8f, -14.8f, 0.0f, catY, matConcrete, SurfaceMaterial::Concrete);
    b.addRampZ( 16.4f,  19.2f, -3.8f, -14.8f, 0.0f, catY, matConcrete, SurfaceMaterial::Concrete);

    // -------------------------------------------------------------------------
    // 6. Indoor Concrete Underpass (z in [-33.0, -23.5], x in [-26.0, 26.0])
    // -------------------------------------------------------------------------
    b.addBox({-26.0f, 4.6f, -33.2f}, {26.0f, 5.8f, -23.4f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({-26.0f, 0.0f, -33.4f}, {26.0f, 5.8f, -32.2f}, matFacadeB, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({-15.5f, 0.0f, -28.8f}, {-14.1f, 4.6f, -27.4f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({ -8.6f, 0.0f, -28.0f}, { -7.2f, 4.6f, -26.6f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({  7.2f, 0.0f, -28.0f}, {  8.6f, 4.6f, -26.6f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    b.addBox({ 14.1f, 0.0f, -28.8f}, { 15.5f, 4.6f, -27.4f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
    // Warm overhead tactical fluorescent light strips inside the underpass (blooms in HDR)
    b.addBox({-12.0f, 4.46f, -28.4f}, {-6.0f, 4.60f, -28.0f}, matLight, SurfaceMaterial::Metal, false, false);
    b.addBox({  6.0f, 4.46f, -28.4f}, {12.0f, 4.60f, -28.0f}, matLight, SurfaceMaterial::Metal, false, false);
    b.addBox({ -3.0f, 4.46f, -25.4f}, { 3.0f, 4.60f, -25.0f}, matLight, SurfaceMaterial::Metal, false, false);

    // -------------------------------------------------------------------------
    // 7. Perimeter Multi-Story Urban Buildings (HLOD Clusters 0..7)
    // -------------------------------------------------------------------------
    b.addBuildingCluster({-41.0f, 0.0f, -34.0f}, {-31.5f, 13.5f,  -4.0f}, matFacadeA, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({-41.0f, 0.0f,   2.0f}, {-31.5f, 11.0f,  34.0f}, matFacadeB, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({ 31.5f, 0.0f, -34.0f}, { 41.0f, 14.2f,  -4.0f}, matFacadeB, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({ 31.5f, 0.0f,   2.0f}, { 41.0f, 11.8f,  34.0f}, matFacadeA, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({-31.0f, 0.0f, -42.0f}, { -4.0f, 16.5f, -33.4f}, matFacadeA, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({  4.0f, 0.0f, -42.0f}, { 31.0f, 15.0f, -33.4f}, matFacadeB, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({-31.0f, 0.0f,  32.5f}, { -5.0f, 12.0f,  41.5f}, matFacadeB, matConcrete, matSteel, matGlass, outManifest);
    b.addBuildingCluster({  5.0f, 0.0f,  32.5f}, { 31.0f, 13.2f,  41.5f}, matFacadeA, matConcrete, matSteel, matGlass, outManifest);

    // Perimeter low security boundary walls plugging alley gaps so nobody leaves the arena
    b.addBox({-32.0f, 0.0f,  32.0f}, { 32.0f, 4.5f,  32.8f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({ -5.0f, 0.0f, -34.0f}, {  5.0f, 9.5f, -33.0f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({-32.0f, 0.0f,  -4.5f}, {-31.2f, 4.5f,   2.5f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);
    b.addBox({ 31.2f, 0.0f,  -4.5f}, { 32.0f, 4.5f,   2.5f}, matConcrete, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);

    // -------------------------------------------------------------------------
    // 8. Real Scanned CC0 Poly Haven Urban Props (.glb) with Jolt OBB Collisions
    //    Replaces flat cover silhouettes across the 3-lane courtyard, alleys & underpass
    // -------------------------------------------------------------------------
    const std::vector<PropPlacement> barrierPlacements = {
        // South Courtyard tactical Jersey barriers (paired angled roadblocks)
        { { -6.1f, 0.04f,  9.6f },  4.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { { -4.2f, 0.04f,  9.6f }, -3.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { {  4.2f, 0.04f,  9.6f },  3.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { {  6.1f, 0.04f,  9.6f }, -5.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        // North Courtyard roadblocks
        { { -6.4f, 0.04f, -11.8f },  2.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { { -4.5f, 0.04f, -11.8f }, -4.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { {  4.5f, 0.04f, -11.8f },  4.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { {  6.4f, 0.04f, -11.8f }, -2.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        // West & East Alley north choke barriers
        { {-22.8f, 0.00f, -17.0f },  6.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { {-21.0f, 0.00f, -17.0f }, -3.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { { 21.0f, 0.00f, -17.0f },  3.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        { { 22.8f, 0.00f, -17.0f }, -6.0f, 1.15f, SurfaceMaterial::Concrete, true, true },
        // South spawn lane flank barriers
        { { -3.6f, 0.04f,  20.6f }, 16.0f, 1.10f, SurfaceMaterial::Concrete, true, true },
        { {  3.6f, 0.04f,  20.6f }, -16.0f, 1.10f, SurfaceMaterial::Concrete, true, true },
    };
    const bool loadedBarriers = GltfLoader::loadPropInstances(
        platform, "props/concrete_barrier.glb", astcSupported, lightmapTexIdx, barrierPlacements, outScene);
    if (!loadedBarriers) {
        // Safe fallback boxes only if barrier GLB is missing
        b.addBox({-7.4f, 0.0f,  9.2f}, {-3.0f, 1.22f, 10.0f}, matConcrete, SurfaceMaterial::Concrete, true, true);
        b.addBox({ 3.0f, 0.0f,  9.2f}, { 7.4f, 1.22f, 10.0f}, matConcrete, SurfaceMaterial::Concrete, true, true);
        b.addBox({-7.5f, 0.0f, -12.2f}, {-3.4f, 1.22f, -11.4f}, matConcrete, SurfaceMaterial::Concrete, true, true);
        b.addBox({ 3.4f, 0.0f, -12.2f}, { 7.5f, 1.22f, -11.4f}, matConcrete, SurfaceMaterial::Concrete, true, true);
        b.addBox({-24.2f, 0.0f, -17.5f}, {-20.2f, 1.25f, -16.6f}, matConcrete, SurfaceMaterial::Concrete, true, true);
        b.addBox({ 20.2f, 0.0f, -17.5f}, { 24.2f, 1.25f, -16.6f}, matConcrete, SurfaceMaterial::Concrete, true, true);
    }

    // Weathered industrial oil drums clustered by containers, walls, and underpass columns
    const std::vector<PropPlacement> barrelPlacements = {
        { { -12.2f, 0.04f,  11.0f },  15.0f, 1.10f, SurfaceMaterial::Metal, true, true },
        { { -11.5f, 0.04f,  10.3f }, 125.0f, 1.10f, SurfaceMaterial::Metal, true, true },
        { {  12.2f, 0.04f,  11.0f },  45.0f, 1.10f, SurfaceMaterial::Metal, true, true },
        { {  11.5f, 0.04f,  10.2f }, 210.0f, 1.10f, SurfaceMaterial::Metal, true, true },
        { { -19.6f, 0.00f,  -2.4f },  30.0f, 1.12f, SurfaceMaterial::Metal, true, true },
        { { -19.6f, 0.00f,  -3.2f }, 165.0f, 1.12f, SurfaceMaterial::Metal, true, true },
        { {  19.6f, 0.00f,  -2.4f },  72.0f, 1.12f, SurfaceMaterial::Metal, true, true },
        { {  19.6f, 0.00f,  -3.2f }, 290.0f, 1.12f, SurfaceMaterial::Metal, true, true },
        { {  -4.3f, 0.04f,   2.8f },  55.0f, 1.08f, SurfaceMaterial::Metal, true, true },
        { {   4.3f, 0.04f,  -2.8f }, 190.0f, 1.08f, SurfaceMaterial::Metal, true, true },
        { { -14.8f, 0.00f, -26.5f },  10.0f, 1.10f, SurfaceMaterial::Metal, true, true },
        { {  14.8f, 0.00f, -26.5f }, 140.0f, 1.10f, SurfaceMaterial::Metal, true, true },
    };
    GltfLoader::loadPropInstances(
        platform, "props/oil_barrel.glb", astcSupported, lightmapTexIdx, barrelPlacements, outScene);

    // Scanned wooden supply crates scattered around courtyard cover & alleys
    const std::vector<PropPlacement> cratePlacements = {
        { { -8.3f, 0.04f,   9.7f },  14.0f, 1.45f, SurfaceMaterial::Wood, true, true },
        { { -8.1f, 0.55f,   9.6f }, -22.0f, 1.35f, SurfaceMaterial::Wood, false, true },
        { {  8.3f, 0.04f,   9.7f }, -18.0f, 1.45f, SurfaceMaterial::Wood, true, true },
        { { -10.0f, 0.04f, -3.5f },  25.0f, 1.50f, SurfaceMaterial::Wood, true, true },
        { {  10.0f, 0.04f, -3.5f }, -20.0f, 1.50f, SurfaceMaterial::Wood, true, true },
        { { -25.2f, 0.00f,  13.2f },  12.0f, 1.55f, SurfaceMaterial::Wood, true, true },
        { {  25.2f, 0.00f,  13.2f }, -14.0f, 1.55f, SurfaceMaterial::Wood, true, true },
        { {  -5.4f, 0.00f, -31.2f },   8.0f, 1.55f, SurfaceMaterial::Wood, true, true },
        { {   5.4f, 0.00f, -31.2f }, -11.0f, 1.55f, SurfaceMaterial::Wood, true, true },
        { {  -6.8f, catY,  -20.8f },   6.0f, 1.45f, SurfaceMaterial::Wood, true, true },
        { {   6.8f, catY,  -20.8f },  -9.0f, 1.45f, SurfaceMaterial::Wood, true, true },
    };
    GltfLoader::loadPropInstances(
        platform, "props/wooden_crate.glb", astcSupported, lightmapTexIdx, cratePlacements, outScene);

    // Urban street electrical utility cabinets against lane divider walls & building facades
    const std::vector<PropPlacement> utilityPlacements = {
        { { -12.6f, 0.04f,   6.8f },  90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
        { {  12.6f, 0.04f,   6.8f }, -90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
        { { -12.6f, 0.04f,  -7.5f },  90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
        { {  12.6f, 0.04f,  -7.5f }, -90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
        { { -30.8f, 0.00f,  -9.0f },  90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
        { {  30.8f, 0.00f,  -9.0f }, -90.0f, 1.15f, SurfaceMaterial::Metal, true, true },
    };
    GltfLoader::loadPropInstances(
        platform, "props/utility_box.glb", astcSupported, lightmapTexIdx, utilityPlacements, outScene);

    // Tactical steel ammo cans resting on top of crates, planters, and catwalk positions
    const std::vector<PropPlacement> ammoPlacements = {
        { {  -2.2f, 1.15f,   2.85f },  28.0f, 1.6f, SurfaceMaterial::Metal, false, true },
        { {   2.2f, 1.15f,  -2.85f }, 145.0f, 1.6f, SurfaceMaterial::Metal, false, true },
        { {  -7.8f, 2.25f,  -3.4f  }, -35.0f, 1.6f, SurfaceMaterial::Metal, false, true },
        { {   7.8f, 2.25f,  -3.4f  },  42.0f, 1.6f, SurfaceMaterial::Metal, false, true },
        { {   0.0f, catY,  -19.1f  },  12.0f, 1.7f, SurfaceMaterial::Metal, false, true },
        { {  -8.1f, 0.04f,  17.4f  },  18.0f, 1.7f, SurfaceMaterial::Metal, false, true },
        { {   8.1f, 0.04f,  17.4f  }, -24.0f, 1.7f, SurfaceMaterial::Metal, false, true },
    };
    GltfLoader::loadPropInstances(
        platform, "props/ammo_box.glb", astcSupported, lightmapTexIdx, ammoPlacements, outScene);

    populateDefaultUrbanManifest(outManifest);
}

bool MapLoader::loadUrbanDistrict(const PlatformServices& platform,
                                  bool astcSupported,
                                  i32 defaultLightmapTexIdx,
                                  LoadedSceneData& outScene,
                                  MapManifest& outManifest) {
    outManifest = MapManifest{};

    // Attempt to read optional tactical sidecar manifest
    bool manifestParsed = false;
    {
        std::vector<u8> bytes;
        if (platform.readBinaryAsset("maps/urban_district/map_manifest.json", bytes) && !bytes.empty()) {
            const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            manifestParsed = parseManifestJson(text, outManifest);
        }
    }

    // Optional external lightmap override from manifest
    i32 mapLightmapIdx = defaultLightmapTexIdx;
    if (!outManifest.lightmapPath.empty()) {
        ImageData lmImg{};
        if (TextureLoader::loadFromAsset(platform, outManifest.lightmapPath, false, astcSupported, lmImg)) {
            outScene.textures.push_back(std::move(lmImg));
            mapLightmapIdx = static_cast<i32>(outScene.textures.size() - 1);
        }
    }

    // Attempt to load external urban district GLB
    if (GltfLoader::loadFromAsset(platform, "maps/urban_district/map_visual.glb",
                                  astcSupported, false, mapLightmapIdx, outScene)) {
        outScene.loadedMapName = "URBAN_DISTRICT_GLB";
        if (!manifestParsed || outManifest.botSpawns.empty() || outManifest.patrolWaypoints.empty()) {
            MapManifest fallback{};
            populateDefaultUrbanManifest(fallback);
            if (outManifest.botSpawns.empty()) outManifest.botSpawns = std::move(fallback.botSpawns);
            if (outManifest.coverNodes.empty()) outManifest.coverNodes = std::move(fallback.coverNodes);
            if (outManifest.patrolWaypoints.empty()) outManifest.patrolWaypoints = std::move(fallback.patrolWaypoints);
        }
        return true;
    }

    // Build upgraded 3-lane urban district with real Poly Haven PBR textures & scanned .glb props
    buildProceduralUrbanDistrict(platform, astcSupported, mapLightmapIdx, outScene, outManifest);
    return true;
}

} // namespace g68
