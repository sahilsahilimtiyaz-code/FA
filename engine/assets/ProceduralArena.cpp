#include "engine/assets/ProceduralArena.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace g68 {

namespace {

AABB computeBounds(const Vertex* verts, size_t count) noexcept {
    AABB box;
    box.min[0] = box.min[1] = box.min[2] = std::numeric_limits<f32>::max();
    box.max[0] = box.max[1] = box.max[2] = std::numeric_limits<f32>::lowest();
    for (size_t i = 0; i < count; ++i) {
        const glm::vec3& p = verts[i].pos;
        box.min[0] = std::min(box.min[0], p.x);
        box.min[1] = std::min(box.min[1], p.y);
        box.min[2] = std::min(box.min[2], p.z);
        box.max[0] = std::max(box.max[0], p.x);
        box.max[1] = std::max(box.max[1], p.y);
        box.max[2] = std::max(box.max[2], p.z);
    }
    return box;
}

AABB transformAABB(const AABB& local, const glm::mat4& m) noexcept {
    AABB world;
    world.min[0] = world.min[1] = world.min[2] = std::numeric_limits<f32>::max();
    world.max[0] = world.max[1] = world.max[2] = std::numeric_limits<f32>::lowest();
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 corner(
            (i & 1) ? local.max[0] : local.min[0],
            (i & 2) ? local.max[1] : local.min[1],
            (i & 4) ? local.max[2] : local.min[2]
        );
        const glm::vec3 tp = glm::vec3(m * glm::vec4(corner, 1.0f));
        world.min[0] = std::min(world.min[0], tp.x);
        world.min[1] = std::min(world.min[1], tp.y);
        world.min[2] = std::min(world.min[2], tp.z);
        world.max[0] = std::max(world.max[0], tp.x);
        world.max[1] = std::max(world.max[1], tp.y);
        world.max[2] = std::max(world.max[2], tp.z);
    }
    return world;
}

u32 appendBoxSubmesh(LoadedSceneData& scene, glm::vec3 halfExtents, f32 uvScale, u32 materialIndex) {
    const u32 baseVertex = static_cast<u32>(scene.vertices.size());
    const u32 firstIndex = static_cast<u32>(scene.indices.size());

    struct FaceDef {
        glm::vec3 n;
        glm::vec3 u;
        glm::vec3 v;
    };
    static constexpr FaceDef kFaces[6] = {
        {{ 0,  0,  1}, { 1,  0,  0}, { 0,  1,  0}},
        {{ 0,  0, -1}, {-1,  0,  0}, { 0,  1,  0}},
        {{ 1,  0,  0}, { 0,  0, -1}, { 0,  1,  0}},
        {{-1,  0,  0}, { 0,  0,  1}, { 0,  1,  0}},
        {{ 0,  1,  0}, { 1,  0,  0}, { 0,  0, -1}},
        {{ 0, -1,  0}, { 1,  0,  0}, { 0,  0,  1}},
    };

    for (const FaceDef& f : kFaces) {
        const u32 faceStart = static_cast<u32>(scene.vertices.size()) - baseVertex;
        const glm::vec3 center = f.n * halfExtents;
        const glm::vec3 du = f.u * halfExtents;
        const glm::vec3 dv = f.v * halfExtents;
        const f32 spanU = glm::length(du) * 2.0f * uvScale;
        const f32 spanV = glm::length(dv) * 2.0f * uvScale;

        const glm::vec3 p0 = center - du - dv;
        const glm::vec3 p1 = center + du - dv;
        const glm::vec3 p2 = center + du + dv;
        const glm::vec3 p3 = center - du + dv;
        const glm::vec4 tangent(glm::normalize(f.u), 1.0f);

        scene.vertices.push_back({p0, f.n, {0.0f, 0.0f}, tangent, {0.5f, 0.5f}});
        scene.vertices.push_back({p1, f.n, {spanU, 0.0f}, tangent, {0.5f, 0.5f}});
        scene.vertices.push_back({p2, f.n, {spanU, spanV}, tangent, {0.5f, 0.5f}});
        scene.vertices.push_back({p3, f.n, {0.0f, spanV}, tangent, {0.5f, 0.5f}});

        scene.indices.push_back(faceStart + 0);
        scene.indices.push_back(faceStart + 1);
        scene.indices.push_back(faceStart + 2);
        scene.indices.push_back(faceStart + 0);
        scene.indices.push_back(faceStart + 2);
        scene.indices.push_back(faceStart + 3);
    }

    MeshSubmesh sub;
    sub.firstIndex = firstIndex;
    sub.indexCount = 36;
    sub.vertexOffset = static_cast<i32>(baseVertex);
    sub.materialIndex = materialIndex;
    sub.localBounds = computeBounds(scene.vertices.data() + baseVertex, 24);
    scene.submeshes.push_back(sub);
    return static_cast<u32>(scene.submeshes.size() - 1);
}

// Appends a smooth-shaded anatomical capsule segment (p0 -> p1 with elliptical radii rx/ry and
// rounded multi-ring hemispherical end caps) for realistic organic fingers, palms, wrists, and forearms.
void appendTaperedLimbVerts(LoadedSceneData& scene, u32 baseVertex,
                            glm::vec3 p0, glm::vec3 p1,
                            glm::vec2 r0, glm::vec2 r1, u32 segs = 12) {
    const glm::vec3 axis = p1 - p0;
    const f32 len = glm::length(axis);
    if (len < 1e-5f) {
        return;
    }
    const glm::vec3 dir = axis / len;
    const glm::vec3 ref = (std::abs(dir.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 right = glm::normalize(glm::cross(ref, dir));
    const glm::vec3 up = glm::normalize(glm::cross(dir, right));

    constexpr f32 kTwoPi = 6.283185307f;
    // 6-ring sculpted profile: rounded proximal cap -> slight organic mid-swell -> rounded distal cap
    struct RingDef { f32 tLen; f32 capPush; f32 radScale; f32 vCoord; };
    const f32 capR0 = std::min(r0.x, r0.y) * 0.62f;
    const f32 capR1 = std::min(r1.x, r1.y) * 0.62f;
    const RingDef rings[6] = {
        {0.00f, -capR0 * 0.95f, 0.28f, 0.00f},
        {0.00f, -capR0 * 0.45f, 0.82f, 0.08f},
        {0.18f,  0.00f,         1.02f, 0.25f},
        {0.82f,  0.00f,         1.01f, 0.75f},
        {1.00f,  capR1 * 0.45f, 0.82f, 0.92f},
        {1.00f,  capR1 * 0.95f, 0.28f, 1.00f},
    };
    const u32 stride = segs + 1;
    const u32 ringStart = static_cast<u32>(scene.vertices.size()) - baseVertex;
    const f32 vSpan = std::max(0.25f, len * 5.2f);

    for (u32 r = 0; r < 6; ++r) {
        const glm::vec3 c = glm::mix(p0, p1, rings[r].tLen) + dir * rings[r].capPush;
        const glm::vec2 rad = glm::mix(r0, r1, rings[r].tLen) * rings[r].radScale;
        const f32 capTilt = (r == 0) ? -0.78f : ((r == 1) ? -0.28f : ((r == 4) ? 0.28f : ((r == 5) ? 0.78f : 0.0f)));

        for (u32 s = 0; s <= segs; ++s) {
            const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
            const f32 ang = u * kTwoPi;
            const f32 ca = std::cos(ang);
            const f32 sa = std::sin(ang);

            const glm::vec3 radialN = glm::normalize(right * (ca / std::max(rad.x, 1e-4f)) + up * (sa / std::max(rad.y, 1e-4f)));
            const glm::vec3 n = glm::normalize(radialN * std::sqrt(std::max(0.05f, 1.0f - capTilt * capTilt)) + dir * capTilt);
            const glm::vec4 tan(dir, 1.0f);
            const glm::vec3 pos = c + right * (ca * rad.x) + up * (sa * rad.y);
            scene.vertices.push_back({pos, n, {u, rings[r].vCoord * vSpan}, tan, {0.5f, 0.5f}});
        }
    }

    for (u32 r = 0; r < 5; ++r) {
        for (u32 s = 0; s < segs; ++s) {
            const u32 i0 = ringStart + r * stride + s;
            const u32 i1 = i0 + stride;
            const u32 i2 = i0 + 1;
            const u32 i3 = i1 + 1;
            scene.indices.push_back(i0);
            scene.indices.push_back(i2);
            scene.indices.push_back(i3);
            scene.indices.push_back(i0);
            scene.indices.push_back(i3);
            scene.indices.push_back(i1);
        }
    }

    // Smooth closed poles on both ends
    const u32 pole0 = static_cast<u32>(scene.vertices.size()) - baseVertex;
    scene.vertices.push_back({p0 - dir * (capR0 * 1.05f), -dir, {0.5f, 0.0f}, {right, 1.0f}, {0.5f, 0.5f}});
    const u32 pole1 = static_cast<u32>(scene.vertices.size()) - baseVertex;
    scene.vertices.push_back({p1 + dir * (capR1 * 1.05f),  dir, {0.5f, vSpan}, {right, 1.0f}, {0.5f, 0.5f}});

    for (u32 s = 0; s < segs; ++s) {
        scene.indices.push_back(pole0);
        scene.indices.push_back(ringStart + s + 1);
        scene.indices.push_back(ringStart + s);

        const u32 topRing = ringStart + 5 * stride;
        scene.indices.push_back(pole1);
        scene.indices.push_back(topRing + s);
        scene.indices.push_back(topRing + s + 1);
    }
}

// Appends a sculpted smooth ellipsoid (used for anatomical MCP/PIP knuckles, thenar pad, fingertips, watch case)
void appendEllipsoidVerts(LoadedSceneData& scene, u32 baseVertex,
                          glm::vec3 center, glm::vec3 radii, u32 rings = 6, u32 segs = 10) {
    constexpr f32 kPi = 3.14159265359f;
    constexpr f32 kTwoPi = 6.28318530718f;
    const u32 start = static_cast<u32>(scene.vertices.size()) - baseVertex;
    const u32 stride = segs + 1;

    for (u32 r = 0; r <= rings; ++r) {
        const f32 v = static_cast<f32>(r) / static_cast<f32>(rings);
        const f32 phi = v * kPi;
        const f32 sp = std::sin(phi);
        const f32 cp = std::cos(phi);
        for (u32 s = 0; s <= segs; ++s) {
            const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
            const f32 theta = u * kTwoPi;
            const f32 st = std::sin(theta);
            const f32 ct = std::cos(theta);
            const glm::vec3 dir(sp * ct, cp, sp * st);
            const glm::vec3 pos = center + dir * radii;
            const glm::vec3 n = glm::normalize(glm::vec3(
                dir.x / std::max(radii.x, 1e-4f),
                dir.y / std::max(radii.y, 1e-4f),
                dir.z / std::max(radii.z, 1e-4f)));
            const glm::vec3 t = glm::normalize(glm::vec3(-st, 0.0f, ct) + glm::vec3(1e-5f, 0.0f, 0.0f));
            scene.vertices.push_back({pos, n, {u, v}, {t, 1.0f}, {0.5f, 0.5f}});
        }
    }
    for (u32 r = 0; r < rings; ++r) {
        for (u32 s = 0; s < segs; ++s) {
            const u32 i0 = start + r * stride + s;
            const u32 i1 = i0 + stride;
            const u32 i2 = i0 + 1;
            const u32 i3 = i1 + 1;
            scene.indices.push_back(i0);
            scene.indices.push_back(i1);
            scene.indices.push_back(i2);
            scene.indices.push_back(i2);
            scene.indices.push_back(i1);
            scene.indices.push_back(i3);
        }
    }
}

// Appends a sculpted cylindrical disc/ring oriented along an arbitrary axis (for tactical watch bezel & dial)
void appendCylinderDiscVerts(LoadedSceneData& scene, u32 baseVertex,
                             glm::vec3 center, glm::vec3 axisDir, f32 radius, f32 halfHeight, u32 segs = 16) {
    const glm::vec3 dir = glm::normalize(axisDir);
    const glm::vec3 ref = (std::abs(dir.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 right = glm::normalize(glm::cross(ref, dir));
    const glm::vec3 up = glm::normalize(glm::cross(dir, right));
    constexpr f32 kTwoPi = 6.28318530718f;

    const glm::vec3 p0 = center - dir * halfHeight;
    const glm::vec3 p1 = center + dir * halfHeight;
    const u32 ringStart = static_cast<u32>(scene.vertices.size()) - baseVertex;
    for (u32 s = 0; s <= segs; ++s) {
        const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
        const f32 ang = u * kTwoPi;
        const glm::vec3 rn = right * std::cos(ang) + up * std::sin(ang);
        scene.vertices.push_back({p0 + rn * radius, rn, {u, 0.0f}, {dir, 1.0f}, {0.5f, 0.5f}});
        scene.vertices.push_back({p1 + rn * radius, rn, {u, 1.0f}, {dir, 1.0f}, {0.5f, 0.5f}});
    }
    for (u32 s = 0; s < segs; ++s) {
        const u32 i0 = ringStart + s * 2;
        scene.indices.push_back(i0);
        scene.indices.push_back(i0 + 2);
        scene.indices.push_back(i0 + 3);
        scene.indices.push_back(i0);
        scene.indices.push_back(i0 + 3);
        scene.indices.push_back(i0 + 1);
    }
    // Top & bottom flat faces
    const u32 cBot = static_cast<u32>(scene.vertices.size()) - baseVertex;
    scene.vertices.push_back({p0, -dir, {0.5f, 0.5f}, {right, 1.0f}, {0.5f, 0.5f}});
    const u32 cTop = static_cast<u32>(scene.vertices.size()) - baseVertex;
    scene.vertices.push_back({p1,  dir, {0.5f, 0.5f}, {right, 1.0f}, {0.5f, 0.5f}});
    const u32 topStart = static_cast<u32>(scene.vertices.size()) - baseVertex;
    for (u32 s = 0; s <= segs; ++s) {
        const f32 u = static_cast<f32>(s) / static_cast<f32>(segs);
        const f32 ang = u * kTwoPi;
        const glm::vec3 rn = right * std::cos(ang) + up * std::sin(ang);
        scene.vertices.push_back({p0 + rn * radius, -dir, {0.5f + std::cos(ang) * 0.5f, 0.5f + std::sin(ang) * 0.5f}, {right, 1.0f}, {0.5f, 0.5f}});
        scene.vertices.push_back({p1 + rn * radius,  dir, {0.5f + std::cos(ang) * 0.5f, 0.5f + std::sin(ang) * 0.5f}, {right, 1.0f}, {0.5f, 0.5f}});
    }
    for (u32 s = 0; s < segs; ++s) {
        const u32 b0 = topStart + s * 2;
        scene.indices.push_back(cBot);
        scene.indices.push_back(b0 + 2);
        scene.indices.push_back(b0);

        scene.indices.push_back(cTop);
        scene.indices.push_back(b0 + 1);
        scene.indices.push_back(b0 + 3);
    }
}

void addViewmodelBox(LoadedSceneData& scene, u32 slotIdx, glm::vec3 center, glm::vec3 halfExtents,
                     u32 materialIndex, WeaponPartRole role, glm::mat4 extraRot = glm::mat4(1.0f)) {
    const u32 subIdx = appendBoxSubmesh(scene, halfExtents, 1.0f, materialIndex);
    const glm::mat4 model = glm::translate(glm::mat4(1.0f), center) * extraRot;
    SceneInstance inst;
    inst.model = model;
    inst.submeshIndex = subIdx;
    inst.materialIndex = materialIndex;
    inst.worldBounds = transformAABB(scene.submeshes[subIdx].localBounds, model);
    inst.castsShadow = false;
    inst.useLightmap = false;
    inst.isViewmodel = true;
    inst.partRole = role;
    scene.weaponSlots[slotIdx].parts.push_back(inst);
}

// Builds a ground/floor slab with world-mapped UV1 lightmap coords [0, 1] across [-48, 48]
u32 appendGroundSubmesh(LoadedSceneData& scene, glm::vec3 halfExtents, f32 uvScale, u32 materialIndex) {
    const u32 subIdx = appendBoxSubmesh(scene, halfExtents, uvScale, materialIndex);
    const MeshSubmesh& sub = scene.submeshes[subIdx];
    for (u32 v = 0; v < 24; ++v) {
        Vertex& vert = scene.vertices[static_cast<u32>(sub.vertexOffset) + v];
        vert.uv1 = {
            std::clamp(vert.pos.x / 96.0f + 0.5f, 0.0f, 1.0f),
            std::clamp(vert.pos.z / 96.0f + 0.5f, 0.0f, 1.0f),
        };
    }
    return subIdx;
}

void addWorldInstance(LoadedSceneData& scene, u32 submeshIdx, const glm::mat4& model,
                      bool castsShadow = true, bool useLightmap = true, bool addCollision = true,
                      SurfaceMaterial surface = SurfaceMaterial::Concrete) {
    const MeshSubmesh& sub = scene.submeshes[submeshIdx];
    SceneInstance inst;
    inst.model = model;
    inst.submeshIndex = submeshIdx;
    inst.materialIndex = sub.materialIndex;
    inst.worldBounds = transformAABB(sub.localBounds, model);
    inst.castsShadow = castsShadow;
    inst.useLightmap = useLightmap;
    inst.isViewmodel = false;
    scene.instances.push_back(inst);

    if (addCollision) {
        for (u32 i = 0; i + 2 < sub.indexCount; i += 3) {
            const u32 ia = static_cast<u32>(sub.vertexOffset) + scene.indices[sub.firstIndex + i + 0];
            const u32 ib = static_cast<u32>(sub.vertexOffset) + scene.indices[sub.firstIndex + i + 1];
            const u32 ic = static_cast<u32>(sub.vertexOffset) + scene.indices[sub.firstIndex + i + 2];
            scene.collisionTriangles.push_back({
                glm::vec3(model * glm::vec4(scene.vertices[ia].pos, 1.0f)),
                glm::vec3(model * glm::vec4(scene.vertices[ib].pos, 1.0f)),
                glm::vec3(model * glm::vec4(scene.vertices[ic].pos, 1.0f)),
                surface,
            });
        }
    }
}

} // namespace

void ProceduralArena::buildEnvironment(bool buildFallbackMap,
                                       bool buildFallbackWeapon,
                                       LoadedSceneData& outScene,
                                       i32& outLightmapTexIdx) {
    // Shared default/fallback textures (fixed indices 0..13 when initialized once)
    if (outScene.textures.empty()) {
        outScene.textures.push_back(TextureLoader::makeSolidColor(255, 255, 255, 255, false)); // 0: white
        outScene.textures.push_back(TextureLoader::makeSolidColor(128, 128, 255, 255, false)); // 1: flat normal
        outScene.textures.push_back(TextureLoader::makeSolidColor(0, 0, 0, 255, true));        // 2: black
        outScene.textures.push_back(TextureLoader::makeProceduralLightmap(256));                 // 3: lightmap (UNORM)
        outScene.textures.push_back(TextureLoader::makeConcreteAlbedo(256));                   // 4
        outScene.textures.push_back(TextureLoader::makeConcreteNormal(256));                   // 5
        outScene.textures.push_back(TextureLoader::makeConcreteMR(256, 212, 6));               // 6
        outScene.textures.push_back(TextureLoader::makeGridFloorAlbedo(256));                  // 7: weathered urban asphalt
        outScene.textures.push_back(TextureLoader::makeConcreteMR(256, 198, 10));              // 8: asphalt roughness
        outScene.textures.push_back(TextureLoader::makeMetalCrateAlbedo(256));                 // 9
        outScene.textures.push_back(TextureLoader::makeMetalCrateMR(256));                     // 10
        outScene.textures.push_back(TextureLoader::makeSolidColor(115, 122, 134, 255, true));  // 11: anodized gunmetal
        outScene.textures.push_back(TextureLoader::makeConcreteMR(64, 122, 212));              // 12: matte gunmetal rough=0.48 metal=0.83
        outScene.textures.push_back(TextureLoader::makeSolidColor(255, 64, 48, 255, true));    // 13: optic reticle red
    }

    constexpr u32 whiteTex = 0;
    constexpr u32 flatNormalTex = 1;
    constexpr u32 blackTex = 2;
    constexpr u32 lightmapTex = 3;
    outLightmapTexIdx = static_cast<i32>(lightmapTex);
    constexpr u32 concreteAlbedo = 4;
    constexpr u32 concreteNormal = 5;
    constexpr u32 concreteMR = 6;
    constexpr u32 floorAlbedo = 7;
    constexpr u32 floorMR = 8;
    constexpr u32 crateAlbedo = 9;
    constexpr u32 crateMR = 10;

    auto makeMat = [&](glm::vec4 color, f32 metal, f32 rough, f32 emissiveStr, glm::vec3 emissiveCol,
                       u32 albedo, u32 normal, u32 mr, i32 lm,
                       u32 surfaceClass = 0, f32 detailStr = 0.0f, f32 edgeWear = 0.0f, f32 grainScale = 220.0f) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.emissiveStrength = emissiveStr;
        md.emissiveFactor = emissiveCol;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = static_cast<i32>(albedo);
        md.normalTexIndex = static_cast<i32>(normal);
        md.mrTexIndex = static_cast<i32>(mr);
        md.occlusionTexIndex = static_cast<i32>(whiteTex);
        md.emissiveTexIndex = (emissiveStr > 0.0f) ? static_cast<i32>(whiteTex) : static_cast<i32>(blackTex);
        md.lightmapTexIndex = lm;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = edgeWear;
        md.grainScale = grainScale;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    if (buildFallbackMap) {
        const u32 matFloor = makeMat({1.0f, 1.0f, 1.0f, 1.0f}, 1.0f, 1.0f, 0.0f, {0, 0, 0},
                                     floorAlbedo, concreteNormal, floorMR, outLightmapTexIdx);
        const u32 matConcrete = makeMat({0.95f, 0.93f, 0.89f, 1.0f}, 1.0f, 1.0f, 0.0f, {0, 0, 0},
                                        concreteAlbedo, concreteNormal, concreteMR, outLightmapTexIdx);
        const u32 matPlinth = makeMat({0.58f, 0.57f, 0.55f, 1.0f}, 1.0f, 1.0f, 0.0f, {0, 0, 0},
                                      concreteAlbedo, concreteNormal, concreteMR, outLightmapTexIdx);
        const u32 matBarrier = makeMat({0.80f, 0.77f, 0.72f, 1.0f}, 1.0f, 1.0f, 0.0f, {0, 0, 0},
                                       concreteAlbedo, concreteNormal, concreteMR, outLightmapTexIdx);
        const u32 matCrate = makeMat({1.0f, 1.0f, 1.0f, 1.0f}, 1.0f, 1.0f, 0.0f, {0, 0, 0},
                                     crateAlbedo, flatNormalTex, crateMR, outLightmapTexIdx);
        const u32 matDarkSteel = makeMat({0.19f, 0.21f, 0.24f, 1.0f}, 0.78f, 0.44f, 0.0f, {0, 0, 0},
                                         whiteTex, flatNormalTex, whiteTex, outLightmapTexIdx);
        const u32 matWindowGlass = makeMat({0.06f, 0.09f, 0.12f, 1.0f}, 0.14f, 0.14f, 0.0f, {0, 0, 0},
                                           whiteTex, flatNormalTex, whiteTex, -1);
        const u32 matHazardTrim = makeMat({0.66f, 0.45f, 0.14f, 1.0f}, 0.15f, 0.65f, 0.0f, {0, 0, 0},
                                          whiteTex, flatNormalTex, whiteTex, outLightmapTexIdx);

        const u32 subGround     = appendGroundSubmesh(outScene, {48.0f, 0.25f, 48.0f}, 0.25f, matFloor);
        const u32 subTower      = appendBoxSubmesh(outScene, {4.5f, 5.5f, 4.5f}, 0.25f, matConcrete);
        const u32 subTowerCap   = appendBoxSubmesh(outScene, {4.75f, 0.35f, 4.75f}, 0.25f, matDarkSteel);
        const u32 subTowerBase  = appendBoxSubmesh(outScene, {4.72f, 0.65f, 4.72f}, 0.25f, matPlinth);
        const u32 subWindowBand = appendBoxSubmesh(outScene, {3.4f, 0.85f, 4.58f}, 0.25f, matWindowGlass);
        const u32 subWallLong   = appendBoxSubmesh(outScene, {12.0f, 3.0f, 0.6f}, 0.25f, matConcrete);
        const u32 subWallCoping = appendBoxSubmesh(outScene, {12.05f, 0.18f, 0.74f}, 0.25f, matDarkSteel);
        const u32 subBridge     = appendBoxSubmesh(outScene, {6.0f, 0.4f, 2.4f}, 0.25f, matConcrete);
        const u32 subBridgeRail = appendBoxSubmesh(outScene, {6.0f, 0.12f, 0.12f}, 0.25f, matHazardTrim);
        const u32 subRamp       = appendBoxSubmesh(outScene, {2.0f, 0.25f, 6.2f}, 0.35f, matConcrete);
        const u32 subBarrier    = appendBoxSubmesh(outScene, {1.4f, 0.65f, 0.35f}, 0.5f, matBarrier);
        const u32 subCrate      = appendBoxSubmesh(outScene, {0.75f, 0.75f, 0.75f}, 0.66f, matCrate);
        const u32 subPillar     = appendBoxSubmesh(outScene, {0.6f, 2.8f, 0.6f}, 0.4f, matConcrete);
        const u32 subPillarBase = appendBoxSubmesh(outScene, {0.74f, 0.32f, 0.74f}, 0.4f, matPlinth);

        // Ground slab (top at y = 0)
        addWorldInstance(outScene, subGround, glm::translate(glm::mat4(1.0f), {0.0f, -0.25f, 0.0f}), false, true, true);

        // Perimeter tactical compound walls + dark steel roof coping
        const glm::mat4 wallTransforms[] = {
            glm::translate(glm::mat4(1.0f), {0.0f, 3.0f, -28.0f}),
            glm::translate(glm::mat4(1.0f), {-24.0f, 3.0f, -28.0f}),
            glm::translate(glm::mat4(1.0f), {24.0f, 3.0f, -28.0f}),
            glm::translate(glm::mat4(1.0f), {0.0f, 3.0f, 28.0f}),
            glm::rotate(glm::translate(glm::mat4(1.0f), {-28.0f, 3.0f, 0.0f}), glm::radians(90.0f), {0, 1, 0}),
            glm::rotate(glm::translate(glm::mat4(1.0f), {28.0f, 3.0f, 0.0f}), glm::radians(90.0f), {0, 1, 0}),
        };
        for (const glm::mat4& wm : wallTransforms) {
            addWorldInstance(outScene, subWallLong, wm, true, true, true);
            addWorldInstance(outScene, subWallCoping, wm * glm::translate(glm::mat4(1.0f), {0.0f, 3.12f, 0.0f}), false, true, false);
        }

        // Multi-story concrete towers with plinth bases, recessed dark window bands, and rooftop steel parapets
        const glm::vec3 towerPositions[] = {
            {-14.0f, 5.5f, -14.0f},
            { 14.0f, 5.5f, -14.0f},
            {-15.0f, 5.5f,  12.0f},
            { 15.0f, 5.5f,  12.0f},
        };
        for (const glm::vec3& tp : towerPositions) {
            addWorldInstance(outScene, subTower, glm::translate(glm::mat4(1.0f), tp), true, true, true);
            addWorldInstance(outScene, subTowerBase, glm::translate(glm::mat4(1.0f), {tp.x, 0.65f, tp.z}), false, true, false);
            addWorldInstance(outScene, subTowerCap, glm::translate(glm::mat4(1.0f), {tp.x, 11.15f, tp.z}), true, true, false);
            // Two stories of dark tinted horizontal architectural window bands
            for (const f32 wy : {4.2f, 8.2f}) {
                addWorldInstance(outScene, subWindowBand, glm::translate(glm::mat4(1.0f), {tp.x, wy, tp.z}), false, false, false);
                addWorldInstance(outScene, subWindowBand,
                                 glm::rotate(glm::translate(glm::mat4(1.0f), {tp.x, wy, tp.z}), glm::radians(90.0f), {0, 1, 0}),
                                 false, false, false);
            }
        }

        // Elevated tactical catwalk bridges + ochre hazard curb trim
        const glm::mat4 bridgeA = glm::translate(glm::mat4(1.0f), {0.0f, 4.2f, -14.0f});
        const glm::mat4 bridgeB = glm::rotate(glm::translate(glm::mat4(1.0f), {-14.5f, 4.2f, -1.0f}), glm::radians(90.0f), {0, 1, 0});
        addWorldInstance(outScene, subBridge, bridgeA, true, true, true);
        addWorldInstance(outScene, subBridge, bridgeB, true, true, true);
        for (const glm::mat4& bm : {bridgeA, bridgeB}) {
            addWorldInstance(outScene, subBridgeRail, bm * glm::translate(glm::mat4(1.0f), {0.0f, 0.45f, 2.35f}), false, true, false);
            addWorldInstance(outScene, subBridgeRail, bm * glm::translate(glm::mat4(1.0f), {0.0f, 0.45f, -2.35f}), false, true, false);
        }

        // Walkable concrete ramp up to the -14m catwalk bridge (tests Jolt slope/step traversal)
        glm::mat4 rampM = glm::translate(glm::mat4(1.0f), {0.0f, 2.0f, -7.2f});
        rampM = glm::rotate(rampM, glm::radians(-34.0f), {1, 0, 0});
        addWorldInstance(outScene, subRamp, rampM, true, true, true);

        // Mid-lane colonnade pillars with concrete plinth bases
        for (int i = -2; i <= 2; ++i) {
            const f32 z = static_cast<f32>(i) * 7.5f;
            addWorldInstance(outScene, subPillar, glm::translate(glm::mat4(1.0f), {-6.5f, 2.8f, z}), true, true, true);
            addWorldInstance(outScene, subPillar, glm::translate(glm::mat4(1.0f), { 6.5f, 2.8f, z}), true, true, true);
            addWorldInstance(outScene, subPillarBase, glm::translate(glm::mat4(1.0f), {-6.5f, 0.32f, z}), false, true, false);
            addWorldInstance(outScene, subPillarBase, glm::translate(glm::mat4(1.0f), { 6.5f, 0.32f, z}), false, true, false);
        }

        // Cover barriers
        const glm::vec3 barrierPositions[] = {
            {-3.5f, 0.65f, -3.5f}, {3.5f, 0.65f, -3.5f},
            {-8.5f, 0.65f, -8.0f}, {8.5f, 0.65f, -8.0f},
            {-3.2f, 0.65f, 4.0f},  {3.2f, 0.65f, 4.0f},
            {0.0f, 0.65f, -19.0f},
        };
        for (size_t i = 0; i < sizeof(barrierPositions) / sizeof(barrierPositions[0]); ++i) {
            glm::mat4 m = glm::translate(glm::mat4(1.0f), barrierPositions[i]);
            if (i == 2 || i == 3) {
                m = glm::rotate(m, glm::radians(25.0f * (i == 2 ? 1.0f : -1.0f)), {0, 1, 0});
            }
            addWorldInstance(outScene, subBarrier, m, true, true, true);
        }

        // Metallic tactical supply crates
        addWorldInstance(outScene, subCrate, glm::translate(glm::mat4(1.0f), {-4.0f, 0.75f, -13.5f}));
        addWorldInstance(outScene, subCrate, glm::rotate(glm::translate(glm::mat4(1.0f), {-2.4f, 0.75f, -13.2f}), glm::radians(18.0f), {0, 1, 0}));
        addWorldInstance(outScene, subCrate, glm::rotate(glm::translate(glm::mat4(1.0f), {-3.2f, 2.25f, -13.35f}), glm::radians(-10.0f), {0, 1, 0}));
        addWorldInstance(outScene, subCrate, glm::translate(glm::mat4(1.0f), {5.2f, 0.75f, -2.5f}));
        addWorldInstance(outScene, subCrate, glm::rotate(glm::translate(glm::mat4(1.0f), {5.6f, 2.25f, -2.4f}), glm::radians(32.0f), {0, 1, 0}));
        addWorldInstance(outScene, subCrate, glm::translate(glm::mat4(1.0f), {-10.0f, 0.75f, 3.0f}));
        addWorldInstance(outScene, subCrate, glm::translate(glm::mat4(1.0f), {10.5f, 0.75f, 5.5f}));
    }

    if (buildFallbackWeapon) {
        buildFallbackWeaponSlot(0, outScene);
    }

    // Build shared 3D brass shell casing cylinder submesh once for shell ejection FX
    if (!outScene.hasShellMesh) {
        const u32 matBrass = makeMat({0.88f, 0.66f, 0.22f, 1.0f}, 0.94f, 0.24f, 0.0f, {0, 0, 0},
                                     whiteTex, flatNormalTex, whiteTex, -1, 5u, 0.35f, 0.18f, 280.0f);
        const u32 baseVertex = static_cast<u32>(outScene.vertices.size());
        const u32 firstIndex = static_cast<u32>(outScene.indices.size());
        constexpr u32 kSegs = 8;
        constexpr f32 kRadius = 0.0052f;
        constexpr f32 kHalfLen = 0.022f;
        for (u32 s = 0; s < kSegs; ++s) {
            const f32 a0 = (static_cast<f32>(s) / static_cast<f32>(kSegs)) * 6.2831853f;
            const f32 a1 = (static_cast<f32>(s + 1) / static_cast<f32>(kSegs)) * 6.2831853f;
            const glm::vec3 n0 = glm::normalize(glm::vec3(std::cos(a0), std::sin(a0), 0.0f));
            const glm::vec3 n1 = glm::normalize(glm::vec3(std::cos(a1), std::sin(a1), 0.0f));
            const glm::vec4 t{0.0f, 0.0f, 1.0f, 1.0f};
            const u32 vBase = static_cast<u32>(outScene.vertices.size()) - baseVertex;
            outScene.vertices.push_back({{n0.x * kRadius, n0.y * kRadius, -kHalfLen}, n0, {0, 0}, t, {0, 0}});
            outScene.vertices.push_back({{n1.x * kRadius, n1.y * kRadius, -kHalfLen}, n1, {1, 0}, t, {0, 0}});
            outScene.vertices.push_back({{n1.x * kRadius, n1.y * kRadius,  kHalfLen}, n1, {1, 1}, t, {0, 0}});
            outScene.vertices.push_back({{n0.x * kRadius, n0.y * kRadius,  kHalfLen}, n0, {0, 1}, t, {0, 0}});
            outScene.indices.push_back(vBase + 0);
            outScene.indices.push_back(vBase + 1);
            outScene.indices.push_back(vBase + 2);
            outScene.indices.push_back(vBase + 0);
            outScene.indices.push_back(vBase + 2);
            outScene.indices.push_back(vBase + 3);
        }
        MeshSubmesh sub;
        sub.firstIndex = firstIndex;
        sub.indexCount = kSegs * 6;
        sub.vertexOffset = static_cast<i32>(baseVertex);
        sub.materialIndex = matBrass;
        sub.localBounds = computeBounds(outScene.vertices.data() + baseVertex, kSegs * 4);
        outScene.submeshes.push_back(sub);
        outScene.shellSubmeshIndex = static_cast<u32>(outScene.submeshes.size() - 1);
        outScene.shellMaterialIndex = matBrass;
        outScene.hasShellMesh = true;
    }
}

void ProceduralArena::buildFallbackWeaponSlot(u32 slotIdx, LoadedSceneData& outScene) {
    if (slotIdx >= LoadedSceneData::kMaxWeaponSlots || outScene.textures.size() < 13) {
        return;
    }
    constexpr i32 whiteTex = 0;
    constexpr i32 flatNormalTex = 1;
    constexpr i32 blackTex = 2;
    constexpr i32 gunAlbedo = 11;
    constexpr i32 gunMR = 12;

    auto makeSlotMat = [&](glm::vec4 color, f32 metal, f32 rough, i32 albedo, i32 mr,
                           u32 surfaceClass, f32 detailStr, f32 edgeWear, f32 grainScale) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = albedo;
        md.normalTexIndex = flatNormalTex;
        md.mrTexIndex = mr;
        md.occlusionTexIndex = whiteTex;
        md.emissiveTexIndex = blackTex;
        md.lightmapTexIndex = -1;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = edgeWear;
        md.grainScale = grainScale;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    const u32 matGun = makeSlotMat({1.0f, 1.0f, 1.0f, 1.0f}, 1.0f, 1.0f, gunAlbedo, gunMR, 1u, 0.90f, 0.68f, 230.0f);
    const u32 matPolymer = makeSlotMat({0.08f, 0.085f, 0.092f, 1.0f}, 0.08f, 0.66f, whiteTex, whiteTex, 2u, 0.85f, 0.28f, 290.0f);

    WeaponModelData& slot = outScene.weaponSlots[slotIdx];
    const f32 lenScale = (slotIdx == 0) ? 1.0f : 0.78f;

    addViewmodelBox(outScene, slotIdx, {0.0f, 0.0f, 0.0f}, {0.026f, 0.038f, 0.18f * lenScale}, matGun, WeaponPartRole::Body);
    addViewmodelBox(outScene, slotIdx, {0.0f, 0.010f, -0.25f * lenScale}, {0.020f, 0.022f, 0.15f * lenScale}, matPolymer, WeaponPartRole::Body);
    addViewmodelBox(outScene, slotIdx, {0.0f, -0.092f, -0.04f * lenScale}, {0.014f, 0.072f, 0.028f},
                    matPolymer, WeaponPartRole::Magazine, glm::rotate(glm::mat4(1.0f), glm::radians(8.0f), {1.0f, 0.0f, 0.0f}));

    slot.displayName = (slotIdx == 0) ? "M4A1" : "MP5-9MM";
    slot.muzzleLocalPos = {0.0f, 0.012f, -0.42f * lenScale};
    slot.ejectionPortLocalPos = {0.024f, 0.014f, -0.02f};
    slot.opticMountLocalPos = {0.0f, 0.038f, -0.02f};
    slot.rightHandAnchor = {0.0f, -0.055f, 0.06f};
    slot.leftHandAnchor = {0.0f, -0.014f, -0.24f * lenScale};
    slot.magAnchor = {0.0f, -0.092f, -0.04f * lenScale};
    slot.chargingHandleAnchor = {0.0f, 0.036f, 0.10f * lenScale};
    slot.hasOpticMount = true;
    slot.isProceduralFallback = true;
    slot.adsFovDeg = (slotIdx == 0) ? 50.0f : 56.0f;
}

void ProceduralArena::buildWarzoneWeaponSilhouette(u32 slotIdx, const WarzoneWeaponDef& def, LoadedSceneData& outScene) {
    if (slotIdx >= LoadedSceneData::kMaxWeaponSlots || outScene.textures.size() < 3) {
        return;
    }

    constexpr i32 whiteTex = 0;
    constexpr i32 flatNormalTex = 1;
    constexpr i32 blackTex = 2;
    const i32 gunAlbedo = (outScene.textures.size() > 11) ? 11 : whiteTex;
    const i32 gunMR     = (outScene.textures.size() > 12) ? 12 : whiteTex;

    auto makeMat = [&](glm::vec4 color, f32 metal, f32 rough, i32 albedo, i32 mr,
                       u32 surfaceClass, f32 detailStr, f32 edgeWear, f32 grainScale,
                       f32 emissiveStr = 0.0f, glm::vec3 emissiveCol = {0.0f, 0.0f, 0.0f}) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.emissiveStrength = emissiveStr;
        md.emissiveFactor = emissiveCol;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = albedo;
        md.normalTexIndex = flatNormalTex;
        md.mrTexIndex = mr;
        md.occlusionTexIndex = whiteTex;
        md.emissiveTexIndex = (emissiveStr > 0.0f) ? whiteTex : blackTex;
        md.lightmapTexIndex = -1;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = edgeWear;
        md.grainScale = grainScale;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    const u32 matReceiver = makeMat({def.receiverTint, 1.0f}, 0.86f, 0.36f, gunAlbedo, gunMR, 1u, 0.92f, 0.72f, 240.0f);
    const u32 matSteel    = makeMat({0.14f, 0.15f, 0.17f, 1.0f}, 0.92f, 0.30f, whiteTex, whiteTex, 1u, 0.85f, 0.80f, 260.0f);
    const u32 matFurniture= makeMat({def.furnitureTint, 1.0f}, 0.08f, 0.62f, whiteTex, whiteTex, 2u, 0.88f, 0.25f, 290.0f);
    const u32 matBolt     = makeMat({0.42f, 0.44f, 0.47f, 1.0f}, 0.95f, 0.24f, whiteTex, whiteTex, 1u, 0.65f, 0.70f, 210.0f);
    const u32 matBrass    = makeMat({0.88f, 0.66f, 0.22f, 1.0f}, 0.94f, 0.24f, whiteTex, whiteTex, 5u, 0.35f, 0.18f, 280.0f);
    const u32 matScopeGlass = makeMat({0.04f, 0.10f, 0.14f, 1.0f}, 0.15f, 0.08f, whiteTex, whiteTex, 1u, 0.0f, 0.0f, 120.0f,
                                      0.35f, {0.10f, 0.35f, 0.45f});

    WeaponModelData& slot = outScene.weaponSlots[slotIdx];
    slot.parts.clear();
    slot.displayName = def.displayName;
    slot.isProceduralFallback = true;
    slot.hasOpticMount = true;
    slot.hasAuthoredScope = false;
    slot.hasCustomAdsPose = false;
    slot.adsFovDeg = def.adsFovDeg;

    auto addCyl = [&](glm::vec3 a, glm::vec3 b, f32 rA, f32 rB, u32 matIdx, WeaponPartRole role, u32 segs = 12) {
        const u32 baseVertex = static_cast<u32>(outScene.vertices.size());
        const u32 firstIndex = static_cast<u32>(outScene.indices.size());
        appendTaperedLimbVerts(outScene, baseVertex, a, b, {rA, rA}, {rB, rB}, segs);
        const u32 addedVerts = static_cast<u32>(outScene.vertices.size()) - baseVertex;
        const u32 addedIndices = static_cast<u32>(outScene.indices.size()) - firstIndex;
        MeshSubmesh sub;
        sub.firstIndex = firstIndex;
        sub.indexCount = addedIndices;
        sub.vertexOffset = static_cast<i32>(baseVertex);
        sub.materialIndex = matIdx;
        sub.localBounds = computeBounds(outScene.vertices.data() + baseVertex, addedVerts);
        const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
        outScene.submeshes.push_back(sub);

        SceneInstance inst;
        inst.model = glm::mat4(1.0f);
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = sub.localBounds;
        inst.castsShadow = false;
        inst.useLightmap = false;
        inst.isViewmodel = true;
        inst.partRole = role;
        slot.parts.push_back(inst);
    };

    const glm::mat4 gripTilt = glm::rotate(glm::mat4(1.0f), glm::radians(18.0f), {1.0f, 0.0f, 0.0f});

    switch (def.id) {
        case WarzoneWeaponId::KattAmr: {
            // .50 BMG Anti-Materiel Bolt-Action Sniper (heavy fluted barrel, colossal twin-baffle brake, 6x variable optic)
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.010f, -0.02f}, {0.028f, 0.036f, 0.19f}, matReceiver, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.016f, -0.32f}, {0.024f, 0.026f, 0.17f}, matFurniture, WeaponPartRole::Body); // vented chassis shroud
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.048f, -0.10f}, {0.012f, 0.005f, 0.24f}, matSteel, WeaponPartRole::Body); // full picatinny top rail
            addCyl({0.0f, 0.018f, -0.45f}, {0.0f, 0.018f, -0.78f}, 0.0145f, 0.0125f, matSteel, WeaponPartRole::Body, 14);
            // Iconic twin-baffle .50 BMG tank muzzle brake
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.018f, -0.81f}, {0.026f, 0.018f, 0.038f}, matSteel, WeaponPartRole::Body);
            // Heavy skeleton sniper stock + adjustable cheek riser
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.004f, 0.24f}, {0.020f, 0.028f, 0.12f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.036f, 0.23f}, {0.018f, 0.010f, 0.065f}, matFurniture, WeaponPartRole::Body);
            // Pistol grip + trigger
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.056f, 0.095f}, {0.015f, 0.048f, 0.020f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.032f, 0.055f}, {0.003f, 0.012f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // Wide .50 BMG 5-round box magazine
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.068f, -0.08f}, {0.020f, 0.055f, 0.058f}, matSteel, WeaponPartRole::Magazine);
            // Oversized sniper bolt knob (right side)
            addViewmodelBox(outScene, slotIdx, {0.024f, 0.018f, 0.06f}, {0.016f, 0.008f, 0.048f}, matBolt, WeaponPartRole::Bolt);
            addCyl({0.030f, 0.018f, 0.07f}, {0.058f, 0.002f, 0.08f}, 0.0055f, 0.0105f, matBolt, WeaponPartRole::ChargingHandle, 10);
            // Authored 6x High-Magnification Variable Sniper Scope
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.064f, -0.04f}, {0.014f, 0.016f, 0.014f}, matSteel, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.064f, -0.14f}, {0.014f, 0.016f, 0.014f}, matSteel, WeaponPartRole::Body);
            addCyl({0.0f, 0.084f, 0.08f}, {0.0f, 0.084f, -0.20f}, 0.019f, 0.017f, matSteel, WeaponPartRole::Body, 16);
            addCyl({0.0f, 0.084f, -0.20f}, {0.0f, 0.084f, -0.29f}, 0.018f, 0.027f, matSteel, WeaponPartRole::Body, 16);
            addCyl({0.0f, 0.084f, 0.082f}, {0.0f, 0.084f, 0.078f}, 0.016f, 0.016f, matScopeGlass, WeaponPartRole::Body, 14);
            addCyl({0.0f, 0.104f, -0.09f}, {0.0f, 0.118f, -0.09f}, 0.009f, 0.009f, matFurniture, WeaponPartRole::Body, 10); // elevation turret
            // Folded bipod legs beneath handguard
            addCyl({-0.026f, -0.012f, -0.45f}, {-0.030f, -0.018f, -0.27f}, 0.005f, 0.005f, matSteel, WeaponPartRole::Body, 8);
            addCyl({ 0.026f, -0.012f, -0.45f}, { 0.030f, -0.018f, -0.27f}, 0.005f, 0.005f, matSteel, WeaponPartRole::Body, 8);

            slot.muzzleLocalPos = {0.0f, 0.018f, -0.86f};
            slot.ejectionPortLocalPos = {0.030f, 0.022f, -0.01f};
            slot.opticMountLocalPos = {0.0f, 0.084f, -0.06f};
            slot.rightHandAnchor = {0.0f, -0.056f, 0.095f};
            slot.leftHandAnchor = {0.0f, -0.012f, -0.32f};
            slot.magAnchor = {0.0f, -0.068f, -0.08f};
            slot.chargingHandleAnchor = {0.045f, 0.016f, 0.075f};
            slot.hasAuthoredScope = true;
            slot.adsPose = {0.0f, -0.084f, -0.18f};
            slot.hasCustomAdsPose = true;
            break;
        }
        case WarzoneWeaponId::Kar98k: {
            // Classic 7.92mm Walnut Stock Marksman Bolt Rifle + 4x Quickscope Optic
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.004f, -0.08f}, {0.020f, 0.024f, 0.30f}, matFurniture, WeaponPartRole::Body); // full walnut stock body
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.026f, 0.23f}, {0.018f, 0.034f, 0.14f}, matFurniture, WeaponPartRole::Body,
                            glm::rotate(glm::mat4(1.0f), glm::radians(-8.0f), {1.0f, 0.0f, 0.0f}));
            addCyl({0.0f, 0.020f, 0.04f}, {0.0f, 0.020f, -0.12f}, 0.017f, 0.016f, matReceiver, WeaponPartRole::Body, 14); // Mauser steel action
            addCyl({0.0f, 0.020f, -0.12f}, {0.0f, 0.020f, -0.68f}, 0.0125f, 0.0085f, matSteel, WeaponPartRole::Body, 12); // tapered rifle barrel
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.004f, -0.42f}, {0.015f, 0.012f, 0.14f}, matFurniture, WeaponPartRole::Body); // upper wood handguard
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.032f, 0.04f}, {0.003f, 0.011f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // Internal clip magazine well + brass stripper clip accent
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.028f, -0.06f}, {0.014f, 0.020f, 0.045f}, matSteel, WeaponPartRole::Magazine);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.028f, -0.04f}, {0.008f, 0.006f, 0.030f}, matBrass, WeaponPartRole::Bolt);
            // Curved Mauser bolt handle
            addCyl({0.018f, 0.022f, 0.03f}, {0.046f, -0.002f, 0.04f}, 0.0045f, 0.0095f, matBolt, WeaponPartRole::ChargingHandle, 10);
            // Slim 4x Quickscope Marksman Optic
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.046f, -0.02f}, {0.010f, 0.014f, 0.010f}, matSteel, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.046f, -0.14f}, {0.010f, 0.014f, 0.010f}, matSteel, WeaponPartRole::Body);
            addCyl({0.0f, 0.064f, 0.06f}, {0.0f, 0.064f, -0.22f}, 0.015f, 0.020f, matSteel, WeaponPartRole::Body, 16);
            addCyl({0.0f, 0.064f, 0.062f}, {0.0f, 0.064f, 0.058f}, 0.013f, 0.013f, matScopeGlass, WeaponPartRole::Body, 14);

            slot.muzzleLocalPos = {0.0f, 0.020f, -0.71f};
            slot.ejectionPortLocalPos = {0.022f, 0.024f, -0.02f};
            slot.opticMountLocalPos = {0.0f, 0.064f, -0.06f};
            slot.rightHandAnchor = {0.0f, -0.036f, 0.11f};
            slot.leftHandAnchor = {0.0f, -0.012f, -0.32f};
            slot.magAnchor = {0.0f, -0.028f, -0.06f};
            slot.chargingHandleAnchor = {0.038f, 0.014f, 0.038f};
            slot.hasAuthoredScope = true;
            slot.adsPose = {0.0f, -0.064f, -0.16f};
            slot.hasCustomAdsPose = true;
            break;
        }
        case WarzoneWeaponId::BruenMk9: {
            // M249 SAW / Bruen MK9 Squad LMG (heavy receiver, vented heat shield, 60-round box mag + brass ammo belt)
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.008f, -0.02f}, {0.034f, 0.044f, 0.19f}, matReceiver, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.054f, -0.04f}, {0.026f, 0.009f, 0.13f}, matSteel, WeaponPartRole::Body); // hinged feed tray cover
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.016f, -0.32f}, {0.028f, 0.028f, 0.16f}, matSteel, WeaponPartRole::Body); // perforated heat shroud
            addCyl({0.0f, 0.016f, -0.44f}, {0.0f, 0.016f, -0.64f}, 0.013f, 0.011f, matSteel, WeaponPartRole::Body, 12);
            addCyl({0.0f, 0.016f, -0.64f}, {0.0f, 0.016f, -0.69f}, 0.015f, 0.015f, matSteel, WeaponPartRole::Body, 10); // birdcage flash hider
            // Heavy collapsible SAW stock + pistol grip
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.004f, 0.24f}, {0.022f, 0.034f, 0.11f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.058f, 0.09f}, {0.016f, 0.050f, 0.022f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.032f, 0.048f}, {0.003f, 0.011f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // Iconic bulky 60-round OD-green SAW box magazine + exposed brass belt links
            addViewmodelBox(outScene, slotIdx, {-0.006f, -0.092f, -0.08f}, {0.044f, 0.064f, 0.058f}, matFurniture, WeaponPartRole::Magazine);
            addViewmodelBox(outScene, slotIdx, {-0.036f, -0.012f, -0.08f}, {0.012f, 0.026f, 0.032f}, matBrass, WeaponPartRole::Magazine); // exposed 5.56 brass belt
            // Heavy side charging handle
            addViewmodelBox(outScene, slotIdx, {0.036f, 0.014f, -0.02f}, {0.014f, 0.009f, 0.022f}, matBolt, WeaponPartRole::ChargingHandle);
            addViewmodelBox(outScene, slotIdx, {0.022f, 0.018f, -0.04f}, {0.008f, 0.014f, 0.042f}, matBolt, WeaponPartRole::Bolt);

            slot.muzzleLocalPos = {0.0f, 0.016f, -0.71f};
            slot.ejectionPortLocalPos = {0.036f, 0.014f, -0.03f};
            slot.opticMountLocalPos = {0.0f, 0.062f, -0.03f};
            slot.rightHandAnchor = {0.0f, -0.058f, 0.09f};
            slot.leftHandAnchor = {0.0f, -0.018f, -0.30f};
            slot.magAnchor = {-0.006f, -0.092f, -0.08f};
            slot.chargingHandleAnchor = {0.038f, 0.016f, -0.02f};
            break;
        }
        case WarzoneWeaponId::Ram7: {
            // Tavor TAR-21 / RAM-7 Compact Bullpup AR (rear magazine behind grip, sleek monoblock polymer body)
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.012f, -0.04f}, {0.026f, 0.042f, 0.25f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.052f, -0.08f}, {0.013f, 0.007f, 0.20f}, matReceiver, WeaponPartRole::Body); // full-length bullpup rail
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.012f, -0.22f}, {0.022f, 0.022f, 0.11f}, matReceiver, WeaponPartRole::Body);
            addCyl({0.0f, 0.018f, -0.29f}, {0.0f, 0.018f, -0.44f}, 0.0105f, 0.0095f, matSteel, WeaponPartRole::Body, 12);
            // Cutlass handguard + trigger grip forward of mag
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.052f, -0.04f}, {0.015f, 0.048f, 0.020f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.030f, -0.08f}, {0.003f, 0.011f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // Bullpup rear magazine BEHIND firing grip!
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.086f, 0.105f}, {0.014f, 0.072f, 0.030f}, matSteel, WeaponPartRole::Magazine,
                            glm::rotate(glm::mat4(1.0f), glm::radians(10.0f), {1.0f, 0.0f, 0.0f}));
            addViewmodelBox(outScene, slotIdx, {-0.026f, 0.026f, -0.18f}, {0.012f, 0.007f, 0.016f}, matBolt, WeaponPartRole::ChargingHandle);
            addViewmodelBox(outScene, slotIdx, {0.022f, 0.016f, 0.08f}, {0.006f, 0.012f, 0.038f}, matBolt, WeaponPartRole::Bolt);

            slot.muzzleLocalPos = {0.0f, 0.018f, -0.46f};
            slot.ejectionPortLocalPos = {0.028f, 0.018f, 0.08f};
            slot.opticMountLocalPos = {0.0f, 0.058f, -0.06f};
            slot.rightHandAnchor = {0.0f, -0.052f, -0.04f};
            slot.leftHandAnchor = {0.0f, -0.018f, -0.24f};
            slot.magAnchor = {0.0f, -0.086f, 0.105f};
            slot.chargingHandleAnchor = {-0.026f, 0.026f, -0.18f};
            break;
        }
        case WarzoneWeaponId::Hrm9:
        case WarzoneWeaponId::Striker: {
            // Compact Meta SMGs (HRM-9 crisp 9mm monolithic / Striker heavy .45 ACP UMP profile)
            const bool isStriker = (def.id == WarzoneWeaponId::Striker);
            const f32 len = isStriker ? 1.06f : 0.92f;
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.008f, -0.02f}, {0.023f, 0.034f, 0.15f * len}, matReceiver, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.010f, -0.21f * len}, {0.020f, 0.024f, 0.095f * len}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.044f, -0.06f}, {0.012f, 0.005f, 0.16f * len}, matSteel, WeaponPartRole::Body);
            addCyl({0.0f, 0.012f, -0.30f * len}, {0.0f, 0.012f, -0.40f * len}, 0.0095f, 0.0095f, matSteel, WeaponPartRole::Body, 12);
            // Compact folding stock + pistol grip
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.008f, 0.18f}, {0.012f, 0.022f, 0.085f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.052f, 0.065f}, {0.014f, 0.046f, 0.019f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.028f, 0.028f}, {0.003f, 0.010f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // Iconic slim extended stick SMG magazine (angled slightly forward)
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.098f, -0.075f}, {0.012f, 0.082f, 0.019f}, matSteel, WeaponPartRole::Magazine,
                            glm::rotate(glm::mat4(1.0f), glm::radians(-11.0f), {1.0f, 0.0f, 0.0f}));
            addViewmodelBox(outScene, slotIdx, {-0.022f, 0.022f, -0.14f}, {0.011f, 0.006f, 0.014f}, matBolt, WeaponPartRole::ChargingHandle);
            addViewmodelBox(outScene, slotIdx, {0.020f, 0.014f, -0.02f}, {0.006f, 0.011f, 0.032f}, matBolt, WeaponPartRole::Bolt);

            slot.muzzleLocalPos = {0.0f, 0.012f, -0.42f * len};
            slot.ejectionPortLocalPos = {0.024f, 0.014f, -0.02f};
            slot.opticMountLocalPos = {0.0f, 0.048f, -0.03f};
            slot.rightHandAnchor = {0.0f, -0.052f, 0.065f};
            slot.leftHandAnchor = {0.0f, -0.016f, -0.21f * len};
            slot.magAnchor = {0.0f, -0.098f, -0.075f};
            slot.chargingHandleAnchor = {-0.022f, 0.022f, -0.14f};
            break;
        }
        case WarzoneWeaponId::Lockwood680: {
            // Fallback 12GA Pump Shotgun if shotgun.glb unavailable
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.006f, -0.02f}, {0.022f, 0.030f, 0.14f}, matReceiver, WeaponPartRole::Body);
            addCyl({0.0f, 0.020f, -0.15f}, {0.0f, 0.020f, -0.62f}, 0.0115f, 0.0110f, matSteel, WeaponPartRole::Body, 12);
            addCyl({0.0f, -0.004f, -0.15f}, {0.0f, -0.004f, -0.56f}, 0.0105f, 0.0105f, matSteel, WeaponPartRole::Body, 10); // tubular mag
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.006f, -0.34f}, {0.019f, 0.018f, 0.095f}, matFurniture, WeaponPartRole::ChargingHandle); // ribbed pump forend
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.024f, 0.21f}, {0.018f, 0.032f, 0.13f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.028f, 0.05f}, {0.003f, 0.010f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            addViewmodelBox(outScene, slotIdx, {0.020f, 0.010f, -0.02f}, {0.005f, 0.010f, 0.036f}, matBolt, WeaponPartRole::Bolt);

            slot.muzzleLocalPos = {0.0f, 0.020f, -0.64f};
            slot.ejectionPortLocalPos = {0.024f, 0.012f, -0.02f};
            slot.opticMountLocalPos = {0.0f, 0.036f, -0.02f};
            slot.rightHandAnchor = {0.0f, -0.036f, 0.10f};
            slot.leftHandAnchor = {0.0f, -0.016f, -0.34f};
            slot.magAnchor = {0.0f, -0.016f, -0.10f};
            slot.chargingHandleAnchor = {0.0f, -0.006f, -0.34f};
            break;
        }
        case WarzoneWeaponId::Renetti: {
            // Fallback 9mm Tactical Pistol if pistol.glb unavailable
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.014f, -0.05f}, {0.015f, 0.017f, 0.115f}, matReceiver, WeaponPartRole::Bolt); // reciprocating slide
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.004f, -0.04f}, {0.014f, 0.012f, 0.105f}, matFurniture, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.056f, 0.035f}, {0.014f, 0.050f, 0.021f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.068f, 0.035f}, {0.011f, 0.046f, 0.016f}, matSteel, WeaponPartRole::Magazine, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.026f, -0.005f}, {0.003f, 0.010f, 0.004f}, matSteel, WeaponPartRole::Trigger);

            slot.muzzleLocalPos = {0.0f, 0.014f, -0.18f};
            slot.ejectionPortLocalPos = {0.018f, 0.018f, -0.02f};
            slot.opticMountLocalPos = {0.0f, 0.032f, 0.00f};
            slot.rightHandAnchor = {0.0f, -0.056f, 0.035f};
            slot.leftHandAnchor = {-0.012f, -0.052f, 0.025f};
            slot.magAnchor = {0.0f, -0.068f, 0.035f};
            slot.chargingHandleAnchor = {0.0f, 0.014f, -0.02f};
            slot.hasOpticMount = false;
            slot.adsPose = {0.0f, -0.032f, -0.22f};
            slot.hasCustomAdsPose = true;
            break;
        }
        case WarzoneWeaponId::Mcw:
        default: {
            // MCW (Bushmaster ACR 5.56) — Monolithic FDE/tan upper receiver, quad-vented M-LOK handguard, folding ACR stock
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.012f, -0.02f}, {0.025f, 0.036f, 0.17f}, matReceiver, WeaponPartRole::Body); // monolithic FDE upper
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.018f, 0.00f}, {0.022f, 0.016f, 0.12f}, matFurniture, WeaponPartRole::Body); // polymer lower
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.048f, -0.10f}, {0.012f, 0.005f, 0.28f}, matSteel, WeaponPartRole::Body); // full monolithic rail
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.012f, -0.29f}, {0.022f, 0.025f, 0.145f}, matReceiver, WeaponPartRole::Body); // ACR handguard
            addCyl({0.0f, 0.014f, -0.43f}, {0.0f, 0.014f, -0.56f}, 0.0105f, 0.0095f, matSteel, WeaponPartRole::Body, 12);
            addCyl({0.0f, 0.014f, -0.56f}, {0.0f, 0.014f, -0.61f}, 0.013f, 0.013f, matSteel, WeaponPartRole::Body, 10); // compensator
            // Iconic ACR folding "Ugg-boot" polymer stock + grip
            addViewmodelBox(outScene, slotIdx, {0.0f, 0.004f, 0.22f}, {0.020f, 0.032f, 0.105f}, matReceiver, WeaponPartRole::Body);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.056f, 0.075f}, {0.015f, 0.048f, 0.020f}, matFurniture, WeaponPartRole::Body, gripTilt);
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.030f, 0.035f}, {0.003f, 0.011f, 0.004f}, matSteel, WeaponPartRole::Trigger);
            // PMAG 30-round polymer magazine
            addViewmodelBox(outScene, slotIdx, {0.0f, -0.094f, -0.065f}, {0.014f, 0.074f, 0.028f}, matFurniture, WeaponPartRole::Magazine,
                            glm::rotate(glm::mat4(1.0f), glm::radians(9.0f), {1.0f, 0.0f, 0.0f}));
            // Forward non-reciprocating ACR side charging handle
            addViewmodelBox(outScene, slotIdx, {-0.026f, 0.024f, -0.17f}, {0.012f, 0.006f, 0.016f}, matBolt, WeaponPartRole::ChargingHandle);
            addViewmodelBox(outScene, slotIdx, {0.022f, 0.016f, -0.03f}, {0.006f, 0.012f, 0.036f}, matBolt, WeaponPartRole::Bolt);

            slot.muzzleLocalPos = {0.0f, 0.014f, -0.63f};
            slot.ejectionPortLocalPos = {0.026f, 0.016f, -0.03f};
            slot.opticMountLocalPos = {0.0f, 0.052f, -0.04f};
            slot.rightHandAnchor = {0.0f, -0.056f, 0.075f};
            slot.leftHandAnchor = {0.0f, -0.016f, -0.29f};
            slot.magAnchor = {0.0f, -0.094f, -0.065f};
            slot.chargingHandleAnchor = {-0.026f, 0.024f, -0.17f};
            break;
        }
    }
}

void ProceduralArena::buildWeaponAttachments(LoadedSceneData& outScene, u32 slotIdx) {
    if (slotIdx >= LoadedSceneData::kMaxWeaponSlots) {
        return;
    }
    WeaponModelData& slot = outScene.weaponSlots[slotIdx];
    if (slot.parts.empty() || outScene.textures.size() < 3) {
        return;
    }

    constexpr i32 whiteTex = 0;
    constexpr i32 flatNormalTex = 1;
    constexpr i32 blackTex = 2;

    auto makeAttachMat = [&](glm::vec4 color, f32 metal, f32 rough, f32 emissiveStr, glm::vec3 emissiveCol,
                             u32 surfaceClass, f32 detailStr, f32 edgeWear, f32 grainScale) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.emissiveStrength = emissiveStr;
        md.emissiveFactor = emissiveCol;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = whiteTex;
        md.normalTexIndex = flatNormalTex;
        md.mrTexIndex = whiteTex;
        md.occlusionTexIndex = whiteTex;
        md.emissiveTexIndex = (emissiveStr > 0.0f) ? whiteTex : blackTex;
        md.lightmapTexIndex = -1;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = edgeWear;
        md.grainScale = grainScale;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    // Generate shared realistic PBR textures for operator skin, stitched gloves, carbon knuckles & ripstop sleeve once
    if (outScene.handTextures.skinAlbedo < 0) {
        auto pushTex = [&](ImageData img) -> i32 {
            const i32 idx = static_cast<i32>(outScene.textures.size());
            outScene.textures.push_back(std::move(img));
            return idx;
        };
        outScene.handTextures.skinAlbedo    = pushTex(TextureLoader::makeSkinAlbedo(256));
        outScene.handTextures.skinNormal    = pushTex(TextureLoader::makeSkinNormal(256));
        outScene.handTextures.skinORM       = pushTex(TextureLoader::makeSkinORM(256));
        outScene.handTextures.gloveAlbedo   = pushTex(TextureLoader::makeTacticalGloveAlbedo(256));
        outScene.handTextures.gloveNormal   = pushTex(TextureLoader::makeTacticalGloveNormal(256));
        outScene.handTextures.gloveORM      = pushTex(TextureLoader::makeTacticalGloveORM(256));
        outScene.handTextures.carbonNormal  = pushTex(TextureLoader::makeCarbonKnuckleNormal(256));
        outScene.handTextures.carbonORM     = pushTex(TextureLoader::makeCarbonKnuckleORM(256));
        outScene.handTextures.sleeveAlbedo  = pushTex(TextureLoader::makeCombatSleeveAlbedo(256));
        outScene.handTextures.sleeveNormal  = pushTex(TextureLoader::makeCombatSleeveNormal(256));
    }
    const auto& ht = outScene.handTextures;

    auto makeTexturedAttachMat = [&](glm::vec4 color, f32 metal, f32 rough,
                                     i32 albedoTex, i32 normalTex, i32 mrTex, i32 occTex,
                                     f32 emissiveStr, glm::vec3 emissiveCol,
                                     u32 surfaceClass, f32 detailStr, f32 edgeWear, f32 grainScale) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.emissiveStrength = emissiveStr;
        md.emissiveFactor = emissiveCol;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = albedoTex;
        md.normalTexIndex = normalTex;
        md.mrTexIndex = mrTex;
        md.occlusionTexIndex = occTex;
        md.emissiveTexIndex = (emissiveStr > 0.0f) ? whiteTex : blackTex;
        md.lightmapTexIndex = -1;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = edgeWear;
        md.grainScale = grainScale;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    const u32 matOpticMetal   = makeAttachMat({0.145f, 0.155f, 0.175f, 1.0f}, 0.84f, 0.46f, 0.0f, {0, 0, 0},
                                              1u, 0.90f, 0.72f, 250.0f);
    const u32 matOpticPolymer = makeAttachMat({0.062f, 0.066f, 0.072f, 1.0f}, 0.06f, 0.64f, 0.0f, {0, 0, 0},
                                              2u, 0.80f, 0.25f, 300.0f);
    const u32 matReticleRed   = makeAttachMat({1.0f, 0.10f, 0.06f, 1.0f}, 0.0f, 0.1f, 8.5f, {1.0f, 0.09f, 0.05f},
                                              4u, 0.0f, 0.0f, 1.0f);

    // Realistic Operator Hand Materials (PBR textured skin + fingernails + Mechanix fingerless glove + 2x2 carbon armor + Crye sleeve)
    const u32 matSkin         = makeTexturedAttachMat({1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.96f,
                                                      ht.skinAlbedo, ht.skinNormal, ht.skinORM, ht.skinORM,
                                                      0.0f, {0, 0, 0}, 0u, 0.12f, 0.0f, 260.0f);
    const u32 matFingernail   = makeAttachMat({0.84f, 0.70f, 0.62f, 1.0f}, 0.0f, 0.26f, 0.0f, {0, 0, 0},
                                              0u, 0.0f, 0.0f, 120.0f);
    const u32 matGloveLeather = makeTexturedAttachMat({1.0f, 1.0f, 1.0f, 1.0f}, 0.04f, 1.0f,
                                                      ht.gloveAlbedo, ht.gloveNormal, ht.gloveORM, ht.gloveORM,
                                                      0.0f, {0, 0, 0}, 3u, 0.65f, 0.20f, 310.0f);
    const u32 matGloveArmor   = makeTexturedAttachMat({0.105f, 0.112f, 0.122f, 1.0f}, 0.22f, 0.95f,
                                                      whiteTex, ht.carbonNormal, ht.carbonORM, ht.carbonORM,
                                                      0.0f, {0, 0, 0}, 2u, 0.45f, 0.40f, 280.0f);
    const u32 matSleeve       = makeTexturedAttachMat({1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, 0.90f,
                                                      ht.sleeveAlbedo, ht.sleeveNormal, whiteTex, whiteTex,
                                                      0.0f, {0, 0, 0}, 3u, 0.55f, 0.12f, 210.0f);
    const u32 matWatchFace    = makeAttachMat({0.035f, 0.045f, 0.055f, 1.0f}, 0.18f, 0.10f, 0.0f, {0, 0, 0},
                                              1u, 0.0f, 0.0f, 100.0f);
    const u32 matWatchDial    = makeAttachMat({0.25f, 0.98f, 0.62f, 1.0f}, 0.0f, 0.18f, 2.2f, {0.22f, 0.98f, 0.58f},
                                              4u, 0.0f, 0.0f, 1.0f);

    // 1. Slim reflex sight ONLY for procedural fallback weapons (never bolt fake boxes onto authored .glb guns)
    if (slot.isProceduralFallback && slot.hasOpticMount && !slot.hasAuthoredScope) {
        const glm::vec3 M = slot.opticMountLocalPos;

        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0f, 0.0055f, -0.004f), {0.0145f, 0.0055f, 0.036f},
                        matOpticMetal, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(-0.0165f, 0.0055f, -0.002f), {0.0030f, 0.0040f, 0.015f},
                        matOpticPolymer, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0f, 0.0145f, -0.028f), {0.0165f, 0.0075f, 0.016f},
                        matOpticPolymer, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0f, 0.0125f, 0.004f), {0.0175f, 0.0028f, 0.022f},
                        matOpticMetal, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(-0.0175f, 0.0295f, 0.004f), {0.0022f, 0.0160f, 0.021f},
                        matOpticMetal, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3( 0.0175f, 0.0295f, 0.004f), {0.0022f, 0.0160f, 0.021f},
                        matOpticMetal, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0f, 0.0468f, 0.004f), {0.0196f, 0.0022f, 0.021f},
                        matOpticMetal, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0195f, 0.0185f, -0.008f), {0.0028f, 0.0038f, 0.0038f},
                        matOpticPolymer, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, M + glm::vec3(0.0195f, 0.0185f,  0.006f), {0.0028f, 0.0038f, 0.0038f},
                        matOpticPolymer, WeaponPartRole::Body);

        const glm::vec3 R = M + glm::vec3(0.0f, 0.0295f, 0.004f);
        addViewmodelBox(outScene, slotIdx, R, {0.00062f, 0.00062f, 0.00045f}, matReticleRed, WeaponPartRole::Body);
        constexpr f32 kTickOff = 0.0054f;
        constexpr f32 kTickHalfLen = 0.0014f;
        constexpr f32 kTickThick = 0.00038f;
        addViewmodelBox(outScene, slotIdx, R + glm::vec3(-kTickOff, 0.0f, 0.0f), {kTickHalfLen, kTickThick, 0.0004f}, matReticleRed, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, R + glm::vec3( kTickOff, 0.0f, 0.0f), {kTickHalfLen, kTickThick, 0.0004f}, matReticleRed, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, R + glm::vec3(0.0f,  kTickOff, 0.0f), {kTickThick, kTickHalfLen, 0.0004f}, matReticleRed, WeaponPartRole::Body);
        addViewmodelBox(outScene, slotIdx, R + glm::vec3(0.0f, -kTickOff, 0.0f), {kTickThick, kTickHalfLen, 0.0004f}, matReticleRed, WeaponPartRole::Body);

        constexpr f32 kTargetOpticCamZ = -0.235f;
        slot.adsPose = {-R.x, -R.y, kTargetOpticCamZ - R.z};
        slot.hasCustomAdsPose = true;
    }

    // 2. Anatomically Sculpted First-Person Tactical Operator Hands & Rolled Combat Forearms
    auto buildLimbBatch = [&](u32 materialIndex, WeaponPartRole role, auto&& emitter) {
        const u32 baseVertex = static_cast<u32>(outScene.vertices.size());
        const u32 firstIndex = static_cast<u32>(outScene.indices.size());
        emitter(baseVertex);
        const u32 addedVerts = static_cast<u32>(outScene.vertices.size()) - baseVertex;
        const u32 addedIndices = static_cast<u32>(outScene.indices.size()) - firstIndex;
        if (addedVerts == 0 || addedIndices == 0) {
            return;
        }
        MeshSubmesh sub;
        sub.firstIndex = firstIndex;
        sub.indexCount = addedIndices;
        sub.vertexOffset = static_cast<i32>(baseVertex);
        sub.materialIndex = materialIndex;
        sub.localBounds = computeBounds(outScene.vertices.data() + baseVertex, addedVerts);
        const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
        outScene.submeshes.push_back(sub);

        SceneInstance inst;
        inst.model = glm::mat4(1.0f);
        inst.submeshIndex = subIdx;
        inst.materialIndex = materialIndex;
        inst.worldBounds = sub.localBounds;
        inst.castsShadow = false;
        inst.useLightmap = false;
        inst.isViewmodel = true;
        inst.partRole = role;
        slot.parts.push_back(inst);
    };

    // ==================== RIGHT FIRING HAND & FOREARM ====================
    {
        const glm::vec3 RG = slot.rightHandAnchor;
        const glm::vec3 rWrist = RG + glm::vec3(0.032f, -0.020f, 0.068f);
        const glm::vec3 rSkinForearm = RG + glm::vec3(0.056f, -0.044f, 0.132f);
        const glm::vec3 rElbow = RG + glm::vec3(0.145f, -0.145f, 0.345f);

        // 2a. Fingerless Mechanix Ballistic Glove (sculpted palm, thenar pad, proximal/mid phalanges)
        buildLimbBatch(matGloveLeather, WeaponPartRole::RightHand, [&](u32 bv) {
            // Sculpted palm + backhand metacarpal arch
            appendTaperedLimbVerts(outScene, bv, rWrist, RG + glm::vec3(0.020f, 0.006f, -0.010f), {0.026f, 0.021f}, {0.023f, 0.029f}, 14);
            // Anatomical thenar muscle pad (thumb base wrapping rear of pistol grip)
            appendEllipsoidVerts(outScene, bv, RG + glm::vec3(0.015f, 0.008f, 0.024f), {0.017f, 0.019f, 0.022f}, 7, 12);
            // Hypothenar heel pad (outer lower palm)
            appendEllipsoidVerts(outScene, bv, RG + glm::vec3(0.026f, -0.026f, 0.026f), {0.013f, 0.016f, 0.020f}, 6, 10);
            // Index (trigger) finger proximal phalanx (gloved up to PIP joint)
            const glm::vec3 idxMcp = RG + glm::vec3(0.024f, 0.018f, -0.004f);
            const glm::vec3 idxPip = RG + glm::vec3(0.020f, 0.020f, -0.026f);
            appendTaperedLimbVerts(outScene, bv, idxMcp, idxPip, {0.0092f, 0.0092f}, {0.0084f, 0.0084f}, 10);
            appendEllipsoidVerts(outScene, bv, idxMcp, {0.0096f, 0.0094f, 0.0094f}, 5, 8);
            // Middle, ring, pinky proximal + intermediate phalanges wrapping pistol grip
            for (int f = 0; f < 3; ++f) {
                const f32 scale = (f == 2) ? 0.84f : ((f == 1) ? 0.94f : 1.0f);
                const f32 dy = -0.001f - static_cast<f32>(f) * 0.0165f;
                const f32 dz = -0.006f + static_cast<f32>(f) * 0.0055f;
                const glm::vec3 mcp = RG + glm::vec3(0.024f, dy, dz);
                const glm::vec3 pip = RG + glm::vec3(0.010f, dy - 0.003f, dz - 0.022f);
                const glm::vec3 dip = RG + glm::vec3(-0.006f, dy - 0.005f, dz - 0.018f);
                appendEllipsoidVerts(outScene, bv, mcp, glm::vec3(0.0092f, 0.0088f, 0.0088f) * scale, 5, 8);
                appendTaperedLimbVerts(outScene, bv, mcp, pip, glm::vec2(0.0086f, 0.0082f) * scale, glm::vec2(0.0080f, 0.0076f) * scale, 10);
                appendEllipsoidVerts(outScene, bv, pip, glm::vec3(0.0082f, 0.0078f, 0.0078f) * scale, 5, 8);
                appendTaperedLimbVerts(outScene, bv, pip, dip, glm::vec2(0.0078f, 0.0075f) * scale, glm::vec2(0.0072f, 0.0070f) * scale, 10);
            }
            // Thumb proximal phalanx (wrapping left side of grip web)
            const glm::vec3 thBase = RG + glm::vec3(0.005f, 0.015f, 0.024f);
            const glm::vec3 thMid = RG + glm::vec3(-0.012f, 0.021f, 0.002f);
            appendTaperedLimbVerts(outScene, bv, thBase, thMid, {0.0112f, 0.0102f}, {0.0096f, 0.0090f}, 10);
        });

        // 2b. Exposed Realistic Human Skin (distal trigger finger, fingertips, thumb tip, and lower wrist)
        buildLimbBatch(matSkin, WeaponPartRole::RightHand, [&](u32 bv) {
            // Trigger finger distal phalanx curled cleanly onto trigger blade
            const glm::vec3 idxPip = RG + glm::vec3(0.020f, 0.020f, -0.026f);
            const glm::vec3 idxDip = RG + glm::vec3(0.012f, 0.021f, -0.042f);
            const glm::vec3 idxTip = RG + glm::vec3(0.002f, 0.020f, -0.049f);
            appendTaperedLimbVerts(outScene, bv, idxPip, idxDip, {0.0078f, 0.0076f}, {0.0070f, 0.0068f}, 10);
            appendTaperedLimbVerts(outScene, bv, idxDip, idxTip, {0.0069f, 0.0066f}, {0.0056f, 0.0054f}, 10);

            // Exposed fingertips on middle, ring, pinky wrapping front strap of grip
            for (int f = 0; f < 3; ++f) {
                const f32 scale = (f == 2) ? 0.84f : ((f == 1) ? 0.94f : 1.0f);
                const f32 dy = -0.001f - static_cast<f32>(f) * 0.0165f;
                const f32 dz = -0.006f + static_cast<f32>(f) * 0.0055f;
                const glm::vec3 dip = RG + glm::vec3(-0.006f, dy - 0.005f, dz - 0.018f);
                const glm::vec3 tip = RG + glm::vec3(-0.018f, dy - 0.006f, dz - 0.008f);
                appendTaperedLimbVerts(outScene, bv, dip, tip, glm::vec2(0.0068f, 0.0065f) * scale, glm::vec2(0.0056f, 0.0054f) * scale, 10);
            }
            // Exposed thumb distal phalanx resting near safety selector
            const glm::vec3 thMid = RG + glm::vec3(-0.012f, 0.021f, 0.002f);
            const glm::vec3 thTip = RG + glm::vec3(-0.022f, 0.025f, -0.018f);
            appendTaperedLimbVerts(outScene, bv, thMid, thTip, {0.0088f, 0.0082f}, {0.0072f, 0.0066f}, 10);

            // Exposed anatomical wrist & lower forearm skin between Velcro glove cuff & rolled sleeve
            appendTaperedLimbVerts(outScene, bv, rWrist + glm::vec3(0.010f, -0.008f, 0.022f), rSkinForearm,
                                   {0.0265f, 0.0225f}, {0.0320f, 0.0285f}, 14);
        });

        // 2c. Sculpted Fingernails on exposed fingertips
        buildLimbBatch(matFingernail, WeaponPartRole::RightHand, [&](u32 bv) {
            appendEllipsoidVerts(outScene, bv, RG + glm::vec3(0.006f, 0.0238f, -0.047f), {0.0040f, 0.0018f, 0.0046f}, 4, 8);
            appendEllipsoidVerts(outScene, bv, RG + glm::vec3(-0.022f, 0.0285f, -0.015f), {0.0044f, 0.0019f, 0.0052f}, 4, 8);
        });

        // 2d. Molded 2x2 Carbon-Fiber Knuckle Shell + Finger Bridges + Velcro Wrist Cuff
        buildLimbBatch(matGloveArmor, WeaponPartRole::RightHand, [&](u32 bv) {
            // Sculpted 4-knuckle carbon guard ridge across MCP knuckles
            appendTaperedLimbVerts(outScene, bv, RG + glm::vec3(0.029f, 0.019f, -0.002f), RG + glm::vec3(0.028f, -0.035f, 0.012f),
                                   {0.0078f, 0.0105f}, {0.0068f, 0.0095f}, 12);
            for (int k = 0; k < 4; ++k) {
                const f32 ky = 0.016f - static_cast<f32>(k) * 0.016f;
                const f32 kz = -0.002f + static_cast<f32>(k) * 0.0045f;
                appendEllipsoidVerts(outScene, bv, RG + glm::vec3(0.031f, ky, kz), {0.0065f, 0.0072f, 0.0080f}, 5, 8);
            }
            // Molded Velcro wrist strap
            appendTaperedLimbVerts(outScene, bv, rWrist + glm::vec3(0.001f, -0.001f, 0.002f), rWrist + glm::vec3(0.012f, -0.009f, 0.028f),
                                   {0.0295f, 0.0250f}, {0.0305f, 0.0260f}, 14);
        });

        // 2e. Rolled Crye Ripstop Combat Sleeve (with thick folded cuff roll)
        buildLimbBatch(matSleeve, WeaponPartRole::RightHand, [&](u32 bv) {
            // Rolled cuff fold
            appendTaperedLimbVerts(outScene, bv, rSkinForearm + glm::vec3(-0.004f, 0.004f, -0.008f),
                                   rSkinForearm + glm::vec3(0.010f, -0.010f, 0.024f),
                                   {0.0365f, 0.0335f}, {0.0385f, 0.0355f}, 14);
            // Muscular combat forearm sleeve
            appendTaperedLimbVerts(outScene, bv, rSkinForearm + glm::vec3(0.008f, -0.008f, 0.018f), rElbow,
                                   {0.0375f, 0.0345f}, {0.0485f, 0.0455f}, 14);
        });
    }

    // ==================== LEFT SUPPORT HAND & FOREARM ====================
    {
        const bool isHandgun = (glm::distance(slot.leftHandAnchor, slot.rightHandAnchor) < 0.08f);
        const glm::vec3 LG = isHandgun
            ? (slot.rightHandAnchor + glm::vec3(-0.016f, -0.012f, 0.004f))
            : slot.leftHandAnchor;
        const glm::vec3 lWrist = isHandgun
            ? (LG + glm::vec3(-0.052f, -0.022f, 0.068f))
            : (LG + glm::vec3(-0.040f, -0.034f, 0.072f));
        const glm::vec3 lSkinForearm = isHandgun
            ? (LG + glm::vec3(-0.095f, -0.055f, 0.145f))
            : (LG + glm::vec3(-0.072f, -0.068f, 0.145f));
        const glm::vec3 lElbow = LG + glm::vec3(-0.185f, -0.195f, 0.420f);

        // 2a. Fingerless Mechanix Support Glove (palm, thenar arch, proximal & intermediate phalanges)
        buildLimbBatch(matGloveLeather, WeaponPartRole::LeftHand, [&](u32 bv) {
            if (isHandgun) {
                // Two-handed thumbs-forward tactical pistol support palm & fingers wrapping right grip knuckles
                appendTaperedLimbVerts(outScene, bv, lWrist, LG + glm::vec3(-0.008f, -0.002f, -0.012f), {0.024f, 0.020f}, {0.024f, 0.024f}, 14);
                appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.014f, 0.004f, 0.012f), {0.014f, 0.016f, 0.020f}, 7, 12);
                for (int f = 0; f < 4; ++f) {
                    const f32 scale = (f == 3) ? 0.84f : 0.96f;
                    const f32 dy = 0.004f - static_cast<f32>(f) * 0.0145f;
                    const glm::vec3 mcp = LG + glm::vec3(-0.014f, dy, -0.014f);
                    const glm::vec3 pip = LG + glm::vec3( 0.012f, dy - 0.002f, -0.024f);
                    const glm::vec3 dip = LG + glm::vec3( 0.024f, dy - 0.003f, -0.012f);
                    appendEllipsoidVerts(outScene, bv, mcp, glm::vec3(0.0082f, 0.0080f, 0.0080f) * scale, 5, 8);
                    appendTaperedLimbVerts(outScene, bv, mcp, pip, glm::vec2(0.0080f, 0.0076f) * scale, glm::vec2(0.0074f, 0.0072f) * scale, 10);
                    appendEllipsoidVerts(outScene, bv, pip, glm::vec3(0.0076f, 0.0074f, 0.0074f) * scale, 5, 8);
                    appendTaperedLimbVerts(outScene, bv, pip, dip, glm::vec2(0.0072f, 0.0070f) * scale, glm::vec2(0.0066f, 0.0064f) * scale, 10);
                }
                const glm::vec3 thBase = LG + glm::vec3(-0.016f, 0.018f, 0.008f);
                const glm::vec3 thMid = LG + glm::vec3(-0.015f, 0.026f, -0.026f);
                appendTaperedLimbVerts(outScene, bv, thBase, thMid, {0.0102f, 0.0094f}, {0.0088f, 0.0082f}, 10);
            } else {
                appendTaperedLimbVerts(outScene, bv, lWrist, LG + glm::vec3(-0.016f, -0.012f, -0.016f), {0.026f, 0.021f}, {0.028f, 0.020f}, 14);
                // Sculpted thenar pad & thumb web (classic C-clamp rifle grip)
                appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.026f, -0.006f, 0.016f), {0.016f, 0.017f, 0.023f}, 7, 12);
                appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.018f, -0.022f, -0.008f), {0.020f, 0.013f, 0.028f}, 6, 10);
                for (int f = 0; f < 4; ++f) {
                    const f32 scale = (f == 3) ? 0.84f : ((f == 0) ? 0.96f : 1.0f);
                    const f32 dz = -0.035f + static_cast<f32>(f) * 0.0165f;
                    const glm::vec3 mcp = LG + glm::vec3(-0.012f, -0.020f, dz);
                    const glm::vec3 pip = LG + glm::vec3(0.014f, -0.017f, dz);
                    const glm::vec3 dip = LG + glm::vec3(0.022f, -0.002f, dz - 0.003f);
                    appendEllipsoidVerts(outScene, bv, mcp, glm::vec3(0.0088f, 0.0084f, 0.0084f) * scale, 5, 8);
                    appendTaperedLimbVerts(outScene, bv, mcp, pip, glm::vec2(0.0084f, 0.0078f) * scale, glm::vec2(0.0078f, 0.0074f) * scale, 10);
                    appendEllipsoidVerts(outScene, bv, pip, glm::vec3(0.0080f, 0.0076f, 0.0076f) * scale, 5, 8);
                    appendTaperedLimbVerts(outScene, bv, pip, dip, glm::vec2(0.0076f, 0.0072f) * scale, glm::vec2(0.0070f, 0.0068f) * scale, 10);
                }
                // C-clamp thumb proximal phalanx along left rail
                const glm::vec3 thBase = LG + glm::vec3(-0.028f, -0.006f, 0.020f);
                const glm::vec3 thMid = LG + glm::vec3(-0.026f, 0.010f, -0.008f);
                appendTaperedLimbVerts(outScene, bv, thBase, thMid, {0.0112f, 0.0102f}, {0.0095f, 0.0090f}, 10);
            }
        });

        // 2b. Exposed Realistic Human Skin (C-clamp fingertips or thumbs-forward pistol thumb + lower wrist/forearm)
        buildLimbBatch(matSkin, WeaponPartRole::LeftHand, [&](u32 bv) {
            if (isHandgun) {
                const glm::vec3 thMid = LG + glm::vec3(-0.015f, 0.026f, -0.026f);
                const glm::vec3 thTip = LG + glm::vec3(-0.012f, 0.029f, -0.056f);
                appendTaperedLimbVerts(outScene, bv, thMid, thTip, {0.0084f, 0.0080f}, {0.0068f, 0.0064f}, 10);
            } else {
                for (int f = 0; f < 4; ++f) {
                    const f32 scale = (f == 3) ? 0.84f : ((f == 0) ? 0.96f : 1.0f);
                    const f32 dz = -0.035f + static_cast<f32>(f) * 0.0165f;
                    const glm::vec3 dip = LG + glm::vec3(0.022f, -0.002f, dz - 0.003f);
                    const glm::vec3 tip = LG + glm::vec3(0.023f, 0.014f, dz - 0.005f);
                    appendTaperedLimbVerts(outScene, bv, dip, tip, glm::vec2(0.0068f, 0.0065f) * scale, glm::vec2(0.0056f, 0.0054f) * scale, 10);
                }
                // Prominent C-clamp exposed thumb tip (highly visible in 1P view & during inspection!)
                const glm::vec3 thMid = LG + glm::vec3(-0.026f, 0.010f, -0.008f);
                const glm::vec3 thTip = LG + glm::vec3(-0.020f, 0.020f, -0.030f);
                appendTaperedLimbVerts(outScene, bv, thMid, thTip, {0.0088f, 0.0084f}, {0.0072f, 0.0068f}, 10);
            }

            // Exposed wrist & muscular lower forearm between glove cuff & rolled sleeve (watch sits right here!)
            appendTaperedLimbVerts(outScene, bv, lWrist + glm::vec3(-0.010f, -0.009f, 0.024f), lSkinForearm,
                                   {0.0265f, 0.0225f}, {0.0325f, 0.0290f}, 14);
        });

        // 2c. Sculpted Fingernails (clearly visible on C-clamp thumb & rail fingertips)
        buildLimbBatch(matFingernail, WeaponPartRole::LeftHand, [&](u32 bv) {
            if (isHandgun) {
                appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.013f, 0.033f, -0.052f), {0.0044f, 0.0019f, 0.0054f}, 4, 8);
            } else {
                appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.0235f, 0.0232f, -0.026f), {0.0046f, 0.0020f, 0.0056f}, 4, 8);
                for (int f = 0; f < 4; ++f) {
                    const f32 dz = -0.035f + static_cast<f32>(f) * 0.0165f;
                    appendEllipsoidVerts(outScene, bv, LG + glm::vec3(0.0265f, 0.013f, dz - 0.005f), {0.0018f, 0.0038f, 0.0042f}, 4, 8);
                }
            }
        });

        // 2d. Molded Carbon-Fiber Knuckle Shell + Velcro Cuff + Ribbed Tactical Watch Strap
        buildLimbBatch(matGloveArmor, WeaponPartRole::LeftHand, [&](u32 bv) {
            if (!isHandgun) {
                appendTaperedLimbVerts(outScene, bv, LG + glm::vec3(-0.023f, -0.023f, -0.034f), LG + glm::vec3(-0.025f, -0.023f, 0.016f),
                                       {0.0082f, 0.0086f}, {0.0082f, 0.0086f}, 12);
                for (int k = 0; k < 4; ++k) {
                    const f32 kz = -0.032f + static_cast<f32>(k) * 0.0155f;
                    appendEllipsoidVerts(outScene, bv, LG + glm::vec3(-0.026f, -0.024f, kz), {0.0068f, 0.0068f, 0.0074f}, 5, 8);
                }
            }
            // Velcro glove wrist closure
            appendTaperedLimbVerts(outScene, bv, lWrist + glm::vec3(-0.002f, -0.002f, 0.002f), lWrist + glm::vec3(-0.013f, -0.011f, 0.028f),
                                   {0.0295f, 0.0250f}, {0.0305f, 0.0260f}, 14);
            // Rubber tactical watch band wrapping exposed wrist skin
            const glm::vec3 watchWrist = lWrist + glm::vec3(-0.020f, -0.018f, 0.044f);
            appendTaperedLimbVerts(outScene, bv, watchWrist + glm::vec3(0.004f, 0.004f, -0.009f),
                                   watchWrist + glm::vec3(-0.004f, -0.004f, 0.009f),
                                   {0.0300f, 0.0255f}, {0.0305f, 0.0260f}, 14);
        });

        // 2e. Genuine Round Tactical Chronograph Watch (machined bezel + dark sapphire face + luminous hands/ticks)
        const glm::vec3 watchCenter = lWrist + glm::vec3(-0.020f, 0.008f, 0.042f);
        const glm::vec3 watchNormal = glm::normalize(glm::vec3(-0.18f, 0.94f, 0.28f));
        buildLimbBatch(matOpticMetal, WeaponPartRole::LeftHand, [&](u32 bv) {
            appendCylinderDiscVerts(outScene, bv, watchCenter, watchNormal, 0.0155f, 0.0042f, 18);
            // Side crown knob
            appendEllipsoidVerts(outScene, bv, watchCenter + glm::vec3(0.004f, 0.001f, -0.016f), {0.0026f, 0.0026f, 0.0032f}, 4, 8);
        });
        buildLimbBatch(matWatchFace, WeaponPartRole::LeftHand, [&](u32 bv) {
            appendCylinderDiscVerts(outScene, bv, watchCenter + watchNormal * 0.0036f, watchNormal, 0.0124f, 0.0012f, 18);
        });
        buildLimbBatch(matWatchDial, WeaponPartRole::LeftHand, [&](u32 bv) {
            // Luminous tritium indices (12, 3, 6, 9) + minute/hour hands
            const glm::vec3 wFace = watchCenter + watchNormal * 0.0051f;
            const glm::vec3 wRight = glm::normalize(glm::cross(glm::vec3(0.0f, 0.0f, -1.0f), watchNormal));
            const glm::vec3 wFwd = glm::normalize(glm::cross(watchNormal, wRight));
            appendTaperedLimbVerts(outScene, bv, wFace, wFace + wFwd * 0.0085f + wRight * 0.0025f, {0.0009f, 0.0005f}, {0.0006f, 0.0004f}, 6);
            appendTaperedLimbVerts(outScene, bv, wFace, wFace + wRight * 0.0062f - wFwd * 0.0020f, {0.0010f, 0.0005f}, {0.0007f, 0.0004f}, 6);
            appendEllipsoidVerts(outScene, bv, wFace + wFwd * 0.0102f, {0.0012f, 0.0008f, 0.0016f}, 4, 6);
            appendEllipsoidVerts(outScene, bv, wFace - wFwd * 0.0102f, {0.0010f, 0.0008f, 0.0013f}, 4, 6);
            appendEllipsoidVerts(outScene, bv, wFace + wRight * 0.0102f, {0.0013f, 0.0008f, 0.0010f}, 4, 6);
            appendEllipsoidVerts(outScene, bv, wFace - wRight * 0.0102f, {0.0013f, 0.0008f, 0.0010f}, 4, 6);
        });

        // 2f. Rolled Crye Ripstop Combat Sleeve
        buildLimbBatch(matSleeve, WeaponPartRole::LeftHand, [&](u32 bv) {
            // Thick rolled cuff fold
            appendTaperedLimbVerts(outScene, bv, lSkinForearm + glm::vec3(0.005f, 0.005f, -0.010f),
                                   lSkinForearm + glm::vec3(-0.012f, -0.012f, 0.026f),
                                   {0.0370f, 0.0340f}, {0.0390f, 0.0360f}, 14);
            // Forearm combat sleeve
            appendTaperedLimbVerts(outScene, bv, lSkinForearm + glm::vec3(-0.010f, -0.010f, 0.020f), lElbow,
                                   {0.0380f, 0.0350f}, {0.0495f, 0.0460f}, 14);
        });
    }
}

void ProceduralArena::buildBotOperatorMeshes(LoadedSceneData& outScene) {
    if (outScene.botMeshes.valid || outScene.textures.size() < 3) {
        return;
    }

    constexpr i32 whiteTex = 0;
    constexpr i32 flatNormalTex = 1;
    constexpr i32 blackTex = 2;

    auto makeBotMat = [&](glm::vec4 color, f32 metal, f32 rough, f32 emissiveStr, glm::vec3 emissiveCol,
                          u32 surfaceClass, f32 detailStr) -> u32 {
        MaterialDesc md;
        md.baseColorFactor = color;
        md.metallicFactor = metal;
        md.roughnessFactor = rough;
        md.emissiveStrength = emissiveStr;
        md.emissiveFactor = emissiveCol;
        md.alphaCutoff = 0.5f;
        md.albedoTexIndex = whiteTex;
        md.normalTexIndex = flatNormalTex;
        md.mrTexIndex = whiteTex;
        md.occlusionTexIndex = whiteTex;
        md.emissiveTexIndex = (emissiveStr > 0.0f) ? whiteTex : blackTex;
        md.lightmapTexIndex = -1;
        md.surfaceClass = surfaceClass;
        md.detailStrength = detailStr;
        md.edgeWear = 0.18f;
        md.grainScale = 140.0f;
        outScene.materials.push_back(md);
        return static_cast<u32>(outScene.materials.size() - 1);
    };

    // High-contrast hostile tactical operator palette (dark slate BDU, coyote tan plate carrier,
    // matte ballistic helmet, subtle amber-red tactical visor glow for clear silhouette read)
    const u32 matHelmet = makeBotMat({0.14f, 0.16f, 0.15f, 1.0f}, 0.18f, 0.52f, 0.0f, {0, 0, 0}, 2u, 0.65f);
    const u32 matVisor  = makeBotMat({0.85f, 0.24f, 0.12f, 1.0f}, 0.35f, 0.16f, 1.6f, {0.95f, 0.28f, 0.10f}, 0u, 0.0f);
    const u32 matBdu    = makeBotMat({0.16f, 0.18f, 0.21f, 1.0f}, 0.02f, 0.84f, 0.0f, {0, 0, 0}, 3u, 0.80f);
    const u32 matVest   = makeBotMat({0.34f, 0.29f, 0.21f, 1.0f}, 0.06f, 0.74f, 0.0f, {0, 0, 0}, 3u, 0.72f);
    const u32 matPants  = makeBotMat({0.13f, 0.14f, 0.16f, 1.0f}, 0.02f, 0.86f, 0.0f, {0, 0, 0}, 3u, 0.78f);
    const u32 matRifle  = makeBotMat({0.11f, 0.12f, 0.14f, 1.0f}, 0.82f, 0.42f, 0.0f, {0, 0, 0}, 1u, 0.75f);

    BotMeshIndices bm{};
    bm.helmetMat = matHelmet;
    bm.visorMat  = matVisor;
    bm.torsoMat  = matBdu;
    bm.vestMat   = matVest;
    bm.armMat    = matBdu;
    bm.legMat    = matPants;
    bm.rifleMat  = matRifle;

    bm.helmetSub = appendBoxSubmesh(outScene, {0.135f, 0.145f, 0.155f}, 1.0f, matHelmet);
    bm.visorSub  = appendBoxSubmesh(outScene, {0.110f, 0.045f, 0.032f}, 1.0f, matVisor);
    bm.torsoSub  = appendBoxSubmesh(outScene, {0.205f, 0.275f, 0.125f}, 1.0f, matBdu);
    bm.vestSub   = appendBoxSubmesh(outScene, {0.220f, 0.225f, 0.148f}, 1.0f, matVest);
    bm.armSub    = appendBoxSubmesh(outScene, {0.068f, 0.255f, 0.068f}, 1.0f, matBdu);
    bm.legSub    = appendBoxSubmesh(outScene, {0.088f, 0.390f, 0.092f}, 1.0f, matPants);
    bm.rifleSub  = appendBoxSubmesh(outScene, {0.032f, 0.055f, 0.360f}, 1.0f, matRifle);
    bm.valid = true;

    outScene.botMeshes = bm;
}

} // namespace g68
