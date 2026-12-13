#include "engine/assets/Drydock7Loader.hpp"
#include "engine/assets/TextureLoader.hpp"
#include "drydock7/MapLoader.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <unordered_map>

namespace g68 {

namespace {

uint32_t hashU32(uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

f32 noise01(i32 x, i32 y, uint32_t seed) noexcept {
    const uint32_t h = hashU32(static_cast<uint32_t>(x * 73856093) ^
                               static_cast<uint32_t>(y * 19349663) ^ seed);
    return static_cast<f32>(h & 0x00FFFFFFu) / static_cast<f32>(0x01000000u);
}

glm::mat4 toGlmMat4(const drydock7::Mat4& m) noexcept {
    glm::mat4 out(1.0f);
    std::memcpy(&out[0][0], m.m, sizeof(f32) * 16);
    return out;
}

AABB computeLocalBounds(const Vertex* verts, size_t count) noexcept {
    AABB box{
        {std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()},
        {std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest()}
    };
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
    AABB w{
        {std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max(), std::numeric_limits<f32>::max()},
        {std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest(), std::numeric_limits<f32>::lowest()}
    };
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 c(
            (i & 1) ? local.max[0] : local.min[0],
            (i & 2) ? local.max[1] : local.min[1],
            (i & 4) ? local.max[2] : local.min[2]);
        const glm::vec3 tp = glm::vec3(m * glm::vec4(c, 1.0f));
        w.min[0] = std::min(w.min[0], tp.x);
        w.min[1] = std::min(w.min[1], tp.y);
        w.min[2] = std::min(w.min[2], tp.z);
        w.max[0] = std::max(w.max[0], tp.x);
        w.max[1] = std::max(w.max[1], tp.y);
        w.max[2] = std::max(w.max[2], tp.z);
    }
    return w;
}

SurfaceMaterial mapSurfaceType(drydock7::SurfaceType st) noexcept {
    switch (st) {
        case drydock7::SurfaceType::Metal: return SurfaceMaterial::Metal;
        case drydock7::SurfaceType::Wood:  return SurfaceMaterial::Wood;
        case drydock7::SurfaceType::Dirt:  return SurfaceMaterial::Dirt;
        default:                           return SurfaceMaterial::Concrete;
    }
}

ImageData makeCorrugatedNormal(u32 size = 256) {
    ImageData img;
    img.width = size;
    img.height = size;
    img.format = TextureFormat::R8G8B8A8_UNORM;
    img.pixels.resize(static_cast<size_t>(size) * size * 4u);
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            const f32 u = static_cast<f32>(x) / static_cast<f32>(size);
            const f32 phase = u * 6.2831853f * 10.0f;
            const f32 dhdx = std::cos(phase) * 0.58f;
            const f32 dhdy = (noise01(static_cast<i32>(x), static_cast<i32>(y), 41u) - 0.5f) * 0.06f;
            const glm::vec3 n = glm::normalize(glm::vec3(-dhdx, -dhdy, 1.0f));
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
            img.pixels[idx + 0] = static_cast<u8>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 1] = static_cast<u8>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 2] = static_cast<u8>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 3] = 255u;
        }
    }
    TextureLoader::generateRgba8Mips(img);
    return img;
}

ImageData makeCorrugatedORM(u32 size = 256, u8 baseRough = 112, u8 baseMetal = 175) {
    ImageData img;
    img.width = size;
    img.height = size;
    img.format = TextureFormat::R8G8B8A8_UNORM;
    img.pixels.resize(static_cast<size_t>(size) * size * 4u);
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            const f32 u = static_cast<f32>(x) / static_cast<f32>(size);
            const f32 rib = 0.5f + 0.5f * std::sin(u * 6.2831853f * 10.0f);
            const f32 grit = noise01(static_cast<i32>(x / 4), static_cast<i32>(y / 4), 88u);
            const f32 ao = std::clamp(0.70f + 0.30f * rib - grit * 0.08f, 0.45f, 1.0f);
            const f32 r = std::clamp(static_cast<f32>(baseRough) / 255.0f + (1.0f - rib) * 0.14f + (grit - 0.5f) * 0.08f, 0.12f, 0.96f);
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
            img.pixels[idx + 0] = static_cast<u8>(ao * 255.0f);
            img.pixels[idx + 1] = static_cast<u8>(r * 255.0f);
            img.pixels[idx + 2] = baseMetal;
            img.pixels[idx + 3] = 255u;
        }
    }
    TextureLoader::generateRgba8Mips(img);
    return img;
}

ImageData makeBrickAlbedo(u32 size = 256) {
    ImageData img;
    img.width = size;
    img.height = size;
    img.format = TextureFormat::R8G8B8A8_SRGB;
    img.pixels.resize(static_cast<size_t>(size) * size * 4u);
    constexpr u32 kRows = 8;
    constexpr u32 kCols = 4;
    const u32 rowH = size / kRows;
    const u32 colW = size / kCols;
    for (u32 y = 0; y < size; ++y) {
        const u32 r = y / rowH;
        const u32 ly = y % rowH;
        const u32 xOff = (r & 1u) ? (colW / 2u) : 0u;
        for (u32 x = 0; x < size; ++x) {
            const u32 sx = (x + xOff) % size;
            const u32 c = sx / colW;
            const u32 lx = sx % colW;
            const bool mortar = (ly < 3u || lx < 3u);
            const f32 var = noise01(static_cast<i32>(c), static_cast<i32>(r), 303u);
            const f32 micro = noise01(static_cast<i32>(x / 2), static_cast<i32>(y / 2), 909u);
            glm::vec3 col = mortar
                ? glm::vec3(0.56f, 0.54f, 0.50f) * (0.90f + 0.14f * micro)
                : glm::mix(glm::vec3(0.76f, 0.46f, 0.36f), glm::vec3(0.60f, 0.34f, 0.27f), var) * (0.90f + 0.16f * micro);
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
            img.pixels[idx + 0] = static_cast<u8>(std::clamp(col.r * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 1] = static_cast<u8>(std::clamp(col.g * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 2] = static_cast<u8>(std::clamp(col.b * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 3] = 255u;
        }
    }
    TextureLoader::generateRgba8Mips(img);
    return img;
}

ImageData makeHazardPaintAlbedo(u32 size = 256) {
    ImageData img;
    img.width = size;
    img.height = size;
    img.format = TextureFormat::R8G8B8A8_SRGB;
    img.pixels.resize(static_cast<size_t>(size) * size * 4u);
    for (u32 y = 0; y < size; ++y) {
        const bool band = (y > (size * 7u) / 8u);
        for (u32 x = 0; x < size; ++x) {
            const f32 grit = noise01(static_cast<i32>(x / 3), static_cast<i32>(y / 3), 515u);
            glm::vec3 col(0.94f, 0.90f, 0.78f);
            if (band) {
                const bool stripe = (((x + y) / 18u) & 1u) == 0u;
                col = stripe ? glm::vec3(0.92f, 0.72f, 0.16f) : glm::vec3(0.14f, 0.14f, 0.14f);
            } else {
                col *= (0.90f + 0.14f * grit);
            }
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
            img.pixels[idx + 0] = static_cast<u8>(std::clamp(col.r * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 1] = static_cast<u8>(std::clamp(col.g * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 2] = static_cast<u8>(std::clamp(col.b * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 3] = 255u;
        }
    }
    TextureLoader::generateRgba8Mips(img);
    return img;
}

ImageData makeOceanNormal(u32 size = 256) {
    ImageData img;
    img.width = size;
    img.height = size;
    img.format = TextureFormat::R8G8B8A8_UNORM;
    img.pixels.resize(static_cast<size_t>(size) * size * 4u);
    for (u32 y = 0; y < size; ++y) {
        const f32 v = static_cast<f32>(y) / static_cast<f32>(size);
        for (u32 x = 0; x < size; ++x) {
            const f32 u = static_cast<f32>(x) / static_cast<f32>(size);
            const f32 a1 = (u * 5.0f + v * 2.0f) * 6.2831853f;
            const f32 a2 = (u * 3.0f - v * 7.0f) * 6.2831853f;
            const f32 nx = -0.14f * std::cos(a1) - 0.10f * std::cos(a2);
            const f32 ny = -0.09f * std::sin(a1) + 0.13f * std::sin(a2);
            const glm::vec3 n = glm::normalize(glm::vec3(nx, ny, 1.0f));
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
            img.pixels[idx + 0] = static_cast<u8>(std::clamp((n.x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 1] = static_cast<u8>(std::clamp((n.y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 2] = static_cast<u8>(std::clamp((n.z * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            img.pixels[idx + 3] = 255u;
        }
    }
    TextureLoader::generateRgba8Mips(img);
    return img;
}

struct BoxMeshAppender {
    LoadedSceneData& scene;
    u32 baseVertex = 0;
    u32 firstIndex = 0;

    void begin() {
        baseVertex = static_cast<u32>(scene.vertices.size());
        firstIndex = static_cast<u32>(scene.indices.size());
    }

    // Appends a local-space box with UV tiling proportional to world size so PBR textures never stretch.
    void appendBox(glm::vec3 center, glm::vec3 size, glm::vec3 texWorldSize, f32 uvTileMeters = 2.6f) {
        const glm::vec3 h = size * 0.5f;
        const f32 x0 = center.x - h.x, x1 = center.x + h.x;
        const f32 y0 = center.y - h.y, y1 = center.y + h.y;
        const f32 z0 = center.z - h.z, z1 = center.z + h.z;
        const f32 invTile = 1.0f / std::max(uvTileMeters, 0.25f);
        const f32 sx = std::max(texWorldSize.x * invTile, 0.25f);
        const f32 sy = std::max(texWorldSize.y * invTile, 0.25f);
        const f32 sz = std::max(texWorldSize.z * invTile, 0.25f);

        auto face = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3,
                        glm::vec3 n, glm::vec4 tang, f32 us, f32 vs) {
            const u32 v0 = static_cast<u32>(scene.vertices.size()) - baseVertex;
            scene.vertices.push_back({p0, n, {0.0f, 0.0f}, tang, {0.5f, 0.5f}});
            scene.vertices.push_back({p1, n, {us, 0.0f}, tang, {0.5f, 0.5f}});
            scene.vertices.push_back({p2, n, {us, vs}, tang, {0.5f, 0.5f}});
            scene.vertices.push_back({p3, n, {0.0f, vs}, tang, {0.5f, 0.5f}});
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 1);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 0);
            scene.indices.push_back(v0 + 2);
            scene.indices.push_back(v0 + 3);
        };

        face({x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, {0,  1, 0}, {1, 0, 0, 1}, sx, sz);
        face({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0, -1, 0}, {1, 0, 0, 1}, sx, sz);
        face({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0,  1}, {1, 0, 0, 1}, sx, sy);
        face({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0, -1}, {-1, 0, 0, 1}, sx, sy);
        face({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, { 1, 0, 0}, {0, 0, -1, 1}, sz, sy);
        face({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {-1, 0, 0}, {0, 0,  1, 1}, sz, sy);
    }

    u32 finishSubmesh(u32 materialIndex) {
        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(scene.indices.size()) - firstIndex;
        sub.vertexOffset = static_cast<i32>(baseVertex);
        sub.materialIndex = materialIndex;
        const size_t vertCount = scene.vertices.size() - baseVertex;
        sub.localBounds = computeLocalBounds(scene.vertices.data() + baseVertex, vertCount);
        scene.submeshes.push_back(sub);
        return static_cast<u32>(scene.submeshes.size() - 1);
    }
};

void emitObbCollisionTriangles(const drydock7::OBB& obb, SurfaceMaterial surface, LoadedSceneData& scene) {
    const glm::vec3 c(obb.center.x, obb.center.y, obb.center.z);
    const glm::vec3 ax0(obb.axes[0].x * obb.halfExtents.x, obb.axes[0].y * obb.halfExtents.x, obb.axes[0].z * obb.halfExtents.x);
    const glm::vec3 ax1(obb.axes[1].x * obb.halfExtents.y, obb.axes[1].y * obb.halfExtents.y, obb.axes[1].z * obb.halfExtents.y);
    const glm::vec3 ax2(obb.axes[2].x * obb.halfExtents.z, obb.axes[2].y * obb.halfExtents.z, obb.axes[2].z * obb.halfExtents.z);

    auto v = [&](f32 sx, f32 sy, f32 sz) -> glm::vec3 {
        return c + ax0 * sx + ax1 * sy + ax2 * sz;
    };
    const glm::vec3 p000 = v(-1, -1, -1), p100 = v(1, -1, -1), p110 = v(1, 1, -1), p010 = v(-1, 1, -1);
    const glm::vec3 p001 = v(-1, -1,  1), p101 = v(1, -1,  1), p111 = v(1, 1,  1), p011 = v(-1, 1,  1);

    auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 cc, glm::vec3 d) {
        scene.collisionTriangles.push_back({a, b, cc, surface});
        scene.collisionTriangles.push_back({a, cc, d, surface});
    };
    quad(p011, p111, p110, p010); // +Y
    quad(p000, p100, p101, p001); // -Y
    quad(p001, p101, p111, p011); // +Z
    quad(p100, p000, p010, p110); // -Z
    quad(p101, p100, p110, p111); // +X
    quad(p000, p001, p011, p010); // -X
}

// Builds a compound mesh normalized inside [-0.5, +0.5]^3 matching each DRYDOCK-7 prop silhouette.
u32 buildPropTypeSubmesh(const std::string& propType, u32 matIdx, LoadedSceneData& scene) {
    BoxMeshAppender b{scene};
    b.begin();
    if (propType == "forklift") {
        // Counterweight body + cab + overhead guard + mast + extended dual forks + 4 wheels
        b.appendBox({0.0f, -0.08f, -0.10f}, {0.92f, 0.42f, 0.72f}, {1.3f, 0.9f, 2.0f}, 2.0f);
        b.appendBox({0.0f,  0.28f, -0.06f}, {0.84f, 0.36f, 0.56f}, {1.2f, 0.8f, 1.4f}, 2.0f);
        b.appendBox({0.0f,  0.46f, -0.06f}, {0.88f, 0.05f, 0.62f}, {1.2f, 0.2f, 1.4f}, 2.0f);
        b.appendBox({-0.28f, 0.02f, 0.26f}, {0.10f, 0.92f, 0.08f}, {0.2f, 1.8f, 0.2f}, 2.0f);
        b.appendBox({ 0.28f, 0.02f, 0.26f}, {0.10f, 0.92f, 0.08f}, {0.2f, 1.8f, 0.2f}, 2.0f);
        b.appendBox({-0.22f, -0.34f, 0.38f}, {0.10f, 0.06f, 0.36f}, {0.2f, 0.2f, 0.9f}, 2.0f);
        b.appendBox({ 0.22f, -0.34f, 0.38f}, {0.10f, 0.06f, 0.36f}, {0.2f, 0.2f, 0.9f}, 2.0f);
        b.appendBox({-0.42f, -0.38f,  0.14f}, {0.14f, 0.24f, 0.24f}, {0.4f, 0.5f, 0.5f}, 1.0f);
        b.appendBox({ 0.42f, -0.38f,  0.14f}, {0.14f, 0.24f, 0.24f}, {0.4f, 0.5f, 0.5f}, 1.0f);
        b.appendBox({-0.42f, -0.38f, -0.34f}, {0.14f, 0.24f, 0.24f}, {0.4f, 0.5f, 0.5f}, 1.0f);
        b.appendBox({ 0.42f, -0.38f, -0.34f}, {0.14f, 0.24f, 0.24f}, {0.4f, 0.5f, 0.5f}, 1.0f);
    } else if (propType == "jersey_barrier") {
        // Tapered Jersey barrier silhouette (wide concrete footing + flared curb + thin neck)
        b.appendBox({0.0f, -0.32f, 0.0f}, {1.00f, 0.36f, 1.00f}, {2.4f, 0.40f, 0.8f}, 2.0f);
        b.appendBox({0.0f, -0.02f, 0.0f}, {0.98f, 0.30f, 0.68f}, {2.4f, 0.35f, 0.6f}, 2.0f);
        b.appendBox({0.0f,  0.29f, 0.0f}, {0.96f, 0.42f, 0.44f}, {2.4f, 0.45f, 0.4f}, 2.0f);
    } else if (propType == "sandbag_wall") {
        // 3 staggered stacked burlap sandbag tiers
        for (int row = 0; row < 3; ++row) {
            const f32 y = -0.33f + static_cast<f32>(row) * 0.33f;
            const int bags = 3;
            for (int c = 0; c < bags; ++c) {
                const f32 off = ((row & 1) ? 0.04f : -0.04f) + (static_cast<f32>(c) - 1.0f) * 0.31f;
                b.appendBox({off, y, (row & 1) ? 0.03f : -0.03f}, {0.29f, 0.31f, 0.88f}, {0.6f, 0.35f, 0.7f}, 1.4f);
            }
        }
    } else {
        // Wood crate stack with framed corner skids & stacked upper crate
        b.appendBox({0.0f, -0.18f, 0.0f}, {0.98f, 0.62f, 0.98f}, {1.5f, 0.9f, 1.5f}, 1.6f);
        b.appendBox({-0.06f, 0.28f, 0.04f}, {0.72f, 0.44f, 0.74f}, {1.1f, 0.65f, 1.1f}, 1.6f);
    }
    return b.finishSubmesh(matIdx);
}

u32 buildLadderSubmesh(glm::vec3 size, u32 matIdx, LoadedSceneData& scene) {
    BoxMeshAppender b{scene};
    b.begin();
    const f32 railThickX = 0.055f / std::max(size.x, 0.05f);
    const f32 railZ = 0.42f;
    // Left & right side stringer rails (normalized inside [-0.5,+0.5]^3 so matrix scales to exact bounds)
    b.appendBox({0.0f, 0.0f, -railZ}, {1.0f, 1.0f, 0.10f}, {0.12f, size.y, 0.12f}, 1.5f);
    b.appendBox({0.0f, 0.0f,  railZ}, {1.0f, 1.0f, 0.10f}, {0.12f, size.y, 0.12f}, 1.5f);
    const int rungs = std::max(4, static_cast<int>(std::round(size.y / 0.34f)));
    for (int i = 0; i < rungs; ++i) {
        const f32 ry = -0.45f + (static_cast<f32>(i) / static_cast<f32>(rungs - 1)) * 0.90f;
        b.appendBox({0.0f, ry, 0.0f}, {std::max(0.45f, railThickX), 0.025f, 0.80f}, {0.10f, 0.08f, size.z}, 1.2f);
    }
    return b.finishSubmesh(matIdx);
}

} // namespace

bool Drydock7Loader::load(const PlatformServices& platform,
                          i32 lightmapTexIdx,
                          LoadedSceneData& outScene,
                          MapManifest& outManifest) {
    std::vector<u8> bytes;
    if (!platform.readBinaryAsset("maps/drydock7_map.json", bytes) || bytes.empty()) {
        platform.logError("Drydock7Loader", "Failed to read maps/drydock7_map.json");
        return false;
    }

    auto drydockPtr = std::make_shared<drydock7::DrydockMapData>();
    std::string parseErr;
    const std::string jsonStr(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!drydock7::MapLoader::loadFromString(jsonStr, *drydockPtr, &parseErr)) {
        platform.logError("Drydock7Loader", "drydock7 JSON parse error: %s", parseErr.c_str());
        return false;
    }
    const drydock7::DrydockMapData& dm = *drydockPtr;

    // Synthesize bespoke coastal PBR maps on top of ProceduralArena's base indices (0..13)
    const i32 whiteTex       = 0;
    const i32 flatNormalTex  = 1;
    const i32 blackTex       = 2;
    const i32 concreteAlbedo = (outScene.textures.size() > 4) ? 4 : 0;
    const i32 concreteNormal = (outScene.textures.size() > 5) ? 5 : 1;
    const i32 concreteMR     = (outScene.textures.size() > 6) ? 6 : 0;
    const i32 crateAlbedo    = (outScene.textures.size() > 9) ? 9 : 0;
    const i32 crateMR        = (outScene.textures.size() > 10) ? 10 : 0;

    auto pushTex = [&](ImageData&& img) -> i32 {
        outScene.textures.push_back(std::move(img));
        return static_cast<i32>(outScene.textures.size() - 1);
    };

    const i32 corrNormalTex  = pushTex(makeCorrugatedNormal(256));
    const i32 corrOrmTex     = pushTex(makeCorrugatedORM(256, 128, 220));
    const i32 brickAlbedoTex = pushTex(makeBrickAlbedo(256));
    const i32 hazardTex      = pushTex(makeHazardPaintAlbedo(256));
    const i32 oceanNormalTex = pushTex(makeOceanNormal(256));

    // Convert DRYDOCK-7 MaterialDefs into engine PBR MaterialDescs
    std::vector<u32> matMap(dm.materials.size(), 0u);
    for (size_t i = 0; i < dm.materials.size(); ++i) {
        const drydock7::MaterialDef& src = dm.materials[i];
        MaterialDesc md{};
        md.baseColorFactor = {src.albedo.x, src.albedo.y, src.albedo.z, 1.0f};
        md.metallicFactor = src.metallic;
        md.roughnessFactor = src.roughness;
        md.occlusionTexIndex = whiteTex;
        md.emissiveTexIndex = blackTex;
        md.lightmapTexIndex = lightmapTexIdx;
        md.detailStrength = 0.0f;

        if (src.id == "brick_coastal_pier") {
            md.albedoTexIndex = brickAlbedoTex;
            md.normalTexIndex = concreteNormal;
            md.mrTexIndex = concreteMR;
            md.surfaceClass = 0u;
        } else if (src.id.find("corrugated") != std::string::npos) {
            md.albedoTexIndex = concreteAlbedo;
            md.normalTexIndex = corrNormalTex;
            md.mrTexIndex = corrOrmTex;
            md.metallicFactor = 1.0f; // driven by corrOrmTex B=220/255 (~0.86) and shader tint
            md.baseColorFactor = {src.albedo.x * 1.12f, src.albedo.y * 1.12f, src.albedo.z * 1.12f, 1.0f};
            md.surfaceClass = 1u;
        } else if (src.id == "forklift_yellow") {
            md.albedoTexIndex = hazardTex;
            md.normalTexIndex = flatNormalTex;
            md.mrTexIndex = crateMR;
            md.baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f};
            md.metallicFactor = 0.65f;
            md.surfaceClass = 1u;
        } else if (src.surfaceType == drydock7::SurfaceType::Water) {
            md.albedoTexIndex = whiteTex;
            md.normalTexIndex = oceanNormalTex;
            md.mrTexIndex = whiteTex;
            md.metallicFactor = 0.06f;
            md.roughnessFactor = 0.10f;
            md.surfaceClass = 6u; // Coastal reflective ocean water path in pbr_forward.frag
        } else if (src.surfaceType == drydock7::SurfaceType::Wood || src.id == "wood_crate") {
            md.albedoTexIndex = crateAlbedo;
            md.normalTexIndex = concreteNormal;
            md.mrTexIndex = crateMR;
            md.baseColorFactor = {src.albedo.x * 1.25f, src.albedo.y * 1.25f, src.albedo.z * 1.25f, 1.0f};
            md.surfaceClass = 2u;
        } else if (src.surfaceType == drydock7::SurfaceType::Metal) {
            md.albedoTexIndex = concreteAlbedo;
            md.normalTexIndex = corrNormalTex;
            md.mrTexIndex = corrOrmTex;
            md.baseColorFactor = {src.albedo.x * 1.10f, src.albedo.y * 1.10f, src.albedo.z * 1.10f, 1.0f};
            md.surfaceClass = 1u;
        } else {
            // Weathered concrete, trench concrete, olive canvas, burlap sandbags
            md.albedoTexIndex = concreteAlbedo;
            md.normalTexIndex = concreteNormal;
            md.mrTexIndex = whiteTex;
            md.surfaceClass = (src.surfaceType == drydock7::SurfaceType::Fabric) ? 3u : 0u;
        }

        outScene.materials.push_back(md);
        matMap[i] = static_cast<u32>(outScene.materials.size() - 1);
    }

    auto resolveMat = [&](int idx) -> u32 {
        if (idx >= 0 && static_cast<size_t>(idx) < matMap.size()) {
            return matMap[static_cast<size_t>(idx)];
        }
        return matMap.empty() ? 0u : matMap[0];
    };

    // 1. Static geometry (decks, trench, cover, shipping containers, ramps, ladders)
    for (const auto& piece : dm.staticGeometry) {
        const u32 matIdx = resolveMat(piece.materialIndex);
        const glm::mat4 model = toGlmMat4(piece.modelMatrix);

        u32 subIdx = 0;
        if (piece.shape == "ladder") {
            subIdx = buildLadderSubmesh({piece.size.x, piece.size.y, piece.size.z}, matIdx, outScene);
        } else {
            BoxMeshAppender b{outScene};
            b.begin();
            b.appendBox({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f},
                        {piece.size.x, piece.size.y, piece.size.z}, 2.6f);
            subIdx = b.finishSubmesh(matIdx);
        }

        SceneInstance inst{};
        inst.model = model;
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = transformAABB(outScene.submeshes[subIdx].localBounds, model);
        inst.castsShadow = (piece.id.rfind("deck_", 0) != 0 && piece.id != "trench_floor_main");
        inst.useLightmap = false;
        inst.isViewmodel = false;
        outScene.instances.push_back(inst);
    }

    // 2. Instanced prop batches (shared propType meshes fed cleanly to StaticBatcher & SpatialCuller)
    for (const auto& batch : dm.instancedPropBatches) {
        const u32 matIdx = resolveMat(batch.materialIndex);
        const u32 subIdx = buildPropTypeSubmesh(batch.propType, matIdx, outScene);
        for (const auto& t : batch.transforms) {
            const glm::mat4 model = toGlmMat4(t);
            SceneInstance inst{};
            inst.model = model;
            inst.submeshIndex = subIdx;
            inst.materialIndex = matIdx;
            inst.worldBounds = transformAABB(outScene.submeshes[subIdx].localBounds, model);
            inst.castsShadow = true;
            inst.useLightmap = false;
            inst.isViewmodel = false;
            outScene.instances.push_back(inst);
        }
    }

    // 3. Coastal Vista Geometry (ocean water, cranes, lighthouse, headland)
    for (const auto& vp : dm.vistaGeometry) {
        const u32 matIdx = resolveMat(vp.materialIndex);
        const glm::mat4 model = toGlmMat4(vp.modelMatrix);
        const bool isWater = (vp.id.find("ocean") != std::string::npos || vp.materialId.find("ocean") != std::string::npos);

        BoxMeshAppender b{outScene};
        b.begin();
        b.appendBox({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f},
                    {vp.size.x, vp.size.y, vp.size.z}, isWater ? 8.0f : 5.0f);
        const u32 subIdx = b.finishSubmesh(matIdx);

        SceneInstance inst{};
        inst.model = model;
        inst.submeshIndex = subIdx;
        inst.materialIndex = matIdx;
        inst.worldBounds = transformAABB(outScene.submeshes[subIdx].localBounds, model);
        inst.castsShadow = !isWater;
        inst.useLightmap = false;
        inst.isViewmodel = false;
        outScene.instances.push_back(inst);
    }

    // 4. Register all DRYDOCK-7 OBB colliders (walls, trench, ramps, gantry catwalks, cover, props) into Jolt
    for (const auto& col : dm.colliders) {
        emitObbCollisionTriangles(col.obb, mapSurfaceType(col.surfaceType), outScene);
    }

    // 5. Populate MapManifest (lighting, metrics, spawns, nav graph, POIs, anti-spawn-trap config)
    outScene.loadedMapName = "DRYDOCK-7";
    outManifest = MapManifest{};
    outManifest.worldHalfExtent = std::max(dm.bounds.widthMeters, dm.bounds.lengthMeters) * 0.5f + 6.0f;
    outManifest.riverBaseZ = 999.0f;
    outManifest.hasStormZone = false;
    outManifest.isFiringRange = false;
    outManifest.isTeamSkirmish = true;
    outManifest.useAntiSpawnTrap = true;
    outManifest.playerEyeHeight = dm.metrics.playerEyeHeight;
    outManifest.initialZoneCenter = {0.0f, 0.0f};
    outManifest.initialZoneRadius = 46.0f;
    outManifest.recommendedBotCount = 8u;
    outManifest.drydockData = drydockPtr;

    outManifest.coastalLighting.hasOverride = true;
    outManifest.coastalLighting.sunDir = glm::normalize(glm::vec3(dm.lighting.sunDirection.x, dm.lighting.sunDirection.y, dm.lighting.sunDirection.z));
    outManifest.coastalLighting.sunColor = {dm.lighting.sunColor.x, dm.lighting.sunColor.y, dm.lighting.sunColor.z};
    outManifest.coastalLighting.sunIntensity = dm.lighting.sunIntensity;
    outManifest.coastalLighting.skyHemisphere = {dm.lighting.skyHemisphereColor.x, dm.lighting.skyHemisphereColor.y, dm.lighting.skyHemisphereColor.z};
    outManifest.coastalLighting.groundHemisphere = {dm.lighting.groundHemisphereColor.x, dm.lighting.groundHemisphereColor.y, dm.lighting.groundHemisphereColor.z};
    outManifest.coastalLighting.ambientIntensity = dm.lighting.ambientIntensity;
    outManifest.coastalLighting.fogColor = {dm.lighting.fogColor.x, dm.lighting.fogColor.y, dm.lighting.fogColor.z};
    outManifest.coastalLighting.fogDensity = dm.lighting.fogDensity;
    outManifest.coastalLighting.fogHeightFalloff = dm.lighting.fogHeightFalloff;

    // Player spawns South Base facing North (-Z = yaw 0); bots start in North Base facing South (+Z)
    bool setPlayerSpawn = false;
    for (const auto& sp : dm.spawns) {
        const glm::vec3 p(sp.position.x, sp.position.y + 0.10f, sp.position.z);
        const f32 faceCenterYaw = std::atan2(p.x, p.z); // faces toward (0, 0) in camera (-sin y, -cos y) convention
        outManifest.teamSpawns.push_back({p, faceCenterYaw, sp.team});
        if (sp.team == 1 && !setPlayerSpawn && sp.id == "spawn_s_mid_1") {
            outManifest.playerSpawn = p;
            outManifest.playerSpawnYaw = faceCenterYaw;
            setPlayerSpawn = true;
        }
        if (sp.team == 0) {
            outManifest.botSpawns.push_back(p);
        }
    }
    if (!setPlayerSpawn) {
        outManifest.playerSpawn = {-2.2f, 0.10f, 20.2f};
        outManifest.playerSpawnYaw = 0.0f;
    }

    // Extract nav graph across 3 lanes, sunken trench, and gantry catwalks
    outManifest.navGraph.reserve(dm.navNodes.size());
    outManifest.patrolWaypoints.reserve(dm.navNodes.size());
    for (const auto& n : dm.navNodes) {
        NavGraphNode node;
        node.pos = {n.position.x, n.position.y + 0.05f, n.position.z};
        for (int idx : n.linkIndices) {
            if (idx >= 0) {
                node.neighbors.push_back(static_cast<u32>(idx));
            }
        }
        outManifest.navGraph.push_back(std::move(node));
        outManifest.patrolWaypoints.push_back({n.position.x, n.position.y + 0.05f, n.position.z});
    }

    // Register tactical cover nodes from DRYDOCK-7 crates, barriers, containers, and sandbags
    for (const auto& col : dm.colliders) {
        if (col.isFloorDeck || col.isRamp || col.isLadder) continue;
        const f32 h = col.aabb.max.y - col.aabb.min.y;
        if (h >= dm.metrics.crouchCoverHeight * 0.85f && h <= 3.2f &&
            col.obb.center.y >= dm.metrics.trenchFloorDepth - 0.1f && col.obb.center.y < 3.6f) {
            const glm::vec3 center(col.obb.center.x, std::max(col.aabb.min.y, col.obb.center.y - col.obb.halfExtents.y), col.obb.center.z);
            const f32 offsetZ = col.obb.halfExtents.z + 0.85f;
            if (center.z > 0.0f) {
                outManifest.coverNodes.push_back({center + glm::vec3(0.0f, 0.0f,  offsetZ), {0.0f, 0.0f, -1.0f}, h});
            } else {
                outManifest.coverNodes.push_back({center + glm::vec3(0.0f, 0.0f, -offsetZ), {0.0f, 0.0f,  1.0f}, h});
            }
        }
    }

    outManifest.pois = {
        {"WEST PIER",     "WPR", {-12.5f, 0.0f,   0.0f}, 12.0f, 2u},
        {"SUNKEN TRENCH", "TRN", {  0.0f,-1.6f,   0.0f}, 14.0f, 3u},
        {"EAST YARD",     "EYD", { 12.0f, 0.0f,   0.0f}, 12.0f, 2u},
        {"NORTH GANTRY",  "NGN", {  0.0f, 3.4f, -15.6f}, 10.0f, 3u},
        {"SOUTH GANTRY",  "SGN", {  0.0f, 3.4f,  15.6f}, 10.0f, 3u},
    };

    platform.logInfo("Drydock7Loader",
                     "Loaded DRYDOCK-7 (%zu static, %zu prop batches, %zu vista, %zu colliders, %zu nav nodes)",
                     dm.staticGeometry.size(), dm.instancedPropBatches.size(),
                     dm.vistaGeometry.size(), dm.colliders.size(), dm.navNodes.size());
    return true;
}

} // namespace g68
