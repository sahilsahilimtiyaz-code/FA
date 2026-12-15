#include "engine/assets/MapLoader.hpp"
#include "engine/assets/Drydock7Loader.hpp"
#include "engine/assets/ProceduralArena.hpp"
#include "engine/assets/TextureLoader.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>

namespace g68 {

namespace {

constexpr f32 kIslandHalfExtent = 160.0f;

f32 smoothstepf(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 denom = edge1 - edge0;
    if (std::abs(denom) < 1e-5f) {
        return (x >= edge1) ? 1.0f : 0.0f;
    }
    const f32 t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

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

struct MapBuilder {
    LoadedSceneData& scene;
    i32 lightmapTexIdx = -1;

    static glm::vec2 islandLmUv(glm::vec3 p) noexcept {
        return glm::vec2(
            std::clamp((p.x + kIslandHalfExtent) / (kIslandHalfExtent * 2.0f), 0.02f, 0.98f),
            std::clamp((p.z + kIslandHalfExtent) / (kIslandHalfExtent * 2.0f), 0.02f, 0.98f));
    }

    u32 addMaterial(glm::vec4 baseColor,
                    f32 metallic,
                    f32 roughness,
                    i32 albedoTex = -1,
                    i32 normalTex = -1,
                    i32 mrTex = -1,
                    i32 occlusionTex = -1,
                    glm::vec3 emissive = {0.0f, 0.0f, 0.0f},
                    f32 emissiveStrength = 1.0f,
                    bool useLightmap = false,
                    u32 surfaceClass = 0,
                    f32 detailStrength = 0.0f) {
        MaterialDesc m{};
        m.baseColorFactor = baseColor;
        m.metallicFactor = metallic;
        m.roughnessFactor = roughness;
        m.albedoTexIndex = albedoTex;
        m.normalTexIndex = normalTex;
        m.mrTexIndex = mrTex;
        m.occlusionTexIndex = occlusionTex;
        m.occlusionStrength = (occlusionTex >= 0) ? 0.88f : 1.0f;
        m.emissiveFactor = emissive;
        m.emissiveStrength = emissiveStrength;
        m.emissiveTexIndex = (glm::dot(emissive, emissive) > 1e-4f) ? 0 : 2;
        m.lightmapTexIndex = useLightmap ? lightmapTexIdx : -1;
        m.surfaceClass = surfaceClass;
        m.detailStrength = detailStrength;
        scene.materials.push_back(m);
        return static_cast<u32>(scene.materials.size() - 1);
    }

    u32 addBox(glm::vec3 minP,
               glm::vec3 maxP,
               u32 matIdx,
               SurfaceMaterial surface,
               bool addCollision,
               bool castsShadow = true,
               u32 hlodClusterId = UINT32_MAX,
               bool asHlodProxy = false,
               f32 uvTileMeters = 2.6f) {
        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());

        const glm::vec3 sz = maxP - minP;
        const f32 sx = std::max(sz.x, 0.01f);
        const f32 sy = std::max(sz.y, 0.01f);
        const f32 szz = std::max(sz.z, 0.01f);

        auto emitFace = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3,
                            glm::vec3 n, glm::vec4 tang, f32 uScale, f32 vScale) {
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, tang, islandLmUv(p0)});
            scene.vertices.push_back({p1, n, {uScale, 0.0f}, tang, islandLmUv(p1)});
            scene.vertices.push_back({p2, n, {uScale, vScale}, tang, islandLmUv(p2)});
            scene.vertices.push_back({p3, n, {0.0f, vScale}, tang, islandLmUv(p3)});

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

        emitFace({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0},
                 {0, 1, 0}, {1, 0, 0, 1}, sx * invTile, szz * invTile);
        emitFace({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
                 {0, -1, 0}, {1, 0, 0, 1}, sx * invTile, szz * invTile);
        emitFace({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
                 {0, 0, 1}, {1, 0, 0, 1}, sx * invTile, sy * invTile);
        emitFace({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0},
                 {0, 0, -1}, {-1, 0, 0, 1}, sx * invTile, sy * invTile);
        emitFace({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1},
                 {1, 0, 0}, {0, 0, -1, 1}, szz * invTile, sy * invTile);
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
        inst.useLightmap = false;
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

    // Adds a rotated box (great for angled bridges, windmill blades, shipwreck, satellite dish, and roofs)
    void addOrientedBox(glm::vec3 center,
                        glm::vec3 halfExtents,
                        glm::vec3 eulerRad,
                        u32 matIdx,
                        SurfaceMaterial surface,
                        bool addCollision,
                        bool castsShadow = true,
                        u32 hlodClusterId = UINT32_MAX) {
        glm::mat4 m = glm::translate(glm::mat4(1.0f), center);
        m = glm::rotate(m, eulerRad.y, {0.0f, 1.0f, 0.0f});
        m = glm::rotate(m, eulerRad.x, {1.0f, 0.0f, 0.0f});
        m = glm::rotate(m, eulerRad.z, {0.0f, 0.0f, 1.0f});

        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());
        const glm::vec3 hx = halfExtents;

        AABB wb{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
        auto xformPt = [&](glm::vec3 lp) -> glm::vec3 {
            const glm::vec3 wp = glm::vec3(m * glm::vec4(lp, 1.0f));
            for (int k = 0; k < 3; ++k) {
                wb.min[k] = std::min(wb.min[k], wp[k]);
                wb.max[k] = std::max(wb.max[k], wp[k]);
            }
            return wp;
        };

        auto emitFace = [&](glm::vec3 l0, glm::vec3 l1, glm::vec3 l2, glm::vec3 l3,
                            glm::vec3 ln, glm::vec3 lt, f32 uS, f32 vS) {
            const glm::vec3 p0 = xformPt(l0);
            const glm::vec3 p1 = xformPt(l1);
            const glm::vec3 p2 = xformPt(l2);
            const glm::vec3 p3 = xformPt(l3);
            const glm::vec3 wn = glm::normalize(glm::mat3(m) * ln);
            const glm::vec3 wt = glm::normalize(glm::mat3(m) * lt);

            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({p0, wn, {0.0f, 0.0f}, {wt, 1.0f}, islandLmUv(p0)});
            scene.vertices.push_back({p1, wn, {uS, 0.0f},   {wt, 1.0f}, islandLmUv(p1)});
            scene.vertices.push_back({p2, wn, {uS, vS},     {wt, 1.0f}, islandLmUv(p2)});
            scene.vertices.push_back({p3, wn, {0.0f, vS},   {wt, 1.0f}, islandLmUv(p3)});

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

        const f32 ux = std::max(0.5f, hx.x * 0.8f);
        const f32 uy = std::max(0.5f, hx.y * 0.8f);
        const f32 uz = std::max(0.5f, hx.z * 0.8f);
        emitFace({-hx.x,  hx.y,  hx.z}, { hx.x,  hx.y,  hx.z}, { hx.x,  hx.y, -hx.z}, {-hx.x,  hx.y, -hx.z}, {0, 1, 0}, {1, 0, 0}, ux, uz);
        emitFace({-hx.x, -hx.y, -hx.z}, { hx.x, -hx.y, -hx.z}, { hx.x, -hx.y,  hx.z}, {-hx.x, -hx.y,  hx.z}, {0,-1, 0}, {1, 0, 0}, ux, uz);
        emitFace({-hx.x, -hx.y,  hx.z}, { hx.x, -hx.y,  hx.z}, { hx.x,  hx.y,  hx.z}, {-hx.x,  hx.y,  hx.z}, {0, 0, 1}, {1, 0, 0}, ux, uy);
        emitFace({ hx.x, -hx.y, -hx.z}, {-hx.x, -hx.y, -hx.z}, {-hx.x,  hx.y, -hx.z}, { hx.x,  hx.y, -hx.z}, {0, 0,-1}, {-1,0, 0}, ux, uy);
        emitFace({ hx.x, -hx.y,  hx.z}, { hx.x, -hx.y, -hx.z}, { hx.x,  hx.y, -hx.z}, { hx.x,  hx.y,  hx.z}, {1, 0, 0}, {0, 0,-1}, uz, uy);
        emitFace({-hx.x, -hx.y, -hx.z}, {-hx.x, -hx.y,  hx.z}, {-hx.x,  hx.y,  hx.z}, {-hx.x,  hx.y, -hx.z}, {-1,0, 0}, {0, 0, 1}, uz, uy);

        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(scene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds = wb;
        const u32 subIdx = static_cast<u32>(scene.submeshes.size());
        scene.submeshes.push_back(sub);

        SceneInstance inst{};
        inst.model = glm::mat4(1.0f);
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = wb;
        inst.castsShadow = castsShadow;
        inst.useLightmap = false;
        inst.hlodClusterId = hlodClusterId;
        scene.instances.push_back(inst);
    }

    // Walkable ramp along Z
    void addRampZ(f32 x0, f32 x1, f32 zLow, f32 zHigh, f32 yBottom, f32 yTop,
                  u32 matIdx, SurfaceMaterial surface) {
        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());

        auto emitQuad = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3) {
            const glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p2 - p0));
            const glm::vec3 t = glm::normalize(p1 - p0);
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            const f32 uLen = glm::length(p1 - p0) * 0.4f;
            const f32 vLen = glm::length(p3 - p0) * 0.4f;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, {t, 1.0f}, islandLmUv(p0)});
            scene.vertices.push_back({p1, n, {uLen, 0.0f}, {t, 1.0f}, islandLmUv(p1)});
            scene.vertices.push_back({p2, n, {uLen, vLen}, {t, 1.0f}, islandLmUv(p2)});
            scene.vertices.push_back({p3, n, {0.0f, vLen}, {t, 1.0f}, islandLmUv(p3)});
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
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, {t, 1.0f}, islandLmUv(p0)});
            scene.vertices.push_back({p1, n, {2.0f, 0.0f}, {t, 1.0f}, islandLmUv(p1)});
            scene.vertices.push_back({p2, n, {2.0f, 1.5f}, {t, 1.0f}, islandLmUv(p2)});
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 1);
            scene.indices.push_back(v0 + 2);
            scene.collisionTriangles.push_back({p0, p1, p2, surface});
        };

        const glm::vec3 a0{x0, yBottom, zLow};
        const glm::vec3 a1{x1, yBottom, zLow};
        const glm::vec3 b0{x0, yTop, zHigh};
        const glm::vec3 b1{x1, yTop, zHigh};
        const glm::vec3 c0{x0, yBottom, zHigh};
        const glm::vec3 c1{x1, yBottom, zHigh};

        if (zLow > zHigh) {
            emitQuad(a0, a1, b1, b0);
            emitQuad(c1, c0, b0, b1);
            emitTri(a0, b0, c0);
            emitTri(a1, c1, b1);
        } else {
            emitQuad(a1, a0, b0, b1);
            emitQuad(c0, c1, b1, b0);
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
        inst.useLightmap = false;
        scene.instances.push_back(inst);
    }

    // Reusable local-space tapered cylinder/prism submesh for instanced trees, lighthouse, windmill, columns
    u32 createLocalOctPrismSubmesh(f32 rBottom, f32 rTop, f32 yMin, f32 yMax, u32 matIdx, u32 sides = 8) {
        const u32 baseVert = static_cast<u32>(scene.vertices.size());
        const u32 firstIndex = static_cast<u32>(scene.indices.size());
        constexpr f32 kTwoPi = 6.2831853f;

        for (u32 i = 0; i < sides; ++i) {
            const f32 a0 = kTwoPi * static_cast<f32>(i) / static_cast<f32>(sides);
            const f32 a1 = kTwoPi * static_cast<f32>((i + 1u) % sides) / static_cast<f32>(sides);
            const f32 c0 = std::cos(a0), s0 = std::sin(a0);
            const f32 c1 = std::cos(a1), s1 = std::sin(a1);

            const glm::vec3 p0(c0 * rBottom, yMin, s0 * rBottom);
            const glm::vec3 p1(c1 * rBottom, yMin, s1 * rBottom);
            const glm::vec3 p2(c1 * rTop,    yMax, s1 * rTop);
            const glm::vec3 p3(c0 * rTop,    yMax, s0 * rTop);

            glm::vec3 n = glm::cross(p3 - p0, p1 - p0);
            const f32 nl = glm::length(n);
            n = (nl > 1e-5f) ? (n / nl) : glm::vec3(c0, 0.25f, s0);
            const glm::vec3 t = glm::normalize(glm::vec3(-s0, 0.0f, c0));

            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, {t, 1.0f}, {0.5f, 0.5f}});
            scene.vertices.push_back({p1, n, {1.0f, 0.0f}, {t, 1.0f}, {0.5f, 0.5f}});
            scene.vertices.push_back({p2, n, {1.0f, 2.0f}, {t, 1.0f}, {0.5f, 0.5f}});
            scene.vertices.push_back({p3, n, {0.0f, 2.0f}, {t, 1.0f}, {0.5f, 0.5f}});

            // Outward-facing CCW winding
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 3);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 1);
        }

        // Top cap if rTop > 0.02
        if (rTop > 0.02f) {
            const u32 centerIdx = static_cast<u32>(scene.vertices.size()) - baseVert;
            scene.vertices.push_back({{0.0f, yMax, 0.0f}, {0, 1, 0}, {0.5f, 0.5f}, {1, 0, 0, 1}, {0.5f, 0.5f}});
            for (u32 i = 0; i < sides; ++i) {
                const f32 a = kTwoPi * static_cast<f32>(i) / static_cast<f32>(sides);
                scene.vertices.push_back({{std::cos(a) * rTop, yMax, std::sin(a) * rTop},
                                          {0, 1, 0}, {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)},
                                          {1, 0, 0, 1}, {0.5f, 0.5f}});
            }
            for (u32 i = 0; i < sides; ++i) {
                scene.indices.push_back(centerIdx);
                scene.indices.push_back(centerIdx + 1u + ((i + 1u) % sides));
                scene.indices.push_back(centerIdx + 1u + i);
            }
        }

        const f32 maxR = std::max(rBottom, rTop);
        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(scene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds = {{-maxR, yMin, -maxR}, {maxR, yMax, maxR}};
        const u32 subIdx = static_cast<u32>(scene.submeshes.size());
        scene.submeshes.push_back(sub);
        return subIdx;
    }

    void addSubmeshInstance(u32 subIdx, u32 matIdx, const glm::mat4& model, f32 boundRadiusXZ, f32 yMin, f32 yMax,
                            bool castsShadow = true, u32 hlodClusterId = UINT32_MAX) {
        const glm::vec3 pos(model[3].x, model[3].y, model[3].z);
        SceneInstance inst{};
        inst.model = model;
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = {
            {pos.x - boundRadiusXZ, pos.y + yMin, pos.z - boundRadiusXZ},
            {pos.x + boundRadiusXZ, pos.y + yMax, pos.z + boundRadiusXZ}
        };
        inst.castsShadow = castsShadow;
        inst.useLightmap = false;
        inst.hlodClusterId = hlodClusterId;
        scene.instances.push_back(inst);
    }

    // Adds lightweight box collision hull around an instanced tree trunk or boulder
    void addCollisionBox(glm::vec3 minP, glm::vec3 maxP, SurfaceMaterial surf) {
        const f32 x0 = minP.x, y0 = minP.y, z0 = minP.z;
        const f32 x1 = maxP.x, y1 = maxP.y, z1 = maxP.z;
        auto q = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d) {
            scene.collisionTriangles.push_back({a, b, c, surf});
            scene.collisionTriangles.push_back({a, c, d, surf});
        };
        q({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0});
        q({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1});
        q({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0});
        q({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1});
        q({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0});
    }

    // Builds a walkable Mediterranean stucco house with terracotta roof & 2 opposite doorways (anti-camp rule!)
    void addMediterraneanHouse(glm::vec3 centerXZ,
                               f32 baseY,
                               f32 halfW,
                               f32 halfD,
                               f32 wallH,
                               bool doorAlongZ,
                               u32 wallMat,
                               u32 roofMat,
                               u32 trimMat,
                               MapManifest& manifest) {
        const u32 clusterId = static_cast<u32>(manifest.hlodClusters.size());
        const f32 x0 = centerXZ.x - halfW;
        const f32 x1 = centerXZ.x + halfW;
        const f32 z0 = centerXZ.z - halfD;
        const f32 z1 = centerXZ.z + halfD;
        const f32 t = 0.48f; // Wall thickness
        const f32 doorW = 2.6f;
        const f32 doorH = 2.8f;

        // Solid stone plinth foundation so houses never float on gentle slopes
        addBox({x0 - 0.15f, baseY - 2.2f, z0 - 0.15f}, {x1 + 0.15f, baseY + 0.06f, z1 + 0.15f},
               trimMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);

        if (doorAlongZ) {
            // Solid side walls (-X, +X)
            addBox({x0, baseY, z0}, {x0 + t, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x1 - t, baseY, z0}, {x1, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            // Front (+Z) & Back (-Z) walls with wide 2.6m centered doorways
            const f32 segW = std::max(0.6f, halfW - doorW * 0.5f);
            addBox({x0, baseY, z1 - t}, {x0 + segW, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x1 - segW, baseY, z1 - t}, {x1, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x0 + segW, baseY + doorH, z1 - t}, {x1 - segW, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);

            addBox({x0, baseY, z0}, {x0 + segW, baseY + wallH, z0 + t}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x1 - segW, baseY, z0}, {x1, baseY + wallH, z0 + t}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x0 + segW, baseY + doorH, z0}, {x1 - segW, baseY + wallH, z0 + t}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
        } else {
            // Solid front/back walls (-Z, +Z)
            addBox({x0, baseY, z0}, {x1, baseY + wallH, z0 + t}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x0, baseY, z1 - t}, {x1, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            // Left (-X) & Right (+X) walls with 2.6m centered doorways
            const f32 segD = std::max(0.6f, halfD - doorW * 0.5f);
            addBox({x0, baseY, z0}, {x0 + t, baseY + wallH, z0 + segD}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x0, baseY, z1 - segD}, {x0 + t, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x0, baseY + doorH, z0 + segD}, {x0 + t, baseY + wallH, z1 - segD}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);

            addBox({x1 - t, baseY, z0}, {x1, baseY + wallH, z0 + segD}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x1 - t, baseY, z1 - segD}, {x1, baseY + wallH, z1}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
            addBox({x1 - t, baseY + doorH, z0 + segD}, {x1, baseY + wallH, z1 - segD}, wallMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 3.0f);
        }

        // Stepped Mediterranean terracotta roof overhang (reads crisply from all distances)
        addBox({x0 - 0.45f, baseY + wallH, z0 - 0.45f}, {x1 + 0.45f, baseY + wallH + 0.55f, z1 + 0.45f},
               roofMat, SurfaceMaterial::Concrete, true, true, clusterId, false, 2.2f);
        addBox({x0 + 0.45f, baseY + wallH + 0.55f, z0 + 0.45f}, {x1 - 0.45f, baseY + wallH + 1.25f, z1 - 0.45f},
               roofMat, SurfaceMaterial::Concrete, false, true, clusterId, false, 2.2f);

        // Single merged HLOD proxy box for >95m rendering
        const glm::vec3 pMin{x0 - 0.45f, baseY - 0.5f, z0 - 0.45f};
        const glm::vec3 pMax{x1 + 0.45f, baseY + wallH + 1.25f, z1 + 0.45f};
        const u32 proxyIdx = addBox(pMin, pMax, wallMat, SurfaceMaterial::Concrete, false, true, clusterId, true, 4.0f);

        HlodCluster cl{};
        cl.bounds = {{pMin.x, pMin.y, pMin.z}, {pMax.x, pMax.y, pMax.z}};
        cl.proxyInstanceIndex = proxyIdx;
        manifest.hlodClusters.push_back(cl);
    }

    // Builds procedural Mediterranean tile textures (grass, sand, terracotta, water ripples, bark, foliage)
    i32 makeSurfaceTexture(u32 texSize, SurfaceMaterial type, glm::u8vec3 baseRgb, i32 grainAmp, bool roofTiles = false) {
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

                if (roofTiles) {
                    // Mediterranean barrel terracotta tiles
                    const f32 wave = std::sin(static_cast<f32>(x) / static_cast<f32>(texSize) * 6.2831853f * 8.0f);
                    mod += static_cast<i32>(wave * 20.0f);
                    if (y % 24 == 0 || y % 24 == 1) mod -= 28;
                    mod += static_cast<i32>(hash2(x / 16, y / 24) % 15u) - 7;
                } else if (type == SurfaceMaterial::Concrete) {
                    if (x == 0 || y == 0 || x == texSize / 2 || y == texSize / 2) mod -= 16;
                    mod += static_cast<i32>(hash2(x / 8, y / 8) % 17u) - 8;
                } else if (type == SurfaceMaterial::Metal) {
                    const f32 rib = std::sin(static_cast<f32>(x) / static_cast<f32>(texSize) * 6.2831853f * 6.0f);
                    mod += static_cast<i32>(rib * 16.0f);
                    if (y % 32 == 0) mod -= 12;
                } else if (type == SurfaceMaterial::Wood) {
                    const f32 grain = std::sin(static_cast<f32>(y) * 0.65f +
                                               static_cast<f32>(hash2(x / 4, y / 16) % 10u) * 0.4f);
                    mod += static_cast<i32>(grain * 14.0f);
                    if (y % 32 == 0 || y % 32 == 1) mod -= 26;
                } else if (type == SurfaceMaterial::Dirt) {
                    mod += static_cast<i32>(hash2(x / 4, y / 4) % 25u) - 12;
                    mod += static_cast<i32>(hash2(x / 12, y / 12) % 19u) - 9;
                }

                const size_t idx = (static_cast<size_t>(y) * texSize + x) * 4;
                img.pixels[idx + 0] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.r) + mod, 12, 248));
                img.pixels[idx + 1] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.g) + mod, 12, 248));
                img.pixels[idx + 2] = static_cast<u8>(std::clamp(static_cast<i32>(baseRgb.b) + mod, 12, 248));
                img.pixels[idx + 3] = 255;
            }
        }
        TextureLoader::generateRgba8Mips(img);
        scene.textures.push_back(std::move(img));
        return static_cast<i32>(scene.textures.size() - 1);
    }
};

} // namespace

f32 MapLoader::sampleArborRiverZ(f32 x) noexcept {
    return 20.0f + 9.0f * std::sin(x * 0.024f) + 3.5f * std::cos(x * 0.055f);
}

f32 MapLoader::sampleArborValeHeight(f32 x, f32 z) noexcept {
    // 1. Base rolling Mediterranean hills (gentle, walkable slopes)
    f32 h = 1.6f
          + 1.35f * std::sin(x * 0.028f + 0.4f) * std::cos(z * 0.026f)
          + 0.75f * std::cos(x * 0.055f - z * 0.048f);

    // 2. North Mountain Ridge (z < -62) rising dramatically toward NW Fort Sentinel & NE Bunker
    const f32 northRidge = smoothstepf(-52.0f, -112.0f, z);
    h += northRidge * 9.5f;

    // 3. Sky Ravine central mountain pass carve around x = 0, z in [-132, -66]
    {
        const f32 dx = std::abs(x);
        const f32 ravineW = 1.0f - smoothstepf(9.0f, 27.0f, dx);
        const f32 ravineZ = smoothstepf(-58.0f, -78.0f, z) * (1.0f - smoothstepf(-122.0f, -145.0f, z));
        h = glm::mix(h, 3.0f, ravineW * ravineZ * 0.88f);
    }

    // 4. Flatten & elevate signature POI plateaus cleanly so structures sit flush
    auto blendPlateau = [&](f32 px, f32 pz, f32 innerR, f32 outerR, f32 targetH) {
        const f32 d = std::hypot(x - px, z - pz);
        const f32 w = 1.0f - smoothstepf(innerR, outerR, d);
        h = glm::mix(h, targetH, w);
    };

    // Fort Sentinel summit plateau (NW peak)
    blendPlateau(-92.0f, -96.0f, 18.0f, 38.0f, 12.2f);
    // Redline Research Bunker terrace (NE hillside)
    blendPlateau(84.0f, -92.0f, 18.0f, 36.0f, 6.8f);
    // St. Aedric Monastery hilltop (Central-West)
    blendPlateau(-54.0f, -18.0f, 17.0f, 34.0f, 5.8f);
    // Vineyards / East Farmlands gentle terrace
    blendPlateau(86.0f, -12.0f, 22.0f, 44.0f, 3.1f);
    // Port Tempera flat coastal harbor basin (South-West/Center)
    blendPlateau(-32.0f, 92.0f, 32.0f, 54.0f, 0.95f);
    // Central-South Scenic Player Drop / Outlook Terrace
    blendPlateau(-18.0f, 52.0f, 10.0f, 24.0f, 2.2f);
    // Sapphire Beach resort sandy cove sloping gently into water
    {
        const f32 d = std::hypot(x - 88.0f, z - 94.0f);
        const f32 w = 1.0f - smoothstepf(22.0f, 44.0f, d);
        const f32 beachSlope = glm::mix(1.7f, -1.1f, smoothstepf(74.0f, 124.0f, z));
        h = glm::mix(h, beachSlope, w);
    }

    // 5. East-West River Valley carving across the entire island
    {
        const f32 rz = sampleArborRiverZ(x);
        const f32 distRiver = std::abs(z - rz);
        const f32 riverMask = 1.0f - smoothstepf(4.8f, 13.5f, distRiver);
        h = glm::mix(h, -1.75f, riverMask);
    }

    // 6. Island coastline taper into surrounding turquoise Mediterranean Sea
    const f32 edgeDist = std::max(std::abs(x), std::abs(z));
    const f32 coastFade = smoothstepf(126.0f, 156.0f, edgeDist);
    h = glm::mix(h, -3.2f, coastFade);

    return h;
}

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

    parseStringKey(jsonText, "lightmapPath", outManifest.lightmapPath);
    return true;
}

void MapLoader::populateDefaultUrbanManifest(MapManifest& outManifest) {
    outManifest.worldHalfExtent = kIslandHalfExtent;
    outManifest.riverBaseZ = 20.0f;

    // Scenic elevated central-south lookout facing North toward St. Aedric Monastery, River Bridges, and Sky Ravine
    const f32 spX = -18.0f;
    const f32 spZ = 52.0f;
    outManifest.playerSpawn = {spX, sampleArborValeHeight(spX, spZ) + 0.15f, spZ};
    outManifest.playerSpawnYaw = 0.0f; // Faces -Z (North across river toward Monastery & Mountain Ridge)

    // 7 Iconic Named POIs from the Arbor Vale Design Concept
    outManifest.pois = {
        {"PORT TEMPERA",         "PRT", {-32.0f, sampleArborValeHeight(-32.0f,  92.0f),  92.0f}, 38.0f, 3u},
        {"ST. AEDRIC MONASTERY", "MON", {-54.0f, sampleArborValeHeight(-54.0f, -18.0f), -18.0f}, 28.0f, 3u},
        {"FORT SENTINEL",        "FRT", {-92.0f, sampleArborValeHeight(-92.0f, -96.0f), -96.0f}, 30.0f, 3u},
        {"EAST VINEYARDS",       "VIN", { 86.0f, sampleArborValeHeight( 86.0f, -12.0f), -12.0f}, 34.0f, 2u},
        {"REDLINE BUNKER",       "BNK", { 84.0f, sampleArborValeHeight( 84.0f, -92.0f), -92.0f}, 28.0f, 3u},
        {"SAPPHIRE BEACH",       "BCH", { 88.0f, sampleArborValeHeight( 88.0f,  94.0f),  94.0f}, 32.0f, 2u},
        {"SKY RAVINE",           "RAV", {  0.0f, sampleArborValeHeight(  0.0f, -98.0f), -98.0f}, 26.0f, 2u},
    };

    auto groundPt = [](f32 x, f32 z, f32 yOff = 0.05f) -> glm::vec3 {
        return {x, sampleArborValeHeight(x, z) + yOff, z};
    };

    // 16 Battle Royale Combatant Spawns distributed across all 7 POIs + river bridge approaches
    outManifest.botSpawns = {
        groundPt(  0.0f,  36.0f), // Central Bridge South Approach (early sightline action!)
        groundPt(-36.0f,  74.0f), // Port Tempera North Plaza
        groundPt(-20.0f,  98.0f), // Port Tempera Harbor Alley
        groundPt(-48.0f,  96.0f), // Port Tempera Warehouse Row
        groundPt(-52.0f,  -4.0f), // St. Aedric Courtyard South
        groundPt(-44.0f, -26.0f), // St. Aedric Bell Tower Terrace
        groundPt(-86.0f, -86.0f), // Fort Sentinel Outer Courtyard
        groundPt(-98.0f, -102.0f),// Fort Sentinel Inner Keep
        groundPt(  0.0f, -88.0f), // Sky Ravine Gorge Floor
        groundPt( 76.0f, -86.0f), // Redline Bunker Apron
        groundPt( 92.0f, -96.0f), // Redline Bunker Dish Flank
        groundPt( 74.0f,  -6.0f), // Vineyards West Farmhouse
        groundPt( 96.0f, -22.0f), // Vineyards Windmill Ridge
        groundPt( 62.0f,  42.0f), // East Bridge South Road
        groundPt( 84.0f,  86.0f), // Sapphire Beach Cabanas
        groundPt(-62.0f,  44.0f), // West Bridge South Bank
    };

    // 24 Tactical Cover Nodes across bridges, monastery walls, harbor crates, bunker, vineyards & beach
    outManifest.coverNodes = {
        { groundPt( -3.0f,  32.0f), { 0.0f, 0.0f,  1.0f}, 1.25f }, // Central Bridge South Barrier
        { groundPt(  3.0f,   8.0f), { 0.0f, 0.0f, -1.0f}, 1.25f }, // Central Bridge North Barrier
        { groundPt(-62.0f,  34.0f), { 0.0f, 0.0f,  1.0f}, 1.25f }, // West Bridge South Barrier
        { groundPt( 62.0f,  34.0f), { 0.0f, 0.0f,  1.0f}, 1.25f }, // East Bridge South Barrier
        { groundPt(-26.0f,  84.0f), { 0.0f, 0.0f, -1.0f}, 1.30f }, // Port Tempera Alley Crates
        { groundPt(-42.0f,  94.0f), { 1.0f, 0.0f,  0.0f}, 1.30f }, // Port Tempera Dock Barriers
        { groundPt(-22.0f, 108.0f), { 0.0f, 0.0f, -1.0f}, 1.30f }, // Port Tempera Quay Wall
        { groundPt(-46.0f, -10.0f), { 0.6f, 0.0f,  0.8f}, 1.25f }, // St. Aedric Cloister Wall
        { groundPt(-60.0f, -22.0f), { 0.8f, 0.0f,  0.6f}, 1.25f }, // St. Aedric Chapel Column
        { groundPt(-84.0f, -88.0f), { 0.7f, 0.0f,  0.7f}, 1.35f }, // Fort Sentinel Rampart Wall
        { groundPt(-96.0f, -92.0f), { 0.7f, 0.0f,  0.7f}, 1.35f }, // Fort Sentinel Keep Entry
        { groundPt( -5.0f, -92.0f), { 0.0f, 0.0f,  1.0f}, 1.35f }, // Sky Ravine Cable Car Cover
        { groundPt(  6.0f, -102.0f),{ 0.0f, 0.0f,  1.0f}, 1.35f }, // Sky Ravine Boulder
        { groundPt( 76.0f, -84.0f), {-0.7f, 0.0f,  0.7f}, 1.30f }, // Redline Bunker Concrete Berm
        { groundPt( 88.0f, -98.0f), {-0.7f, 0.0f,  0.7f}, 1.30f }, // Redline Bunker Entrance
        { groundPt( 76.0f, -16.0f), {-1.0f, 0.0f,  0.0f}, 1.20f }, // Vineyard Stone Wall West
        { groundPt( 94.0f,  -6.0f), {-0.6f, 0.0f,  0.8f}, 1.20f }, // Vineyard Olive Row
        { groundPt( 82.0f,  86.0f), {-0.6f, 0.0f, -0.8f}, 1.25f }, // Sapphire Beach Cabana
        { groundPt( 96.0f, 100.0f), {-0.8f, 0.0f, -0.6f}, 1.30f }, // Sapphire Beach Shipwreck
        { groundPt(-14.0f, -24.0f), { 0.0f, 0.0f,  1.0f}, 1.25f }, // Central Plateau Rock Clump
        { groundPt( 24.0f, -28.0f), {-0.7f, 0.0f,  0.7f}, 1.25f }, // Central Forest Cover Clump
        { groundPt( 22.0f,  58.0f), {-0.7f, 0.0f, -0.7f}, 1.25f }, // South Meadow Cover Clump
        { groundPt(-68.0f,  58.0f), { 0.7f, 0.0f, -0.7f}, 1.25f }, // West Coast Road Clump
        { groundPt(  0.0f, -48.0f), { 0.0f, 0.0f,  1.0f}, 1.25f }, // North Approach Boulder
    };

    // 24 Interconnected Patrol & Zone-Rotation Waypoints across Arbor Vale
    outManifest.patrolWaypoints = {
        groundPt(  0.0f,  36.0f), // Central Bridge South
        groundPt(  0.0f,   4.0f), // Central Bridge North
        groundPt(  0.0f, -32.0f), // Central Crossroads
        groundPt(  0.0f, -68.0f), // Sky Ravine Entrance
        groundPt(  0.0f, -98.0f), // Sky Ravine Gorge
        groundPt(-34.0f,  66.0f), // Port Tempera Gate
        groundPt(-32.0f,  94.0f), // Port Tempera Plaza
        groundPt(-16.0f, 108.0f), // Port Tempera Pier
        groundPt(-62.0f,  40.0f), // West Bridge South
        groundPt(-62.0f,   2.0f), // West Bridge North
        groundPt(-52.0f, -18.0f), // St. Aedric Courtyard
        groundPt(-76.0f, -58.0f), // Monastery -> Fort Trail
        groundPt(-90.0f, -94.0f), // Fort Sentinel Courtyard
        groundPt( 62.0f,  42.0f), // East Bridge South
        groundPt( 62.0f,   0.0f), // East Bridge North
        groundPt( 84.0f, -12.0f), // East Vineyards Plaza
        groundPt( 84.0f, -52.0f), // Vineyards -> Bunker Trail
        groundPt( 84.0f, -88.0f), // Redline Bunker Courtyard
        groundPt( 44.0f, -88.0f), // Bunker -> Ravine Ridge
        groundPt( 34.0f,  66.0f), // South Road -> Beach
        groundPt( 84.0f,  88.0f), // Sapphire Beach Cove
        groundPt(-18.0f,  52.0f), // South Lookout
        groundPt( 28.0f, -16.0f), // Central Forest Meadow
        groundPt(-26.0f, -52.0f), // North-West Meadow
    };

    // 24 Tiered Loot Caches & 4 Recon Beacon Contracts across POIs + spawn outlook
    outManifest.lootSpawns = {
        // Immediate nearby starter gear near player spawn so first 10 seconds feel rewarding
        { groundPt(-14.5f,  46.5f, 0.35f), LootType::ArmorPlate,  1u },
        { groundPt(-21.5f,  45.0f, 0.35f), LootType::AmmoCache,   1u },
        { groundPt( -6.5f,  34.5f, 0.35f), LootType::ReconBeacon, 2u }, // Visible right by Central Bridge!

        // Port Tempera (High-Tier Harbor Loot)
        { groundPt(-32.0f,  92.0f, 0.35f), LootType::ArmorPlate,  3u },
        { groundPt(-44.0f, 102.0f, 0.35f), LootType::AmmoCache,   3u },
        { groundPt(-14.0f, 102.0f, 0.35f), LootType::MedKit,      2u },

        // St. Aedric Monastery (High-Tier Hilltop)
        { groundPt(-54.0f, -18.0f, 0.35f), LootType::ArmorPlate,  3u },
        { groundPt(-47.0f, -14.0f, 0.35f), LootType::ReconBeacon, 3u },
        { groundPt(-60.0f, -24.0f, 0.35f), LootType::AmmoCache,   2u },

        // Fort Sentinel (Peak Fortress)
        { groundPt(-92.0f, -96.0f, 0.35f), LootType::ArmorPlate,  3u },
        { groundPt(-84.0f, -90.0f, 0.35f), LootType::MedKit,      3u },
        { groundPt(-98.0f, -88.0f, 0.35f), LootType::AmmoCache,   3u },

        // Redline Research Bunker (High-Tier Underground/Hillside)
        { groundPt( 84.0f, -92.0f, 0.35f), LootType::ArmorPlate,  3u },
        { groundPt( 78.0f, -86.0f, 0.35f), LootType::ReconBeacon, 3u },
        { groundPt( 90.0f, -96.0f, 0.35f), LootType::AmmoCache,   3u },

        // East Vineyards
        { groundPt( 84.0f, -10.0f, 0.35f), LootType::ArmorPlate,  2u },
        { groundPt( 96.0f, -22.0f, 0.35f), LootType::MedKit,      2u },
        { groundPt( 72.0f,  -4.0f, 0.35f), LootType::AmmoCache,   2u },

        // Sapphire Beach
        { groundPt( 86.0f,  90.0f, 0.35f), LootType::ArmorPlate,  2u },
        { groundPt( 98.0f,  98.0f, 0.35f), LootType::MedKit,      2u },

        // Sky Ravine & Central Plateau Risk-Reward Caches
        { groundPt(  0.0f, -98.0f, 0.35f), LootType::ArmorPlate,  3u },
        { groundPt(  3.5f, -94.0f, 0.35f), LootType::AmmoCache,   2u },
        { groundPt( 18.0f, -24.0f, 0.35f), LootType::ReconBeacon, 2u },
        { groundPt(-62.0f,   4.0f, 0.35f), LootType::MedKit,      2u },
    };
}

void MapLoader::buildArborValeIsland(const PlatformServices& platform,
                                     bool astcSupported,
                                     i32 lightmapTexIdx,
                                     LoadedSceneData& outScene,
                                     MapManifest& outManifest) {
    outScene.loadedMapName = "ARBOR_VALE_BR";
    MapBuilder b{outScene, lightmapTexIdx};

    // Load real Poly Haven CC0 photoscanned PBR sets (diffuse, normal GL, ARM) for crisp micro-detail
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

    const i32 fbAsphalt  = pbrAsphalt.loaded  ? pbrAsphalt.albedo  : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {66, 68, 72}, 12);
    const i32 fbConcrete = pbrConcrete.loaded ? pbrConcrete.albedo : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {178, 172, 160}, 10);
    const i32 fbBrick    = pbrBrick.loaded    ? pbrBrick.albedo    : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {176, 148, 126}, 12);
    const i32 fbMetal    = pbrMetal.loaded    ? pbrMetal.albedo    : b.makeSurfaceTexture(128, SurfaceMaterial::Metal, {96, 102, 108}, 10);

    // Mediterranean biome & architectural procedural textures paired with Poly Haven normal/ARM detail
    const i32 grassTex      = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     {114, 132,  76}, 16); // #72844C Mediterranean meadow
    const i32 sandTex       = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     {222, 198, 152}, 10); // #DEC698 Sapphire Beach sand
    const i32 vineyardTex   = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     {134, 114,  82}, 15); // Terraced olive earth
    const i32 terracottaTex = b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {184,  86,  40}, 12, true); // #B85628 barrel tiles
    const i32 woodTex       = b.makeSurfaceTexture(128, SurfaceMaterial::Wood,     {148, 110,  72}, 11);
    const i32 cypressTex    = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     { 52,  82,  38}, 14); // #345226 Cypress foliage
    const i32 oliveTex      = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     { 88, 108,  66}, 14); // #586C42 Olive foliage

    // Mediterranean Art Direction PBR Material Palette
    const u32 matGrass       = b.addMaterial({0.95f, 0.98f, 0.88f, 1.0f}, 0.01f, 0.94f, grassTex,      pbrAsphalt.normal);
    const u32 matSand        = b.addMaterial({0.98f, 0.95f, 0.88f, 1.0f}, 0.01f, 0.92f, sandTex,       pbrAsphalt.normal);
    const u32 matVineyard    = b.addMaterial({0.96f, 0.92f, 0.84f, 1.0f}, 0.01f, 0.95f, vineyardTex,   pbrAsphalt.normal);
    const u32 matMountain    = b.addMaterial({0.78f, 0.75f, 0.69f, 1.0f}, 0.02f, pbrConcrete.mr >= 0 ? 1.0f : 0.90f,
                                             fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matAsphalt     = b.addMaterial({0.84f, 0.85f, 0.88f, 1.0f}, 0.02f, pbrAsphalt.mr >= 0 ? 1.0f : 0.88f,
                                             fbAsphalt, pbrAsphalt.normal, pbrAsphalt.mr, pbrAsphalt.ao);
    const u32 matStuccoWhite = b.addMaterial({0.95f, 0.92f, 0.85f, 1.0f}, 0.01f, pbrConcrete.mr >= 0 ? 0.95f : 0.86f,
                                             fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matStuccoOchre = b.addMaterial({0.96f, 0.82f, 0.64f, 1.0f}, 0.01f, pbrConcrete.mr >= 0 ? 0.95f : 0.86f,
                                             fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matLimestone   = b.addMaterial({0.90f, 0.85f, 0.76f, 1.0f}, 0.02f, pbrBrick.mr >= 0 ? 1.0f : 0.88f,
                                             fbBrick, pbrBrick.normal, pbrBrick.mr, pbrBrick.ao);
    const u32 matTerracotta  = b.addMaterial({0.98f, 0.88f, 0.82f, 1.0f}, 0.02f, 0.78f, terracottaTex, pbrBrick.normal);
    const u32 matBunkerConc  = b.addMaterial({0.72f, 0.75f, 0.76f, 1.0f}, 0.04f, pbrConcrete.mr >= 0 ? 1.0f : 0.84f,
                                             fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 matMetalRust   = b.addMaterial({0.86f, 0.56f, 0.42f, 1.0f}, pbrMetal.mr >= 0 ? 0.92f : 0.72f, pbrMetal.mr >= 0 ? 0.92f : 0.48f,
                                             fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matMetalDark   = b.addMaterial({0.58f, 0.62f, 0.60f, 1.0f}, pbrMetal.mr >= 0 ? 0.96f : 0.82f, pbrMetal.mr >= 0 ? 0.80f : 0.36f,
                                             fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const i32 canvasTex     = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt,     { 86,  96,  64}, 10); // Olive-drab military canvas
    const i32 paintedSteelT = b.makeSurfaceTexture(128, SurfaceMaterial::Metal,    { 54, 108, 128},  9); // Painted coastal industrial steel

    const u32 matWood        = b.addMaterial({0.95f, 0.90f, 0.82f, 1.0f}, 0.02f, 0.84f, woodTex,       pbrConcrete.normal);
    const u32 matBark        = b.addMaterial({0.52f, 0.40f, 0.30f, 1.0f}, 0.01f, 0.94f, woodTex,       pbrConcrete.normal);
    const u32 matCypress     = b.addMaterial({0.86f, 0.95f, 0.82f, 1.0f}, 0.01f, 0.92f, cypressTex);
    const u32 matOlive       = b.addMaterial({0.90f, 0.96f, 0.84f, 1.0f}, 0.01f, 0.90f, oliveTex);
    const u32 matBrickWalk   = b.addMaterial({0.86f, 0.56f, 0.46f, 1.0f}, 0.02f, pbrBrick.mr >= 0 ? 0.95f : 0.86f,
                                             fbBrick, pbrBrick.normal, pbrBrick.mr, pbrBrick.ao);
    const u32 matCorrugated  = b.addMaterial({0.76f, 0.80f, 0.83f, 1.0f}, pbrMetal.mr >= 0 ? 0.92f : 0.78f, pbrMetal.mr >= 0 ? 0.86f : 0.42f,
                                             fbMetal, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matCanvasTent  = b.addMaterial({0.88f, 0.92f, 0.82f, 1.0f}, 0.01f, 0.92f, canvasTex, pbrConcrete.normal, -1, -1, {0.0f, 0.0f, 0.0f}, 1.0f, false, 3u, 0.85f);
    const u32 matPaintedSteel= b.addMaterial({0.84f, 0.92f, 0.96f, 1.0f}, pbrMetal.mr >= 0 ? 0.88f : 0.68f, pbrMetal.mr >= 0 ? 0.84f : 0.40f,
                                             paintedSteelT, pbrMetal.normal, pbrMetal.mr, pbrMetal.ao);
    const u32 matWater       = b.addMaterial({0.07f, 0.46f, 0.58f, 1.0f}, 0.04f, 0.08f, -1, pbrAsphalt.normal, -1, -1, {0.0f, 0.0f, 0.0f}, 1.0f, false, 6u, 0.0f);
    const u32 matBeaconWarm  = b.addMaterial({1.00f, 0.90f, 0.68f, 1.0f}, 0.0f,  0.18f, -1, -1, -1, -1, {1.00f, 0.78f, 0.38f}, 7.0f);
    const u32 matBeaconCyan  = b.addMaterial({0.42f, 0.92f, 1.00f, 1.0f}, 0.0f,  0.18f, -1, -1, -1, -1, {0.22f, 0.82f, 1.00f}, 6.0f);

    // -------------------------------------------------------------------------
    // 1. Chunked 320m x 320m Mediterranean Island Heightfield Terrain (8 x 8 chunks)
    //    Each 40m x 40m chunk frustum-culls cleanly in SpatialCuller!
    // -------------------------------------------------------------------------
    {
        constexpr i32 kChunks = 8;
        constexpr i32 kCellsPerChunk = 10;
        constexpr f32 kChunkSize = (kIslandHalfExtent * 2.0f) / static_cast<f32>(kChunks);
        constexpr f32 kStep = kChunkSize / static_cast<f32>(kCellsPerChunk);

        for (i32 cz = 0; cz < kChunks; ++cz) {
            for (i32 cx = 0; cx < kChunks; ++cx) {
                const f32 xStart = -kIslandHalfExtent + static_cast<f32>(cx) * kChunkSize;
                const f32 zStart = -kIslandHalfExtent + static_cast<f32>(cz) * kChunkSize;
                const f32 midX = xStart + kChunkSize * 0.5f;
                const f32 midZ = zStart + kChunkSize * 0.5f;

                // Choose biome surface material for this 40m x 40m chunk
                u32 chunkMat = matGrass;
                SurfaceMaterial chunkSurf = SurfaceMaterial::Dirt;
                if (midZ < -64.0f) {
                    chunkMat = matMountain;
                    chunkSurf = SurfaceMaterial::Concrete;
                } else if (midX > 38.0f && midZ > 54.0f) {
                    chunkMat = matSand;
                    chunkSurf = SurfaceMaterial::Dirt;
                } else if (midX < 24.0f && midZ > 64.0f) {
                    chunkMat = matLimestone;
                    chunkSurf = SurfaceMaterial::Concrete;
                } else if (midX > 46.0f && midZ >= -58.0f && midZ <= 48.0f) {
                    chunkMat = matVineyard;
                    chunkSurf = SurfaceMaterial::Dirt;
                }

                const u32 baseVert = static_cast<u32>(outScene.vertices.size());
                const u32 firstIndex = static_cast<u32>(outScene.indices.size());
                AABB cb{{xStart, 1e9f, zStart}, {xStart + kChunkSize, -1e9f, zStart + kChunkSize}};

                for (i32 j = 0; j <= kCellsPerChunk; ++j) {
                    const f32 wz = zStart + static_cast<f32>(j) * kStep;
                    for (i32 i = 0; i <= kCellsPerChunk; ++i) {
                        const f32 wx = xStart + static_cast<f32>(i) * kStep;
                        const f32 wy = sampleArborValeHeight(wx, wz);
                        cb.min[1] = std::min(cb.min[1], wy);
                        cb.max[1] = std::max(cb.max[1], wy);

                        const f32 hL = sampleArborValeHeight(wx - 1.2f, wz);
                        const f32 hR = sampleArborValeHeight(wx + 1.2f, wz);
                        const f32 hD = sampleArborValeHeight(wx, wz - 1.2f);
                        const f32 hU = sampleArborValeHeight(wx, wz + 1.2f);
                        const glm::vec3 nrm = glm::normalize(glm::vec3(hL - hR, 2.4f, hD - hU));
                        const glm::vec3 tan = glm::normalize(glm::vec3(2.4f, hR - hL, 0.0f));

                        outScene.vertices.push_back({
                            {wx, wy, wz},
                            nrm,
                            {wx * 0.18f, wz * 0.18f},
                            {tan, 1.0f},
                            MapBuilder::islandLmUv({wx, wy, wz})
                        });
                    }
                }

                const u32 stride = static_cast<u32>(kCellsPerChunk + 1);
                for (i32 j = 0; j < kCellsPerChunk; ++j) {
                    for (i32 i = 0; i < kCellsPerChunk; ++i) {
                        const u32 v00 = static_cast<u32>(j) * stride + static_cast<u32>(i);
                        const u32 v10 = v00 + 1u;
                        const u32 v01 = v00 + stride;
                        const u32 v11 = v01 + 1u;

                        // CCW facing +Y
                        outScene.indices.push_back(v00);
                        outScene.indices.push_back(v01);
                        outScene.indices.push_back(v11);
                        outScene.indices.push_back(v00);
                        outScene.indices.push_back(v11);
                        outScene.indices.push_back(v10);

                        const glm::vec3 p00 = outScene.vertices[baseVert + v00].pos;
                        const glm::vec3 p10 = outScene.vertices[baseVert + v10].pos;
                        const glm::vec3 p01 = outScene.vertices[baseVert + v01].pos;
                        const glm::vec3 p11 = outScene.vertices[baseVert + v11].pos;
                        outScene.collisionTriangles.push_back({p00, p01, p11, chunkSurf});
                        outScene.collisionTriangles.push_back({p00, p11, p10, chunkSurf});
                    }
                }

                MeshSubmesh sub{};
                sub.firstIndex = firstIndex;
                sub.indexCount = static_cast<u32>(outScene.indices.size()) - firstIndex;
                sub.vertexOffset = static_cast<i32>(baseVert);
                sub.materialIndex = chunkMat;
                sub.localBounds = cb;
                const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
                outScene.submeshes.push_back(sub);

                SceneInstance inst{};
                inst.model = glm::mat4(1.0f);
                inst.submeshIndex = subIdx;
                inst.materialIndex = chunkMat;
                inst.worldBounds = cb;
                inst.castsShadow = false; // Terrain receives shadows without self-shadow acne
                inst.useLightmap = false;
                outScene.instances.push_back(inst);
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. Surrounding Mediterranean Turquoise Sea + East-West River Ribbon
    // -------------------------------------------------------------------------
    // Vast shimmering turquoise sea horizon (920m x 920m)
    b.addBox({-460.0f, -2.0f, -460.0f}, {460.0f, -1.55f, 460.0f},
             matWater, SurfaceMaterial::Dirt, false, false, UINT32_MAX, false, 14.0f);

    // East-West River Water Ribbon following sampleArborRiverZ(x)
    for (i32 seg = -15; seg < 15; ++seg) {
        const f32 x0 = static_cast<f32>(seg) * 10.0f;
        const f32 x1 = x0 + 10.2f;
        const f32 rz = sampleArborRiverZ((x0 + x1) * 0.5f);
        b.addBox({x0, -0.85f, rz - 7.5f}, {x1, -0.62f, rz + 7.5f},
                 matWater, SurfaceMaterial::Dirt, false, false, UINT32_MAX, false, 6.0f);
    }

    // -------------------------------------------------------------------------
    // 3. Three Tactical River Bridges (West Stone, Center Highway, East Vineyard)
    //    Each bridge has flanking parapets + walkable approach ramps!
    // -------------------------------------------------------------------------
    auto buildRiverBridge = [&](f32 bx, f32 halfW, u32 deckMat, u32 railMat) {
        const f32 rz = sampleArborRiverZ(bx);
        const f32 deckY = 1.65f;
        const f32 zNorth = rz - 11.0f;
        const f32 zSouth = rz + 11.0f;
        const f32 hNorth = sampleArborValeHeight(bx, zNorth - 7.5f);
        const f32 hSouth = sampleArborValeHeight(bx, zSouth + 7.5f);

        // Main bridge deck
        b.addBox({bx - halfW, deckY - 0.55f, zNorth}, {bx + halfW, deckY, zSouth},
                 deckMat, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
        // Bridge piers into riverbed
        b.addBox({bx - halfW + 0.4f, -2.8f, rz - 6.0f}, {bx - halfW + 1.6f, deckY - 0.55f, rz - 4.4f},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx + halfW - 1.6f, -2.8f, rz - 6.0f}, {bx + halfW - 0.4f, deckY - 0.55f, rz - 4.4f},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx - halfW + 0.4f, -2.8f, rz + 4.4f}, {bx - halfW + 1.6f, deckY - 0.55f, rz + 6.0f},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx + halfW - 1.6f, -2.8f, rz + 4.4f}, {bx + halfW - 0.4f, deckY - 0.55f, rz + 6.0f},
                 railMat, SurfaceMaterial::Concrete, true, true);

        // Waist-high stone/concrete side parapets (with mid-gaps for tactical vaulting/flanks)
        b.addBox({bx - halfW, deckY, zNorth}, {bx - halfW + 0.45f, deckY + 1.05f, rz - 2.0f},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx - halfW, deckY, rz + 2.0f}, {bx - halfW + 0.45f, deckY + 1.05f, zSouth},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx + halfW - 0.45f, deckY, zNorth}, {bx + halfW, deckY + 1.05f, rz - 2.0f},
                 railMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({bx + halfW - 0.45f, deckY, rz + 2.0f}, {bx + halfW, deckY + 1.05f, zSouth},
                 railMat, SurfaceMaterial::Concrete, true, true);

        // Smooth walkable approach ramps connecting ground to bridge deck
        b.addRampZ(bx - halfW, bx + halfW, zSouth + 7.5f, zSouth, std::min(hSouth - 0.35f, deckY - 0.25f), deckY, deckMat, SurfaceMaterial::Concrete);
        b.addRampZ(bx - halfW, bx + halfW, zNorth - 7.5f, zNorth, std::min(hNorth - 0.35f, deckY - 0.25f), deckY, deckMat, SurfaceMaterial::Concrete);
    };

    buildRiverBridge(-62.0f, 3.8f, matLimestone, matLimestone); // West Stone Arch Bridge -> St. Aedric
    buildRiverBridge(  0.0f, 4.6f, matAsphalt,   matBunkerConc); // Center Highway Bridge -> Main Spine
    buildRiverBridge( 62.0f, 3.6f, matWood,      matLimestone); // East Timber/Stone Bridge -> Vineyards

    // -------------------------------------------------------------------------
    // 4. POI 1: PORT TEMPERA (South Harbor City, (-32, +92))
    //    Coastal docks, townhouses, warehouses, helipad, cargo crane, and
    //    the 30m LEANING CLOCKTOWER LIGHTHOUSE (island's tallest skyline landmark!)
    // -------------------------------------------------------------------------
    {
        const f32 baseY = 0.95f;
        // Paved harbor stone quay plaza & extending pier over water
        b.addBox({-60.0f, baseY - 0.3f, 74.0f}, {  6.0f, baseY + 0.04f, 118.0f}, matAsphalt, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 4.2f);
        b.addBox({-28.0f, baseY - 1.8f, 118.0f}, {-10.0f, baseY + 0.04f, 140.0f}, matLimestone, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.2f);

        // Dense Mediterranean harbor townhouses & 2-exit CQB warehouses
        b.addMediterraneanHouse({-48.0f, 0.0f,  84.0f}, baseY, 5.5f, 4.5f, 4.8f, true,  matStuccoWhite, matTerracotta, matLimestone, outManifest);
        b.addMediterraneanHouse({-32.0f, 0.0f,  82.0f}, baseY, 5.2f, 4.2f, 5.4f, false, matStuccoOchre, matTerracotta, matLimestone, outManifest);
        b.addMediterraneanHouse({-16.0f, 0.0f,  84.0f}, baseY, 5.5f, 4.4f, 4.6f, true,  matStuccoWhite, matTerracotta, matLimestone, outManifest);
        b.addMediterraneanHouse({-50.0f, 0.0f, 102.0f}, baseY, 6.2f, 5.0f, 5.6f, false, matBunkerConc,  matMetalRust,  matLimestone, outManifest); // Harbor Warehouse
        b.addMediterraneanHouse({-34.0f, 0.0f, 104.0f}, baseY, 4.8f, 4.2f, 4.6f, true,  matStuccoOchre, matTerracotta, matLimestone, outManifest);

        // Coastal Helipad with glowing perimeter beacons
        b.addBox({ -8.0f, baseY, 96.0f}, {  4.0f, baseY + 0.18f, 108.0f}, matBunkerConc, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 3.0f);
        b.addBox({ -4.5f, baseY + 0.19f, 99.0f}, { -3.5f, baseY + 0.22f, 105.0f}, matBeaconWarm, SurfaceMaterial::Concrete, false, false);
        b.addBox({  0.5f, baseY + 0.19f, 99.0f}, {  1.5f, baseY + 0.22f, 105.0f}, matBeaconWarm, SurfaceMaterial::Concrete, false, false);
        b.addBox({ -3.5f, baseY + 0.19f, 101.6f},{  0.5f, baseY + 0.22f, 102.4f}, matBeaconWarm, SurfaceMaterial::Concrete, false, false);

        // Tall Red-Rust Harbor Cargo Crane
        b.addBox({-44.0f, baseY, 114.0f}, {-42.6f, baseY + 15.5f, 115.4f}, matMetalRust, SurfaceMaterial::Metal, true, true);
        b.addBox({-37.0f, baseY, 114.0f}, {-35.6f, baseY + 15.5f, 115.4f}, matMetalRust, SurfaceMaterial::Metal, true, true);
        b.addBox({-45.5f, baseY + 14.4f, 113.2f}, {-34.0f, baseY + 16.0f, 116.2f}, matMetalRust, SurfaceMaterial::Metal, true, true);
        b.addBox({-42.0f, baseY + 15.2f, 114.0f}, {-24.0f, baseY + 16.4f, 115.4f}, matMetalRust, SurfaceMaterial::Metal, false, true);

        // Coastal Rebirth-style Brick Promenade Walkway, Olive-Drab Canvas Command Tent,
        // Corrugated Metal Supply Shed, Painted Industrial Steel Containers & Wooden Supply Crates
        b.addBox({-44.0f, baseY + 0.03f, 92.0f}, {-8.0f, baseY + 0.11f, 96.5f},
                 matBrickWalk, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 2.2f);
        // Olive-drab military canvas tent (open sides for tactical sightlines + interior shade)
        b.addBox({-23.5f, baseY, 97.5f}, {-23.2f, baseY + 2.8f, 97.8f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({-15.8f, baseY, 97.5f}, {-15.5f, baseY + 2.8f, 97.8f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({-23.5f, baseY, 104.2f}, {-23.2f, baseY + 2.8f, 104.5f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({-15.8f, baseY, 104.2f}, {-15.5f, baseY + 2.8f, 104.5f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({-23.8f, baseY + 2.65f, 97.2f}, {-15.2f, baseY + 3.05f, 104.8f},
                 matCanvasTent, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 2.0f);
        // Corrugated metal coastal shed & painted industrial steel shipping container
        b.addBox({-12.5f, baseY, 108.5f}, {-4.5f, baseY + 3.1f, 113.0f},
                 matCorrugated, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.0f);
        b.addBox({-34.0f, baseY, 109.0f}, {-26.5f, baseY + 2.85f, 112.2f},
                 matPaintedSteel, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 2.4f);
        // Stacked wooden tactical supply crates for waist-high cover
        b.addBox({-25.5f, baseY, 94.0f}, {-24.1f, baseY + 1.15f, 95.4f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.4f);
        b.addBox({-24.0f, baseY, 94.3f}, {-22.8f, baseY + 1.00f, 95.5f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.4f);
        b.addBox({-25.2f, baseY + 1.15f, 94.2f}, {-24.1f, baseY + 2.10f, 95.3f}, matWood, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.4f);

        // SIGNATURE LANDMARK: 30m Leaning Clocktower Lighthouse on the Pier!
        b.addOrientedBox({-19.0f, baseY + 13.5f, 131.0f}, {2.6f, 13.8f, 2.6f}, {0.0f, 0.0f, 0.055f},
                         matStuccoWhite, SurfaceMaterial::Concrete, true, true);
        b.addOrientedBox({-19.8f, baseY + 27.6f, 131.0f}, {3.1f, 0.7f, 3.1f}, {0.0f, 0.0f, 0.055f},
                         matTerracotta, SurfaceMaterial::Concrete, false, true);
        b.addOrientedBox({-20.0f, baseY + 29.4f, 131.0f}, {1.8f, 1.4f, 1.8f}, {0.0f, 0.0f, 0.055f},
                         matBeaconWarm, SurfaceMaterial::Metal, false, false); // Glowing lantern visible across the island!
        b.addOrientedBox({-20.1f, baseY + 31.4f, 131.0f}, {2.1f, 1.1f, 2.1f}, {0.0f, 0.0f, 0.055f},
                         matTerracotta, SurfaceMaterial::Concrete, false, true);
    }

    // -------------------------------------------------------------------------
    // 5. POI 2: ST. AEDRIC MONASTERY (Central-West Hilltop, (-54, -18))
    //    Limestone cloister courtyard, open-sightline chapel hall, and 24m BELL TOWER
    // -------------------------------------------------------------------------
    {
        const f32 baseY = 5.8f;
        // Flagstone courtyard terrace
        b.addBox({-70.0f, baseY - 1.5f, -34.0f}, {-38.0f, baseY + 0.05f, -2.0f}, matLimestone, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.4f);

        // Low waist-high courtyard perimeter parapet walls with wide entrances on N/S/E/W
        b.addBox({-70.0f, baseY,  -3.2f}, {-58.0f, baseY + 1.35f,  -2.2f}, matLimestone, SurfaceMaterial::Concrete, true, true);
        b.addBox({-50.0f, baseY,  -3.2f}, {-38.0f, baseY + 1.35f,  -2.2f}, matLimestone, SurfaceMaterial::Concrete, true, true);
        b.addBox({-39.0f, baseY, -34.0f}, {-38.0f, baseY + 1.35f, -22.0f}, matLimestone, SurfaceMaterial::Concrete, true, true);
        b.addBox({-39.0f, baseY, -14.0f}, {-38.0f, baseY + 1.35f,  -2.2f}, matLimestone, SurfaceMaterial::Concrete, true, true);

        // Walkable Open-Sightline Monastery Chapel (two wide opposite portals)
        b.addMediterraneanHouse({-56.0f, 0.0f, -21.0f}, baseY, 7.2f, 5.2f, 5.6f, false,
                                matLimestone, matTerracotta, matStuccoWhite, outManifest);

        // Courtyard stone colonnade pillars
        for (i32 p = 0; p < 4; ++p) {
            const f32 px = -64.0f + static_cast<f32>(p) * 6.5f;
            b.addBox({px - 0.55f, baseY, -9.5f}, {px + 0.55f, baseY + 3.8f, -8.4f}, matStuccoWhite, SurfaceMaterial::Concrete, true, true);
        }

        // SIGNATURE LANDMARK: 24m St. Aedric Limestone Bell Tower overlooking the central valley
        b.addBox({-46.5f, baseY - 1.0f, -26.5f}, {-41.5f, baseY + 19.5f, -21.5f}, matLimestone, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
        // Open belfry arches at top
        b.addBox({-46.5f, baseY + 19.5f, -26.5f}, {-45.4f, baseY + 23.2f, -25.4f}, matStuccoWhite, SurfaceMaterial::Concrete, false, true);
        b.addBox({-42.6f, baseY + 19.5f, -26.5f}, {-41.5f, baseY + 23.2f, -25.4f}, matStuccoWhite, SurfaceMaterial::Concrete, false, true);
        b.addBox({-46.5f, baseY + 19.5f, -22.6f}, {-45.4f, baseY + 23.2f, -21.5f}, matStuccoWhite, SurfaceMaterial::Concrete, false, true);
        b.addBox({-42.6f, baseY + 19.5f, -22.6f}, {-41.5f, baseY + 23.2f, -21.5f}, matStuccoWhite, SurfaceMaterial::Concrete, false, true);
        b.addBox({-47.0f, baseY + 23.2f, -27.0f}, {-41.0f, baseY + 24.8f, -21.0f}, matTerracotta, SurfaceMaterial::Concrete, false, true);
        b.addBox({-44.6f, baseY + 20.6f, -24.6f}, {-43.4f, baseY + 22.0f, -23.4f}, matBeaconWarm, SurfaceMaterial::Metal, false, false);
    }

    // -------------------------------------------------------------------------
    // 6. POI 3: FORT SENTINEL (North-West Peak, (-92, -96))
    //    Ruined stone fortress with outer ramparts, stone ramps, inner keep,
    //    and 22m COLLAPSED WATCHTOWER landmark
    // -------------------------------------------------------------------------
    {
        const f32 baseY = 12.2f;
        // Fortress summit flagstone yard
        b.addBox({-109.0f, baseY - 2.0f, -113.0f}, {-75.0f, baseY + 0.05f, -79.0f}, matLimestone, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.6f);

        // Outer ramparts (walkable 3.2m high walls with exposed crenellated parapets + wide South & East breaches)
        b.addBox({-109.0f, baseY, -113.0f}, {-75.0f, baseY + 3.2f, -109.2f}, matLimestone, SurfaceMaterial::Concrete, true, true); // North curtain
        b.addBox({-109.0f, baseY, -109.2f}, {-105.2f, baseY + 3.2f, -79.0f}, matLimestone, SurfaceMaterial::Concrete, true, true); // West curtain
        b.addBox({-109.0f, baseY,  -82.8f}, {-95.0f, baseY + 3.2f,  -79.0f}, matLimestone, SurfaceMaterial::Concrete, true, true); // South-West curtain
        b.addBox({ -85.0f, baseY,  -82.8f}, {-75.0f, baseY + 3.2f,  -79.0f}, matLimestone, SurfaceMaterial::Concrete, true, true); // South-East curtain
        b.addBox({ -78.8f, baseY, -109.2f}, {-75.0f, baseY + 3.2f,  -97.0f}, matLimestone, SurfaceMaterial::Concrete, true, true); // East-North curtain
        b.addBox({ -78.8f, baseY,  -88.0f}, {-75.0f, baseY + 3.2f,  -79.0f}, matLimestone, SurfaceMaterial::Concrete, true, true); // East-South curtain

        // Walkable ramp up onto the North rampart walkway
        b.addRampZ(-103.5f, -99.5f, -98.0f, -109.0f, baseY, baseY + 3.2f, matLimestone, SurfaceMaterial::Concrete);

        // Inner Keep (2-exit walkable stone hall)
        b.addMediterraneanHouse({-93.0f, 0.0f, -97.0f}, baseY, 6.0f, 5.2f, 5.2f, true,
                                matLimestone, matMountain, matLimestone, outManifest);

        // SIGNATURE LANDMARK: 22m Collapsed Stone Watchtower (NW corner of Fort Sentinel)
        b.addBox({-109.5f, baseY - 2.0f, -113.5f}, {-102.5f, baseY + 19.5f, -106.5f}, matLimestone, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.0f);
        b.addOrientedBox({-104.5f, baseY + 20.5f, -108.5f}, {2.6f, 2.2f, 2.6f}, {0.18f, 0.25f, -0.22f},
                         matMountain, SurfaceMaterial::Concrete, false, true); // Jagged collapsed crown
    }

    // -------------------------------------------------------------------------
    // 7. POI 4: EAST VINEYARDS / FARMLANDS ((+86, -12))
    //    Stone farmhouses, olive groves, low rock cover walls, irrigation canal,
    //    and 20m BROKEN WINDMILL landmark
    // -------------------------------------------------------------------------
    {
        const f32 baseY = 3.1f;
        // Two walkable Mediterranean farmhouses
        b.addMediterraneanHouse({ 74.0f, 0.0f,  -6.0f}, baseY, 5.2f, 4.4f, 4.5f, true,  matStuccoOchre, matTerracotta, matLimestone, outManifest);
        b.addMediterraneanHouse({ 96.0f, 0.0f,   2.0f}, baseY, 4.8f, 4.0f, 4.2f, false, matStuccoWhite, matTerracotta, matLimestone, outManifest);

        // Low limestone vineyard cover walls & timber grape trellises (break up long-range sightlines)
        for (i32 r = 0; r < 5; ++r) {
            const f32 rz = -28.0f + static_cast<f32>(r) * 7.2f;
            b.addBox({ 80.0f, baseY - 0.6f, rz}, { 92.0f, baseY + 1.15f, rz + 0.55f}, matLimestone, SurfaceMaterial::Concrete, true, true);
            b.addBox({ 96.0f, baseY - 0.6f, rz + 2.0f}, {108.0f, baseY + 1.15f, rz + 2.55f}, matWood, SurfaceMaterial::Wood, true, true);
        }

        // SIGNATURE LANDMARK: 20m Mediterranean Broken Windmill on the Vineyard Crest
        const u32 millTowerSub = b.createLocalOctPrismSubmesh(3.4f, 2.2f, -1.0f, 17.5f, matStuccoWhite, 8);
        const u32 millCapSub   = b.createLocalOctPrismSubmesh(2.4f, 0.2f, 17.5f, 20.6f, matTerracotta, 8);
        const glm::mat4 millXform = glm::translate(glm::mat4(1.0f), {96.0f, baseY, -24.0f});
        b.addSubmeshInstance(millTowerSub, matStuccoWhite, millXform, 3.8f, -1.0f, 17.5f, true);
        b.addSubmeshInstance(millCapSub,   matTerracotta,  millXform, 2.8f, 17.5f, 20.6f, true);
        b.addCollisionBox({93.0f, baseY, -27.0f}, {99.0f, baseY + 6.0f, -21.0f}, SurfaceMaterial::Concrete);
        // Angled broken timber windmill sails
        b.addOrientedBox({96.0f, baseY + 15.2f, -21.2f}, {8.2f, 0.45f, 0.22f}, {0.0f, 0.0f, 0.52f}, matWood, SurfaceMaterial::Wood, false, true);
        b.addOrientedBox({96.0f, baseY + 15.2f, -21.2f}, {5.6f, 0.45f, 0.22f}, {0.0f, 0.0f, 2.08f}, matWood, SurfaceMaterial::Wood, false, true);
    }

    // -------------------------------------------------------------------------
    // 8. POI 5: REDLINE RESEARCH BUNKER (North-East Hillside, (+84, -92))
    //    Reinforced concrete bunker with twin entry portals, glowing CQB control
    //    room, and towering 19m BROKEN SATELLITE DISH surface landmark
    // -------------------------------------------------------------------------
    {
        const f32 baseY = 6.8f;
        // Concrete military compound apron
        b.addBox({68.0f, baseY - 2.0f, -108.0f}, {102.0f, baseY + 0.05f, -76.0f}, matBunkerConc, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.6f);

        // Main concrete bunker structure (walkable 2-exit interior hall + heavy blast roof)
        b.addMediterraneanHouse({84.0f, 0.0f, -92.0f}, baseY, 10.5f, 8.2f, 4.6f, true,
                                matBunkerConc, matBunkerConc, matMetalDark, outManifest);

        // Glowing cyan-amber server console banks inside the CQB bunker control room
        b.addBox({78.0f, baseY, -94.0f}, {80.2f, baseY + 2.1f, -90.0f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({80.22f, baseY + 1.1f, -93.6f}, {80.35f, baseY + 1.75f, -90.4f}, matBeaconCyan, SurfaceMaterial::Metal, false, false);
        b.addBox({87.8f, baseY, -94.0f}, {90.0f, baseY + 2.1f, -90.0f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addBox({87.65f, baseY + 1.1f, -93.6f}, {87.78f, baseY + 1.75f, -90.4f}, matBeaconWarm, SurfaceMaterial::Metal, false, false);

        // SIGNATURE LANDMARK: 19m Broken Military Satellite Dish on Bunker Roof
        const f32 roofY = baseY + 5.85f;
        b.addBox({82.5f, roofY, -93.5f}, {85.5f, roofY + 8.5f, -90.5f}, matMetalDark, SurfaceMaterial::Metal, true, true);
        b.addOrientedBox({84.0f, roofY + 10.2f, -92.0f}, {6.4f, 0.55f, 6.4f}, {0.58f, 0.35f, -0.25f},
                         matStuccoWhite, SurfaceMaterial::Metal, false, true);
        b.addOrientedBox({86.2f, roofY + 13.0f, -90.0f}, {0.35f, 3.2f, 0.35f}, {0.58f, 0.35f, -0.25f},
                         matMetalRust, SurfaceMaterial::Metal, false, true);
        b.addBox({83.6f, roofY + 14.5f, -92.4f}, {84.4f, roofY + 15.3f, -91.6f}, matBeaconCyan, SurfaceMaterial::Metal, false, false);
    }

    // -------------------------------------------------------------------------
    // 9. POI 6: SAPPHIRE BEACH (South-East Resort Cove, (+88, +94))
    //    Beach cabanas, broken wooden resort pier, and tilted weathered SHIPWRECK
    // -------------------------------------------------------------------------
    {
        // Three resort beach cabanas along the sand
        for (i32 c = 0; c < 3; ++c) {
            const f32 cx = 74.0f + static_cast<f32>(c) * 11.5f;
            const f32 cz = 82.0f + static_cast<f32>(c) * 2.5f;
            const f32 cy = sampleArborValeHeight(cx, cz);
            b.addBox({cx - 2.4f, cy - 0.8f, cz - 2.2f}, {cx + 2.4f, cy + 0.15f, cz + 2.2f}, matWood, SurfaceMaterial::Wood, true, true);
            b.addBox({cx - 2.2f, cy, cz - 2.0f}, {cx - 1.9f, cy + 2.8f, cz - 1.7f}, matWood, SurfaceMaterial::Wood, true, true);
            b.addBox({cx + 1.9f, cy, cz - 2.0f}, {cx + 2.2f, cy + 2.8f, cz - 1.7f}, matWood, SurfaceMaterial::Wood, true, true);
            b.addBox({cx - 2.2f, cy, cz + 1.7f}, {cx - 1.9f, cy + 2.8f, cz + 2.0f}, matWood, SurfaceMaterial::Wood, true, true);
            b.addBox({cx + 1.9f, cy, cz + 1.7f}, {cx + 2.2f, cy + 2.8f, cz + 2.0f}, matWood, SurfaceMaterial::Wood, true, true);
            b.addBox({cx - 2.8f, cy + 2.8f, cz - 2.6f}, {cx + 2.8f, cy + 3.25f, cz + 2.6f}, matStuccoWhite, SurfaceMaterial::Wood, false, true);
        }

        // Broken wooden resort pier jutting over shallow turquoise cove
        b.addBox({78.0f, -0.35f, 96.0f}, {82.2f, 0.15f, 118.0f}, matWood, SurfaceMaterial::Wood, true, true);
        b.addOrientedBox({80.1f, -0.65f, 122.0f}, {2.0f, 0.22f, 3.8f}, {0.14f, 0.08f, -0.09f}, matWood, SurfaceMaterial::Wood, true, true);

        // SIGNATURE LANDMARK: Tilted Weathered Coastal Shipwreck Hull
        const f32 wy = sampleArborValeHeight(102.0f, 102.0f);
        b.addOrientedBox({102.0f, wy + 1.8f, 102.0f}, {3.6f, 2.2f, 9.5f}, {0.06f, -0.45f, 0.24f},
                         matMetalRust, SurfaceMaterial::Metal, true, true);
        b.addOrientedBox({100.8f, wy + 4.4f, 100.5f}, {2.2f, 1.8f, 3.2f}, {0.06f, -0.45f, 0.24f},
                         matStuccoWhite, SurfaceMaterial::Metal, true, true);
    }

    // -------------------------------------------------------------------------
    // 10. POI 7: SKY RAVINE (North Mountain Pass, (0, -98))
    //     Half-destroyed high concrete gorge bridge + fallen cable car cabin
    // -------------------------------------------------------------------------
    {
        const f32 gorgeY = sampleArborValeHeight(0.0f, -98.0f);
        // High dramatic broken bridge spans jutting from West & East cliffs over the ravine
        b.addOrientedBox({-15.5f, 12.2f, -98.0f}, {10.5f, 0.75f, 3.4f}, {0.0f, 0.0f, -0.08f},
                         matBunkerConc, SurfaceMaterial::Concrete, true, true);
        b.addOrientedBox({ 16.5f, 11.6f, -98.0f}, { 9.5f, 0.75f, 3.4f}, {0.0f, 0.0f,  0.14f},
                         matBunkerConc, SurfaceMaterial::Concrete, true, true);
        // Massive concrete bridge support pylons flanking the gorge road
        b.addBox({-12.0f, gorgeY - 1.0f, -101.0f}, {-9.2f, 12.2f, -95.0f}, matBunkerConc, SurfaceMaterial::Concrete, true, true);
        b.addBox({  9.2f, gorgeY - 1.0f, -101.0f}, {12.0f, 12.2f, -95.0f}, matBunkerConc, SurfaceMaterial::Concrete, true, true);

        // Fallen steel cable car cabin wedged at a dramatic angle on the ravine floor (tactical cover!)
        b.addOrientedBox({-1.5f, gorgeY + 1.55f, -94.0f}, {2.4f, 1.75f, 3.6f}, {0.16f, 0.38f, -0.22f},
                         matMetalRust, SurfaceMaterial::Metal, true, true);
        b.addOrientedBox({-1.5f, gorgeY + 3.4f, -94.0f}, {0.4f, 0.8f, 0.4f}, {0.16f, 0.38f, -0.22f},
                         matBeaconWarm, SurfaceMaterial::Metal, false, false);
    }

    // -------------------------------------------------------------------------
    // 11. Instanced Mediterranean Cypress & Olive Trees + Cover Clump Boulders
    //     Reuses 5 shared submeshes -> draws 90+ natural objects in ~5 GPU calls!
    // -------------------------------------------------------------------------
    {
        const u32 cypressTrunkSub  = b.createLocalOctPrismSubmesh(0.28f, 0.16f, -0.6f, 2.8f, matBark, 6);
        const u32 cypressCanopySub = b.createLocalOctPrismSubmesh(1.35f, 0.18f,  2.1f, 11.5f, matCypress, 7);
        const u32 oliveTrunkSub    = b.createLocalOctPrismSubmesh(0.36f, 0.24f, -0.6f, 2.6f, matBark, 6);
        const u32 oliveCanopySub   = b.createLocalOctPrismSubmesh(2.85f, 1.65f,  2.2f, 5.6f, matOlive, 7);
        const u32 boulderSub       = b.createLocalOctPrismSubmesh(2.15f, 1.10f, -0.4f, 1.85f, matMountain, 7);

        // Curated Mediterranean cypress groves (tall iconic silhouettes along hills, monastery, vineyards & roads)
        const glm::vec2 cypressCoords[] = {
            {-34.0f, -12.0f}, {-36.0f, -24.0f}, {-68.0f, -38.0f}, {-74.0f, -20.0f}, {-42.0f,  -4.0f},
            {-22.0f, -36.0f}, {-16.0f, -48.0f}, { 16.0f, -36.0f}, { 28.0f, -46.0f}, { 44.0f, -24.0f},
            { 64.0f, -24.0f}, { 68.0f,  -8.0f}, { 72.0f, -36.0f}, {106.0f, -34.0f}, {112.0f, -10.0f},
            {-12.0f,  60.0f}, {-26.0f,  58.0f}, { 16.0f,  52.0f}, { 36.0f,  58.0f}, { 54.0f,  66.0f},
            {-76.0f,  54.0f}, {-82.0f,  74.0f}, {-64.0f,  72.0f}, { 46.0f, -68.0f}, {-46.0f, -68.0f},
            { 56.0f, -86.0f}, {108.0f, -72.0f}, {-64.0f, -88.0f}, { 22.0f,  -4.0f}, {-24.0f,  -6.0f},
        };
        for (size_t i = 0; i < sizeof(cypressCoords) / sizeof(cypressCoords[0]); ++i) {
            const f32 tx = cypressCoords[i].x;
            const f32 tz = cypressCoords[i].y;
            const f32 ty = sampleArborValeHeight(tx, tz);
            if (ty < 0.0f) continue;
            const f32 sc = 0.85f + static_cast<f32>(i % 4u) * 0.14f;
            glm::mat4 m = glm::translate(glm::mat4(1.0f), {tx, ty, tz});
            m = glm::rotate(m, static_cast<f32>(i) * 1.13f, {0.0f, 1.0f, 0.0f});
            m = glm::scale(m, {sc, sc, sc});
            b.addSubmeshInstance(cypressTrunkSub,  matBark,    m, 0.6f * sc, -0.6f, 3.0f * sc, true);
            b.addSubmeshInstance(cypressCanopySub, matCypress, m, 1.6f * sc,  1.8f, 12.0f * sc, true);
            b.addCollisionBox({tx - 0.42f, ty, tz - 0.42f}, {tx + 0.42f, ty + 2.8f, tz + 0.42f}, SurfaceMaterial::Wood);
        }

        // Broad sunlit Mediterranean olive trees across vineyards, central plateau & beach cliffs
        const glm::vec2 oliveCoords[] = {
            { 70.0f, -20.0f}, { 78.0f, -34.0f}, { 88.0f, -38.0f}, {104.0f, -18.0f}, {110.0f,   8.0f},
            { 78.0f,  12.0f}, { 10.0f, -18.0f}, { 24.0f, -24.0f}, { 36.0f, -12.0f}, {-14.0f, -18.0f},
            {-28.0f, -30.0f}, { -6.0f, -54.0f}, { 28.0f, -64.0f}, {-36.0f, -56.0f}, { 42.0f,  48.0f},
            { 22.0f,  66.0f}, { 64.0f,  74.0f}, { 98.0f,  72.0f}, {-50.0f,  48.0f}, {-84.0f,  36.0f},
            {-88.0f, -36.0f}, {-96.0f, -58.0f}, { 52.0f, -44.0f}, { 12.0f,  46.0f},
        };
        for (size_t i = 0; i < sizeof(oliveCoords) / sizeof(oliveCoords[0]); ++i) {
            const f32 tx = oliveCoords[i].x;
            const f32 tz = oliveCoords[i].y;
            const f32 ty = sampleArborValeHeight(tx, tz);
            if (ty < 0.0f) continue;
            const f32 sc = 0.88f + static_cast<f32>(i % 3u) * 0.16f;
            glm::mat4 m = glm::translate(glm::mat4(1.0f), {tx, ty, tz});
            m = glm::rotate(m, static_cast<f32>(i) * 1.71f, {0.0f, 1.0f, 0.0f});
            m = glm::scale(m, {sc, sc, sc});
            b.addSubmeshInstance(oliveTrunkSub,  matBark,  m, 0.7f * sc, -0.6f, 2.8f * sc, true);
            b.addSubmeshInstance(oliveCanopySub, matOlive, m, 3.2f * sc,  1.8f, 6.0f * sc, true);
            b.addCollisionBox({tx - 0.48f, ty, tz - 0.48f}, {tx + 0.48f, ty + 2.6f, tz + 0.48f}, SurfaceMaterial::Wood);
        }

        // Intermediate cover-clump limestone boulders at sprintable distances between POIs (no empty sniper fields!)
        const glm::vec2 boulderCoords[] = {
            {-14.0f, -24.0f}, { 24.0f, -28.0f}, {  0.0f, -48.0f}, {-26.0f, -48.0f}, { 34.0f, -52.0f},
            { 22.0f,  58.0f}, {-68.0f,  58.0f}, { 46.0f,  68.0f}, {-46.0f,  46.0f}, { 40.0f,  -4.0f},
            {-24.0f,   2.0f}, { 30.0f,  36.0f}, {-34.0f,  36.0f}, { -6.0f, -86.0f}, {  6.0f, -102.0f},
            {-70.0f, -72.0f}, { 58.0f, -74.0f}, {112.0f,  58.0f}, {-96.0f,  12.0f}, { 16.0f,  84.0f},
            {-76.0f,  96.0f}, { 72.0f,  64.0f},
        };
        for (size_t i = 0; i < sizeof(boulderCoords) / sizeof(boulderCoords[0]); ++i) {
            const f32 bx = boulderCoords[i].x;
            const f32 bz = boulderCoords[i].y;
            const f32 by = sampleArborValeHeight(bx, bz);
            const f32 sx = 0.95f + static_cast<f32>(i % 3u) * 0.35f;
            const f32 sy = 0.85f + static_cast<f32>((i + 1u) % 3u) * 0.25f;
            glm::mat4 m = glm::translate(glm::mat4(1.0f), {bx, by, bz});
            m = glm::rotate(m, static_cast<f32>(i) * 0.87f, {0.0f, 1.0f, 0.0f});
            m = glm::scale(m, {sx, sy, sx * 0.88f});
            b.addSubmeshInstance(boulderSub, matMountain, m, 2.3f * sx, -0.5f, 2.0f * sy, true);
            b.addCollisionBox({bx - 1.55f * sx, by - 0.2f, bz - 1.45f * sx},
                              {bx + 1.55f * sx, by + 1.65f * sy, bz + 1.45f * sx}, SurfaceMaterial::Concrete);
        }
    }

    // -------------------------------------------------------------------------
    // 12. Real Scanned CC0 Poly Haven Urban/Military Props (.glb) with Jolt Collisions
    //     Scattered across bridges, Port Tempera, Monastery, Fort, Bunker & Beach
    // -------------------------------------------------------------------------
    auto propAt = [](f32 x, f32 z, f32 yawDeg, f32 scale, SurfaceMaterial surf, bool col = true) -> PropPlacement {
        return { {x, sampleArborValeHeight(x, z), z}, yawDeg, scale, surf, col, true };
    };

    const std::vector<PropPlacement> barrierPlacements = {
        // Central Bridge South & North checkpoints
        propAt( -2.8f,  32.5f,  12.0f, 1.25f, SurfaceMaterial::Concrete),
        propAt(  2.8f,  32.5f, -10.0f, 1.25f, SurfaceMaterial::Concrete),
        propAt( -2.8f,   7.5f,  -8.0f, 1.25f, SurfaceMaterial::Concrete),
        propAt(  2.8f,   7.5f,  14.0f, 1.25f, SurfaceMaterial::Concrete),
        // West & East bridgeheads
        propAt(-62.0f,  34.0f,   5.0f, 1.20f, SurfaceMaterial::Concrete),
        propAt( 62.0f,  34.0f,  -5.0f, 1.20f, SurfaceMaterial::Concrete),
        // Port Tempera street barricades
        propAt(-26.0f,  84.0f,  18.0f, 1.20f, SurfaceMaterial::Concrete),
        propAt(-42.0f,  94.0f,  85.0f, 1.20f, SurfaceMaterial::Concrete),
        propAt(-22.0f, 108.0f,  -6.0f, 1.20f, SurfaceMaterial::Concrete),
        // Redline Bunker perimeter
        propAt( 75.5f, -82.0f,  32.0f, 1.25f, SurfaceMaterial::Concrete),
        propAt( 92.0f, -82.0f, -24.0f, 1.25f, SurfaceMaterial::Concrete),
        // Fort Sentinel breach cover
        propAt(-90.0f, -81.0f,   6.0f, 1.20f, SurfaceMaterial::Concrete),
        // Player start outlook flanking cover
        propAt(-12.5f,  49.5f, -20.0f, 1.18f, SurfaceMaterial::Concrete),
        propAt(-23.5f,  49.5f,  22.0f, 1.18f, SurfaceMaterial::Concrete),
    };
    GltfLoader::loadPropInstances(
        platform, "props/concrete_barrier.glb", astcSupported, lightmapTexIdx, barrierPlacements, outScene);

    const std::vector<PropPlacement> barrelPlacements = {
        propAt(-38.0f,  92.0f,  20.0f, 1.15f, SurfaceMaterial::Metal),
        propAt(-37.2f,  92.8f, 140.0f, 1.15f, SurfaceMaterial::Metal),
        propAt(-18.5f, 118.0f,  45.0f, 1.15f, SurfaceMaterial::Metal),
        propAt( 78.0f, -86.0f,  30.0f, 1.15f, SurfaceMaterial::Metal),
        propAt( 78.8f, -86.6f, 210.0f, 1.15f, SurfaceMaterial::Metal),
        propAt( 88.0f,  -8.0f,  60.0f, 1.15f, SurfaceMaterial::Metal),
        propAt( -3.5f, -92.0f, 110.0f, 1.15f, SurfaceMaterial::Metal),
        propAt( 84.0f,  86.0f,  15.0f, 1.15f, SurfaceMaterial::Metal),
        propAt(-50.0f, -12.0f,  75.0f, 1.15f, SurfaceMaterial::Metal),
        propAt(-88.0f, -90.0f, 165.0f, 1.15f, SurfaceMaterial::Metal),
    };
    GltfLoader::loadPropInstances(
        platform, "props/oil_barrel.glb", astcSupported, lightmapTexIdx, barrelPlacements, outScene);

    const std::vector<PropPlacement> cratePlacements = {
        propAt(-15.0f,  46.5f,  16.0f, 1.55f, SurfaceMaterial::Wood),
        propAt(-32.0f,  92.0f, -12.0f, 1.60f, SurfaceMaterial::Wood),
        propAt(-46.0f, 102.0f,  24.0f, 1.60f, SurfaceMaterial::Wood),
        propAt(-54.0f, -16.0f,   8.0f, 1.55f, SurfaceMaterial::Wood),
        propAt(-91.0f, -94.0f, -18.0f, 1.55f, SurfaceMaterial::Wood),
        propAt( 84.0f, -90.0f,  14.0f, 1.55f, SurfaceMaterial::Wood),
        propAt( 84.0f, -10.0f, -22.0f, 1.55f, SurfaceMaterial::Wood),
        propAt( 86.0f,  90.0f,  30.0f, 1.55f, SurfaceMaterial::Wood),
        propAt(  1.5f, -96.0f, -15.0f, 1.55f, SurfaceMaterial::Wood),
    };
    GltfLoader::loadPropInstances(
        platform, "props/wooden_crate.glb", astcSupported, lightmapTexIdx, cratePlacements, outScene);

    const std::vector<PropPlacement> utilityPlacements = {
        propAt( 73.5f, -92.0f,  90.0f, 1.20f, SurfaceMaterial::Metal),
        propAt( 94.5f, -92.0f, -90.0f, 1.20f, SurfaceMaterial::Metal),
        propAt(-42.0f,  84.0f,   0.0f, 1.20f, SurfaceMaterial::Metal),
        propAt(-14.0f,  98.0f,  90.0f, 1.20f, SurfaceMaterial::Metal),
        propAt(  4.8f,  34.0f, -90.0f, 1.20f, SurfaceMaterial::Metal),
    };
    GltfLoader::loadPropInstances(
        platform, "props/utility_box.glb", astcSupported, lightmapTexIdx, utilityPlacements, outScene);

    const std::vector<PropPlacement> ammoPlacements = {
        propAt(-21.5f,  45.0f,  25.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt(-30.5f,  92.0f, -30.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt(-52.5f, -18.0f,  15.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt(-93.0f, -95.0f,  42.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt( 85.5f, -92.0f, -18.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt( 82.5f, -10.0f,  12.0f, 1.85f, SurfaceMaterial::Metal, false),
        propAt(  3.5f, -94.0f,  36.0f, 1.85f, SurfaceMaterial::Metal, false),
    };
    GltfLoader::loadPropInstances(
        platform, "props/ammo_box.glb", astcSupported, lightmapTexIdx, ammoPlacements, outScene);

    populateDefaultUrbanManifest(outManifest);
}

const char* MapLoader::mapDisplayName(GameMapId id) noexcept {
    switch (id) {
        case GameMapId::ArborValeBr:      return "ARBOR VALE";
        case GameMapId::BlacksiteArena:   return "BLACKSITE";
        case GameMapId::PortTemperaBlitz: return "PORT TEMPERA";
        case GameMapId::DeltaFiringRange: return "BLACK SITE RANGE";
        case GameMapId::Drydock7:         return "DRYDOCK-7";
        default:                          return "ARBOR VALE";
    }
}

const char* MapLoader::mapShortTag(GameMapId id) noexcept {
    switch (id) {
        case GameMapId::ArborValeBr:      return "BR";
        case GameMapId::BlacksiteArena:   return "CQB";
        case GameMapId::PortTemperaBlitz: return "BLZ";
        case GameMapId::DeltaFiringRange: return "RNG";
        case GameMapId::Drydock7:         return "DD7";
        default:                          return "BR";
    }
}

const char* MapLoader::mapModeLabel(GameMapId id) noexcept {
    switch (id) {
        case GameMapId::ArborValeBr:      return "BATTLE ROYALE  |  12 HOSTILES";
        case GameMapId::BlacksiteArena:   return "3-LANE CQB ARENA  |  8 HOSTILES";
        case GameMapId::PortTemperaBlitz: return "HARBOR BLITZ  |  10 HOSTILES";
        case GameMapId::DeltaFiringRange: return "FIRING RANGE  |  10M-100M LANES";
        case GameMapId::Drydock7:         return "COASTAL 3-LANE  |  8 HOSTILES";
        default:                          return "BATTLE ROYALE";
    }
}

const char* MapLoader::mapSizeLabel(GameMapId id) noexcept {
    switch (id) {
        case GameMapId::ArborValeBr:      return "320X320M ISLAND  |  7 POIS";
        case GameMapId::BlacksiteArena:   return "96X96M COMPOUND  |  TOWERS";
        case GameMapId::PortTemperaBlitz: return "150X150M HARBOR  |  FAST DROP";
        case GameMapId::DeltaFiringRange: return "108X28M BAY  |  LV.0-6 ARMOR";
        case GameMapId::Drydock7:         return "54X34M DRYDOCK  |  TRENCH + GANTRY";
        default:                          return "320X320M";
    }
}

const char* MapLoader::mapSubtitle(GameMapId id) noexcept {
    switch (id) {
        case GameMapId::ArborValeBr:      return "COASTAL ISLAND  -  RIVER  -  ZONE";
        case GameMapId::BlacksiteArena:   return "CONCRETE TOWERS  -  CATWALKS";
        case GameMapId::PortTemperaBlitz: return "LIGHTHOUSE  -  DOCKS  -  FAST RING";
        case GameMapId::DeltaFiringRange: return "LV.0-6 ARMOR  -  RAILS  -  DPS/TTK";
        case GameMapId::Drydock7:         return "3 LANES  -  TRENCH  -  GANTRY CATWALKS";
        default:                          return "TACTICAL COMBAT";
    }
}

void MapLoader::populateBlacksiteManifest(MapManifest& outManifest) {
    outManifest = MapManifest{};
    outManifest.worldHalfExtent = 34.0f;
    outManifest.riverBaseZ = 999.0f;
    outManifest.hasStormZone = false;
    outManifest.isFiringRange = false;
    outManifest.initialZoneCenter = {0.0f, 0.0f};
    outManifest.initialZoneRadius = 48.0f;
    outManifest.recommendedBotCount = 8u;
    outManifest.playerSpawn = {0.0f, 0.15f, 22.0f};
    outManifest.playerSpawnYaw = 0.0f;

    outManifest.pois = {
        {"BLACKSITE COURTYARD", "BLK", {  0.0f, 0.0f,   0.0f}, 24.0f, 3u},
        {"NORTH CATWALK",       "CAT", {  0.0f, 4.6f, -14.0f}, 12.0f, 3u},
    };

    outManifest.botSpawns = {
        {  0.0f, 0.05f, -21.0f},
        {-21.0f, 0.05f, -18.0f},
        { 21.0f, 0.05f, -18.0f},
        {-22.0f, 0.05f,   0.0f},
        { 22.0f, 0.05f,   0.0f},
        {-10.0f, 0.05f,  -6.0f},
        { 10.0f, 0.05f,  -6.0f},
        {  0.0f, 4.65f, -14.0f},
        {-21.0f, 0.05f,  18.0f},
        { 21.0f, 0.05f,  18.0f},
    };

    outManifest.coverNodes = {
        { {-3.5f, 0.05f, -3.5f}, { 0.0f, 0.0f,  1.0f}, 1.30f },
        { { 3.5f, 0.05f, -3.5f}, { 0.0f, 0.0f,  1.0f}, 1.30f },
        { {-8.5f, 0.05f, -8.0f}, { 0.4f, 0.0f,  0.9f}, 1.30f },
        { { 8.5f, 0.05f, -8.0f}, {-0.4f, 0.0f,  0.9f}, 1.30f },
        { {-3.2f, 0.05f,  4.0f}, { 0.0f, 0.0f, -1.0f}, 1.30f },
        { { 3.2f, 0.05f,  4.0f}, { 0.0f, 0.0f, -1.0f}, 1.30f },
        { { 0.0f, 0.05f,-19.0f}, { 0.0f, 0.0f,  1.0f}, 1.30f },
        { {-6.5f, 0.05f,  0.0f}, { 1.0f, 0.0f,  0.0f}, 1.35f },
        { { 6.5f, 0.05f,  0.0f}, {-1.0f, 0.0f,  0.0f}, 1.35f },
    };

    outManifest.patrolWaypoints = {
        {-22.0f, 0.05f, -21.0f},
        {  0.0f, 0.05f, -21.0f},
        { 22.0f, 0.05f, -21.0f},
        {-22.0f, 0.05f,   0.0f},
        {  0.0f, 0.05f,  10.0f},
        { 22.0f, 0.05f,   0.0f},
        {-10.0f, 0.05f,  -4.0f},
        { 10.0f, 0.05f,  -4.0f},
        {-21.0f, 0.05f,  18.0f},
        { 21.0f, 0.05f,  18.0f},
    };

    outManifest.lootSpawns = {
        { {  0.0f, 0.35f,   0.0f}, LootType::ArmorPlate, 3u },
        { {-21.0f, 0.35f,   0.0f}, LootType::AmmoCache,  2u },
        { { 21.0f, 0.35f,   0.0f}, LootType::MedKit,     2u },
        { {  0.0f, 4.95f, -14.0f}, LootType::ArmorPlate, 3u },
        { {  0.0f, 0.35f, -22.0f}, LootType::AmmoCache,  2u },
    };
}

void MapLoader::populateDeltaRangeManifest(MapManifest& outManifest) {
    outManifest = MapManifest{};
    outManifest.worldHalfExtent = 112.0f;
    outManifest.riverBaseZ = 999.0f;
    outManifest.hasStormZone = false;
    outManifest.isFiringRange = true;
    outManifest.initialZoneCenter = {0.0f, -45.0f};
    outManifest.initialZoneRadius = 140.0f;
    outManifest.recommendedBotCount = 2u;
    outManifest.isTeamSkirmish = true; // Auto-respawn range tactical operators after elimination
    outManifest.botSpawns = {
        {-8.5f, 0.05f, -15.0f},
        { 8.5f, 0.05f, -18.5f},
    };
    outManifest.patrolWaypoints = {
        {-8.5f, 0.05f, -15.0f},
        {-5.5f, 0.05f, -20.0f},
        { 5.5f, 0.05f, -20.0f},
        { 8.5f, 0.05f, -15.0f},
    };
    outManifest.playerSpawn = {0.0f, 0.05f, 3.0f};
    outManifest.playerSpawnYaw = 0.0f; // Faces -Z directly downrange toward 10m-100m lanes

    outManifest.pois = {
        {"FIRING LINE",     "BAY", {0.0f, 0.0f,   2.0f}, 10.0f, 3u},
        {"10M SPRAY WALL",  "SPR", {9.5f, 0.0f, -10.0f},  8.0f, 2u},
        {"MID LANES 30M",   "30M", {0.0f, 0.0f, -30.0f}, 14.0f, 2u},
        {"LONG RANGE 100M", "100", {0.0f, 0.0f,-100.0f}, 14.0f, 3u},
    };
}

void MapLoader::buildDeltaForceFiringRange(const PlatformServices& platform,
                                           bool astcSupported,
                                           i32 lightmapTexIdx,
                                           LoadedSceneData& outScene,
                                           MapManifest& outManifest) {
    outScene.loadedMapName = "DELTA_FIRING_RANGE";
    MapBuilder b{outScene, lightmapTexIdx};

    // Load Poly Haven PBR textures for concrete floor, asphalt deck, brick/metal accents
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
        img = ImageData{};
        if (TextureLoader::loadFromAsset(platform, folder + "/arm.jpg", false, astcSupported, img)) {
            outScene.textures.push_back(std::move(img));
            set.mr = static_cast<i32>(outScene.textures.size() - 1);
            set.ao = set.mr;
        }
        return set;
    };

    const PbrSet pbrConcrete = loadPbrSet("textures/world/concrete");
    const PbrSet pbrAsphalt  = loadPbrSet("textures/world/asphalt");
    const PbrSet pbrMetal    = loadPbrSet("textures/world/metal");

    const i32 fbConcrete = pbrConcrete.loaded ? pbrConcrete.albedo : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {146, 148, 146}, 10);
    const i32 fbAsphalt  = pbrAsphalt.loaded  ? pbrAsphalt.albedo  : b.makeSurfaceTexture(128, SurfaceMaterial::Concrete, {56, 60, 64}, 10);
    const i32 fbMetal    = pbrMetal.loaded    ? pbrMetal.albedo    : b.makeSurfaceTexture(128, SurfaceMaterial::Metal, {82, 88, 96}, 8);
    const i32 woodTex    = b.makeSurfaceTexture(128, SurfaceMaterial::Wood, {122, 88, 56}, 12);
    const i32 dirtTex    = b.makeSurfaceTexture(128, SurfaceMaterial::Dirt, {94, 84, 70}, 16);

    // Build custom high-contrast Spray-Pattern Calibration Board texture (white ballistic grid + concentric rings)
    i32 sprayBoardTex = -1;
    {
        constexpr u32 kSz = 256u;
        ImageData img{};
        img.width = kSz;
        img.height = kSz;
        img.format = TextureFormat::R8G8B8A8_SRGB;
        img.pixels.resize(static_cast<size_t>(kSz) * kSz * 4u);
        for (u32 y = 0; y < kSz; ++y) {
            for (u32 x = 0; x < kSz; ++x) {
                const f32 u = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(kSz);
                const f32 v = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(kSz);
                const f32 dx = (u - 0.5f) * 2.0f;
                const f32 dy = (v - 0.5f) * 2.0f;
                const f32 r = std::hypot(dx, dy);

                u8 cr = 236, cg = 238, cb = 240;
                // Subtle tactical grid lines every 10cm
                if ((x % 32u == 0u) || (y % 32u == 0u)) {
                    cr = 204; cg = 210; cb = 216;
                }
                // Crosshair axis lines
                if (std::abs(static_cast<i32>(x) - static_cast<i32>(kSz / 2u)) <= 1 ||
                    std::abs(static_cast<i32>(y) - static_cast<i32>(kSz / 2u)) <= 1) {
                    cr = 128; cg = 142; cb = 156;
                }
                // Concentric calibration rings
                if (std::abs(r - 0.22f) < 0.016f || std::abs(r - 0.48f) < 0.016f || std::abs(r - 0.74f) < 0.018f) {
                    cr = 38; cg = 44; cb = 52;
                }
                // Center aim bullseye dot (Delta Force teal-orange high visibility)
                if (r < 0.055f) {
                    cr = 232; cg = 92; cb = 34;
                }
                // Outer frame border
                if (x < 6u || x >= kSz - 6u || y < 6u || y >= kSz - 6u) {
                    cr = 44; cg = 50; cb = 58;
                }
                const size_t idx = (static_cast<size_t>(y) * kSz + x) * 4u;
                img.pixels[idx + 0] = cr;
                img.pixels[idx + 1] = cg;
                img.pixels[idx + 2] = cb;
                img.pixels[idx + 3] = 255;
            }
        }
        TextureLoader::generateRgba8Mips(img);
        outScene.textures.push_back(std::move(img));
        sprayBoardTex = static_cast<i32>(outScene.textures.size() - 1);
    }

    // Core Black Site Firing Range materials
    const u32 deckMat       = b.addMaterial({0.68f, 0.70f, 0.72f, 1.0f}, 0.04f, 0.86f, fbAsphalt,  pbrAsphalt.normal,  pbrAsphalt.mr,  pbrAsphalt.ao);
    const u32 boothFloorMat = b.addMaterial({0.78f, 0.80f, 0.82f, 1.0f}, 0.06f, 0.74f, fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 wallMat       = b.addMaterial({0.62f, 0.65f, 0.68f, 1.0f}, 0.04f, 0.88f, fbConcrete, pbrConcrete.normal, pbrConcrete.mr, pbrConcrete.ao);
    const u32 baffleMat     = b.addMaterial({0.22f, 0.25f, 0.29f, 1.0f}, 0.12f, 0.78f, fbMetal,    pbrMetal.normal,    pbrMetal.mr,    pbrMetal.ao);
    const u32 steelMat      = b.addMaterial({0.26f, 0.29f, 0.34f, 1.0f}, 0.78f, 0.38f, fbMetal,    pbrMetal.normal,    pbrMetal.mr,    pbrMetal.ao);
    const u32 benchTopMat   = b.addMaterial({0.58f, 0.44f, 0.30f, 1.0f}, 0.06f, 0.68f, woodTex,    -1,                 -1,             -1);
    const u32 bermDirtMat   = b.addMaterial({0.52f, 0.46f, 0.38f, 1.0f}, 0.02f, 0.94f, dirtTex,    -1,                 -1,             -1);
    const u32 stripeYelMat  = b.addMaterial({0.95f, 0.76f, 0.14f, 1.0f}, 0.08f, 0.50f, -1, -1, -1, -1, {0.32f, 0.25f, 0.04f}, 1.0f);
    const u32 stripeTealMat = b.addMaterial({0.14f, 0.86f, 0.74f, 1.0f}, 0.10f, 0.42f, -1, -1, -1, -1, {0.10f, 0.58f, 0.48f}, 1.4f);
    const u32 ledPanelMat   = b.addMaterial({0.96f, 0.98f, 1.00f, 1.0f}, 0.00f, 0.18f, -1, -1, -1, -1, {0.92f, 0.96f, 1.00f}, 2.4f);
    const u32 sprayBoardMat = b.addMaterial({1.00f, 1.00f, 1.00f, 1.0f}, 0.02f, 0.76f, sprayBoardTex, -1, -1, -1);

    // 1. Main Range Floor Deck (28m wide: x in [-14, 14], 118m long: z in [-108, 10])
    b.addBox({-14.0f, -0.5f, -108.0f}, {14.0f, 0.0f, -1.0f}, deckMat, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 4.0f);
    // Covered Firing Bay Floor (z in [-1.0, 9.5])
    b.addBox({-14.0f, -0.5f, -1.0f}, {14.0f, 0.01f, 9.5f}, boothFloorMat, SurfaceMaterial::Concrete, true, false, UINT32_MAX, false, 3.0f);

    // 2. Concrete Containment Side Walls + Back Wall + Acoustic Ribbing
    b.addBox({-14.6f, 0.0f, -108.0f}, {-14.0f, 6.2f, 9.5f}, wallMat, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 4.0f);
    b.addBox({ 14.0f, 0.0f, -108.0f}, { 14.6f, 6.2f, 9.5f}, wallMat, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 4.0f);
    b.addBox({-14.6f, 0.0f,    9.5f}, { 14.6f, 5.4f, 10.2f}, wallMat, SurfaceMaterial::Concrete, true, true, UINT32_MAX, false, 3.5f);

    // Overhead Firing Bay Roof Canopy (z in [-2.2, 10.2], y in [4.2, 4.8]) + Bright Tactical LED Strips
    b.addBox({-14.6f, 4.25f, -2.2f}, {14.6f, 4.80f, 10.2f}, baffleMat, SurfaceMaterial::Metal, true, true, UINT32_MAX, false, 3.0f);
    for (f32 lx : {-8.0f, -3.0f, 3.0f, 8.0f}) {
        b.addBox({lx - 1.4f, 4.16f, 0.6f}, {lx + 1.4f, 4.24f, 5.2f}, ledPanelMat, SurfaceMaterial::Metal, false, false);
    }

    // 3. Tactical Shooting Bench & Lane Dividers (open walk-through center-left so player can also walk downrange!)
    // Center shooting bench right in front of spawn (z in [-0.35, 0.45], y = 0.92m, x in [-2.8, 2.8])
    b.addBox({-2.8f, 0.84f, -0.35f}, { 2.8f, 0.94f, 0.45f}, benchTopMat, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.8f);
    b.addBox({-2.6f, 0.00f, -0.25f}, {-2.4f, 0.84f, 0.35f}, steelMat, SurfaceMaterial::Metal, true, true);
    b.addBox({ 2.4f, 0.00f, -0.25f}, { 2.6f, 0.84f, 0.35f}, steelMat, SurfaceMaterial::Metal, true, true);

    // Right shooting bench (facing 10m spray board) & left gear table
    b.addBox({ 5.2f, 0.84f, -0.35f}, {11.6f, 0.94f, 0.45f}, benchTopMat, SurfaceMaterial::Wood, true, true, UINT32_MAX, false, 1.8f);
    b.addBox({ 5.4f, 0.00f, -0.25f}, { 5.6f, 0.84f, 0.35f}, steelMat, SurfaceMaterial::Metal, true, true);
    b.addBox({11.2f, 0.00f, -0.25f}, {11.4f, 0.84f, 0.35f}, steelMat, SurfaceMaterial::Metal, true, true);

    // Ballistic steel stall divider partitions flanking the center shooting stall
    b.addBox({-4.8f, 0.0f, -1.2f}, {-4.62f, 2.35f, 3.6f}, baffleMat, SurfaceMaterial::Metal, true, true);
    b.addBox({ 4.8f, 0.0f, -1.2f}, { 4.98f, 2.35f, 3.6f}, baffleMat, SurfaceMaterial::Metal, true, true);
    // Glowing Delta Force teal lane accent strips on dividers
    b.addBox({-4.61f, 1.85f, -1.15f}, {-4.59f, 1.94f, 3.55f}, stripeTealMat, SurfaceMaterial::Metal, false, false);
    b.addBox({ 4.77f, 1.85f, -1.15f}, { 4.79f, 1.94f, 3.55f}, stripeTealMat, SurfaceMaterial::Metal, false, false);

    // Safety yellow firing-line bar on the floor at z = -0.8m
    b.addBox({-13.5f, 0.012f, -0.95f}, {13.5f, 0.025f, -0.65f}, stripeYelMat, SurfaceMaterial::Concrete, false, false);

    // 4. Distance Marker Floor Stripes & Side Wall Distance Pillars at 10m, 20m, 30m, 50m, 75m, 100m
    constexpr f32 kDistMarkers[] = {10.0f, 20.0f, 30.0f, 50.0f, 75.0f, 100.0f};
    for (f32 dist : kDistMarkers) {
        const f32 z = -dist;
        // Crisp floor distance bar
        b.addBox({-12.6f, 0.006f, z - 0.14f}, {12.6f, 0.020f, z + 0.14f},
                 (dist == 10.0f || dist == 50.0f || dist == 100.0f) ? stripeYelMat : stripeTealMat,
                 SurfaceMaterial::Concrete, false, false);
        // Acoustic concrete buttress columns along left & right walls at every range increment
        b.addBox({-14.0f, 0.0f, z - 0.45f}, {-13.1f, 6.2f, z + 0.45f}, baffleMat, SurfaceMaterial::Concrete, true, true);
        b.addBox({ 13.1f, 0.0f, z - 0.45f}, { 14.0f, 6.2f, z + 0.45f}, baffleMat, SurfaceMaterial::Concrete, true, true);
        // Luminous distance beacon strip on inner pillar face
        b.addBox({-13.08f, 2.4f, z - 0.25f}, {-13.02f, 2.75f, z + 0.25f}, stripeTealMat, SurfaceMaterial::Metal, false, false);
        b.addBox({ 13.02f, 2.4f, z - 0.25f}, { 13.08f, 2.75f, z + 0.25f}, stripeTealMat, SurfaceMaterial::Metal, false, false);
    }

    // 5. Overhead Steel Moving-Target Gantry Trusses at 20m, 30m, and 50m (y = 3.25m)
    constexpr f32 kRailZ[] = {-20.0f, -30.0f, -50.0f};
    for (f32 rz : kRailZ) {
        // Main horizontal steel I-beam rail spanning x in [-13.2, 13.2]
        b.addBox({-13.2f, 3.20f, rz - 0.16f}, {13.2f, 3.46f, rz + 0.16f}, steelMat, SurfaceMaterial::Metal, false, true);
        // Under-slung trolley guide track
        b.addBox({ -7.4f, 3.10f, rz - 0.06f}, { 7.4f, 3.20f, rz + 0.06f}, baffleMat, SurfaceMaterial::Metal, false, false);
        // Glowing rail-active teal trim on truss
        b.addBox({ -7.2f, 3.30f, rz + 0.16f}, { 7.2f, 3.37f, rz + 0.19f}, stripeTealMat, SurfaceMaterial::Metal, false, false);
        // Side steel support stanchions
        b.addBox({-13.2f, 0.0f, rz - 0.22f}, {-12.8f, 3.46f, rz + 0.22f}, steelMat, SurfaceMaterial::Metal, true, true);
        b.addBox({ 12.8f, 0.0f, rz - 0.22f}, { 13.2f, 3.46f, rz + 0.22f}, steelMat, SurfaceMaterial::Metal, true, true);
    }

    // 6. 10m Spray-Pattern / Recoil Testing Board (Right side: x in [7.4, 11.6], y in [0.45, 2.95], z = -10.0m)
    b.addBox({7.25f, 0.35f, -10.22f}, {11.75f, 3.05f, -10.04f}, steelMat, SurfaceMaterial::Metal, true, true);
    b.addBox({7.40f, 0.45f, -10.04f}, {11.60f, 2.95f, -9.96f},  sprayBoardMat, SurfaceMaterial::Wood, true, false, UINT32_MAX, false, 4.2f);
    // Support legs for spray board
    b.addBox({7.50f, 0.0f, -10.20f}, {7.75f, 0.40f, -10.00f}, steelMat, SurfaceMaterial::Metal, true, true);
    b.addBox({11.25f, 0.0f, -10.20f}, {11.50f, 0.40f, -10.00f}, steelMat, SurfaceMaterial::Metal, true, true);

    // 7. Sloped Ballistic Sand/Rubber Backstop Berm at z = -105m (stops 100m shots cleanly)
    b.addRampZ(-14.0f, 14.0f, -102.0f, -107.8f, 0.0f, 5.6f, bermDirtMat, SurfaceMaterial::Dirt);
    b.addBox({-14.6f, 0.0f, -108.4f}, {14.6f, 6.4f, -107.6f}, wallMat, SurfaceMaterial::Concrete, true, true);

    // 8. Scanned Tactical Props inside Firing Booth (Ammo Boxes & Wooden Crates)
    const std::vector<PropPlacement> ammoProps = {
        {{-2.1f, 0.94f, 0.05f},  14.0f, 1.15f, SurfaceMaterial::Metal, false, true},
        {{ 2.0f, 0.94f, 0.08f}, -22.0f, 1.15f, SurfaceMaterial::Metal, false, true},
        {{ 6.2f, 0.94f, 0.05f},  10.0f, 1.15f, SurfaceMaterial::Metal, false, true},
    };
    GltfLoader::loadPropInstances(platform, "props/ammo_box.glb", astcSupported, lightmapTexIdx, ammoProps, outScene);

    const std::vector<PropPlacement> crateProps = {
        {{-11.6f, 0.0f, 4.8f},  12.0f, 1.45f, SurfaceMaterial::Wood, true, true},
        {{-10.2f, 0.0f, 6.2f}, -18.0f, 1.35f, SurfaceMaterial::Wood, true, true},
        {{ 11.4f, 0.0f, 5.4f},  26.0f, 1.45f, SurfaceMaterial::Wood, true, true},
    };
    GltfLoader::loadPropInstances(platform, "props/wooden_crate.glb", astcSupported, lightmapTexIdx, crateProps, outScene);

    // 9. Build Reusable Instanced Submeshes for Delta Force Articulated Targets & Lv.0-6 Armor Plates
    auto addLocalBoxSubmesh = [&](glm::vec3 minP, glm::vec3 maxP, u32 matIdx) -> u32 {
        const u32 baseVert = static_cast<u32>(outScene.vertices.size());
        const u32 firstIndex = static_cast<u32>(outScene.indices.size());
        auto emitFace = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, glm::vec3 n, glm::vec4 tang) {
            const u32 v0 = static_cast<u32>(outScene.vertices.size()) - baseVert;
            outScene.vertices.push_back({p0, n, {0.0f, 0.0f}, tang, {0.5f, 0.5f}});
            outScene.vertices.push_back({p1, n, {1.0f, 0.0f}, tang, {0.5f, 0.5f}});
            outScene.vertices.push_back({p2, n, {1.0f, 1.0f}, tang, {0.5f, 0.5f}});
            outScene.vertices.push_back({p3, n, {0.0f, 1.0f}, tang, {0.5f, 0.5f}});
            outScene.indices.push_back(v0 + 0);
            outScene.indices.push_back(v0 + 1);
            outScene.indices.push_back(v0 + 2);
            outScene.indices.push_back(v0 + 0);
            outScene.indices.push_back(v0 + 2);
            outScene.indices.push_back(v0 + 3);
        };
        const f32 x0 = minP.x, y0 = minP.y, z0 = minP.z;
        const f32 x1 = maxP.x, y1 = maxP.y, z1 = maxP.z;
        emitFace({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, {0, 1, 0}, {1, 0, 0, 1});
        emitFace({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0,-1, 0}, {1, 0, 0, 1});
        emitFace({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0, 1}, {1, 0, 0, 1});
        emitFace({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0,-1}, {-1,0, 0, 1});
        emitFace({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {1, 0, 0}, {0, 0,-1, 1});
        emitFace({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {-1,0, 0}, {0, 0, 1, 1});

        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(outScene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds.min[0] = minP.x;
        sub.localBounds.min[1] = minP.y;
        sub.localBounds.min[2] = minP.z;
        sub.localBounds.max[0] = maxP.x;
        sub.localBounds.max[1] = maxP.y;
        sub.localBounds.max[2] = maxP.z;
        const u32 idx = static_cast<u32>(outScene.submeshes.size());
        outScene.submeshes.push_back(sub);
        return idx;
    };

    auto& rm = outScene.rangeMeshes;
    rm.standMat     = b.addMaterial({0.20f, 0.22f, 0.26f, 1.0f}, 0.80f, 0.42f);
    rm.trolleyMat   = b.addMaterial({0.32f, 0.36f, 0.42f, 1.0f}, 0.85f, 0.34f);
    rm.bodyMat      = b.addMaterial({0.84f, 0.80f, 0.72f, 1.0f}, 0.08f, 0.72f); // High-contrast tactical silhouette tan
    rm.headMat      = b.addMaterial({0.92f, 0.88f, 0.80f, 1.0f}, 0.08f, 0.65f);
    rm.bullseyeMat  = b.addMaterial({0.94f, 0.28f, 0.16f, 1.0f}, 0.12f, 0.48f, -1, -1, -1, -1, {0.35f, 0.08f, 0.04f}, 1.0f);
    rm.drillGlowMat = b.addMaterial({0.14f, 0.96f, 0.82f, 1.0f}, 0.10f, 0.25f, -1, -1, -1, -1, {0.16f, 0.96f, 0.82f}, 2.8f);
    rm.sprayMarkMat = b.addMaterial({0.07f, 0.08f, 0.09f, 1.0f}, 0.10f, 0.92f);

    // Authentic Delta Force Lv.0 - Lv.6 Ballistic Armor Tier Plate Materials
    rm.armorTierMat[0] = rm.bodyMat; // Lv.0 Unarmored
    rm.armorTierMat[1] = b.addMaterial({0.62f, 0.66f, 0.70f, 1.0f}, 0.45f, 0.48f); // Lv.1 Gray
    rm.armorTierMat[2] = b.addMaterial({0.18f, 0.76f, 0.38f, 1.0f}, 0.42f, 0.44f); // Lv.2 Green
    rm.armorTierMat[3] = b.addMaterial({0.20f, 0.54f, 0.96f, 1.0f}, 0.50f, 0.38f); // Lv.3 Blue
    rm.armorTierMat[4] = b.addMaterial({0.66f, 0.32f, 0.96f, 1.0f}, 0.56f, 0.34f); // Lv.4 Purple
    rm.armorTierMat[5] = b.addMaterial({0.96f, 0.68f, 0.14f, 1.0f}, 0.72f, 0.28f, -1, -1, -1, -1, {0.22f, 0.14f, 0.02f}, 1.0f); // Lv.5 Gold
    rm.armorTierMat[6] = b.addMaterial({0.94f, 0.18f, 0.22f, 1.0f}, 0.78f, 0.26f, -1, -1, -1, -1, {0.32f, 0.05f, 0.06f}, 1.2f); // Lv.6 Red Titanium

    // Local-space target submeshes (hinged at y = 0.0 so pitch rotation cleanly tips target back!)
    rm.standSub     = addLocalBoxSubmesh({-0.36f, 0.00f, -0.26f}, {0.36f, 0.14f, 0.26f}, rm.standMat);
    rm.trolleySub   = addLocalBoxSubmesh({-0.28f, 1.76f, -0.10f}, {0.28f, 3.16f, 0.10f}, rm.trolleyMat);
    rm.bodySub      = addLocalBoxSubmesh({-0.27f, 0.14f, -0.045f}, {0.27f, 1.44f, 0.045f}, rm.bodyMat);
    rm.headSub      = addLocalBoxSubmesh({-0.13f, 1.46f, -0.050f}, {0.13f, 1.76f, 0.050f}, rm.headMat);
    rm.bullseyeSub  = addLocalBoxSubmesh({-0.09f, 1.08f,  0.046f}, {0.09f, 1.32f, 0.062f}, rm.bullseyeMat);
    rm.armorVestSub = addLocalBoxSubmesh({-0.25f, 0.86f, -0.072f}, {0.25f, 1.40f, 0.072f}, rm.armorTierMat[3]);
    rm.drillGlowSub = addLocalBoxSubmesh({-0.16f, 1.80f, -0.06f},  {0.16f, 1.92f, 0.06f},  rm.drillGlowMat);
    rm.sprayMarkSub = addLocalBoxSubmesh({-0.028f, -0.028f, -0.006f}, {0.028f, 0.028f, 0.012f}, rm.sprayMarkMat);
    rm.valid = true;

    populateDeltaRangeManifest(outManifest);
}

void MapLoader::applyPortTemperaBlitzOverrides(MapManifest& outManifest) {
    auto groundPt = [](f32 x, f32 z, f32 yOff = 0.05f) -> glm::vec3 {
        return {x, sampleArborValeHeight(x, z) + yOff, z};
    };

    outManifest.hasStormZone = true;
    outManifest.isFiringRange = false;
    outManifest.initialZoneCenter = {-32.0f, 92.0f};
    outManifest.initialZoneRadius = 78.0f;
    outManifest.recommendedBotCount = 10u;

    // Waterfront overlook looking southwest directly into Port Tempera & the Lighthouse
    const f32 spX = -10.0f;
    const f32 spZ = 68.0f;
    outManifest.playerSpawn = {spX, sampleArborValeHeight(spX, spZ) + 0.15f, spZ};
    outManifest.playerSpawnYaw = 0.58f;

    outManifest.botSpawns = {
        groundPt(-34.0f,  76.0f),
        groundPt(-32.0f,  94.0f),
        groundPt(-20.0f,  98.0f),
        groundPt(-48.0f,  96.0f),
        groundPt(-16.0f, 114.0f),
        groundPt(-46.0f, 112.0f),
        groundPt(-64.0f,  68.0f),
        groundPt(  0.0f,  46.0f),
        groundPt(-60.0f,  46.0f),
        groundPt( 14.0f,  86.0f),
    };
}

bool MapLoader::loadMap(GameMapId mapId,
                        const PlatformServices& platform,
                        bool astcSupported,
                        i32 defaultLightmapTexIdx,
                        LoadedSceneData& outScene,
                        MapManifest& outManifest) {
    if (mapId == GameMapId::BlacksiteArena) {
        i32 lmIdx = defaultLightmapTexIdx;
        ProceduralArena::buildEnvironment(true, false, outScene, lmIdx);
        outScene.loadedMapName = "BLACKSITE_CQB";
        populateBlacksiteManifest(outManifest);
        return true;
    }

    if (mapId == GameMapId::DeltaFiringRange) {
        i32 lmIdx = defaultLightmapTexIdx;
        ProceduralArena::buildEnvironment(false, false, outScene, lmIdx);
        buildDeltaForceFiringRange(platform, astcSupported, lmIdx, outScene, outManifest);
        return true;
    }

    if (mapId == GameMapId::Drydock7) {
        i32 lmIdx = defaultLightmapTexIdx;
        ProceduralArena::buildEnvironment(false, false, outScene, lmIdx);
        if (Drydock7Loader::load(platform, lmIdx, outScene, outManifest)) {
            return true;
        }
    }

    i32 lmIdx = defaultLightmapTexIdx;
    ProceduralArena::buildEnvironment(false, false, outScene, lmIdx);
    loadUrbanDistrict(platform, astcSupported, lmIdx, outScene, outManifest);

    if (mapId == GameMapId::PortTemperaBlitz) {
        applyPortTemperaBlitzOverrides(outManifest);
        outScene.loadedMapName = "PORT_TEMPERA_BLZ";
    }
    return true;
}

bool MapLoader::loadUrbanDistrict(const PlatformServices& platform,
                                  bool astcSupported,
                                  i32 defaultLightmapTexIdx,
                                  LoadedSceneData& outScene,
                                  MapManifest& outManifest) {
    outManifest = MapManifest{};

    // Optional external map_manifest.json sidecar override
    bool manifestParsed = false;
    {
        std::vector<u8> bytes;
        if (platform.readBinaryAsset("maps/urban_district/map_manifest.json", bytes) && !bytes.empty()) {
            const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            manifestParsed = parseManifestJson(text, outManifest);
        }
    }

    i32 mapLightmapIdx = defaultLightmapTexIdx;
    if (!outManifest.lightmapPath.empty()) {
        ImageData lmImg{};
        if (TextureLoader::loadFromAsset(platform, outManifest.lightmapPath, false, astcSupported, lmImg)) {
            outScene.textures.push_back(std::move(lmImg));
            mapLightmapIdx = static_cast<i32>(outScene.textures.size() - 1);
        }
    }

    // Attempt to load external .glb map if user packages one; otherwise build flagship Arbor Vale BR Island!
    if (GltfLoader::loadFromAsset(platform, "maps/urban_district/map_visual.glb",
                                  astcSupported, false, mapLightmapIdx, outScene)) {
        outScene.loadedMapName = "ARBOR_VALE_GLB";
        if (!manifestParsed || outManifest.botSpawns.empty() || outManifest.patrolWaypoints.empty()) {
            MapManifest fallback{};
            populateDefaultUrbanManifest(fallback);
            if (outManifest.botSpawns.empty()) outManifest.botSpawns = std::move(fallback.botSpawns);
            if (outManifest.coverNodes.empty()) outManifest.coverNodes = std::move(fallback.coverNodes);
            if (outManifest.patrolWaypoints.empty()) outManifest.patrolWaypoints = std::move(fallback.patrolWaypoints);
            if (outManifest.pois.empty()) outManifest.pois = std::move(fallback.pois);
            if (outManifest.lootSpawns.empty()) outManifest.lootSpawns = std::move(fallback.lootSpawns);
        }
        return true;
    }

    buildArborValeIsland(platform, astcSupported, mapLightmapIdx, outScene, outManifest);
    return true;
}

} // namespace g68
