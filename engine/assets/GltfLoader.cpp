#include "engine/assets/GltfLoader.hpp"
#include "engine/gameplay/WeaponViewmodel.hpp"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/glm_element_traits.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <variant>

namespace g68 {

namespace {

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

AABB computeLocalAABB(const Vertex* verts, size_t count) noexcept {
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

// Compute Gram-Schmidt orthogonalized tangents with proper bitangent handedness (w = +/-1)
// so mirrored normal maps on textured glTF weapons render without inverted lighting.
void computeFallbackTangents(std::vector<Vertex>& verts, const std::vector<u32>& indices, u32 firstIdx, u32 idxCount) {
    std::vector<glm::vec3> tanAccum(verts.size(), glm::vec3(0.0f));
    std::vector<glm::vec3> bitanAccum(verts.size(), glm::vec3(0.0f));

    for (u32 i = 0; i + 2 < idxCount; i += 3) {
        const u32 i0 = indices[firstIdx + i + 0];
        const u32 i1 = indices[firstIdx + i + 1];
        const u32 i2 = indices[firstIdx + i + 2];
        if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) {
            continue;
        }
        const glm::vec3 e1 = verts[i1].pos - verts[i0].pos;
        const glm::vec3 e2 = verts[i2].pos - verts[i0].pos;
        const glm::vec2 duv1 = verts[i1].uv0 - verts[i0].uv0;
        const glm::vec2 duv2 = verts[i2].uv0 - verts[i0].uv0;
        const f32 det = duv1.x * duv2.y - duv2.x * duv1.y;
        if (std::abs(det) < 1e-8f) {
            continue;
        }
        const f32 invDet = 1.0f / det;
        const glm::vec3 t = (e1 * duv2.y - e2 * duv1.y) * invDet;
        const glm::vec3 b = (e2 * duv1.x - e1 * duv2.x) * invDet;
        tanAccum[i0] += t;
        tanAccum[i1] += t;
        tanAccum[i2] += t;
        bitanAccum[i0] += b;
        bitanAccum[i1] += b;
        bitanAccum[i2] += b;
    }

    for (size_t i = 0; i < verts.size(); ++i) {
        const glm::vec3 n = glm::normalize(verts[i].normal);
        verts[i].normal = n;
        glm::vec3 t = tanAccum[i] - n * glm::dot(n, tanAccum[i]);
        if (glm::dot(t, t) > 1e-6f) {
            t = glm::normalize(t);
            const f32 handedness = (glm::dot(glm::cross(n, t), bitanAccum[i]) < 0.0f) ? -1.0f : 1.0f;
            verts[i].tangent = glm::vec4(t, handedness);
        } else {
            const glm::vec3 up = (std::abs(n.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            verts[i].tangent = glm::vec4(glm::normalize(glm::cross(up, n)), 1.0f);
        }
    }
}

std::string resolveParentDir(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return (slash == std::string::npos) ? "" : path.substr(0, slash + 1);
}

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool isForeignArmOrBodyName(const std::string& lowerName) noexcept {
    if (lowerName.empty()) {
        return false;
    }
    // Protect real weapon sub-meshes whose names contain substrings like "hand" (Handguard, ChargingHandle)
    static constexpr const char* kWeaponSafeWords[] = {
        "handguard", "handstop", "charging", "handle", "grip", "trigger", "mag",
        "magazine", "bolt", "slide", "barrel", "receiver", "muzzle", "sight",
        "stock", "pistol", "beretta", "uzi", "akm", "ak_", "m5k", "p50", "p220",
        "ammo", "bullet", "shell", "case", "round", "stopper", "selector", "lever"
    };
    for (const char* w : kWeaponSafeWords) {
        if (lowerName.find(w) != std::string::npos) {
            return false;
        }
    }
    static constexpr const char* kArmStripKeywords[] = {
        "arm", "hand", "sleeve", "glove", "finger", "body", "character",
        "wrist", "forearm", "upperarm", "cloth", "watch", "manny", "rig"
    };
    for (const char* k : kArmStripKeywords) {
        if (lowerName.find(k) != std::string::npos) {
            return true;
        }
    }
    return false;
}

SurfaceMaterial inferSurfaceMaterial(const std::string& nameLower) {
    if (nameLower.find("metal") != std::string::npos ||
        nameLower.find("steel") != std::string::npos ||
        nameLower.find("iron") != std::string::npos ||
        nameLower.find("crate") != std::string::npos ||
        nameLower.find("container") != std::string::npos ||
        nameLower.find("catwalk") != std::string::npos ||
        nameLower.find("pipe") != std::string::npos ||
        nameLower.find("fence") != std::string::npos) {
        return SurfaceMaterial::Metal;
    }
    if (nameLower.find("wood") != std::string::npos ||
        nameLower.find("plank") != std::string::npos ||
        nameLower.find("pallet") != std::string::npos ||
        nameLower.find("timber") != std::string::npos ||
        nameLower.find("board") != std::string::npos) {
        return SurfaceMaterial::Wood;
    }
    if (nameLower.find("dirt") != std::string::npos ||
        nameLower.find("earth") != std::string::npos ||
        nameLower.find("sand") != std::string::npos ||
        nameLower.find("soil") != std::string::npos ||
        nameLower.find("mud") != std::string::npos ||
        nameLower.find("grass") != std::string::npos) {
        return SurfaceMaterial::Dirt;
    }
    return SurfaceMaterial::Concrete;
}

} // namespace

bool GltfLoader::loadFromAsset(const PlatformServices& platform,
                               const std::string& relativePath,
                               bool astcSupported,
                               bool asViewmodel,
                               i32 defaultLightmapTexIdx,
                               LoadedSceneData& outScene,
                               u32 weaponSlotIndex,
                               f32 targetWeaponLength) {
    if (weaponSlotIndex >= LoadedSceneData::kMaxWeaponSlots) {
        weaponSlotIndex = 0;
    }
    std::vector<u8> rawBytes;
    if (!platform.readBinaryAsset(relativePath, rawBytes) || rawBytes.empty()) {
        return false;
    }

    auto dataResult = fastgltf::GltfDataBuffer::FromBytes(
        reinterpret_cast<const std::byte*>(rawBytes.data()), rawBytes.size());
    if (dataResult.error() != fastgltf::Error::None) {
        return false;
    }

    constexpr auto kExtensions =
        fastgltf::Extensions::KHR_texture_transform |
        fastgltf::Extensions::KHR_materials_pbrSpecularGlossiness |
        fastgltf::Extensions::KHR_materials_specular |
        fastgltf::Extensions::KHR_materials_ior |
        fastgltf::Extensions::KHR_materials_emissive_strength;
    fastgltf::Parser parser(kExtensions);
    constexpr auto kOptions = fastgltf::Options::LoadExternalBuffers |
                              fastgltf::Options::DecomposeNodeMatrices;
    auto assetResult = parser.loadGltf(dataResult.get(), ".", kOptions);
    if (assetResult.error() != fastgltf::Error::None) {
        platform.logError("GltfLoader", "Failed to parse glTF '%s' (err=%d)",
                          relativePath.c_str(), static_cast<int>(assetResult.error()));
        return false;
    }
    const fastgltf::Asset& asset = assetResult.get();
    const std::string baseDir = resolveParentDir(relativePath);
    const std::string relLower = toLowerAscii(relativePath);

    auto downsampleHalf = [](ImageData& img) {
        if (img.format != TextureFormat::R8G8B8A8_SRGB && img.format != TextureFormat::R8G8B8A8_UNORM) {
            return;
        }
        if (img.width <= 2u || img.height <= 2u || img.pixels.size() < static_cast<size_t>(img.width) * img.height * 4u) {
            return;
        }
        const u32 nw = std::max(1u, img.width / 2u);
        const u32 nh = std::max(1u, img.height / 2u);
        std::vector<u8> dst(static_cast<size_t>(nw) * nh * 4u);
        for (u32 y = 0; y < nh; ++y) {
            const u32 sy = std::min(y * 2u, img.height - 1u);
            const u32 sy1 = std::min(sy + 1u, img.height - 1u);
            for (u32 x = 0; x < nw; ++x) {
                const u32 sx = std::min(x * 2u, img.width - 1u);
                const u32 sx1 = std::min(sx + 1u, img.width - 1u);
                const size_t i00 = (static_cast<size_t>(sy) * img.width + sx) * 4u;
                const size_t i10 = (static_cast<size_t>(sy) * img.width + sx1) * 4u;
                const size_t i01 = (static_cast<size_t>(sy1) * img.width + sx) * 4u;
                const size_t i11 = (static_cast<size_t>(sy1) * img.width + sx1) * 4u;
                const size_t di = (static_cast<size_t>(y) * nw + x) * 4u;
                for (u32 c = 0; c < 4u; ++c) {
                    dst[di + c] = static_cast<u8>((u32(img.pixels[i00 + c]) + u32(img.pixels[i10 + c]) +
                                                   u32(img.pixels[i01 + c]) + u32(img.pixels[i11 + c])) >> 2u);
                }
            }
        }
        img.width = nw;
        img.height = nh;
        img.mips.clear();
        img.pixels = std::move(dst);
        TextureLoader::generateRgba8Mips(img);
    };

    auto decodeImage = [&](const fastgltf::Image& img, bool srgb, bool& outOk) -> ImageData {
        ImageData decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, srgb);
        outOk = false;
        std::visit(Overloaded{
            [&](const fastgltf::sources::Array& arr) {
                const u8* ptr = reinterpret_cast<const u8*>(arr.bytes.data());
                outOk = TextureLoader::parseKtx2(ptr, arr.bytes.size(), srgb, decoded) ||
                        TextureLoader::parseStb(ptr, arr.bytes.size(), srgb, decoded);
            },
            [&](const fastgltf::sources::Vector& vec) {
                const u8* ptr = reinterpret_cast<const u8*>(vec.bytes.data());
                outOk = TextureLoader::parseKtx2(ptr, vec.bytes.size(), srgb, decoded) ||
                        TextureLoader::parseStb(ptr, vec.bytes.size(), srgb, decoded);
            },
            [&](const fastgltf::sources::BufferView& view) {
                const auto& bv = asset.bufferViews[view.bufferViewIndex];
                const auto& buf = asset.buffers[bv.bufferIndex];
                if (const auto* arr = std::get_if<fastgltf::sources::Array>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(arr->bytes.data()) + bv.byteOffset;
                    outOk = TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded) ||
                            TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(vec->bytes.data()) + bv.byteOffset;
                    outOk = TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded) ||
                            TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                }
            },
            [&](const fastgltf::sources::URI& uri) {
                const std::string rel(uri.uri.path().begin(), uri.uri.path().end());
                outOk = TextureLoader::loadFromAsset(platform, baseDir + rel, srgb, astcSupported, decoded);
            },
            [](const auto&) {}
        }, img.data);
        if (!outOk) {
            decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, srgb);
        } else if (asViewmodel) {
            while (decoded.width > 1024u || decoded.height > 1024u) {
                downsampleHalf(decoded);
            }
        }
        return decoded;
    };

    // Track sRGB hints per image index (glTF spec: only baseColor/diffuse & emissive are sRGB;
    // normal, metallicRoughness (G=roughness, B=metallic), and occlusion are linear UNORM).
    std::vector<bool> imageIsSrgb(asset.images.size(), false);
    for (const auto& mat : asset.materials) {
        if (mat.pbrData.baseColorTexture.has_value()) {
            const auto& tex = asset.textures[mat.pbrData.baseColorTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
        if (mat.specularGlossiness && mat.specularGlossiness->diffuseTexture.has_value()) {
            const auto& tex = asset.textures[mat.specularGlossiness->diffuseTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
        if (mat.emissiveTexture.has_value()) {
            const auto& tex = asset.textures[mat.emissiveTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
    }

    const u32 texBase = static_cast<u32>(outScene.textures.size());
    std::vector<bool> imageDecodeOk(asset.images.size(), false);
    for (size_t i = 0; i < asset.images.size(); ++i) {
        bool ok = false;
        ImageData decoded = decodeImage(asset.images[i], imageIsSrgb[i], ok);
        if (ok && decoded.width <= 1u && decoded.height <= 1u && decoded.pixels.size() >= 4u &&
            decoded.pixels[0] == 0u && decoded.pixels[1] == 0u && decoded.pixels[2] == 0u && decoded.pixels[3] == 0u) {
            ok = false;
            decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, imageIsSrgb[i]);
        }
        outScene.textures.push_back(std::move(decoded));
        imageDecodeOk[i] = ok;
    }

    auto resolveTex = [&](const auto& optTexInfo) -> i32 {
        if (!optTexInfo.has_value()) {
            return -1;
        }
        const auto& tex = asset.textures[optTexInfo->textureIndex];
        if (!tex.imageIndex.has_value() || *tex.imageIndex >= imageDecodeOk.size() || !imageDecodeOk[*tex.imageIndex]) {
            return -1;
        }
        return static_cast<i32>(texBase + *tex.imageIndex);
    };

    std::vector<bool> matHidden(asset.materials.size(), false);
    struct UvTransform2D {
        bool active = false;
        glm::vec2 offset{0.0f, 0.0f};
        glm::vec2 scale{1.0f, 1.0f};
        f32 rotation = 0.0f;
    };
    std::vector<UvTransform2D> matUvTransforms(asset.materials.size());

    const u32 matBase = static_cast<u32>(outScene.materials.size());
    for (size_t matLocalIdx = 0; matLocalIdx < asset.materials.size(); ++matLocalIdx) {
        const auto& mat = asset.materials[matLocalIdx];
        MaterialDesc md;
        const auto& pbr = mat.pbrData;
        md.baseColorFactor = glm::vec4(pbr.baseColorFactor[0], pbr.baseColorFactor[1],
                                       pbr.baseColorFactor[2], pbr.baseColorFactor[3]);
        md.metallicFactor = pbr.metallicFactor;
        md.roughnessFactor = pbr.roughnessFactor;
        md.emissiveFactor = glm::vec3(mat.emissiveFactor[0], mat.emissiveFactor[1], mat.emissiveFactor[2]);
        md.emissiveStrength = mat.emissiveStrength;
        md.alphaCutoff = mat.alphaCutoff;
        md.albedoTexIndex = resolveTex(pbr.baseColorTexture);
        md.normalTexIndex = resolveTex(mat.normalTexture);
        md.mrTexIndex = resolveTex(pbr.metallicRoughnessTexture);
        md.occlusionTexIndex = resolveTex(mat.occlusionTexture);
        md.emissiveTexIndex = resolveTex(mat.emissiveTexture);
        md.lightmapTexIndex = asViewmodel ? -1 : defaultLightmapTexIdx;
        if (mat.occlusionTexture.has_value()) {
            md.occlusionStrength = mat.occlusionTexture->strength;
        }
        if (mat.specularGlossiness) {
            const auto& sg = *mat.specularGlossiness;
            md.baseColorFactor = glm::vec4(sg.diffuseFactor[0], sg.diffuseFactor[1],
                                           sg.diffuseFactor[2], sg.diffuseFactor[3]);
            const i32 diffIdx = resolveTex(sg.diffuseTexture);
            if (diffIdx >= 0) {
                md.albedoTexIndex = diffIdx;
            }
            md.roughnessFactor = std::clamp(1.0f - sg.glossinessFactor, 0.12f, 0.96f);
            const f32 specMax = std::max({sg.specularFactor[0], sg.specularFactor[1], sg.specularFactor[2]});
            md.metallicFactor = (specMax > 0.01f) ? std::clamp(specMax, 0.05f, 0.85f) : 0.22f;
        }
        if (pbr.baseColorTexture.has_value() && pbr.baseColorTexture->transform) {
            const auto* tr = pbr.baseColorTexture->transform.get();
            matUvTransforms[matLocalIdx] = {true, {tr->uvOffset.x(), tr->uvOffset.y()}, {tr->uvScale.x(), tr->uvScale.y()}, tr->rotation};
        } else if (mat.normalTexture.has_value() && mat.normalTexture->transform) {
            const auto* tr = mat.normalTexture->transform.get();
            matUvTransforms[matLocalIdx] = {true, {tr->uvOffset.x(), tr->uvOffset.y()}, {tr->uvScale.x(), tr->uvScale.y()}, tr->rotation};
        }

        const std::string mname = toLowerAscii(std::string(mat.name.begin(), mat.name.end()));
        const bool isP9MannyMat = (relLower.find("p9_manny") != std::string::npos || relLower.find("manny") != std::string::npos);
        const bool isAkmMat = (relLower.find("akm") != std::string::npos);
        const bool isBerettaMat = (relLower.find("animated_pistol") != std::string::npos);
        const bool isUziMat = (relLower.find("uzi") != std::string::npos);
        const bool stripForeignArmsMat = asViewmodel && isForeignArmOrBodyName(mname);
        if (asViewmodel && ((mat.alphaMode == fastgltf::AlphaMode::Blend && md.baseColorFactor.a < 0.05f) ||
                            mname == "background" || mname == "aim_aim" || mname == "aimbottom" ||
                            mname == "parallax" || stripForeignArmsMat ||
                            (isP9MannyMat && mname == "mi_manny_01"))) {
            matHidden[matLocalIdx] = true;
        }
        (void)isAkmMat;
        (void)isBerettaMat;
        (void)isUziMat;

        if (asViewmodel) {
            const bool isUntexturedFlat = (md.albedoTexIndex < 0 && md.mrTexIndex < 0);

            const auto& ht = outScene.handTextures;
            const bool hasHandTex = (ht.gloveAlbedo >= 0 && ht.sleeveAlbedo >= 0);

            if ((isP9MannyMat && mname == "mi_manny_02") ||
                (isAkmMat && mname == "arms") ||
                (isBerettaMat && mname == "arms")) {
                // Unify ALL viewmodel arms/hands to textured Vanguard dark Mechanix tactical gloves & charcoal-olive sleeves
                if (hasHandTex) {
                    md.albedoTexIndex = isAkmMat ? ht.sleeveAlbedo : ht.gloveAlbedo;
                    md.normalTexIndex = isAkmMat ? ht.sleeveNormal : ht.gloveNormal;
                    md.mrTexIndex = ht.gloveORM;
                    md.occlusionTexIndex = ht.gloveORM;
                    md.baseColorFactor = isAkmMat
                        ? glm::vec4(0.50f, 0.52f, 0.47f, 1.0f)
                        : glm::vec4(0.46f, 0.47f, 0.46f, 1.0f);
                } else {
                    md.albedoTexIndex = 0;
                    md.mrTexIndex = -1;
                    md.baseColorFactor = glm::vec4(0.015f, 0.016f, 0.017f, 1.0f);
                }
                md.metallicFactor = 0.04f;
                md.roughnessFactor = 0.90f;
                md.surfaceClass = 3;
                md.detailStrength = 0.55f;
                md.edgeWear = 0.14f;
                md.grainScale = 270.0f;
            } else if (isUziMat && (mname == "cloths" || mname == "body" || mname == "gloves" ||
                                    mname == "watch" || mname == "watch_emission")) {
                if (mname == "watch_emission") {
                    md.baseColorFactor = {0.12f, 0.35f, 0.24f, 1.0f};
                    md.emissiveFactor = {0.18f, 0.72f, 0.45f};
                    md.emissiveStrength = 1.6f;
                    md.surfaceClass = 4;
                } else if (mname == "watch") {
                    md.albedoTexIndex = 0;
                    md.mrTexIndex = -1;
                    md.baseColorFactor = {0.022f, 0.024f, 0.028f, 1.0f};
                    md.metallicFactor = 0.26f;
                    md.roughnessFactor = 0.52f;
                    md.surfaceClass = 2;
                    md.detailStrength = 0.35f;
                    md.edgeWear = 0.18f;
                } else {
                    const bool isCloth = (mname == "cloths");
                    if (hasHandTex) {
                        md.albedoTexIndex = isCloth ? ht.sleeveAlbedo : ht.gloveAlbedo;
                        md.normalTexIndex = isCloth ? ht.sleeveNormal : ht.gloveNormal;
                        md.mrTexIndex = ht.gloveORM;
                        md.occlusionTexIndex = ht.gloveORM;
                        md.baseColorFactor = isCloth
                            ? glm::vec4(0.52f, 0.54f, 0.48f, 1.0f)
                            : glm::vec4(0.46f, 0.47f, 0.46f, 1.0f);
                    } else {
                        md.albedoTexIndex = 0;
                        md.mrTexIndex = -1;
                        md.baseColorFactor = {0.016f, 0.017f, 0.018f, 1.0f};
                    }
                    md.metallicFactor = 0.04f;
                    md.roughnessFactor = 0.90f;
                    md.surfaceClass = 3;
                    md.detailStrength = 0.55f;
                    md.edgeWear = 0.14f;
                    md.grainScale = 260.0f;
                }
            } else if (isUntexturedFlat) {
                if (mname.find("arm") != std::string::npos || mname.find("body") != std::string::npos ||
                    mname.find("glove") != std::string::npos || mname.find("cloth") != std::string::npos) {
                    md.baseColorFactor = {0.17f, 0.18f, 0.16f, 1.0f};
                    md.metallicFactor = 0.02f;
                    md.roughnessFactor = 0.80f;
                    md.surfaceClass = 3;
                    md.detailStrength = 0.45f;
                    md.edgeWear = 0.05f;
                    md.grainScale = 240.0f;
                } else if (mname.find("fx") != std::string::npos || mname.find("muzzle") != std::string::npos) {
                    md.baseColorFactor = {1.0f, 0.72f, 0.25f, 1.0f};
                    md.emissiveFactor = {1.0f, 0.65f, 0.18f};
                    md.emissiveStrength = std::max(md.emissiveStrength, 6.0f);
                    md.metallicFactor = 0.0f;
                    md.roughnessFactor = 0.25f;
                    md.surfaceClass = 4;
                } else if (mname.find("indicator") != std::string::npos || mname.find("red") != std::string::npos) {
                    md.baseColorFactor = {0.42f, 0.02f, 0.02f, 1.0f};
                    md.metallicFactor = 0.05f;
                    md.roughnessFactor = 0.26f;
                    md.surfaceClass = 2;
                } else if (mname.find("brass") != std::string::npos || mname.find("yellow") != std::string::npos) {
                    md.baseColorFactor = {0.86f, 0.65f, 0.24f, 1.0f};
                    md.metallicFactor = 0.94f;
                    md.roughnessFactor = 0.25f;
                    md.surfaceClass = 5;
                    md.detailStrength = 0.35f;
                    md.edgeWear = 0.20f;
                    md.grainScale = 280.0f;
                } else if (mname.find("brown") != std::string::npos || mname.find("wood") != std::string::npos ||
                           mname.find("fde") != std::string::npos || mname.find("tan") != std::string::npos) {
                    md.baseColorFactor = {0.16f, 0.125f, 0.088f, 1.0f};
                    md.metallicFactor = 0.05f;
                    md.roughnessFactor = 0.66f;
                    md.surfaceClass = 2;
                    md.detailStrength = 0.78f;
                    md.edgeWear = 0.24f;
                    md.grainScale = 270.0f;
                } else if (mname.find("white") != std::string::npos) {
                    md.baseColorFactor = {0.74f, 0.76f, 0.79f, 1.0f};
                    md.metallicFactor = 0.10f;
                    md.roughnessFactor = 0.48f;
                    md.surfaceClass = 2;
                    md.detailStrength = 0.28f;
                    md.edgeWear = 0.10f;
                    md.grainScale = 220.0f;
                } else if (mname.find("grey_dark") != std::string::npos && mname.find("darker") == std::string::npos) {
                    md.baseColorFactor = {0.26f, 0.275f, 0.30f, 1.0f};
                    md.metallicFactor = 0.88f;
                    md.roughnessFactor = 0.36f;
                    md.surfaceClass = 1;
                    md.detailStrength = 0.55f;
                    md.edgeWear = 0.22f;
                    md.grainScale = 260.0f;
                } else if (mname.find("grey") != std::string::npos || mname.find("gray") != std::string::npos ||
                           mname.find("steel") != std::string::npos || mname.find("metal") != std::string::npos ||
                           mname.find("mag") != std::string::npos || mname.find("uzi") != std::string::npos) {
                    md.baseColorFactor = {0.145f, 0.155f, 0.172f, 1.0f};
                    md.metallicFactor = 0.85f;
                    md.roughnessFactor = 0.42f;
                    md.surfaceClass = 1;
                    md.detailStrength = 0.60f;
                    md.edgeWear = 0.24f;
                    md.grainScale = 240.0f;
                } else if (mname.find("lighter") != std::string::npos || mname.find("polymer") != std::string::npos ||
                           mname.find("grip") != std::string::npos || mname.find("plastic") != std::string::npos) {
                    md.baseColorFactor = {0.052f, 0.055f, 0.062f, 1.0f};
                    md.metallicFactor = 0.04f;
                    md.roughnessFactor = 0.68f;
                    md.surfaceClass = 2;
                    md.detailStrength = 0.68f;
                    md.edgeWear = 0.10f;
                    md.grainScale = 300.0f;
                } else {
                    md.baseColorFactor = {0.098f, 0.106f, 0.120f, 1.0f};
                    md.metallicFactor = 0.82f;
                    md.roughnessFactor = 0.46f;
                    md.surfaceClass = 1;
                    md.detailStrength = 0.62f;
                    md.edgeWear = 0.22f;
                    md.grainScale = 230.0f;
                }
            } else {
                const bool isNonMetalMat =
                    (mname.find("wood") != std::string::npos || mname.find("walnut") != std::string::npos ||
                     mname.find("sling") != std::string::npos || mname.find("strap") != std::string::npos ||
                     mname.find("leather") != std::string::npos || mname.find("cloth") != std::string::npos ||
                     mname.find("arm") != std::string::npos || mname.find("glove") != std::string::npos ||
                     mname.find("body") != std::string::npos ||
                     mname.find("polymer") != std::string::npos || mname.find("plastic") != std::string::npos ||
                     mname.find("rubber") != std::string::npos || mname.find("grip") != std::string::npos ||
                     mname.find("glass") != std::string::npos);
                const bool isMetalNamed =
                    (!isNonMetalMat &&
                     (mname.find("metal") != std::string::npos || mname.find("steel") != std::string::npos ||
                      mname.find("stainless") != std::string::npos || mname.find("enamel") != std::string::npos ||
                      mname.find("parkerized") != std::string::npos ||
                      mname.find("receiver") != std::string::npos || mname.find("barrel") != std::string::npos ||
                      mname.find("beretta") != std::string::npos || mname.find("ak74") != std::string::npos ||
                      mname.find("scope") != std::string::npos || mname.find("optic") != std::string::npos));
                const bool isMetallicPbr = !isNonMetalMat && (md.metallicFactor >= 0.45f || isMetalNamed);
                md.surfaceClass = isMetallicPbr ? 1u : 2u;
                md.detailStrength = (md.albedoTexIndex >= 0) ? 0.0f : 0.20f;
                md.edgeWear = 0.0f;
                md.grainScale = 260.0f;
            }
        }
        outScene.materials.push_back(md);
    }

    if (asViewmodel) {
        bool anyTextured = false;
        for (size_t mi = matBase; mi < outScene.materials.size(); ++mi) {
            if (outScene.materials[mi].albedoTexIndex >= 0 &&
                (outScene.materials[mi].normalTexIndex >= 0 || outScene.materials[mi].mrTexIndex >= 0)) {
                anyTextured = true;
                break;
            }
        }
        outScene.weaponSlots[weaponSlotIndex].hasTexturedPbr = anyTextured;
    }

    auto classifyJointName = [](const std::string& name) -> WeaponPartRole {
        const std::string lower = toLowerAscii(name);
        if (lower.find("rear sight") != std::string::npos ||
            lower.find("front sight") != std::string::npos ||
            lower.find("ironsight") != std::string::npos ||
            lower.find("iron sight") != std::string::npos) {
            return WeaponPartRole::IronSights;
        }
        if (lower.find("magazine release") == std::string::npos &&
            (lower.find("magazine") != std::string::npos || lower.find("mag_") != std::string::npos)) {
            return WeaponPartRole::Magazine;
        }
        if (lower.find("charging handle") != std::string::npos || lower.find("spanner") != std::string::npos) {
            return WeaponPartRole::ChargingHandle;
        }
        if (lower.find("bolt release") == std::string::npos &&
            (lower.find("bolt") != std::string::npos || lower.find("dust cover") != std::string::npos ||
             lower.find("slide") != std::string::npos)) {
            return WeaponPartRole::Bolt;
        }
        if (lower.find("trigger") != std::string::npos || lower.find("fire_button") != std::string::npos) {
            return WeaponPartRole::Trigger;
        }
        return WeaponPartRole::Body;
    };

    std::vector<WeaponPartRole> skinJointRoles;
    if (asViewmodel && !asset.skins.empty()) {
        const auto& joints = asset.skins[0].joints;
        skinJointRoles.resize(joints.size(), WeaponPartRole::Body);
        for (size_t ji = 0; ji < joints.size(); ++ji) {
            const size_t nid = joints[ji];
            if (nid < asset.nodes.size()) {
                skinJointRoles[ji] = classifyJointName(std::string(asset.nodes[nid].name.begin(), asset.nodes[nid].name.end()));
            }
        }
    }

    struct PrimMeta {
        u32 submeshIdx = 0;
        bool hasUv1 = false;
        bool isSkinned = false;
        WeaponPartRole role = WeaponPartRole::Body;
    };
    std::vector<std::vector<PrimMeta>> meshToSubmeshes(asset.meshes.size());

    // Compact skin joint remapping when skin.joints has > kMaxSkeletonBones (e.g. Uzi 1072 Rigify bones -> 64 used)
    // or any vertex references joint index >= kMaxSkeletonBones (e.g. AKS-74 max_joint=72 -> 51 used).
    std::vector<i32> origJointToCompact;
    std::vector<u32> compactToOrigJoint;
    if (asViewmodel && !asset.skins.empty()) {
        const size_t totalSkinJoints = asset.skins[0].joints.size();
        origJointToCompact.assign(totalSkinJoints, -1);
        for (size_t mIdx = 0; mIdx < asset.meshes.size(); ++mIdx) {
            for (const auto& prim : asset.meshes[mIdx].primitives) {
                if (prim.materialIndex.has_value() && *prim.materialIndex < matHidden.size() &&
                    matHidden[*prim.materialIndex]) {
                    continue;
                }
                const auto jIt = prim.findAttribute("JOINTS_0");
                const auto wIt = prim.findAttribute("WEIGHTS_0");
                if (jIt == prim.attributes.end()) continue;
                std::vector<glm::u16vec4> js;
                std::vector<glm::vec4> ws;
                const auto& jAcc = asset.accessors[jIt->accessorIndex];
                js.resize(jAcc.count);
                fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
                    asset, jAcc, [&](fastgltf::math::u16vec4 j, size_t idx) { js[idx] = {j.x(), j.y(), j.z(), j.w()}; });
                if (wIt != prim.attributes.end()) {
                    const auto& wAcc = asset.accessors[wIt->accessorIndex];
                    ws.resize(wAcc.count);
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                        asset, wAcc, [&](fastgltf::math::fvec4 w, size_t idx) { ws[idx] = {w.x(), w.y(), w.z(), w.w()}; });
                }
                for (size_t vi = 0; vi < js.size(); ++vi) {
                    for (int a = 0; a < 4; ++a) {
                        const f32 w = (vi < ws.size()) ? ws[vi][a] : 1.0f;
                        const u16 j = js[vi][a];
                        if (w > 1e-4f && j < origJointToCompact.size() && origJointToCompact[j] < 0) {
                            if (compactToOrigJoint.size() < kMaxSkeletonBones) {
                                origJointToCompact[j] = static_cast<i32>(compactToOrigJoint.size());
                                compactToOrigJoint.push_back(j);
                            } else {
                                origJointToCompact[j] = 0;
                            }
                        }
                    }
                }
            }
        }
    }

    struct RawScopeInfo {
        bool valid = false;
        size_t meshIdx = 0;
        glm::vec3 localCenter{0.0f};
        f32 apertureRadius = 0.018f;
    } rawScopeInfo{};

    for (size_t mIdx = 0; mIdx < asset.meshes.size(); ++mIdx) {
        const std::string meshLower = toLowerAscii(std::string(asset.meshes[mIdx].name.begin(), asset.meshes[mIdx].name.end()));
        if (asViewmodel && (meshLower.find("background") != std::string::npos ||
                            meshLower.find("aim_aim") != std::string::npos ||
                            meshLower.find("aimbottom") != std::string::npos ||
                            meshLower.find("parallax") != std::string::npos ||
                            isForeignArmOrBodyName(meshLower))) {
            platform.logInfo("GltfLoader", "  [%s] Stripped foreign arm mesh '%s' (keeping skeleton active)",
                             relativePath.c_str(), asset.meshes[mIdx].name.c_str());
            continue;
        }
        for (const auto& prim : asset.meshes[mIdx].primitives) {
            if (prim.type != fastgltf::PrimitiveType::Triangles) {
                continue;
            }
            if (prim.materialIndex.has_value() && *prim.materialIndex < matHidden.size() &&
                matHidden[*prim.materialIndex]) {
                continue;
            }
            const auto posIt = prim.findAttribute("POSITION");
            if (posIt == prim.attributes.end()) {
                continue;
            }

            const auto& posAcc = asset.accessors[posIt->accessorIndex];
            const size_t vertCount = posAcc.count;
            std::vector<Vertex> localVerts(vertCount);
            for (auto& v : localVerts) {
                v.normal = {0.0f, 1.0f, 0.0f};
                v.uv0 = {0.0f, 0.0f};
                v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                v.uv1 = {0.0f, 0.0f};
            }

            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, posAcc, [&](fastgltf::math::fvec3 p, size_t idx) {
                    localVerts[idx].pos = {p.x(), p.y(), p.z()};
                });

            const bool isUziAsset = asViewmodel && (relLower.find("uzi") != std::string::npos);
            constexpr glm::vec3 kUziFixScale(-0.00022723f, -0.00104918f, -0.00100602f);
            constexpr glm::vec3 kUziFixOffset(-0.000282f, 0.014332f, -0.002572f);
            bool applyUziVertFix = false;
            if (isUziAsset) {
                for (const auto& lv : localVerts) {
                    if (std::abs(lv.pos.x) > 10.0f || std::abs(lv.pos.y) > 10.0f || std::abs(lv.pos.z) > 10.0f) {
                        applyUziVertFix = true;
                        break;
                    }
                }
                if (applyUziVertFix) {
                    for (auto& lv : localVerts) {
                        lv.pos = lv.pos * kUziFixScale + kUziFixOffset;
                    }
                }
            }

            // Sketchfab FBX-exported AKM L_Arm/R_Arm vertex buffers carry ~3200x bind-pose scale/orientation mismatch vs IBM.
            // Least-squares affine alignment into the arm skeleton's actual joint frame restores anatomical arms cleanly.
            const bool isAkmAsset = asViewmodel && (relLower.find("akm") != std::string::npos);
            int akmArmMode = 0; // 1 = L_Arm (requires winding swap), 2 = R_Arm (det < 0, preserves winding)
            glm::mat3 akmArmLinear(1.0f);
            glm::mat3 akmArmNormMat(1.0f);
            glm::vec3 akmArmOffset(0.0f);
            if (isAkmAsset && !localVerts.empty()) {
                const bool isL = (meshLower.find("l_arm") != std::string::npos);
                const bool isR = (meshLower.find("r_arm") != std::string::npos);
                if (isL || isR) {
                    bool needsScaleFix = false;
                    for (const auto& lv : localVerts) {
                        if (std::abs(lv.pos.x) > 100.0f || std::abs(lv.pos.y) > 100.0f || std::abs(lv.pos.z) > 100.0f) {
                            needsScaleFix = true;
                            break;
                        }
                    }
                    if (needsScaleFix) {
                        akmArmMode = isL ? 1 : 2;
                        if (isL) {
                            akmArmLinear = glm::mat3(
                                glm::vec3( 2.97260e-04f,  1.28800e-05f, -5.47500e-05f),
                                glm::vec3( 2.31000e-06f,  2.88900e-04f, -2.73200e-05f),
                                glm::vec3( 1.40200e-05f, -3.13700e-05f,  3.46870e-04f));
                            akmArmOffset = glm::vec3(-0.09210516f, 0.49996955f, -0.85277231f);
                        } else {
                            akmArmLinear = glm::mat3(
                                glm::vec3(-3.66890e-04f,  1.59000e-05f, -6.75800e-05f),
                                glm::vec3( 2.86000e-06f, -3.56570e-04f,  3.37200e-05f),
                                glm::vec3( 1.73100e-05f,  3.87200e-05f, -4.28120e-04f));
                            akmArmOffset = glm::vec3( 0.09210517f, 0.49996953f, -0.85277218f);
                        }
                        akmArmNormMat = glm::transpose(glm::inverse(akmArmLinear));
                        for (auto& lv : localVerts) {
                            lv.pos = akmArmLinear * lv.pos + akmArmOffset;
                        }
                    }
                }
            }

            if (const auto normIt = prim.findAttribute("NORMAL"); normIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, asset.accessors[normIt->accessorIndex], [&](fastgltf::math::fvec3 n, size_t idx) {
                        glm::vec3 nv(n.x(), n.y(), n.z());
                        if (applyUziVertFix) {
                            nv /= kUziFixScale;
                            const f32 len = glm::length(nv);
                            if (len > 1e-6f) nv /= len;
                        } else if (akmArmMode != 0) {
                            nv = akmArmNormMat * nv;
                            const f32 len = glm::length(nv);
                            if (len > 1e-6f) nv /= len;
                        }
                        localVerts[idx].normal = nv;
                    });
            }
            if (const auto uvIt = prim.findAttribute("TEXCOORD_0"); uvIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                    asset, asset.accessors[uvIt->accessorIndex], [&](fastgltf::math::fvec2 uv, size_t idx) {
                        localVerts[idx].uv0 = {uv.x(), uv.y()};
                        localVerts[idx].uv1 = {uv.x(), uv.y()};
                    });
            }
            if (prim.materialIndex.has_value() && *prim.materialIndex < matUvTransforms.size() &&
                matUvTransforms[*prim.materialIndex].active) {
                const auto& ut = matUvTransforms[*prim.materialIndex];
                const f32 cr = std::cos(ut.rotation);
                const f32 sr = std::sin(ut.rotation);
                for (auto& v : localVerts) {
                    const f32 sx = v.uv0.x * ut.scale.x;
                    const f32 sy = v.uv0.y * ut.scale.y;
                    v.uv0 = {
                        cr * sx - sr * sy + ut.offset.x,
                        sr * sx + cr * sy + ut.offset.y
                    };
                }
            }

            bool hasUv1 = false;
            if (const auto uv1It = prim.findAttribute("TEXCOORD_1"); uv1It != prim.attributes.end()) {
                hasUv1 = true;
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                    asset, asset.accessors[uv1It->accessorIndex], [&](fastgltf::math::fvec2 uv, size_t idx) {
                        localVerts[idx].uv1 = {uv.x(), uv.y()};
                    });
            }
            if (const auto jIt = prim.findAttribute("JOINTS_0"); jIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
                    asset, asset.accessors[jIt->accessorIndex], [&](fastgltf::math::u16vec4 j, size_t idx) {
                        auto mapJ = [&](u16 oj) -> u16 {
                            if (oj < origJointToCompact.size() && origJointToCompact[oj] >= 0) {
                                return static_cast<u16>(origJointToCompact[oj]);
                            }
                            return (oj < kMaxSkeletonBones) ? oj : 0u;
                        };
                        localVerts[idx].joints = {mapJ(j.x()), mapJ(j.y()), mapJ(j.z()), mapJ(j.w())};
                    });
            }
            if (const auto wIt = prim.findAttribute("WEIGHTS_0"); wIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                    asset, asset.accessors[wIt->accessorIndex], [&](fastgltf::math::fvec4 w, size_t idx) {
                        localVerts[idx].weights = {w.x(), w.y(), w.z(), w.w()};
                    });
            }

            std::vector<u32> localIndices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idxAcc = asset.accessors[*prim.indicesAccessor];
                localIndices.reserve(idxAcc.count);
                fastgltf::iterateAccessor<u32>(asset, idxAcc, [&](u32 indexVal) {
                    localIndices.push_back(indexVal);
                });
            } else {
                localIndices.resize(vertCount);
                for (u32 i = 0; i < static_cast<u32>(vertCount); ++i) {
                    localIndices[i] = i;
                }
            }

            // Detect weapon's authored scope primitive (e.g. "scope" material in rifle.glb),
            // compute optical bore center & open opaque end-cap faces inside the inner lens aperture.
            if (asViewmodel && prim.materialIndex.has_value() && *prim.materialIndex < asset.materials.size()) {
                const auto& primMat = asset.materials[*prim.materialIndex];
                const std::string matLower = toLowerAscii(std::string(primMat.name.begin(), primMat.name.end()));
                if ((matLower.find("scope") != std::string::npos || matLower.find("optic") != std::string::npos) &&
                    !localVerts.empty()) {
                    f32 yMin = std::numeric_limits<f32>::max();
                    f32 yMax = std::numeric_limits<f32>::lowest();
                    for (const auto& lv : localVerts) {
                        yMin = std::min(yMin, lv.pos.y);
                        yMax = std::max(yMax, lv.pos.y);
                    }
                    const f32 yThresh = glm::mix(yMin, yMax, 0.36f);
                    glm::vec3 sumPos(0.0f);
                    u32 sumCnt = 0;
                    for (const auto& lv : localVerts) {
                        if (lv.pos.y >= yThresh) {
                            sumPos += lv.pos;
                            ++sumCnt;
                        }
                    }
                    if (sumCnt > 0) {
                        const glm::vec3 tubeCenter = sumPos / static_cast<f32>(sumCnt);
                        f32 outerR = 0.0f;
                        for (const auto& lv : localVerts) {
                            if (lv.pos.y >= yThresh) {
                                const f32 dx = lv.pos.x - tubeCenter.x;
                                const f32 dy = lv.pos.y - tubeCenter.y;
                                outerR = std::max(outerR, std::sqrt(dx * dx + dy * dy));
                            }
                        }
                        const f32 cullR = outerR * 0.58f;
                        std::vector<u32> openIndices;
                        openIndices.reserve(localIndices.size());
                        for (size_t i = 0; i + 2 < localIndices.size(); i += 3) {
                            const u32 i0 = localIndices[i + 0];
                            const u32 i1 = localIndices[i + 1];
                            const u32 i2 = localIndices[i + 2];
                            if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount) {
                                continue;
                            }
                            const glm::vec3& p0 = localVerts[i0].pos;
                            const glm::vec3& p1 = localVerts[i1].pos;
                            const glm::vec3& p2 = localVerts[i2].pos;
                            const glm::vec3 triC = (p0 + p1 + p2) * (1.0f / 3.0f);
                            const glm::vec3 nrm = glm::cross(p1 - p0, p2 - p0);
                            const f32 nLen = glm::length(nrm);
                            const f32 absNz = (nLen > 1e-8f) ? std::abs(nrm.z) / nLen : 0.0f;
                            const f32 r = std::hypot(triC.x - tubeCenter.x, triC.y - tubeCenter.y);
                            if (r < cullR && absNz > 0.55f) {
                                continue; // Hollow opaque lens cap so ADS looks cleanly through scope
                            }
                            openIndices.push_back(i0);
                            openIndices.push_back(i1);
                            openIndices.push_back(i2);
                        }
                        if (!openIndices.empty()) {
                            localIndices = std::move(openIndices);
                        }
                        rawScopeInfo.valid = true;
                        rawScopeInfo.meshIdx = mIdx;
                        rawScopeInfo.localCenter = tubeCenter;
                        rawScopeInfo.apertureRadius = std::max(outerR * 0.56f, 0.012f);
                    }
                }
            }

            if (akmArmMode == 1) {
                for (size_t i = 0; i + 2 < localIndices.size(); i += 3) {
                    std::swap(localIndices[i + 1], localIndices[i + 2]);
                }
            }

            if (const auto tanIt = prim.findAttribute("TANGENT"); tanIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                    asset, asset.accessors[tanIt->accessorIndex], [&](fastgltf::math::fvec4 t, size_t idx) {
                        glm::vec3 tv(t.x(), t.y(), t.z());
                        f32 tw = t.w();
                        if (applyUziVertFix) {
                            tv *= kUziFixScale;
                            const f32 len = glm::length(tv);
                            if (len > 1e-6f) tv /= len;
                            tw = -tw;
                        } else if (akmArmMode != 0) {
                            tv = akmArmLinear * tv;
                            const f32 len = glm::length(tv);
                            if (len > 1e-6f) tv /= len;
                            if (akmArmMode == 2) {
                                tw = -tw;
                            }
                        }
                        localVerts[idx].tangent = {tv.x, tv.y, tv.z, tw};
                    });
            } else {
                computeFallbackTangents(localVerts, localIndices, 0, static_cast<u32>(localIndices.size()));
            }

            if (outScene.materials.empty()) {
                outScene.materials.push_back(MaterialDesc{});
            }
            const u32 matIdx = prim.materialIndex.has_value()
                ? (matBase + static_cast<u32>(*prim.materialIndex))
                : 0u;
            const auto jointsIt = prim.findAttribute("JOINTS_0");
            const bool primSkinned = (jointsIt != prim.attributes.end());

            if (asViewmodel && asset.animations.empty() && !skinJointRoles.empty() && primSkinned) {
                std::vector<WeaponPartRole> vertRoles(vertCount, WeaponPartRole::Body);
                fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
                    asset, asset.accessors[jointsIt->accessorIndex], [&](fastgltf::math::u16vec4 j4, size_t idx) {
                        if (j4.x() < skinJointRoles.size()) {
                            vertRoles[idx] = skinJointRoles[j4.x()];
                        }
                    });

                constexpr size_t kBucketCount = 6; // Body, Magazine, Bolt, ChargingHandle, Trigger, IronSights
                std::vector<u32> bucketTris[kBucketCount];
                for (size_t i = 0; i + 2 < localIndices.size(); i += 3) {
                    const u32 i0 = localIndices[i + 0];
                    const u32 i1 = localIndices[i + 1];
                    const u32 i2 = localIndices[i + 2];
                    const size_t rIdx = (i0 < vertCount && static_cast<size_t>(vertRoles[i0]) < kBucketCount)
                        ? static_cast<size_t>(vertRoles[i0])
                        : 0u;
                    bucketTris[rIdx].push_back(i0);
                    bucketTris[rIdx].push_back(i1);
                    bucketTris[rIdx].push_back(i2);
                }

                std::vector<i32> remap(vertCount, -1);
                for (size_t rIdx = 0; rIdx < kBucketCount; ++rIdx) {
                    if (bucketTris[rIdx].empty()) {
                        continue;
                    }
                    std::fill(remap.begin(), remap.end(), -1);
                    const u32 baseVert = static_cast<u32>(outScene.vertices.size());
                    const u32 firstIndex = static_cast<u32>(outScene.indices.size());
                    u32 localNext = 0;
                    for (const u32 oldIdx : bucketTris[rIdx]) {
                        if (oldIdx >= vertCount) {
                            continue;
                        }
                        if (remap[oldIdx] < 0) {
                            remap[oldIdx] = static_cast<i32>(localNext++);
                            outScene.vertices.push_back(localVerts[oldIdx]);
                        }
                        outScene.indices.push_back(static_cast<u32>(remap[oldIdx]));
                    }
                    const u32 addedIdxCount = static_cast<u32>(outScene.indices.size()) - firstIndex;
                    MeshSubmesh sub;
                    sub.firstIndex = firstIndex;
                    sub.indexCount = addedIdxCount;
                    sub.vertexOffset = static_cast<i32>(baseVert);
                    sub.materialIndex = matIdx;
                    sub.localBounds = computeLocalAABB(outScene.vertices.data() + baseVert, localNext);
                    const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
                    outScene.submeshes.push_back(sub);
                    meshToSubmeshes[mIdx].push_back({subIdx, hasUv1, primSkinned, static_cast<WeaponPartRole>(rIdx)});
                }
            } else {
                const u32 baseVert = static_cast<u32>(outScene.vertices.size());
                const u32 firstIndex = static_cast<u32>(outScene.indices.size());
                outScene.vertices.insert(outScene.vertices.end(), localVerts.begin(), localVerts.end());
                outScene.indices.insert(outScene.indices.end(), localIndices.begin(), localIndices.end());

                MeshSubmesh sub;
                sub.firstIndex = firstIndex;
                sub.indexCount = static_cast<u32>(localIndices.size());
                sub.vertexOffset = static_cast<i32>(baseVert);
                sub.materialIndex = matIdx;
                sub.localBounds = computeLocalAABB(localVerts.data(), localVerts.size());
                const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
                outScene.submeshes.push_back(sub);
                meshToSubmeshes[mIdx].push_back({subIdx, hasUv1, primSkinned, WeaponPartRole::Body});
            }
        }
    }

    // Track named weapon joint/socket anchors (captured in raw glTF scene space before auto-fit)
    struct RawWeaponAnchors {
        bool isCanonicalSpace = false;
        bool hasRightGrip = false;
        bool hasLeftHand = false;
        bool hasScope = false;
        bool hasMuzzle = false;
        bool hasTrigger = false;
        bool hasBottomRail = false;
        bool hasMag = false;
        bool hasChargingHandle = false;
        glm::vec3 rightGripPos{0.0f};
        glm::vec3 leftHandPos{0.0f};
        glm::vec3 scopePos{0.0f};
        glm::vec3 muzzlePos{0.0f};
        glm::vec3 triggerPos{0.0f};
        glm::vec3 bottomRailPos{0.0f};
        glm::vec3 magPos{0.0f};
        glm::vec3 chargingHandlePos{0.0f};
        glm::mat4 scopeNodeModel{1.0f};
    } rawAnchors{};

    WeaponModelData& slot = outScene.weaponSlots[weaponSlotIndex];
    const size_t vmStartIdx = slot.parts.size();
    const size_t sceneIdx = asset.defaultScene.value_or(0);
    i32 firstSkinnedMeshNodeIdx = -1;
    if (sceneIdx < asset.scenes.size()) {
        auto trsToGlm = [](const fastgltf::Node& nd) -> glm::mat4 {
            if (const auto* trs = std::get_if<fastgltf::TRS>(&nd.transform)) {
                glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(trs->translation.x(), trs->translation.y(), trs->translation.z()));
                m *= glm::mat4_cast(glm::normalize(glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(), trs->rotation.z())));
                m = glm::scale(m, glm::vec3(trs->scale.x(), trs->scale.y(), trs->scale.z()));
                return m;
            }
            if (const auto* mat = std::get_if<fastgltf::math::fmat4x4>(&nd.transform)) {
                glm::mat4 gm(1.0f);
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) gm[c][r] = (*mat)[c][r];
                }
                return gm;
            }
            return glm::mat4(1.0f);
        };

        auto walkSceneNode = [&](auto& self, size_t nodeIdx, const glm::mat4& parentMat) -> void {
            if (nodeIdx >= asset.nodes.size()) return;
            const fastgltf::Node& node = asset.nodes[nodeIdx];
            const glm::mat4 glmMat = parentMat * trsToGlm(node);

            const std::string lname = !node.name.empty()
                ? toLowerAscii(std::string(node.name.begin(), node.name.end()))
                : std::string{};

            if (asViewmodel && !lname.empty()) {
                const glm::vec3 nodePos(glmMat[3]);
                if (lname == "g68_canonical_space") {
                    rawAnchors.isCanonicalSpace = true;
                } else if (lname == "g68_anchor_right_grip") {
                    rawAnchors.hasRightGrip = true;
                    rawAnchors.rightGripPos = nodePos;
                } else if (lname == "g68_anchor_left_hand") {
                    rawAnchors.hasLeftHand = true;
                    rawAnchors.leftHandPos = nodePos;
                } else if (lname == "g68_anchor_mag") {
                    rawAnchors.hasMag = true;
                    rawAnchors.magPos = nodePos;
                } else if (lname == "g68_anchor_bolt") {
                    rawAnchors.hasChargingHandle = true;
                    rawAnchors.chargingHandlePos = nodePos;
                } else if (lname == "g68_anchor_muzzle") {
                    rawAnchors.hasMuzzle = true;
                    rawAnchors.muzzlePos = nodePos;
                } else if (lname == "g68_anchor_scope") {
                    rawAnchors.hasScope = true;
                    rawAnchors.scopePos = nodePos;
                } else if (lname.find("attach_scope") != std::string::npos || lname.find("optic") != std::string::npos) {
                    rawAnchors.hasScope = true;
                    rawAnchors.scopePos = nodePos;
                } else if (lname.find("attach_muzzle") != std::string::npos || lname == "muzzle") {
                    rawAnchors.hasMuzzle = true;
                    rawAnchors.muzzlePos = nodePos;
                } else if (lname == "trigger" || lname.find("trigger") != std::string::npos) {
                    rawAnchors.hasTrigger = true;
                    rawAnchors.triggerPos = nodePos;
                } else if (lname.find("attach_rail.bottom") != std::string::npos || lname.find("foregrip") != std::string::npos) {
                    rawAnchors.hasBottomRail = true;
                    rawAnchors.bottomRailPos = nodePos;
                } else if (lname == "magazine") {
                    rawAnchors.hasMag = true;
                    rawAnchors.magPos = nodePos;
                } else if (lname.find("charging handle") != std::string::npos) {
                    rawAnchors.hasChargingHandle = true;
                    rawAnchors.chargingHandlePos = nodePos;
                }
            }

            if (node.meshIndex.has_value() && *node.meshIndex < meshToSubmeshes.size() &&
                !(asViewmodel && isForeignArmOrBodyName(lname))) {
                if (asViewmodel && rawScopeInfo.valid && *node.meshIndex == rawScopeInfo.meshIdx) {
                    rawAnchors.scopeNodeModel = glmMat;
                }

                const bool isCollisionOnlyNode = (!asViewmodel) && (lname.rfind("col_", 0) == 0);
                const SurfaceMaterial nodeSurface = inferSurfaceMaterial(lname);
                const WeaponPartRole nodeRigidRole = asViewmodel ? classifyJointName(lname) : WeaponPartRole::Body;
                const bool nodeHasSkin = node.skinIndex.has_value();

                for (const PrimMeta& pm : meshToSubmeshes[*node.meshIndex]) {
                    const MeshSubmesh& sub = outScene.submeshes[pm.submeshIdx];
                    SceneInstance inst;
                    inst.model = glmMat;
                    inst.submeshIndex = pm.submeshIdx;
                    inst.materialIndex = sub.materialIndex;
                    inst.worldBounds = transformAABB(sub.localBounds, glmMat);
                    inst.castsShadow = !asViewmodel;
                    inst.useLightmap = (!asViewmodel) && (pm.hasUv1 || defaultLightmapTexIdx >= 0);
                    inst.isViewmodel = asViewmodel;
                    inst.isSkinned = pm.isSkinned && nodeHasSkin;
                    inst.rigNodeIndex = static_cast<i32>(nodeIdx);
                    inst.partRole = (pm.role != WeaponPartRole::Body) ? pm.role : nodeRigidRole;

                    if (inst.isSkinned && firstSkinnedMeshNodeIdx < 0) {
                        firstSkinnedMeshNodeIdx = static_cast<i32>(nodeIdx);
                    }

                    if (asViewmodel) {
                        slot.parts.push_back(inst);
                    } else {
                        if (!isCollisionOnlyNode) {
                            outScene.instances.push_back(inst);
                        }
                        SurfaceMaterial surf = nodeSurface;
                        if (surf == SurfaceMaterial::Concrete && sub.materialIndex >= matBase) {
                            const size_t localMat = sub.materialIndex - matBase;
                            if (localMat < asset.materials.size()) {
                                const std::string mlower = toLowerAscii(std::string(
                                    asset.materials[localMat].name.begin(),
                                    asset.materials[localMat].name.end()));
                                surf = inferSurfaceMaterial(mlower);
                            }
                        }
                        for (u32 i = 0; i + 2 < sub.indexCount; i += 3) {
                            const u32 ia = static_cast<u32>(sub.vertexOffset) + outScene.indices[sub.firstIndex + i + 0];
                            const u32 ib = static_cast<u32>(sub.vertexOffset) + outScene.indices[sub.firstIndex + i + 1];
                            const u32 ic = static_cast<u32>(sub.vertexOffset) + outScene.indices[sub.firstIndex + i + 2];
                            outScene.collisionTriangles.push_back({
                                glm::vec3(glmMat * glm::vec4(outScene.vertices[ia].pos, 1.0f)),
                                glm::vec3(glmMat * glm::vec4(outScene.vertices[ib].pos, 1.0f)),
                                glm::vec3(glmMat * glm::vec4(outScene.vertices[ic].pos, 1.0f)),
                                surf,
                            });
                        }
                    }
                }
            }

            for (const size_t childIdx : node.children) {
                self(self, childIdx, glmMat);
            }
        };

        for (const size_t rootIdx : asset.scenes[sceneIdx].nodeIndices) {
            walkSceneNode(walkSceneNode, rootIdx, glm::mat4(1.0f));
        }
    }

    // Auto-fit & align imported .glb weapon viewmodel (barrel -> -Z, grip/receiver pivot)
    if (asViewmodel && slot.parts.size() > vmStartIdx) {
        AABB combined{};
        combined.min[0] = combined.min[1] = combined.min[2] = std::numeric_limits<f32>::max();
        combined.max[0] = combined.max[1] = combined.max[2] = std::numeric_limits<f32>::lowest();
        for (size_t i = vmStartIdx; i < slot.parts.size(); ++i) {
            const AABB& b = slot.parts[i].worldBounds;
            for (int a = 0; a < 3; ++a) {
                combined.min[a] = std::min(combined.min[a], b.min[a]);
                combined.max[a] = std::max(combined.max[a], b.max[a]);
            }
        }

        const ViewmodelAlignmentConfig cfg{};
        const glm::vec3 ext(
            combined.max[0] - combined.min[0],
            combined.max[1] - combined.min[1],
            combined.max[2] - combined.min[2]);
        const f32 targetLen = (targetWeaponLength > 0.05f) ? targetWeaponLength : cfg.targetLongestAxisMeters;

        const bool isM5kSmg = (relLower.find("m5k") != std::string::npos);
        const bool isP50Pistol = (relLower.find("p50") != std::string::npos);
        const bool isBeretta = (relLower.find("animated_pistol") != std::string::npos);
        const bool isAkm = (relLower.find("akm") != std::string::npos);
        const bool isUzi = (relLower.find("uzi") != std::string::npos);
        const bool isP9Manny = (relLower.find("p9_manny") != std::string::npos || relLower.find("manny") != std::string::npos);

        f32 normScale = 1.0f;
        glm::mat4 fitTransform(1.0f);
        if (isM5kSmg || isP50Pistol) {
            fitTransform = glm::mat4(1.0f);
        } else if (isBeretta) {
            fitTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.145f, 0.0f)) *
                           glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        } else if (isAkm) {
            fitTransform = glm::translate(glm::mat4(1.0f), glm::vec3(-0.075f, 0.165f, -0.145f)) *
                           glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f)) *
                           glm::scale(glm::mat4(1.0f), glm::vec3(0.0245f));
        } else if (isUzi) {
            fitTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.462f, 0.0f)) *
                           glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        } else if (isP9Manny) {
            fitTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.735f, 0.060f)) *
                           glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f)) *
                           glm::scale(glm::mat4(1.0f), glm::vec3(0.36f));
        } else if (rawAnchors.isCanonicalSpace) {
            const f32 canonLen = std::max(ext.z, 0.05f);
            normScale = targetLen / canonLen;
            fitTransform = glm::scale(glm::mat4(1.0f), glm::vec3(normScale));
        } else {
            const f32 longestAxis = std::max({ext.x, ext.y, ext.z, 1e-4f});
            normScale = targetLen / longestAxis;

            // Rotate longest axis to forward -Z in view space
            glm::mat4 axisAlign(1.0f);
            if (ext.x >= ext.y && ext.x >= ext.z) {
                axisAlign = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), {0.0f, 1.0f, 0.0f});
            } else if (ext.y >= ext.x && ext.y >= ext.z) {
                axisAlign = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), {1.0f, 0.0f, 0.0f});
            }

            const glm::mat4 preMat = axisAlign * glm::scale(glm::mat4(1.0f), glm::vec3(normScale));
            const AABB scaledBounds = transformAABB(combined, preMat);
            // Center pivot near receiver/grip (X center, slightly below vertical mid, 32% from rear toward muzzle)
            const glm::vec3 pivot(
                (scaledBounds.min[0] + scaledBounds.max[0]) * 0.5f,
                glm::mix(scaledBounds.min[1], scaledBounds.max[1], 0.38f),
                glm::mix(scaledBounds.max[2], scaledBounds.min[2], 0.32f));

            glm::mat4 tweakMat(1.0f);
            tweakMat = glm::translate(tweakMat, cfg.localOffset);
            tweakMat = glm::rotate(tweakMat, glm::radians(cfg.yawOffsetDeg), {0.0f, 1.0f, 0.0f});
            tweakMat = glm::rotate(tweakMat, glm::radians(cfg.pitchOffsetDeg), {1.0f, 0.0f, 0.0f});
            tweakMat = glm::rotate(tweakMat, glm::radians(cfg.rollOffsetDeg), {0.0f, 0.0f, 1.0f});

            fitTransform = tweakMat * glm::translate(glm::mat4(1.0f), -pivot) * preMat;
        }
        slot.fitTransform = fitTransform;

        AABB finalBounds{};
        finalBounds.min[0] = finalBounds.min[1] = finalBounds.min[2] = std::numeric_limits<f32>::max();
        finalBounds.max[0] = finalBounds.max[1] = finalBounds.max[2] = std::numeric_limits<f32>::lowest();
        bool hasBoltBounds = false;
        AABB boltBounds{};
        boltBounds.min[0] = boltBounds.min[1] = boltBounds.min[2] = std::numeric_limits<f32>::max();
        boltBounds.max[0] = boltBounds.max[1] = boltBounds.max[2] = std::numeric_limits<f32>::lowest();

        for (size_t i = vmStartIdx; i < slot.parts.size(); ++i) {
            SceneInstance& part = slot.parts[i];
            part.model = fitTransform * part.model;
            part.worldBounds = transformAABB(outScene.submeshes[part.submeshIndex].localBounds, part.model);
            for (int a = 0; a < 3; ++a) {
                finalBounds.min[a] = std::min(finalBounds.min[a], part.worldBounds.min[a]);
                finalBounds.max[a] = std::max(finalBounds.max[a], part.worldBounds.max[a]);
            }
            if (part.partRole == WeaponPartRole::Bolt) {
                hasBoltBounds = true;
                for (int a = 0; a < 3; ++a) {
                    boltBounds.min[a] = std::min(boltBounds.min[a], part.worldBounds.min[a]);
                    boltBounds.max[a] = std::max(boltBounds.max[a], part.worldBounds.max[a]);
                }
            }
        }

        const f32 centerX = (finalBounds.min[0] + finalBounds.max[0]) * 0.5f;
        auto xformPoint = [&](glm::vec3 p) -> glm::vec3 {
            return glm::vec3(fitTransform * glm::vec4(p, 1.0f));
        };

        if (rawAnchors.hasMuzzle) {
            const glm::vec3 mp = xformPoint(rawAnchors.muzzlePos);
            slot.muzzleLocalPos = rawAnchors.isCanonicalSpace
                ? mp
                : glm::vec3{mp.x, mp.y, std::min(mp.z, finalBounds.min[2])};
        } else {
            slot.muzzleLocalPos = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.68f),
                finalBounds.min[2]
            };
        }

        if (hasBoltBounds) {
            slot.ejectionPortLocalPos = {
                boltBounds.max[0] + 0.010f,
                (boltBounds.min[1] + boltBounds.max[1]) * 0.5f,
                (boltBounds.min[2] + boltBounds.max[2]) * 0.5f
            };
        } else {
            slot.ejectionPortLocalPos = {
                finalBounds.max[0] + 0.006f,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.68f),
                glm::mix(finalBounds.max[2], finalBounds.min[2], 0.44f)
            };
        }

        // Weapon-specific optical bore & ADS alignment (authored scope vs iron sights)
        slot.isProceduralFallback = false;
        if (rawScopeInfo.valid) {
            const glm::vec3 optCenter = xformPoint(glm::vec3(rawAnchors.scopeNodeModel * glm::vec4(rawScopeInfo.localCenter, 1.0f)));
            const f32 apertureR = rawScopeInfo.apertureRadius * normScale;

            slot.opticMountLocalPos = optCenter;
            slot.hasAuthoredScope = true;
            slot.hasOpticMount = false;
            slot.adsFovDeg = 46.0f;
            slot.adsPose = {-optCenter.x, -optCenter.y, -0.235f - optCenter.z};
            slot.hasCustomAdsPose = true;

            // Append a circular collimated reticle + AR-coated lens ring directly inside the gun's own scope tube
            const i32 whiteTex = outScene.textures.empty() ? -1 : 0;
            const i32 flatNorm = (outScene.textures.size() > 1) ? 1 : whiteTex;
            MaterialDesc lensMat{};
            lensMat.baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f};
            lensMat.emissiveFactor = {1.0f, 0.16f, 0.10f};
            lensMat.emissiveStrength = 10.5f;
            lensMat.metallicFactor = 0.0f;
            lensMat.roughnessFactor = 0.08f;
            lensMat.albedoTexIndex = whiteTex;
            lensMat.normalTexIndex = flatNorm;
            lensMat.mrTexIndex = whiteTex;
            lensMat.occlusionTexIndex = whiteTex;
            lensMat.emissiveTexIndex = whiteTex;
            lensMat.lightmapTexIndex = -1;
            lensMat.surfaceClass = 4u;
            lensMat.detailStrength = 1.0f; // Signals pbr_forward.frag to render circular AR rim + parallax EOTech reticle
            lensMat.edgeWear = 0.0f;
            lensMat.grainScale = 1.0f;
            const u32 lensMatIdx = static_cast<u32>(outScene.materials.size());
            outScene.materials.push_back(lensMat);

            const u32 baseVert = static_cast<u32>(outScene.vertices.size());
            const u32 firstIndex = static_cast<u32>(outScene.indices.size());
            constexpr u32 kDiscSegs = 32;
            const glm::vec3 nrm(0.0f, 0.0f, 1.0f);
            const glm::vec4 tang(1.0f, 0.0f, 0.0f, 1.0f);
            outScene.vertices.push_back({{0.0f, 0.0f, 0.0f}, nrm, {0.5f, 0.5f}, tang, {0.5f, 0.5f}});
            for (u32 s = 0; s <= kDiscSegs; ++s) {
                const f32 ang = (static_cast<f32>(s) / static_cast<f32>(kDiscSegs)) * 6.283185307f;
                const f32 ca = std::cos(ang);
                const f32 sa = std::sin(ang);
                outScene.vertices.push_back({
                    {ca * apertureR, sa * apertureR, 0.0f},
                    nrm,
                    {0.5f + ca * 0.5f, 0.5f + sa * 0.5f},
                    tang,
                    {0.5f, 0.5f}
                });
            }
            for (u32 s = 0; s < kDiscSegs; ++s) {
                outScene.indices.push_back(0u);
                outScene.indices.push_back(1u + s);
                outScene.indices.push_back(2u + s);
            }
            MeshSubmesh lensSub{};
            lensSub.firstIndex = firstIndex;
            lensSub.indexCount = kDiscSegs * 3;
            lensSub.vertexOffset = static_cast<i32>(baseVert);
            lensSub.materialIndex = lensMatIdx;
            lensSub.localBounds = computeLocalAABB(outScene.vertices.data() + baseVert, static_cast<size_t>(kDiscSegs + 2));
            const u32 lensSubIdx = static_cast<u32>(outScene.submeshes.size());
            outScene.submeshes.push_back(lensSub);

            SceneInstance lensInst{};
            lensInst.model = glm::translate(glm::mat4(1.0f), optCenter);
            lensInst.submeshIndex = lensSubIdx;
            lensInst.materialIndex = lensMatIdx;
            lensInst.worldBounds = transformAABB(lensSub.localBounds, lensInst.model);
            lensInst.castsShadow = false;
            lensInst.useLightmap = false;
            lensInst.isViewmodel = true;
            lensInst.partRole = WeaponPartRole::Body;
            slot.parts.push_back(lensInst);
        } else {
            // Iron-sighted firearm (e.g. MP5-9MM): no artificial bolted-on scope, align camera over top iron sights
            slot.hasAuthoredScope = false;
            slot.hasOpticMount = false;
            slot.adsFovDeg = 56.0f;
            const glm::vec3 ironSightPt = rawAnchors.hasScope
                ? xformPoint(rawAnchors.scopePos)
                : glm::vec3(centerX,
                            glm::mix(finalBounds.min[1], finalBounds.max[1], 0.86f),
                            glm::mix(finalBounds.max[2], finalBounds.min[2], 0.52f));
            slot.opticMountLocalPos = ironSightPt;
            slot.adsPose = {-ironSightPt.x, -ironSightPt.y - 0.006f, -0.220f - ironSightPt.z};
            slot.hasCustomAdsPose = true;
        }

        // Automatically partition unskinned real .glb weapons into animated Magazine submeshes so
        // BOTH M4A1 (rifle.glb) and MP5-9MM (smg.glb) physically drop/tilt/seat their real magazine
        // during reloads and Warzone-style weapon inspections!
        bool hasMagazinePart = false;
        for (size_t i = vmStartIdx; i < slot.parts.size(); ++i) {
            if (slot.parts[i].partRole == WeaponPartRole::Magazine) {
                hasMagazinePart = true;
                break;
            }
        }
        bool hasMagBounds = false;
        AABB magBounds{};
        magBounds.min[0] = magBounds.min[1] = magBounds.min[2] = std::numeric_limits<f32>::max();
        magBounds.max[0] = magBounds.max[1] = magBounds.max[2] = std::numeric_limits<f32>::lowest();

        const glm::vec3 magHint = rawAnchors.hasMag ? xformPoint(rawAnchors.magPos) : glm::vec3(0.0f);
        const bool isCompactSmg = (finalBounds.max[2] - finalBounds.min[2]) < 0.70f;
        const bool allowAutoMagSplit = !hasMagazinePart && asset.animations.empty() && asset.skins.empty() &&
            (!rawAnchors.isCanonicalSpace || (rawAnchors.hasMag && magHint.y < -0.025f));

        if (allowAutoMagSplit) {
            const f32 extX = std::max(finalBounds.max[0] - finalBounds.min[0], 1e-4f);
            const f32 extY = std::max(finalBounds.max[1] - finalBounds.min[1], 1e-4f);
            const f32 extZ = std::max(finalBounds.max[2] - finalBounds.min[2], 1e-4f);
            // Normalized weapon coordinates: normZ = 0.0 at muzzle (-Z), 1.0 at buttstock (+Z); normY = 0.0 bottom, 1.0 top
            f32 magZMin = isCompactSmg ? 0.145f : 0.395f;
            f32 magZMax = isCompactSmg ? 0.335f : 0.565f;
            const f32 magYMax = isCompactSmg ? 0.455f : 0.495f;
            if (rawAnchors.isCanonicalSpace && rawAnchors.hasMag) {
                const f32 magNormZ = (magHint.z - finalBounds.min[2]) / extZ;
                magZMin = std::clamp(magNormZ - 0.095f, 0.05f, 0.90f);
                magZMax = std::clamp(magNormZ + 0.095f, 0.10f, 0.95f);
            }

            const size_t origPartCount = slot.parts.size();
            for (size_t pi = vmStartIdx; pi < origPartCount; ++pi) {
                SceneInstance& part = slot.parts[pi];
                if (part.partRole != WeaponPartRole::Body) {
                    continue;
                }
                const MeshSubmesh& srcSub = outScene.submeshes[part.submeshIndex];
                if (srcSub.indexCount < 120) {
                    continue;
                }

                std::vector<u32> bodyTris;
                std::vector<u32> magTris;
                bodyTris.reserve(srcSub.indexCount);
                magTris.reserve(srcSub.indexCount / 8);

                for (u32 ti = 0; ti + 2 < srcSub.indexCount; ti += 3) {
                    const u32 ia = outScene.indices[srcSub.firstIndex + ti + 0];
                    const u32 ib = outScene.indices[srcSub.firstIndex + ti + 1];
                    const u32 ic = outScene.indices[srcSub.firstIndex + ti + 2];
                    const glm::vec3 pa = glm::vec3(part.model * glm::vec4(outScene.vertices[static_cast<u32>(srcSub.vertexOffset) + ia].pos, 1.0f));
                    const glm::vec3 pb = glm::vec3(part.model * glm::vec4(outScene.vertices[static_cast<u32>(srcSub.vertexOffset) + ib].pos, 1.0f));
                    const glm::vec3 pc = glm::vec3(part.model * glm::vec4(outScene.vertices[static_cast<u32>(srcSub.vertexOffset) + ic].pos, 1.0f));
                    const glm::vec3 c = (pa + pb + pc) * (1.0f / 3.0f);
                    const f32 nz = (c.z - finalBounds.min[2]) / extZ;
                    const f32 ny = (c.y - finalBounds.min[1]) / extY;
                    const f32 nx = std::abs(c.x - centerX) / extX;
                    if (nz >= magZMin && nz <= magZMax && ny <= magYMax && nx < 0.46f) {
                        magTris.push_back(ia);
                        magTris.push_back(ib);
                        magTris.push_back(ic);
                    } else {
                        bodyTris.push_back(ia);
                        bodyTris.push_back(ib);
                        bodyTris.push_back(ic);
                    }
                }

                // Only split if we captured a substantial clean magazine mesh (at least 60 triangles)
                if (magTris.size() >= 180 && bodyTris.size() >= 300) {
                    const u32 bodyFirst = static_cast<u32>(outScene.indices.size());
                    outScene.indices.insert(outScene.indices.end(), bodyTris.begin(), bodyTris.end());
                    outScene.submeshes[part.submeshIndex].firstIndex = bodyFirst;
                    outScene.submeshes[part.submeshIndex].indexCount = static_cast<u32>(bodyTris.size());

                    const u32 magFirst = static_cast<u32>(outScene.indices.size());
                    outScene.indices.insert(outScene.indices.end(), magTris.begin(), magTris.end());
                    MeshSubmesh magSub = outScene.submeshes[part.submeshIndex];
                    magSub.firstIndex = magFirst;
                    magSub.indexCount = static_cast<u32>(magTris.size());

                    AABB localMagBox{};
                    localMagBox.min[0] = localMagBox.min[1] = localMagBox.min[2] = std::numeric_limits<f32>::max();
                    localMagBox.max[0] = localMagBox.max[1] = localMagBox.max[2] = std::numeric_limits<f32>::lowest();
                    for (u32 idxVal : magTris) {
                        const glm::vec3& lp = outScene.vertices[static_cast<u32>(magSub.vertexOffset) + idxVal].pos;
                        localMagBox.min[0] = std::min(localMagBox.min[0], lp.x);
                        localMagBox.min[1] = std::min(localMagBox.min[1], lp.y);
                        localMagBox.min[2] = std::min(localMagBox.min[2], lp.z);
                        localMagBox.max[0] = std::max(localMagBox.max[0], lp.x);
                        localMagBox.max[1] = std::max(localMagBox.max[1], lp.y);
                        localMagBox.max[2] = std::max(localMagBox.max[2], lp.z);
                    }
                    magSub.localBounds = localMagBox;
                    const u32 magSubIdx = static_cast<u32>(outScene.submeshes.size());
                    outScene.submeshes.push_back(magSub);

                    SceneInstance magInst = part;
                    magInst.submeshIndex = magSubIdx;
                    magInst.partRole = WeaponPartRole::Magazine;
                    magInst.worldBounds = transformAABB(localMagBox, magInst.model);
                    for (int a = 0; a < 3; ++a) {
                        magBounds.min[a] = std::min(magBounds.min[a], magInst.worldBounds.min[a]);
                        magBounds.max[a] = std::max(magBounds.max[a], magInst.worldBounds.max[a]);
                    }
                    hasMagBounds = true;
                    slot.parts.push_back(magInst);
                }
            }
        }

        // Right-hand pistol grip anchor
        const bool isSmgSlot = isCompactSmg;
        if (rawAnchors.hasRightGrip) {
            slot.rightHandAnchor = xformPoint(rawAnchors.rightGripPos);
        } else if (rawAnchors.hasTrigger) {
            const glm::vec3 tp = xformPoint(rawAnchors.triggerPos);
            slot.rightHandAnchor = tp + glm::vec3(0.0f, -0.028f, 0.044f);
        } else if (isSmgSlot) {
            slot.rightHandAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.34f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.51f)
            };
        } else {
            slot.rightHandAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.34f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.65f)
            };
        }

        // Left-hand C-clamp handguard (or handgun cupping) support anchor
        if (rawAnchors.hasLeftHand) {
            slot.leftHandAnchor = xformPoint(rawAnchors.leftHandPos);
        } else if (rawAnchors.hasBottomRail) {
            slot.leftHandAnchor = xformPoint(rawAnchors.bottomRailPos);
        } else if (isSmgSlot) {
            slot.leftHandAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.56f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.14f)
            };
        } else {
            slot.leftHandAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.66f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.28f)
            };
        }

        // Magazine & charging handle anchors for animated left-hand reload & Warzone inspection IK
        if (rawAnchors.hasMag) {
            slot.magAnchor = xformPoint(rawAnchors.magPos) +
                (rawAnchors.isCanonicalSpace ? glm::vec3(0.0f) : glm::vec3(0.0f, -0.055f, 0.0f));
        } else if (hasMagBounds) {
            slot.magAnchor = {
                (magBounds.min[0] + magBounds.max[0]) * 0.5f,
                glm::mix(magBounds.min[1], magBounds.max[1], 0.42f),
                (magBounds.min[2] + magBounds.max[2]) * 0.5f
            };
        } else {
            slot.magAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.28f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], isSmgSlot ? 0.23f : 0.48f)
            };
        }

        if (rawAnchors.hasChargingHandle) {
            slot.chargingHandleAnchor = xformPoint(rawAnchors.chargingHandlePos);
        } else if (isSmgSlot) {
            // Forward left-side MP5 cocking tube handle (signature HK Slap position!)
            slot.chargingHandleAnchor = {
                finalBounds.min[0] - 0.012f,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.78f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.21f)
            };
        } else {
            // M4A1 rear T-handle behind upper receiver
            slot.chargingHandleAnchor = {
                centerX,
                glm::mix(finalBounds.min[1], finalBounds.max[1], 0.80f),
                glm::mix(finalBounds.min[2], finalBounds.max[2], 0.69f)
            };
        }

        // Weapon-specific poses, muzzle/ejection anchors, and unified Master Arms IK metadata
        slot.useWhitePistolHands = false;
        slot.hasBuiltInArms = false; // Unified Master Arms rig holds ALL weapons cleanly via Two-Bone IK
        if (isM5kSmg) {
            slot.hasRootMotionAds = true;
            slot.hipPose = {0.0f, 0.0f, 0.0f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {0.0f, 0.0f, 0.0f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 56.0f;
            slot.muzzleLocalPos = {0.130f, -0.083f, -0.724f};
            slot.ejectionPortLocalPos = {0.155f, -0.062f, -0.505f};
            slot.rightHandAnchor = {0.130f, -0.195f, -0.348f};
            slot.leftHandAnchor = {0.127f, -0.114f, -0.565f};
        } else if (isP50Pistol) {
            slot.hasRootMotionAds = true;
            slot.hipPose = {0.078f, -0.072f, -0.255f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {0.048f, -0.038f, -0.232f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 60.0f;
            slot.muzzleLocalPos = {0.082f, -0.070f, -0.484f};
            slot.ejectionPortLocalPos = {0.102f, -0.066f, -0.284f};
            slot.rightHandAnchor = {0.000f, -0.058f, 0.056f};
            slot.leftHandAnchor = {-0.012f, -0.056f, 0.044f};
        } else if (isBeretta) {
            slot.hasRootMotionAds = false;
            slot.hipPose = {0.065f, -0.025f, -0.145f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {0.000f, 0.028f, -0.115f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 58.0f;
            slot.muzzleLocalPos = {0.065f, -0.055f, -0.420f};
            slot.ejectionPortLocalPos = {0.085f, -0.050f, -0.320f};
        } else if (isAkm) {
            slot.hasRootMotionAds = false;
            slot.hipPose = {0.085f, -0.125f, -0.045f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {-0.020f, -0.100f, 0.000f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 52.0f;
            slot.muzzleLocalPos = {0.010f, -0.025f, -0.760f};
            slot.ejectionPortLocalPos = {0.038f, -0.015f, -0.240f};
        } else if (isUzi) {
            slot.hasRootMotionAds = true;
            slot.hipPose = {0.030f, -0.032f, -0.020f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {0.000f, 0.002f, -0.035f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 56.0f;
            slot.muzzleLocalPos = {0.074f, -0.060f, -0.660f};
            slot.ejectionPortLocalPos = {0.095f, -0.055f, -0.340f};
        } else if (isP9Manny) {
            slot.hasRootMotionAds = false;
            slot.hipPose = {0.025f, 0.035f, -0.085f};
            slot.hasCustomHipPose = true;
            slot.adsPose = {-0.034f, 0.060f, -0.055f};
            slot.hasCustomAdsPose = true;
            slot.adsFovDeg = 58.0f;
            slot.muzzleLocalPos = {0.059f, -0.035f, -0.420f};
            slot.ejectionPortLocalPos = {0.078f, -0.030f, -0.305f};
        }

        // Import full glTF 2.0 node-hierarchy + skin skeleton & animation clips
        if (!asset.skins.empty() || !asset.animations.empty()) {
            SkeletalRig importedRig;
            const u32 nodeCount = static_cast<u32>(asset.nodes.size());
            importedRig.boneCount = nodeCount;
            importedRig.resizeNodes(nodeCount);
            importedRig.skinnedMeshNodeIndex = firstSkinnedMeshNodeIdx;
            importedRig.hasNodeAnimations = !asset.animations.empty();

            for (u32 ni = 0; ni < nodeCount; ++ni) {
                const auto& node = asset.nodes[ni];
                importedRig.boneNames[ni] = std::string(node.name.begin(), node.name.end());
                if (const auto* trs = std::get_if<fastgltf::TRS>(&node.transform)) {
                    importedRig.restPose[ni].t = {trs->translation.x(), trs->translation.y(), trs->translation.z()};
                    importedRig.restPose[ni].r = glm::normalize(glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(), trs->rotation.z()));
                    importedRig.restPose[ni].s = {trs->scale.x(), trs->scale.y(), trs->scale.z()};
                } else if (const auto* mat = std::get_if<fastgltf::math::fmat4x4>(&node.transform)) {
                    glm::mat4 gm(1.0f);
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) gm[c][r] = (*mat)[c][r];
                    }
                    importedRig.restMatrix[ni] = gm;
                    importedRig.hasRestMatrix[ni] = 1u;
                }
                for (const size_t childIdx : node.children) {
                    if (childIdx < nodeCount) {
                        importedRig.parentIndices[static_cast<u32>(childIdx)] = static_cast<i32>(ni);
                    }
                }
            }

            if (!asset.skins.empty()) {
                const auto& skin = asset.skins[0];
                importedRig.hasExternalSkin = true;
                std::vector<glm::mat4> rawIbms(skin.joints.size(), glm::mat4(1.0f));
                if (skin.inverseBindMatrices.has_value()) {
                    const auto& ibmAcc = asset.accessors[*skin.inverseBindMatrices];
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fmat4x4>(
                        asset, ibmAcc, [&](fastgltf::math::fmat4x4 m, size_t idx) {
                            if (idx < rawIbms.size()) {
                                glm::mat4 gm(1.0f);
                                for (int c = 0; c < 4; ++c) {
                                    for (int r = 0; r < 4; ++r) gm[c][r] = m[c][r];
                                }
                                rawIbms[idx] = gm;
                            }
                        });
                }

                if (!compactToOrigJoint.empty()) {
                    importedRig.skinJointCount = static_cast<u32>(std::min<size_t>(compactToOrigJoint.size(), kMaxSkeletonBones));
                    for (u32 ci = 0; ci < importedRig.skinJointCount; ++ci) {
                        const u32 origJ = compactToOrigJoint[ci];
                        if (origJ < skin.joints.size()) {
                            importedRig.skinJointNodeIndices[ci] = static_cast<i32>(skin.joints[origJ]);
                            importedRig.inverseBindMatrices[ci] = rawIbms[origJ];
                        }
                    }
                } else {
                    importedRig.skinJointCount = static_cast<u32>(std::min<size_t>(skin.joints.size(), kMaxSkeletonBones));
                    for (u32 ci = 0; ci < importedRig.skinJointCount; ++ci) {
                        importedRig.skinJointNodeIndices[ci] = static_cast<i32>(skin.joints[ci]);
                        importedRig.inverseBindMatrices[ci] = rawIbms[ci];
                    }
                }
            }
            importedRig.detectCameraBone();

            bool hasNamedReloadTactical = false;
            for (const auto& anim : asset.animations) {
                const std::string aLow = toLowerAscii(std::string(anim.name.begin(), anim.name.end()));
                if (aLow.find("reload_tactical") != std::string::npos || aLow.find("reload_t") != std::string::npos) {
                    hasNamedReloadTactical = true;
                    break;
                }
            }

            auto sliceClipWindow = [](const SkeletalAnimClip& src, const char* newName,
                                      f32 startSec, f32 endSec, bool looping) -> SkeletalAnimClip {
                SkeletalAnimClip out;
                out.name = newName;
                out.looping = looping;
                out.durationSec = std::max(endSec - startSec, 0.05f);
                for (const BoneAnimChannel& sc : src.channels) {
                    BoneAnimChannel dc;
                    dc.boneIndex = sc.boneIndex;
                    auto sliceTimes = [&](const std::vector<f32>& ts, std::vector<f32>& outTs,
                                          size_t& outFirst, size_t& outLast) {
                        outFirst = 0;
                        outLast = ts.size();
                        for (size_t k = 0; k < ts.size(); ++k) {
                            if (ts[k] >= startSec - 1e-4f && ts[k] <= endSec + 1e-4f) {
                                if (outTs.empty()) outFirst = k;
                                outLast = k + 1;
                                outTs.push_back(std::max(0.0f, ts[k] - startSec));
                            }
                        }
                    };
                    if (!sc.translation.times.empty()) {
                        size_t f0 = 0, f1 = 0;
                        sliceTimes(sc.translation.times, dc.translation.times, f0, f1);
                        dc.translation.interp = sc.translation.interp;
                        if (sc.translation.interp != AnimInterp::CubicSpline && f1 <= sc.translation.values.size()) {
                            dc.translation.values.insert(dc.translation.values.end(),
                                sc.translation.values.begin() + static_cast<ptrdiff_t>(f0),
                                sc.translation.values.begin() + static_cast<ptrdiff_t>(f1));
                        } else {
                            dc.translation.times.clear();
                        }
                    }
                    if (!sc.rotation.times.empty()) {
                        size_t f0 = 0, f1 = 0;
                        sliceTimes(sc.rotation.times, dc.rotation.times, f0, f1);
                        dc.rotation.interp = sc.rotation.interp;
                        if (sc.rotation.interp != AnimInterp::CubicSpline && f1 <= sc.rotation.values.size()) {
                            dc.rotation.values.insert(dc.rotation.values.end(),
                                sc.rotation.values.begin() + static_cast<ptrdiff_t>(f0),
                                sc.rotation.values.begin() + static_cast<ptrdiff_t>(f1));
                        } else {
                            dc.rotation.times.clear();
                        }
                    }
                    if (!sc.scale.times.empty()) {
                        size_t f0 = 0, f1 = 0;
                        sliceTimes(sc.scale.times, dc.scale.times, f0, f1);
                        dc.scale.interp = sc.scale.interp;
                        if (sc.scale.interp != AnimInterp::CubicSpline && f1 <= sc.scale.values.size()) {
                            dc.scale.values.insert(dc.scale.values.end(),
                                sc.scale.values.begin() + static_cast<ptrdiff_t>(f0),
                                sc.scale.values.begin() + static_cast<ptrdiff_t>(f1));
                        } else {
                            dc.scale.times.clear();
                        }
                    }
                    if (!dc.translation.times.empty() || !dc.rotation.times.empty() || !dc.scale.times.empty()) {
                        out.channels.push_back(std::move(dc));
                    }
                }
                return out;
            };

            // Load all glTF 2.0 animation channels (both node-TRS hierarchy pivots and skinned joints)
            for (const auto& anim : asset.animations) {
                const std::string origName(anim.name.begin(), anim.name.end());
                const std::string aName = toLowerAscii(origName);

                SkeletalAnimClip clip;
                clip.name = origName;
                f32 maxTime = 0.0f;

                for (const auto& ch : anim.channels) {
                    if (!ch.nodeIndex.has_value() || *ch.nodeIndex >= nodeCount) continue;
                    const i32 bIdx = static_cast<i32>(*ch.nodeIndex);
                    if (ch.samplerIndex >= anim.samplers.size()) continue;

                    const auto& samp = anim.samplers[ch.samplerIndex];
                    AnimInterp interp = AnimInterp::Linear;
                    if (samp.interpolation == fastgltf::AnimationInterpolation::Step) interp = AnimInterp::Step;
                    else if (samp.interpolation == fastgltf::AnimationInterpolation::CubicSpline) interp = AnimInterp::CubicSpline;

                    BoneAnimChannel* targetCh = nullptr;
                    for (auto& existing : clip.channels) {
                        if (existing.boneIndex == bIdx) { targetCh = &existing; break; }
                    }
                    if (!targetCh) {
                        clip.channels.push_back(BoneAnimChannel{});
                        targetCh = &clip.channels.back();
                        targetCh->boneIndex = bIdx;
                    }

                    std::vector<f32> times;
                    fastgltf::iterateAccessor<f32>(asset, asset.accessors[samp.inputAccessor], [&](f32 t) {
                        times.push_back(t);
                        maxTime = std::max(maxTime, t);
                    });

                    if (ch.path == fastgltf::AnimationPath::Translation) {
                        targetCh->translation.times = std::move(times);
                        targetCh->translation.interp = interp;
                        fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec3 v) {
                            targetCh->translation.values.push_back({v.x(), v.y(), v.z()});
                        });
                    } else if (ch.path == fastgltf::AnimationPath::Rotation) {
                        targetCh->rotation.times = std::move(times);
                        targetCh->rotation.interp = interp;
                        fastgltf::iterateAccessor<fastgltf::math::fvec4>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec4 q) {
                            targetCh->rotation.values.push_back(glm::normalize(glm::quat(q.w(), q.x(), q.y(), q.z())));
                        });
                    } else if (ch.path == fastgltf::AnimationPath::Scale) {
                        targetCh->scale.times = std::move(times);
                        targetCh->scale.interp = interp;
                        fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec3 s) {
                            targetCh->scale.values.push_back({s.x(), s.y(), s.z()});
                        });
                    }
                }
                if (maxTime <= 0.01f || clip.channels.empty()) {
                    continue;
                }
                clip.durationSec = maxTime;

                if (aName == "allanimations" && maxTime > 8.0f) {
                    // Slice combined Beretta timeline into dedicated Warzone combat clips
                    auto setSliced = [&](AnimClipState st, const char* nm, f32 t0, f32 t1, bool loop) {
                        SkeletalAnimClip sc = sliceClipWindow(clip, nm, t0, t1, loop);
                        if (!sc.channels.empty()) {
                            platform.logInfo("GltfLoader", "  [%s] Sliced clip '%s' -> %s (%.2fs, %zu ch)",
                                             relativePath.c_str(), sc.name.c_str(),
                                             SkeletalAnimator::clipStateName(st), sc.durationSec, sc.channels.size());
                            importedRig.clips[static_cast<size_t>(st)] = std::move(sc);
                            importedRig.hasClip[static_cast<size_t>(st)] = true;
                        }
                    };
                    setSliced(AnimClipState::Fire,           "Fire",         0.00f, 0.42f, false);
                    setSliced(AnimClipState::ReloadTactical, "Reload",       0.42f, 2.30f, false);
                    setSliced(AnimClipState::ReloadEmpty,    "Reload_Empty", 2.80f, 5.30f, false);
                    setSliced(AnimClipState::Inspect,        "Inspect",      5.35f, 7.45f, false);
                    // Build a calm stationary frame-0 Idle hold from Fire[0] so pistol never loops arm swings
                    {
                        SkeletalAnimClip idleHold;
                        idleHold.name = "Idle_Static";
                        idleHold.looping = true;
                        idleHold.durationSec = 2.0f;
                        const SkeletalAnimClip& fireSrc = importedRig.clips[static_cast<size_t>(AnimClipState::Fire)];
                        for (const BoneAnimChannel& sc : fireSrc.channels) {
                            BoneAnimChannel dc;
                            dc.boneIndex = sc.boneIndex;
                            if (!sc.translation.values.empty()) {
                                dc.translation.times = {0.0f, 2.0f};
                                dc.translation.values = {sc.translation.values.front(), sc.translation.values.front()};
                            }
                            if (!sc.rotation.values.empty()) {
                                dc.rotation.times = {0.0f, 2.0f};
                                dc.rotation.values = {sc.rotation.values.front(), sc.rotation.values.front()};
                            }
                            if (!sc.scale.values.empty()) {
                                dc.scale.times = {0.0f, 2.0f};
                                dc.scale.values = {sc.scale.values.front(), sc.scale.values.front()};
                            }
                            idleHold.channels.push_back(std::move(dc));
                        }
                        importedRig.clips[static_cast<size_t>(AnimClipState::Idle)] = std::move(idleHold);
                        importedRig.hasClip[static_cast<size_t>(AnimClipState::Idle)] = true;
                        platform.logInfo("GltfLoader", "  [%s] Synthesized calm stationary 'Idle_Static' -> Idle (2.00s)",
                                         relativePath.c_str());
                    }
                    continue;
                }

                AnimClipState targetState = AnimClipState::Inspect;
                bool looping = false;
                bool skipDuplicate = false;
                if (aName.find("ads_idle") != std::string::npos || aName.find("aim_idle") != std::string::npos) {
                    targetState = AnimClipState::AdsIdle;
                    looping = true;
                } else if (aName.find("ads_fire") != std::string::npos || aName.find("fire_ads") != std::string::npos) {
                    targetState = AnimClipState::AdsFire;
                } else if (aName.find("dryfire") != std::string::npos) {
                    targetState = AnimClipState::DryFire;
                } else if (aName.find("aim_in") != std::string::npos) {
                    targetState = AnimClipState::AimIn;
                } else if (aName.find("aim_out") != std::string::npos) {
                    targetState = AnimClipState::AimOut;
                } else if (aName.find("idle_2") != std::string::npos) {
                    if (importedRig.hasClip[static_cast<size_t>(AnimClipState::Idle)]) skipDuplicate = true;
                    targetState = AnimClipState::Idle;
                    looping = true;
                } else if (aName.find("idle") != std::string::npos) {
                    targetState = AnimClipState::Idle;
                    looping = true;
                } else if (aName.find("walk") != std::string::npos) {
                    targetState = AnimClipState::Walk;
                    looping = true;
                } else if (aName.find("sprint") != std::string::npos || aName.find("|run") != std::string::npos || aName == "run") {
                    targetState = AnimClipState::Sprint;
                    looping = true;
                } else if (aName.find("firemode") != std::string::npos) {
                    targetState = AnimClipState::Cock;
                } else if (aName.find("fire") != std::string::npos || aName.find("shot") != std::string::npos) {
                    targetState = AnimClipState::Fire;
                } else if (aName.find("reload_empty") != std::string::npos || aName.find("reload_f") != std::string::npos) {
                    targetState = AnimClipState::ReloadEmpty;
                } else if (aName.find("reload_tactical") != std::string::npos || aName.find("reload_t") != std::string::npos) {
                    targetState = AnimClipState::ReloadTactical;
                } else if (aName.find("reload") != std::string::npos) {
                    targetState = hasNamedReloadTactical ? AnimClipState::ReloadEmpty : AnimClipState::ReloadTactical;
                } else if (aName.find("inspect") != std::string::npos) {
                    targetState = AnimClipState::Inspect;
                } else if (aName.find("unequip") != std::string::npos || aName.find("holster") != std::string::npos) {
                    targetState = AnimClipState::SwapOut;
                } else if (aName.find("equip") != std::string::npos || aName.find("draw") != std::string::npos) {
                    targetState = AnimClipState::SwapIn;
                } else if (aName.find("cock") != std::string::npos) {
                    targetState = AnimClipState::Cock;
                } else if (aName.find("slide_lock") != std::string::npos) {
                    targetState = AnimClipState::SlideLock;
                }

                if (skipDuplicate) continue;

                clip.looping = looping;
                platform.logInfo("GltfLoader", "  [%s] Loaded clip '%s' -> %s (%.2fs, loop=%d, %zu ch)",
                                 relativePath.c_str(), clip.name.c_str(),
                                 SkeletalAnimator::clipStateName(targetState),
                                 clip.durationSec, looping ? 1 : 0, clip.channels.size());
                importedRig.clips[static_cast<size_t>(targetState)] = std::move(clip);
                importedRig.hasClip[static_cast<size_t>(targetState)] = true;
            }

            // Guarantee a stationary Idle pose when GLB lacks one (e.g. AKM Reload-only glb) so loops never stutter
            if (!importedRig.hasClip[static_cast<size_t>(AnimClipState::Idle)]) {
                const AnimClipState srcState = importedRig.hasClip[static_cast<size_t>(AnimClipState::Fire)]
                    ? AnimClipState::Fire
                    : (importedRig.hasClip[static_cast<size_t>(AnimClipState::Walk)]
                        ? AnimClipState::Walk
                        : (importedRig.hasClip[static_cast<size_t>(AnimClipState::ReloadTactical)]
                            ? AnimClipState::ReloadTactical
                            : AnimClipState::ReloadEmpty));
                if (importedRig.hasClip[static_cast<size_t>(srcState)]) {
                    SkeletalAnimClip idleHold;
                    idleHold.name = "Idle_Static";
                    idleHold.looping = true;
                    idleHold.durationSec = 2.0f;
                    const SkeletalAnimClip& srcClip = importedRig.clips[static_cast<size_t>(srcState)];
                    for (const BoneAnimChannel& sc : srcClip.channels) {
                        BoneAnimChannel dc;
                        dc.boneIndex = sc.boneIndex;
                        if (!sc.translation.values.empty()) {
                            dc.translation.times = {0.0f, 2.0f};
                            dc.translation.values = {sc.translation.values.front(), sc.translation.values.front()};
                        }
                        if (!sc.rotation.values.empty()) {
                            dc.rotation.times = {0.0f, 2.0f};
                            dc.rotation.values = {sc.rotation.values.front(), sc.rotation.values.front()};
                        }
                        if (!sc.scale.values.empty()) {
                            dc.scale.times = {0.0f, 2.0f};
                            dc.scale.values = {sc.scale.values.front(), sc.scale.values.front()};
                        }
                        idleHold.channels.push_back(std::move(dc));
                    }
                    importedRig.clips[static_cast<size_t>(AnimClipState::Idle)] = std::move(idleHold);
                    importedRig.hasClip[static_cast<size_t>(AnimClipState::Idle)] = true;
                    platform.logInfo("GltfLoader", "  [%s] Synthesized calm stationary 'Idle_Static' -> Idle (2.00s)",
                                     relativePath.c_str());
                }
            }

            // Synthesize crisp AKM Fire & Warzone tilt-Inspect clips when only Reload is authored in the GLB
            if (isAkm && importedRig.hasClip[static_cast<size_t>(AnimClipState::Idle)]) {
                if (!importedRig.hasClip[static_cast<size_t>(AnimClipState::ReloadEmpty)] &&
                    importedRig.hasClip[static_cast<size_t>(AnimClipState::ReloadTactical)]) {
                    importedRig.clips[static_cast<size_t>(AnimClipState::ReloadEmpty)] =
                        importedRig.clips[static_cast<size_t>(AnimClipState::ReloadTactical)];
                    importedRig.hasClip[static_cast<size_t>(AnimClipState::ReloadEmpty)] = true;
                }
                const SkeletalAnimClip& idleBase = importedRig.clips[static_cast<size_t>(AnimClipState::Idle)];
                const i32 rootJointBone = importedRig.findBoneByName("_rootJoint");
                const i32 weaponBone    = importedRig.findBoneByName("weapon_050");
                const i32 boltBone      = importedRig.findBoneByName("bolt_051");

                if (!importedRig.hasClip[static_cast<size_t>(AnimClipState::Fire)] && rootJointBone >= 0) {
                    SkeletalAnimClip fireClip;
                    fireClip.name = "AKM_Fire_Synth";
                    fireClip.looping = false;
                    fireClip.durationSec = 0.14f;
                    const glm::vec3 baseT = importedRig.restPose[static_cast<u32>(rootJointBone)].t;
                    const glm::quat baseR = importedRig.restPose[static_cast<u32>(rootJointBone)].r;

                    for (const BoneAnimChannel& ic : idleBase.channels) {
                        BoneAnimChannel c = ic;
                        if (ic.boneIndex == boltBone) {
                            // Reciprocate bolt carrier crisply without rotating 360
                            const glm::vec3 bPos = importedRig.restPose[static_cast<u32>(boltBone)].t;
                            c.translation.times = {0.0f, 0.03f, 0.09f, 0.14f};
                            c.translation.interp = AnimInterp::Linear;
                            c.translation.values = {
                                bPos,
                                bPos + glm::vec3(0.0f, 0.0f, 0.085f),
                                bPos + glm::vec3(0.0f, 0.0f, 0.015f),
                                bPos
                            };
                        }
                        fireClip.channels.push_back(std::move(c));
                    }
                    BoneAnimChannel kickCh;
                    kickCh.boneIndex = rootJointBone;
                    kickCh.translation.times = {0.0f, 0.025f, 0.075f, 0.14f};
                    kickCh.translation.interp = AnimInterp::Linear;
                    kickCh.translation.values = {
                        baseT,
                        baseT + glm::vec3(0.0f, 0.35f, -1.60f),
                        baseT + glm::vec3(0.0f, 0.12f, -0.45f),
                        baseT
                    };
                    kickCh.rotation.times = {0.0f, 0.025f, 0.085f, 0.14f};
                    kickCh.rotation.interp = AnimInterp::Linear;
                    kickCh.rotation.values = {
                        baseR,
                        baseR * glm::quat(glm::vec3(glm::radians(2.8f), 0.0f, glm::radians(-0.8f))),
                        baseR * glm::quat(glm::vec3(glm::radians(0.9f), 0.0f, 0.0f)),
                        baseR
                    };
                    fireClip.channels.push_back(std::move(kickCh));
                    importedRig.clips[static_cast<size_t>(AnimClipState::Fire)] = std::move(fireClip);
                    importedRig.hasClip[static_cast<size_t>(AnimClipState::Fire)] = true;
                    platform.logInfo("GltfLoader", "  [%s] Synthesized crisp 'AKM_Fire_Synth' -> Fire (0.14s)",
                                     relativePath.c_str());
                }

                if (!importedRig.hasClip[static_cast<size_t>(AnimClipState::Inspect)] && rootJointBone >= 0) {
                    SkeletalAnimClip inspClip;
                    inspClip.name = "AKM_Inspect_Synth";
                    inspClip.looping = false;
                    inspClip.durationSec = 3.60f;
                    const glm::vec3 baseT = importedRig.restPose[static_cast<u32>(rootJointBone)].t;
                    const glm::quat baseR = importedRig.restPose[static_cast<u32>(rootJointBone)].r;

                    for (const BoneAnimChannel& ic : idleBase.channels) {
                        BoneAnimChannel c = ic;
                        if (ic.boneIndex == boltBone) {
                            const glm::vec3 bPos = importedRig.restPose[static_cast<u32>(boltBone)].t;
                            c.translation.times = {0.0f, 1.35f, 1.55f, 1.95f, 2.15f, 3.60f};
                            c.translation.interp = AnimInterp::Linear;
                            c.translation.values = {
                                bPos, bPos,
                                bPos + glm::vec3(0.0f, 0.0f, 0.065f),
                                bPos + glm::vec3(0.0f, 0.0f, 0.065f),
                                bPos, bPos
                            };
                        }
                        inspClip.channels.push_back(std::move(c));
                    }
                    BoneAnimChannel inspCh;
                    inspCh.boneIndex = rootJointBone;
                    inspCh.translation.times = {0.0f, 0.55f, 1.40f, 2.35f, 3.05f, 3.60f};
                    inspCh.translation.interp = AnimInterp::Linear;
                    inspCh.translation.values = {
                        baseT,
                        baseT + glm::vec3(-1.2f, 0.9f,  0.6f),
                        baseT + glm::vec3(-0.6f, 0.4f,  1.2f),
                        baseT + glm::vec3( 1.5f, 0.8f,  0.5f),
                        baseT + glm::vec3( 0.4f, 0.2f,  0.1f),
                        baseT
                    };
                    inspCh.rotation.times = {0.0f, 0.55f, 1.40f, 2.35f, 3.05f, 3.60f};
                    inspCh.rotation.interp = AnimInterp::Linear;
                    inspCh.rotation.values = {
                        baseR,
                        baseR * glm::quat(glm::vec3(glm::radians(8.0f), glm::radians(26.0f), glm::radians(24.0f))),
                        baseR * glm::quat(glm::vec3(glm::radians(5.0f), glm::radians(18.0f), glm::radians(30.0f))),
                        baseR * glm::quat(glm::vec3(glm::radians(7.0f), glm::radians(-24.0f), glm::radians(-22.0f))),
                        baseR * glm::quat(glm::vec3(glm::radians(2.0f), glm::radians(-6.0f), glm::radians(-5.0f))),
                        baseR
                    };
                    inspClip.channels.push_back(std::move(inspCh));
                    importedRig.clips[static_cast<size_t>(AnimClipState::Inspect)] = std::move(inspClip);
                    importedRig.hasClip[static_cast<size_t>(AnimClipState::Inspect)] = true;
                    platform.logInfo("GltfLoader", "  [%s] Synthesized Warzone 'AKM_Inspect_Synth' -> Inspect (3.60s)",
                                     relativePath.c_str());
                }
                (void)weaponBone;
            }

            // Locate root motion node (for riding attached hands cleanly on handless node-animated GLBs)
            slot.rootMotionNodeIndex = importedRig.findBoneByName("piv_weaponroot");
            if (slot.rootMotionNodeIndex < 0) {
                slot.rootMotionNodeIndex = importedRig.findBoneByName("anim_weaponmotion");
            }
            if (slot.rootMotionNodeIndex >= 0) {
                SkeletalAnimator restEval;
                restEval.setRig(importedRig);
                slot.restRootNodeMatrix = restEval.nodeGlobalMatrix(slot.rootMotionNodeIndex);
            }

            if (importedRig.boneCount > 0) {
                platform.logInfo("GltfLoader", "[%s] Rig ready: nodes=%u, skinJoints=%u (skinned=%d, nodeAnim=%d)",
                                 relativePath.c_str(), importedRig.boneCount, importedRig.skinJointCount,
                                 importedRig.hasExternalSkin ? 1 : 0, importedRig.hasNodeAnimations ? 1 : 0);
                slot.rig = std::move(importedRig);
                slot.hasExternalRig = true;
                slot.hasExternalNodeAnim = slot.rig.hasNodeAnimations;
            }
        }
    }

    const size_t slash = relativePath.find_last_of('/');
    std::string shortName = (slash == std::string::npos) ? relativePath : relativePath.substr(slash + 1);
    const size_t dot = shortName.find_last_of('.');
    if (dot != std::string::npos) {
        shortName = shortName.substr(0, dot);
    }
    for (char& ch : shortName) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    if (asViewmodel) {
        if (shortName == "RIFLE") {
            slot.displayName = "M4A1";
        } else if (shortName == "SMG") {
            slot.displayName = "MP5-9MM";
        } else {
            slot.displayName = shortName;
        }

        // Load lightweight per-weapon *_ik.json config (mode: "sockets" vs "ghost_bones")
        const size_t extPos = relativePath.find_last_of('.');
        const std::string ikJsonPath = ((extPos == std::string::npos) ? relativePath : relativePath.substr(0, extPos)) + "_ik.json";
        std::vector<u8> ikBytes;
        if (platform.readBinaryAsset(ikJsonPath, ikBytes) && !ikBytes.empty()) {
            const std::string jsonStr(reinterpret_cast<const char*>(ikBytes.data()), ikBytes.size());
            if (parseWeaponIkJson(jsonStr, slot.rig, slot.ikConfig)) {
                platform.logInfo("GltfLoader", "  [%s] Loaded IK config '%s' (mode=%s L=%d R=%d root=%d mag=%d bolt=%d)",
                                 relativePath.c_str(), ikJsonPath.c_str(),
                                 slot.ikConfig.mode == HandIkMode::GhostBones ? "ghost_bones" : "sockets",
                                 slot.ikConfig.ghostLeftHandNode, slot.ikConfig.ghostRightHandNode,
                                 slot.ikConfig.socketRootNode, slot.ikConfig.socketMagNode, slot.ikConfig.socketBoltNode);
            }
        }
    } else {
        outScene.loadedMapName = shortName;
    }
    return true;
}

bool GltfLoader::loadPropInstances(const PlatformServices& platform,
                                   const std::string& relativePath,
                                   bool astcSupported,
                                   i32 defaultLightmapTexIdx,
                                   const std::vector<PropPlacement>& placements,
                                   LoadedSceneData& outScene) {
    if (placements.empty()) {
        return false;
    }

    std::vector<u8> rawBytes;
    if (!platform.readBinaryAsset(relativePath, rawBytes) || rawBytes.empty()) {
        return false;
    }

    auto dataResult = fastgltf::GltfDataBuffer::FromBytes(
        reinterpret_cast<const std::byte*>(rawBytes.data()), rawBytes.size());
    if (dataResult.error() != fastgltf::Error::None) {
        return false;
    }

    fastgltf::Parser parser;
    constexpr auto kOptions = fastgltf::Options::LoadExternalBuffers |
                              fastgltf::Options::DecomposeNodeMatrices;
    auto assetResult = parser.loadGltf(dataResult.get(), ".", kOptions);
    if (assetResult.error() != fastgltf::Error::None) {
        return false;
    }
    const fastgltf::Asset& asset = assetResult.get();
    const std::string baseDir = resolveParentDir(relativePath);

    auto decodeImage = [&](const fastgltf::Image& img, bool srgb) -> ImageData {
        ImageData decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, srgb);
        std::visit(Overloaded{
            [&](const fastgltf::sources::Array& arr) {
                const u8* ptr = reinterpret_cast<const u8*>(arr.bytes.data());
                if (!TextureLoader::parseKtx2(ptr, arr.bytes.size(), srgb, decoded)) {
                    TextureLoader::parseStb(ptr, arr.bytes.size(), srgb, decoded);
                }
            },
            [&](const fastgltf::sources::Vector& vec) {
                const u8* ptr = reinterpret_cast<const u8*>(vec.bytes.data());
                if (!TextureLoader::parseKtx2(ptr, vec.bytes.size(), srgb, decoded)) {
                    TextureLoader::parseStb(ptr, vec.bytes.size(), srgb, decoded);
                }
            },
            [&](const fastgltf::sources::BufferView& view) {
                const auto& bv = asset.bufferViews[view.bufferViewIndex];
                const auto& buf = asset.buffers[bv.bufferIndex];
                if (const auto* arr = std::get_if<fastgltf::sources::Array>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(arr->bytes.data()) + bv.byteOffset;
                    if (!TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded)) {
                        TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                    }
                } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(vec->bytes.data()) + bv.byteOffset;
                    if (!TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded)) {
                        TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                    }
                }
            },
            [&](const fastgltf::sources::URI& uri) {
                const std::string rel(uri.uri.path().begin(), uri.uri.path().end());
                TextureLoader::loadFromAsset(platform, baseDir + rel, srgb, astcSupported, decoded);
            },
            [](const auto&) {}
        }, img.data);
        return decoded;
    };

    std::vector<bool> imageIsSrgb(asset.images.size(), false);
    for (const auto& mat : asset.materials) {
        if (mat.pbrData.baseColorTexture.has_value()) {
            const auto& tex = asset.textures[mat.pbrData.baseColorTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
        if (mat.emissiveTexture.has_value()) {
            const auto& tex = asset.textures[mat.emissiveTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
    }

    const u32 texBase = static_cast<u32>(outScene.textures.size());
    for (size_t i = 0; i < asset.images.size(); ++i) {
        outScene.textures.push_back(decodeImage(asset.images[i], imageIsSrgb[i]));
    }

    auto resolveTex = [&](const auto& optTexInfo) -> i32 {
        if (!optTexInfo.has_value()) {
            return -1;
        }
        const auto& tex = asset.textures[optTexInfo->textureIndex];
        if (!tex.imageIndex.has_value()) {
            return -1;
        }
        return static_cast<i32>(texBase + *tex.imageIndex);
    };

    const u32 matBase = static_cast<u32>(outScene.materials.size());
    for (const auto& mat : asset.materials) {
        MaterialDesc md{};
        const auto& pbr = mat.pbrData;
        md.baseColorFactor = glm::vec4(pbr.baseColorFactor[0], pbr.baseColorFactor[1],
                                       pbr.baseColorFactor[2], pbr.baseColorFactor[3]);
        md.metallicFactor = pbr.metallicFactor;
        md.roughnessFactor = pbr.roughnessFactor;
        md.emissiveFactor = glm::vec3(mat.emissiveFactor[0], mat.emissiveFactor[1], mat.emissiveFactor[2]);
        md.emissiveStrength = 1.0f;
        md.alphaCutoff = mat.alphaCutoff;
        md.albedoTexIndex = resolveTex(pbr.baseColorTexture);
        md.normalTexIndex = resolveTex(mat.normalTexture);
        md.mrTexIndex = resolveTex(pbr.metallicRoughnessTexture);
        md.occlusionTexIndex = resolveTex(mat.occlusionTexture);
        md.emissiveTexIndex = resolveTex(mat.emissiveTexture);
        md.lightmapTexIndex = defaultLightmapTexIdx;
        md.surfaceClass = 0;
        md.detailStrength = 0.0f;
        if (mat.occlusionTexture.has_value()) {
            md.occlusionStrength = mat.occlusionTexture->strength;
        }
        outScene.materials.push_back(md);
    }
    if (outScene.materials.empty()) {
        outScene.materials.push_back(MaterialDesc{});
    }

    std::vector<std::vector<u32>> meshToSubmeshes(asset.meshes.size());
    for (size_t mIdx = 0; mIdx < asset.meshes.size(); ++mIdx) {
        for (const auto& prim : asset.meshes[mIdx].primitives) {
            if (prim.type != fastgltf::PrimitiveType::Triangles) {
                continue;
            }
            const auto posIt = prim.findAttribute("POSITION");
            if (posIt == prim.attributes.end()) {
                continue;
            }
            const auto& posAcc = asset.accessors[posIt->accessorIndex];
            const size_t vertCount = posAcc.count;
            std::vector<Vertex> localVerts(vertCount);
            for (auto& v : localVerts) {
                v.normal = {0.0f, 1.0f, 0.0f};
                v.uv0 = {0.0f, 0.0f};
                v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                v.uv1 = {0.5f, 0.5f};
            }

            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, posAcc, [&](fastgltf::math::fvec3 p, size_t idx) {
                    localVerts[idx].pos = {p.x(), p.y(), p.z()};
                });

            if (const auto normIt = prim.findAttribute("NORMAL"); normIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, asset.accessors[normIt->accessorIndex], [&](fastgltf::math::fvec3 n, size_t idx) {
                        localVerts[idx].normal = {n.x(), n.y(), n.z()};
                    });
            }
            if (const auto uvIt = prim.findAttribute("TEXCOORD_0"); uvIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                    asset, asset.accessors[uvIt->accessorIndex], [&](fastgltf::math::fvec2 uv, size_t idx) {
                        localVerts[idx].uv0 = {uv.x(), uv.y()};
                        localVerts[idx].uv1 = {0.5f, 0.5f};
                    });
            }

            std::vector<u32> localIndices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idxAcc = asset.accessors[*prim.indicesAccessor];
                localIndices.reserve(idxAcc.count);
                fastgltf::iterateAccessor<u32>(asset, idxAcc, [&](u32 indexVal) {
                    localIndices.push_back(indexVal);
                });
            } else {
                localIndices.resize(vertCount);
                for (u32 i = 0; i < static_cast<u32>(vertCount); ++i) {
                    localIndices[i] = i;
                }
            }

            if (const auto tanIt = prim.findAttribute("TANGENT"); tanIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                    asset, asset.accessors[tanIt->accessorIndex], [&](fastgltf::math::fvec4 t, size_t idx) {
                        localVerts[idx].tangent = {t.x(), t.y(), t.z(), t.w()};
                    });
            } else {
                computeFallbackTangents(localVerts, localIndices, 0, static_cast<u32>(localIndices.size()));
            }

            const u32 matIdx = prim.materialIndex.has_value()
                ? (matBase + static_cast<u32>(*prim.materialIndex))
                : 0u;
            const u32 baseVert = static_cast<u32>(outScene.vertices.size());
            const u32 firstIndex = static_cast<u32>(outScene.indices.size());
            outScene.vertices.insert(outScene.vertices.end(), localVerts.begin(), localVerts.end());
            outScene.indices.insert(outScene.indices.end(), localIndices.begin(), localIndices.end());

            MeshSubmesh sub{};
            sub.firstIndex = firstIndex;
            sub.indexCount = static_cast<u32>(localIndices.size());
            sub.vertexOffset = static_cast<i32>(baseVert);
            sub.materialIndex = matIdx;
            sub.localBounds = computeLocalAABB(localVerts.data(), localVerts.size());
            const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
            outScene.submeshes.push_back(sub);
            meshToSubmeshes[mIdx].push_back(subIdx);
        }
    }

    struct PropNodePart {
        glm::mat4 localModel{1.0f};
        u32 submeshIdx = 0;
    };
    std::vector<PropNodePart> parts;
    AABB combined{};
    combined.min[0] = combined.min[1] = combined.min[2] = std::numeric_limits<f32>::max();
    combined.max[0] = combined.max[1] = combined.max[2] = std::numeric_limits<f32>::lowest();

    const size_t sceneIdx = asset.defaultScene.value_or(0);
    if (sceneIdx < asset.scenes.size()) {
        fastgltf::iterateSceneNodes(asset, sceneIdx, fastgltf::math::fmat4x4(1.0f),
            [&](const fastgltf::Node& node, const fastgltf::math::fmat4x4& matrix) {
                if (!node.meshIndex.has_value()) {
                    return;
                }
                glm::mat4 glmMat(1.0f);
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        glmMat[c][r] = matrix[c][r];
                    }
                }
                for (const u32 subIdx : meshToSubmeshes[*node.meshIndex]) {
                    parts.push_back({glmMat, subIdx});
                    const AABB wb = transformAABB(outScene.submeshes[subIdx].localBounds, glmMat);
                    for (int a = 0; a < 3; ++a) {
                        combined.min[a] = std::min(combined.min[a], wb.min[a]);
                        combined.max[a] = std::max(combined.max[a], wb.max[a]);
                    }
                }
            });
    }

    if (parts.empty()) {
        return false;
    }

    // Center X/Z at 0 and rest base flush at y = 0 so PropPlacement.pos sits directly on the ground
    const glm::vec3 pivotShift(
        -(combined.min[0] + combined.max[0]) * 0.5f,
        -combined.min[1],
        -(combined.min[2] + combined.max[2]) * 0.5f);
    const glm::mat4 pivotMat = glm::translate(glm::mat4(1.0f), pivotShift);

    const glm::vec3 halfExt(
        (combined.max[0] - combined.min[0]) * 0.5f,
        (combined.max[1] - combined.min[1]) * 0.5f,
        (combined.max[2] - combined.min[2]) * 0.5f);
    const glm::vec3 colMin(-halfExt.x * 0.96f, 0.0f, -halfExt.z * 0.96f);
    const glm::vec3 colMax( halfExt.x * 0.96f, halfExt.y * 2.0f, halfExt.z * 0.96f);

    for (const PropPlacement& pl : placements) {
        glm::mat4 worldXform(1.0f);
        worldXform = glm::translate(worldXform, pl.pos);
        worldXform = glm::rotate(worldXform, glm::radians(pl.yawDeg), {0.0f, 1.0f, 0.0f});
        worldXform = glm::scale(worldXform, glm::vec3(pl.scale));

        const glm::mat4 propModel = worldXform * pivotMat;
        for (const PropNodePart& p : parts) {
            const MeshSubmesh& sub = outScene.submeshes[p.submeshIdx];
            SceneInstance inst{};
            inst.model = propModel * p.localModel;
            inst.submeshIndex = p.submeshIdx;
            inst.materialIndex = sub.materialIndex;
            inst.worldBounds = transformAABB(sub.localBounds, inst.model);
            inst.castsShadow = pl.castsShadow;
            inst.useLightmap = false;
            inst.isViewmodel = false;
            outScene.instances.push_back(inst);
        }

        // Cook tight 12-triangle oriented bounding box collision hull in Jolt world space
        if (pl.addCollision) {
            auto xf = [&](f32 x, f32 y, f32 z) -> glm::vec3 {
                return glm::vec3(worldXform * glm::vec4(x, y, z, 1.0f));
            };
            const glm::vec3 c000 = xf(colMin.x, colMin.y, colMin.z);
            const glm::vec3 c100 = xf(colMax.x, colMin.y, colMin.z);
            const glm::vec3 c110 = xf(colMax.x, colMax.y, colMin.z);
            const glm::vec3 c010 = xf(colMin.x, colMax.y, colMin.z);
            const glm::vec3 c001 = xf(colMin.x, colMin.y, colMax.z);
            const glm::vec3 c101 = xf(colMax.x, colMin.y, colMax.z);
            const glm::vec3 c111 = xf(colMax.x, colMax.y, colMax.z);
            const glm::vec3 c011 = xf(colMin.x, colMax.y, colMax.z);

            auto pushQuad = [&](const glm::vec3& a, const glm::vec3& b,
                                const glm::vec3& c, const glm::vec3& d) {
                outScene.collisionTriangles.push_back({a, b, c, pl.surface});
                outScene.collisionTriangles.push_back({a, c, d, pl.surface});
            };
            pushQuad(c011, c111, c110, c010); // +Y top
            pushQuad(c000, c100, c101, c001); // -Y bottom
            pushQuad(c001, c101, c111, c011); // +Z front
            pushQuad(c100, c000, c010, c110); // -Z back
            pushQuad(c101, c100, c110, c111); // +X right
            pushQuad(c000, c001, c011, c010); // -X left
        }
    }
    return true;
}

bool GltfLoader::loadBotOperatorFromAsset(const PlatformServices& platform,
                                          const std::string& relativePath,
                                          bool astcSupported,
                                          LoadedSceneData& outScene) {
    if (outScene.botMeshes.valid) {
        return true;
    }

    std::vector<u8> rawBytes;
    if (!platform.readBinaryAsset(relativePath, rawBytes) || rawBytes.empty()) {
        return false;
    }

    auto dataResult = fastgltf::GltfDataBuffer::FromBytes(
        reinterpret_cast<const std::byte*>(rawBytes.data()), rawBytes.size());
    if (dataResult.error() != fastgltf::Error::None) {
        return false;
    }

    fastgltf::Parser parser;
    constexpr auto kOptions = fastgltf::Options::LoadExternalBuffers |
                              fastgltf::Options::DecomposeNodeMatrices;
    auto assetResult = parser.loadGltf(dataResult.get(), ".", kOptions);
    if (assetResult.error() != fastgltf::Error::None) {
        return false;
    }
    const fastgltf::Asset& asset = assetResult.get();
    const std::string baseDir = resolveParentDir(relativePath);

    auto decodeImage = [&](const fastgltf::Image& img, bool srgb) -> ImageData {
        ImageData decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, srgb);
        std::visit(Overloaded{
            [&](const fastgltf::sources::Array& arr) {
                const u8* ptr = reinterpret_cast<const u8*>(arr.bytes.data());
                if (!TextureLoader::parseKtx2(ptr, arr.bytes.size(), srgb, decoded)) {
                    TextureLoader::parseStb(ptr, arr.bytes.size(), srgb, decoded);
                }
            },
            [&](const fastgltf::sources::Vector& vec) {
                const u8* ptr = reinterpret_cast<const u8*>(vec.bytes.data());
                if (!TextureLoader::parseKtx2(ptr, vec.bytes.size(), srgb, decoded)) {
                    TextureLoader::parseStb(ptr, vec.bytes.size(), srgb, decoded);
                }
            },
            [&](const fastgltf::sources::BufferView& view) {
                const auto& bv = asset.bufferViews[view.bufferViewIndex];
                const auto& buf = asset.buffers[bv.bufferIndex];
                if (const auto* arr = std::get_if<fastgltf::sources::Array>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(arr->bytes.data()) + bv.byteOffset;
                    if (!TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded)) {
                        TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                    }
                } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(vec->bytes.data()) + bv.byteOffset;
                    if (!TextureLoader::parseKtx2(ptr, bv.byteLength, srgb, decoded)) {
                        TextureLoader::parseStb(ptr, bv.byteLength, srgb, decoded);
                    }
                }
            },
            [&](const fastgltf::sources::URI& uri) {
                const std::string rel(uri.uri.path().begin(), uri.uri.path().end());
                TextureLoader::loadFromAsset(platform, baseDir + rel, srgb, astcSupported, decoded);
            },
            [](const auto&) {}
        }, img.data);
        return decoded;
    };

    std::vector<bool> imageIsSrgb(asset.images.size(), false);
    for (const auto& mat : asset.materials) {
        if (mat.pbrData.baseColorTexture.has_value()) {
            const auto& tex = asset.textures[mat.pbrData.baseColorTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
        if (mat.emissiveTexture.has_value()) {
            const auto& tex = asset.textures[mat.emissiveTexture->textureIndex];
            if (tex.imageIndex.has_value() && *tex.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tex.imageIndex] = true;
            }
        }
    }

    const u32 texBase = static_cast<u32>(outScene.textures.size());
    for (size_t i = 0; i < asset.images.size(); ++i) {
        outScene.textures.push_back(decodeImage(asset.images[i], imageIsSrgb[i]));
    }

    auto resolveTex = [&](const auto& optTexInfo) -> i32 {
        if (!optTexInfo.has_value()) {
            return -1;
        }
        const auto& tex = asset.textures[optTexInfo->textureIndex];
        if (!tex.imageIndex.has_value()) {
            return -1;
        }
        return static_cast<i32>(texBase + *tex.imageIndex);
    };

    const u32 matBase = static_cast<u32>(outScene.materials.size());
    i32 visorMatIdx = -1;
    i32 bodyMatIdx = -1;
    for (size_t mi = 0; mi < asset.materials.size(); ++mi) {
        const auto& mat = asset.materials[mi];
        const std::string mlower = toLowerAscii(std::string(mat.name.begin(), mat.name.end()));
        const bool isVisor = (mlower.find("visor") != std::string::npos || mlower.find("glass") != std::string::npos);

        MaterialDesc md{};
        const auto& pbr = mat.pbrData;
        md.baseColorFactor = glm::vec4(pbr.baseColorFactor[0], pbr.baseColorFactor[1],
                                       pbr.baseColorFactor[2], pbr.baseColorFactor[3]);
        md.albedoTexIndex = resolveTex(pbr.baseColorTexture);
        md.normalTexIndex = resolveTex(mat.normalTexture);
        md.mrTexIndex = resolveTex(pbr.metallicRoughnessTexture);
        md.occlusionTexIndex = resolveTex(mat.occlusionTexture);
        md.emissiveTexIndex = resolveTex(mat.emissiveTexture);
        md.lightmapTexIndex = -1;
        md.alphaCutoff = mat.alphaCutoff;

        if (isVisor) {
            // Smoked reflective ballistic visor with subtle amber-crimson tactical rim cue
            md.baseColorFactor = {0.22f, 0.14f, 0.10f, 1.0f};
            md.metallicFactor = 0.86f;
            md.roughnessFactor = 0.14f;
            md.emissiveFactor = {0.92f, 0.24f, 0.08f};
            md.emissiveStrength = 1.10f;
            md.emissiveTexIndex = (outScene.textures.size() > 0) ? 0 : -1;
            md.surfaceClass = 1u;
            md.detailStrength = 0.05f;
            md.edgeWear = 0.0f;
            md.grainScale = 120.0f;
        } else {
            // Calibrate PBR armor plates & tactical combat uniform (avoid flat metallic=0/roughness=1 export)
            md.baseColorFactor = {0.88f, 0.88f, 0.86f, 1.0f};
            md.metallicFactor = 0.24f;
            md.roughnessFactor = 0.54f;
            md.surfaceClass = 3u;
            md.detailStrength = 0.24f;
            md.edgeWear = 0.22f;
            md.grainScale = 180.0f;
        }

        const u32 idx = static_cast<u32>(outScene.materials.size());
        outScene.materials.push_back(md);
        if (isVisor && visorMatIdx < 0) {
            visorMatIdx = static_cast<i32>(idx);
        } else if (!isVisor && bodyMatIdx < 0) {
            bodyMatIdx = static_cast<i32>(idx);
        }
    }
    if (bodyMatIdx < 0) {
        bodyMatIdx = static_cast<i32>(matBase);
    }
    if (visorMatIdx < 0) {
        visorMatIdx = bodyMatIdx;
    }

    // Build full GPU-skinned SkeletalRig + animation clips when asset.skins is present
    SkeletalRig opRig;
    std::vector<i32> opNodeToBone(asset.nodes.size(), -1);
    const bool hasSkin = !asset.skins.empty() && !asset.skins[0].joints.empty();
    if (hasSkin) {
        const auto& skin = asset.skins[0];
        opRig.hasExternalSkin = true;
        const u32 jointCount = static_cast<u32>(std::min<size_t>(skin.joints.size(), kMaxSkeletonBones));
        opRig.boneCount = jointCount;

        for (u32 bi = 0; bi < jointCount; ++bi) {
            const size_t nodeIdx = skin.joints[bi];
            if (nodeIdx < asset.nodes.size()) {
                opNodeToBone[nodeIdx] = static_cast<i32>(bi);
                const auto& node = asset.nodes[nodeIdx];
                opRig.boneNames[bi] = std::string(node.name.begin(), node.name.end());
                if (const auto* trs = std::get_if<fastgltf::TRS>(&node.transform)) {
                    opRig.restPose[bi].t = {trs->translation.x(), trs->translation.y(), trs->translation.z()};
                    opRig.restPose[bi].r = glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(), trs->rotation.z());
                    opRig.restPose[bi].s = {trs->scale.x(), trs->scale.y(), trs->scale.z()};
                    opRig.hasRestMatrix[bi] = 0u;
                } else if (const auto* mat4x4 = std::get_if<fastgltf::math::fmat4x4>(&node.transform)) {
                    glm::mat4 gm(1.0f);
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) {
                            gm[c][r] = (*mat4x4)[c][r];
                        }
                    }
                    opRig.restMatrix[bi] = gm;
                    opRig.hasRestMatrix[bi] = 1u;
                }
            }
        }
        for (size_t ni = 0; ni < asset.nodes.size(); ++ni) {
            const i32 parentBone = opNodeToBone[ni];
            if (parentBone < 0) continue;
            for (size_t childIdx : asset.nodes[ni].children) {
                if (childIdx < opNodeToBone.size() && opNodeToBone[childIdx] >= 0) {
                    opRig.parentIndices[static_cast<u32>(opNodeToBone[childIdx])] = parentBone;
                }
            }
        }
        if (skin.inverseBindMatrices.has_value()) {
            const auto& ibmAcc = asset.accessors[*skin.inverseBindMatrices];
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fmat4x4>(
                asset, ibmAcc, [&](fastgltf::math::fmat4x4 m, size_t idx) {
                    if (idx < jointCount) {
                        glm::mat4 gm(1.0f);
                        for (int c = 0; c < 4; ++c) {
                            for (int r = 0; r < 4; ++r) {
                                gm[c][r] = m[c][r];
                            }
                        }
                        opRig.inverseBindMatrices[idx] = gm;
                    }
                });
        }

        for (const auto& anim : asset.animations) {
            const std::string aName = toLowerAscii(std::string(anim.name.begin(), anim.name.end()));
            AnimClipState targetState = AnimClipState::Count;
            bool looping = false;
            if (aName.find("idle") != std::string::npos) { targetState = AnimClipState::Idle; looping = true; }
            else if (aName.find("forward") != std::string::npos || aName.find("walk") != std::string::npos || aName.find("run") != std::string::npos) { targetState = AnimClipState::Walk; looping = true; }
            else if (aName.find("backward") != std::string::npos || aName.find("back") != std::string::npos) { targetState = AnimClipState::WalkBack; looping = true; }
            else if (aName.find("left") != std::string::npos) { targetState = AnimClipState::StrafeLeft; looping = true; }
            else if (aName.find("right") != std::string::npos) { targetState = AnimClipState::StrafeRight; looping = true; }
            else if (aName.find("death2") != std::string::npos) { targetState = AnimClipState::Death2; looping = false; }
            else if (aName.find("death") != std::string::npos) { targetState = AnimClipState::Death1; looping = false; }

            if (targetState == AnimClipState::Count) {
                continue;
            }

            SkeletalAnimClip clip;
            clip.name = std::string(anim.name.begin(), anim.name.end());
            clip.looping = looping;
            f32 maxTime = 0.0f;

            for (const auto& ch : anim.channels) {
                if (!ch.nodeIndex.has_value() || *ch.nodeIndex >= opNodeToBone.size()) continue;
                const i32 bIdx = opNodeToBone[*ch.nodeIndex];
                if (bIdx < 0 || ch.samplerIndex >= anim.samplers.size()) continue;

                const auto& samp = anim.samplers[ch.samplerIndex];
                AnimInterp interp = AnimInterp::Linear;
                if (samp.interpolation == fastgltf::AnimationInterpolation::Step) interp = AnimInterp::Step;
                else if (samp.interpolation == fastgltf::AnimationInterpolation::CubicSpline) interp = AnimInterp::CubicSpline;

                BoneAnimChannel* targetCh = nullptr;
                for (auto& existing : clip.channels) {
                    if (existing.boneIndex == bIdx) { targetCh = &existing; break; }
                }
                if (!targetCh) {
                    clip.channels.push_back(BoneAnimChannel{});
                    targetCh = &clip.channels.back();
                    targetCh->boneIndex = bIdx;
                }

                std::vector<f32> times;
                fastgltf::iterateAccessor<f32>(asset, asset.accessors[samp.inputAccessor], [&](f32 t) {
                    times.push_back(t);
                    maxTime = std::max(maxTime, t);
                });

                if (ch.path == fastgltf::AnimationPath::Translation) {
                    targetCh->translation.times = std::move(times);
                    targetCh->translation.interp = interp;
                    fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec3 v) {
                        targetCh->translation.values.push_back({v.x(), v.y(), v.z()});
                    });
                } else if (ch.path == fastgltf::AnimationPath::Rotation) {
                    targetCh->rotation.times = std::move(times);
                    targetCh->rotation.interp = interp;
                    fastgltf::iterateAccessor<fastgltf::math::fvec4>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec4 q) {
                        targetCh->rotation.values.push_back(glm::normalize(glm::quat(q.w(), q.x(), q.y(), q.z())));
                    });
                } else if (ch.path == fastgltf::AnimationPath::Scale) {
                    targetCh->scale.times = std::move(times);
                    targetCh->scale.interp = interp;
                    fastgltf::iterateAccessor<fastgltf::math::fvec3>(asset, asset.accessors[samp.outputAccessor], [&](fastgltf::math::fvec3 s) {
                        targetCh->scale.values.push_back({s.x(), s.y(), s.z()});
                    });
                }
            }
            if (maxTime > 0.01f && !clip.channels.empty()) {
                clip.durationSec = maxTime;
                opRig.clips[static_cast<size_t>(targetState)] = std::move(clip);
                opRig.hasClip[static_cast<size_t>(targetState)] = true;
            }
        }
    }

    // Compute world transform of the first mesh node and rotate 180 deg around Y so operator faces -Z
    glm::mat4 meshNodeMat(1.0f);
    const size_t sceneIdx = asset.defaultScene.value_or(0);
    if (sceneIdx < asset.scenes.size()) {
        bool found = false;
        fastgltf::iterateSceneNodes(asset, sceneIdx, fastgltf::math::fmat4x4(1.0f),
            [&](const fastgltf::Node& node, const fastgltf::math::fmat4x4& matrix) {
                if (!found && node.meshIndex.has_value()) {
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) {
                            meshNodeMat[c][r] = matrix[c][r];
                        }
                    }
                    found = true;
                }
            });
    }
    const glm::mat4 faceNegZMat = glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), {0.0f, 1.0f, 0.0f}) * meshNodeMat;
    const glm::mat3 normMat = glm::transpose(glm::inverse(glm::mat3(faceNegZMat)));

    std::vector<Vertex> skinnedBodyVerts, skinnedVisorVerts;
    std::vector<u32> skinnedBodyIdx, skinnedVisorIdx;

    std::vector<Vertex> groupVerts[7];
    std::vector<u32> groupIndices[7];

    for (size_t mIdx = 0; mIdx < asset.meshes.size(); ++mIdx) {
        for (const auto& prim : asset.meshes[mIdx].primitives) {
            if (prim.type != fastgltf::PrimitiveType::Triangles) {
                continue;
            }
            const auto posIt = prim.findAttribute("POSITION");
            if (posIt == prim.attributes.end()) {
                continue;
            }
            const auto& posAcc = asset.accessors[posIt->accessorIndex];
            const size_t vertCount = posAcc.count;
            std::vector<Vertex> localVerts(vertCount);
            for (auto& v : localVerts) {
                v.normal = {0.0f, 1.0f, 0.0f};
                v.uv0 = {0.0f, 0.0f};
                v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                v.uv1 = {0.5f, 0.5f};
                v.joints = {0u, 0u, 0u, 0u};
                v.weights = {0.0f, 0.0f, 0.0f, 0.0f};
            }

            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, posAcc, [&](fastgltf::math::fvec3 p, size_t idx) {
                    localVerts[idx].pos = hasSkin
                        ? glm::vec3(p.x(), p.y(), p.z())
                        : glm::vec3(faceNegZMat * glm::vec4(p.x(), p.y(), p.z(), 1.0f));
                });

            if (const auto normIt = prim.findAttribute("NORMAL"); normIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, asset.accessors[normIt->accessorIndex], [&](fastgltf::math::fvec3 n, size_t idx) {
                        localVerts[idx].normal = hasSkin
                            ? glm::normalize(glm::vec3(n.x(), n.y(), n.z()))
                            : glm::normalize(normMat * glm::vec3(n.x(), n.y(), n.z()));
                    });
            }
            if (const auto uvIt = prim.findAttribute("TEXCOORD_0"); uvIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                    asset, asset.accessors[uvIt->accessorIndex], [&](fastgltf::math::fvec2 uv, size_t idx) {
                        localVerts[idx].uv0 = {uv.x(), uv.y()};
                    });
            }

            if (hasSkin) {
                const auto jointsIt = prim.findAttribute("JOINTS_0");
                const auto weightsIt = prim.findAttribute("WEIGHTS_0");
                if (jointsIt != prim.attributes.end()) {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
                        asset, asset.accessors[jointsIt->accessorIndex], [&](fastgltf::math::u16vec4 j4, size_t idx) {
                            const u16 maxJ = static_cast<u16>(std::max<u32>(opRig.boneCount, 1u) - 1u);
                            localVerts[idx].joints = {
                                std::min<u16>(j4.x(), maxJ),
                                std::min<u16>(j4.y(), maxJ),
                                std::min<u16>(j4.z(), maxJ),
                                std::min<u16>(j4.w(), maxJ)
                            };
                        });
                }
                if (weightsIt != prim.attributes.end()) {
                    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                        asset, asset.accessors[weightsIt->accessorIndex], [&](fastgltf::math::fvec4 w4, size_t idx) {
                            localVerts[idx].weights = {w4.x(), w4.y(), w4.z(), w4.w()};
                        });
                }
            }

            std::vector<u32> localIndices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idxAcc = asset.accessors[*prim.indicesAccessor];
                localIndices.reserve(idxAcc.count);
                fastgltf::iterateAccessor<u32>(asset, idxAcc, [&](u32 indexVal) {
                    localIndices.push_back(indexVal);
                });
            } else {
                localIndices.resize(vertCount);
                for (u32 i = 0; i < static_cast<u32>(vertCount); ++i) {
                    localIndices[i] = i;
                }
            }

            computeFallbackTangents(localVerts, localIndices, 0, static_cast<u32>(localIndices.size()));

            const u32 primMat = prim.materialIndex.has_value()
                ? (matBase + static_cast<u32>(*prim.materialIndex))
                : static_cast<u32>(bodyMatIdx);
            const bool isVisorPrim = (static_cast<i32>(primMat) == visorMatIdx);

            if (hasSkin) {
                auto& dstV = isVisorPrim ? skinnedVisorVerts : skinnedBodyVerts;
                auto& dstI = isVisorPrim ? skinnedVisorIdx : skinnedBodyIdx;
                const u32 base = static_cast<u32>(dstV.size());
                dstV.insert(dstV.end(), localVerts.begin(), localVerts.end());
                for (u32 idx : localIndices) {
                    dstI.push_back(base + idx);
                }
                continue;
            }
        }
    }

    auto commitMeshBuf = [&](const std::vector<Vertex>& verts, const std::vector<u32>& inds, u32 matIdx) -> u32 {
        if (verts.empty() || inds.empty()) {
            return 0u;
        }
        const u32 baseVert = static_cast<u32>(outScene.vertices.size());
        const u32 firstIndex = static_cast<u32>(outScene.indices.size());
        outScene.vertices.insert(outScene.vertices.end(), verts.begin(), verts.end());
        outScene.indices.insert(outScene.indices.end(), inds.begin(), inds.end());
        MeshSubmesh sub{};
        sub.firstIndex = firstIndex;
        sub.indexCount = static_cast<u32>(inds.size());
        sub.vertexOffset = static_cast<i32>(baseVert);
        sub.materialIndex = matIdx;
        sub.localBounds = computeLocalAABB(verts.data(), verts.size());
        outScene.submeshes.push_back(sub);
        return static_cast<u32>(outScene.submeshes.size() - 1);
    };

    BotMeshIndices bm{};
    bm.torsoMat    = static_cast<u32>(bodyMatIdx);
    bm.helmetMat   = static_cast<u32>(bodyMatIdx);
    bm.visorMat    = static_cast<u32>(visorMatIdx);
    bm.vestMat     = static_cast<u32>(bodyMatIdx);
    bm.leftArmMat  = static_cast<u32>(bodyMatIdx);
    bm.rightArmMat = static_cast<u32>(bodyMatIdx);
    bm.armMat      = static_cast<u32>(bodyMatIdx);
    bm.leftLegMat  = static_cast<u32>(bodyMatIdx);
    bm.legMat      = static_cast<u32>(bodyMatIdx);

    if (hasSkin && !skinnedBodyVerts.empty()) {
        bm.skinnedBodyMat  = static_cast<u32>(bodyMatIdx);
        bm.skinnedVisorMat = static_cast<u32>(visorMatIdx);
        bm.skinnedBodySub  = commitMeshBuf(skinnedBodyVerts, skinnedBodyIdx, bm.skinnedBodyMat);
        bm.skinnedVisorSub = commitMeshBuf(skinnedVisorVerts, skinnedVisorIdx, bm.skinnedVisorMat);
        bm.armatureToModel = faceNegZMat;
        bm.hipsBoneIdx          = opRig.findBoneByName("Hips");
        bm.lowerSpineBoneIdx    = opRig.findBoneByName("Spine");
        bm.spineBoneIdx         = opRig.findBoneByName("Spine2");
        bm.headBoneIdx          = opRig.findBoneByName("Head");
        bm.leftShoulderBoneIdx  = opRig.findBoneByName("LeftShoulder");
        bm.rightShoulderBoneIdx = opRig.findBoneByName("RightShoulder");
        bm.leftArmBoneIdx       = opRig.findBoneByName("LeftArm");
        bm.rightArmBoneIdx      = opRig.findBoneByName("RightArm");
        bm.leftForeArmBoneIdx   = opRig.findBoneByName("LeftForeArm");
        bm.rightForeArmBoneIdx  = opRig.findBoneByName("RightForeArm");
        bm.leftHandBoneIdx      = opRig.findBoneByName("LeftHand");
        bm.rightHandBoneIdx     = opRig.findBoneByName("RightHand");
        bm.leftUpLegBoneIdx     = opRig.findBoneByName("LeftUpLeg");
        bm.rightUpLegBoneIdx    = opRig.findBoneByName("RightUpLeg");
        bm.leftLegBoneIdx       = opRig.findBoneByName("LeftLeg");
        bm.rightLegBoneIdx      = opRig.findBoneByName("RightLeg");
        bm.leftFootBoneIdx      = opRig.findBoneByName("LeftFoot");
        bm.rightFootBoneIdx     = opRig.findBoneByName("RightFoot");
        bm.operatorRig = std::move(opRig);
        bm.hasSkinnedRig = (bm.skinnedBodySub != 0u);
    } else {
        bm.torsoSub    = commitMeshBuf(groupVerts[0], groupIndices[0], bm.torsoMat);
        bm.helmetSub   = commitMeshBuf(groupVerts[1], groupIndices[1], bm.helmetMat);
        bm.leftArmSub  = commitMeshBuf(groupVerts[2], groupIndices[2], bm.leftArmMat);
        bm.rightArmSub = commitMeshBuf(groupVerts[3], groupIndices[3], bm.rightArmMat);
        bm.armSub      = bm.rightArmSub;
        bm.leftLegSub  = commitMeshBuf(groupVerts[4], groupIndices[4], bm.leftLegMat);
        bm.legSub      = commitMeshBuf(groupVerts[5], groupIndices[5], bm.legMat);
        bm.visorSub    = commitMeshBuf(groupVerts[6], groupIndices[6], bm.visorMat);
        bm.vestSub     = bm.torsoSub;
    }

    // Give each tactical operator a real 3D M4A1 carbine baked from loaded slot 0 (or clean dark steel fallback)
    const auto& primarySlot = outScene.weaponSlots[0];
    if (!primarySlot.parts.empty()) {
        std::vector<Vertex> rifleVerts;
        std::vector<u32> rifleIndices;
        u32 chosenMat = primarySlot.parts[0].materialIndex;
        for (const SceneInstance& part : primarySlot.parts) {
            if (part.partRole == WeaponPartRole::RightHand || part.partRole == WeaponPartRole::LeftHand) {
                continue;
            }
            if (part.submeshIndex >= outScene.submeshes.size()) {
                continue;
            }
            const MeshSubmesh& srcSub = outScene.submeshes[part.submeshIndex];
            // Skip additive reticle disc on bots
            if (srcSub.materialIndex < outScene.materials.size() &&
                outScene.materials[srcSub.materialIndex].surfaceClass == 4u) {
                continue;
            }
            if (part.partRole == WeaponPartRole::Body && srcSub.indexCount > 1500) {
                chosenMat = srcSub.materialIndex;
            }
            const glm::mat3 nrmM = glm::transpose(glm::inverse(glm::mat3(part.model)));
            const u32 dstBase = static_cast<u32>(rifleVerts.size());
            // Collect unique vertices in this submesh span
            u32 maxLocalIdx = 0;
            for (u32 ii = 0; ii < srcSub.indexCount; ++ii) {
                maxLocalIdx = std::max(maxLocalIdx, outScene.indices[srcSub.firstIndex + ii]);
            }
            const u32 srcVertStart = static_cast<u32>(srcSub.vertexOffset);
            for (u32 vi = 0; vi <= maxLocalIdx && (srcVertStart + vi) < outScene.vertices.size(); ++vi) {
                Vertex v = outScene.vertices[srcVertStart + vi];
                v.pos = glm::vec3(part.model * glm::vec4(v.pos, 1.0f));
                v.normal = glm::normalize(nrmM * v.normal);
                const glm::vec3 t = glm::normalize(nrmM * glm::vec3(v.tangent));
                v.tangent = glm::vec4(t, v.tangent.w);
                v.joints = {0u, 0u, 0u, 0u};
                v.weights = {0.0f, 0.0f, 0.0f, 0.0f};
                rifleVerts.push_back(v);
            }
            for (u32 ii = 0; ii < srcSub.indexCount; ++ii) {
                rifleIndices.push_back(dstBase + outScene.indices[srcSub.firstIndex + ii]);
            }
        }
        if (!rifleVerts.empty() && !rifleIndices.empty()) {
            bm.rifleSub = commitMeshBuf(rifleVerts, rifleIndices, chosenMat);
            bm.rifleMat = chosenMat;
        }
    }

    bm.isArticulatedOperator = !bm.hasSkinnedRig;
    bm.valid = bm.hasSkinnedRig || (bm.torsoSub != 0 && bm.helmetSub != 0);
    if (bm.valid) {
        outScene.botMeshes = bm;
    }
    return bm.valid;
}

bool GltfLoader::parseWeaponIkJson(const std::string& jsonText,
                                   const SkeletalRig& weaponRig,
                                   WeaponIkConfig& outCfg) {
    outCfg = WeaponIkConfig{};
    auto extractStr = [&](const char* key) -> std::string {
        const std::string pat = std::string("\"") + key + "\"";
        const size_t kp = jsonText.find(pat);
        if (kp == std::string::npos) return {};
        const size_t colon = jsonText.find(':', kp + pat.size());
        if (colon == std::string::npos) return {};
        const size_t q0 = jsonText.find('"', colon + 1);
        if (q0 == std::string::npos) return {};
        const size_t q1 = jsonText.find('"', q0 + 1);
        if (q1 == std::string::npos) return {};
        return jsonText.substr(q0 + 1, q1 - (q0 + 1));
    };
    auto extractVec3 = [&](const char* key, glm::vec3& outV) -> bool {
        const std::string pat = std::string("\"") + key + "\"";
        const size_t kp = jsonText.find(pat);
        if (kp == std::string::npos) return false;
        const size_t b0 = jsonText.find('[', kp + pat.size());
        const size_t b1 = jsonText.find(']', b0 == std::string::npos ? kp : b0);
        if (b0 == std::string::npos || b1 == std::string::npos) return false;
        const std::string arr = jsonText.substr(b0 + 1, b1 - b0 - 1);
        f32 v[3] = {0.0f, 0.0f, 0.0f};
        const char* p = arr.c_str();
        for (int k = 0; k < 3; ++k) {
            while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
            if (*p == '\0') break;
            char* endP = nullptr;
            v[k] = std::strtof(p, &endP);
            if (endP == p) break;
            p = endP;
        }
        outV = {v[0], v[1], v[2]};
        return true;
    };
    auto parsePreset = [](const std::string& s, FingerCurlPreset def) -> FingerCurlPreset {
        const std::string ls = toLowerAscii(s);
        if (ls == "pistol_grip") return FingerCurlPreset::PistolGrip;
        if (ls == "rifle_handguard") return FingerCurlPreset::RifleHandguard;
        if (ls == "pistol_support") return FingerCurlPreset::PistolSupport;
        if (ls == "mag_grab") return FingerCurlPreset::MagGrab;
        if (ls == "rest") return FingerCurlPreset::Rest;
        return def;
    };

    const std::string modeStr = toLowerAscii(extractStr("mode"));
    outCfg.mode = (modeStr == "ghost_bones") ? HandIkMode::GhostBones : HandIkMode::Sockets;

    const std::string lBone = extractStr("leftHandBone");
    const std::string rBone = extractStr("rightHandBone");
    if (!lBone.empty()) outCfg.ghostLeftHandNode = weaponRig.findBoneByName(lBone.c_str());
    if (!rBone.empty()) outCfg.ghostRightHandNode = weaponRig.findBoneByName(rBone.c_str());

    const std::string rootBone = extractStr("rootNode");
    const std::string magBone  = extractStr("magNode");
    const std::string boltBone = extractStr("boltNode");
    if (!rootBone.empty()) outCfg.socketRootNode = weaponRig.findBoneByName(rootBone.c_str());
    if (!magBone.empty())  outCfg.socketMagNode  = weaponRig.findBoneByName(magBone.c_str());
    if (!boltBone.empty()) outCfg.socketBoltNode = weaponRig.findBoneByName(boltBone.c_str());

    extractVec3("rightPosOffset", outCfg.rightPosOffset);
    extractVec3("rightRotDegOffset", outCfg.rightRotDegOffset);
    extractVec3("leftPosOffset", outCfg.leftPosOffset);
    extractVec3("leftRotDegOffset", outCfg.leftRotDegOffset);
    extractVec3("magGrabPosOffset", outCfg.magGrabPosOffset);
    extractVec3("magGrabRotDegOffset", outCfg.magGrabRotDegOffset);
    extractVec3("boltGrabPosOffset", outCfg.boltGrabPosOffset);
    extractVec3("boltGrabRotDegOffset", outCfg.boltGrabRotDegOffset);

    outCfg.rightFingerPreset      = parsePreset(extractStr("rightFingerPreset"), FingerCurlPreset::PistolGrip);
    outCfg.leftFingerPreset       = parsePreset(extractStr("leftFingerPreset"), FingerCurlPreset::RifleHandguard);
    outCfg.reloadLeftFingerPreset = parsePreset(extractStr("reloadLeftFingerPreset"), FingerCurlPreset::MagGrab);
    outCfg.loadedFromJson = true;
    return true;
}

bool GltfLoader::loadMasterFpArmsFromAsset(const PlatformServices& platform,
                                           const std::string& relativePath,
                                           bool astcSupported,
                                           LoadedSceneData& outScene) {
    (void)astcSupported;
    std::vector<u8> bytes;
    if (!platform.readBinaryAsset(relativePath, bytes) || bytes.empty()) {
        platform.logError("GltfLoader", "Failed to read Master FP Arms asset: %s", relativePath.c_str());
        return false;
    }

    auto dataResult = fastgltf::GltfDataBuffer::FromBytes(
        reinterpret_cast<const std::byte*>(bytes.data()), bytes.size());
    if (dataResult.error() != fastgltf::Error::None) {
        platform.logError("GltfLoader", "Failed to wrap bytes for %s", relativePath.c_str());
        return false;
    }

    fastgltf::Parser parser(fastgltf::Extensions::KHR_materials_emissive_strength);
    auto assetResult = parser.loadGltfBinary(dataResult.get(), std::filesystem::path("."),
                                             fastgltf::Options::LoadExternalBuffers);
    if (assetResult.error() != fastgltf::Error::None) {
        platform.logError("GltfLoader", "Failed to parse Master FP Arms glTF: %s", relativePath.c_str());
        return false;
    }
    const fastgltf::Asset& asset = assetResult.get();

    const size_t texBase = outScene.textures.size();
    std::vector<bool> imageIsSrgb(asset.images.size(), false);
    for (const auto& mat : asset.materials) {
        if (mat.pbrData.baseColorTexture.has_value()) {
            const auto& tx = asset.textures[mat.pbrData.baseColorTexture->textureIndex];
            if (tx.imageIndex.has_value() && *tx.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tx.imageIndex] = true;
            }
        }
        if (mat.emissiveTexture.has_value()) {
            const auto& tx = asset.textures[mat.emissiveTexture->textureIndex];
            if (tx.imageIndex.has_value() && *tx.imageIndex < imageIsSrgb.size()) {
                imageIsSrgb[*tx.imageIndex] = true;
            }
        }
    }

    std::vector<bool> imgOk(asset.images.size(), false);
    for (size_t i = 0; i < asset.images.size(); ++i) {
        ImageData decoded = TextureLoader::makeSolidColor(255, 255, 255, 255, imageIsSrgb[i]);
        bool ok = false;
        std::visit(Overloaded{
            [&](const fastgltf::sources::BufferView& view) {
                const auto& bv = asset.bufferViews[view.bufferViewIndex];
                const auto& buf = asset.buffers[bv.bufferIndex];
                if (const auto* arr = std::get_if<fastgltf::sources::Array>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(arr->bytes.data()) + bv.byteOffset;
                    ok = TextureLoader::parseStb(ptr, bv.byteLength, imageIsSrgb[i], decoded);
                } else if (const auto* vec = std::get_if<fastgltf::sources::Vector>(&buf.data)) {
                    const u8* ptr = reinterpret_cast<const u8*>(vec->bytes.data()) + bv.byteOffset;
                    ok = TextureLoader::parseStb(ptr, bv.byteLength, imageIsSrgb[i], decoded);
                }
            },
            [](const auto&) {}
        }, asset.images[i].data);
        if (!ok) {
            decoded = TextureLoader::makeSolidColor(96, 86, 72, 255, imageIsSrgb[i]);
        }
        TextureLoader::generateRgba8Mips(decoded);
        imgOk[i] = ok;
        outScene.textures.push_back(std::move(decoded));
    }

    auto resolveTex = [&](const auto& optTexInfo) -> i32 {
        if (!optTexInfo.has_value()) return -1;
        const auto& tex = asset.textures[optTexInfo->textureIndex];
        if (!tex.imageIndex.has_value() || !imgOk[*tex.imageIndex]) return -1;
        return static_cast<i32>(texBase + *tex.imageIndex);
    };

    const u32 matBase = static_cast<u32>(outScene.materials.size());
    for (const auto& mat : asset.materials) {
        MaterialDesc md{};
        const auto& pbr = mat.pbrData;
        std::string mLower = toLowerAscii(std::string(mat.name.c_str()));
        md.baseColorFactor = glm::vec4(pbr.baseColorFactor[0], pbr.baseColorFactor[1],
                                       pbr.baseColorFactor[2], pbr.baseColorFactor[3]);
        md.metallicFactor = pbr.metallicFactor;
        md.albedoTexIndex = resolveTex(pbr.baseColorTexture);
        md.normalTexIndex = resolveTex(mat.normalTexture);
        md.mrTexIndex = resolveTex(pbr.metallicRoughnessTexture);
        md.occlusionTexIndex = resolveTex(mat.occlusionTexture);
        md.lightmapTexIndex = -1;
        if (mLower.find("watch") != std::string::npos || mLower.find("titanium") != std::string::npos) {
            md.roughnessFactor = pbr.roughnessFactor;
            md.surfaceClass = 1u;
            md.detailStrength = 0.25f;
            md.edgeWear = 0.35f;
            md.grainScale = 180.0f;
        } else if (mLower.find("skin") != std::string::npos || mLower.find("forearm") != std::string::npos) {
            md.roughnessFactor = (md.mrTexIndex >= 0) ? 1.0f : std::clamp(pbr.roughnessFactor, 0.48f, 0.70f);
            md.surfaceClass = 0u;
            md.detailStrength = 0.14f;
            md.grainScale = 220.0f;
        } else {
            md.roughnessFactor = (md.mrTexIndex >= 0) ? 1.0f : std::max(0.62f, pbr.roughnessFactor);
            md.surfaceClass = 3u;
            md.detailStrength = 0.35f;
            md.grainScale = 260.0f;
        }
        outScene.materials.push_back(md);
    }

    MasterFpArmsData arms{};
    if (!asset.skins.empty()) {
        const auto& skin = asset.skins[0];
        const u32 jointCount = static_cast<u32>(std::min<size_t>(skin.joints.size(), kMaxSkeletonBones));
        arms.rig.hasExternalSkin = true;
        arms.rig.hasNodeAnimations = false;
        arms.rig.boneCount = jointCount;
        arms.rig.skinJointCount = jointCount;
        arms.rig.resizeNodes(jointCount);

        std::vector<i32> nodeToBone(asset.nodes.size(), -1);
        for (u32 bi = 0; bi < jointCount; ++bi) {
            const size_t ni = skin.joints[bi];
            if (ni < asset.nodes.size()) {
                nodeToBone[ni] = static_cast<i32>(bi);
                const auto& node = asset.nodes[ni];
                arms.rig.boneNames[bi] = std::string(node.name.begin(), node.name.end());
                arms.rig.skinJointNodeIndices[bi] = static_cast<i32>(bi);
                if (const auto* trs = std::get_if<fastgltf::TRS>(&node.transform)) {
                    arms.rig.restPose[bi].t = {trs->translation.x(), trs->translation.y(), trs->translation.z()};
                    arms.rig.restPose[bi].r = glm::quat(trs->rotation.w(), trs->rotation.x(), trs->rotation.y(), trs->rotation.z());
                    arms.rig.restPose[bi].s = {trs->scale.x(), trs->scale.y(), trs->scale.z()};
                } else if (const auto* mat4x4 = std::get_if<fastgltf::math::fmat4x4>(&node.transform)) {
                    glm::mat4 gm(1.0f);
                    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) gm[c][r] = (*mat4x4)[c][r];
                    arms.rig.restMatrix[bi] = gm;
                    arms.rig.hasRestMatrix[bi] = 1u;
                }
            }
        }
        for (size_t ni = 0; ni < asset.nodes.size(); ++ni) {
            const i32 pBone = nodeToBone[ni];
            if (pBone < 0) continue;
            for (size_t childIdx : asset.nodes[ni].children) {
                if (childIdx < nodeToBone.size() && nodeToBone[childIdx] >= 0) {
                    arms.rig.parentIndices[static_cast<u32>(nodeToBone[childIdx])] = pBone;
                }
            }
        }
        if (skin.inverseBindMatrices.has_value()) {
            const auto& ibmAcc = asset.accessors[*skin.inverseBindMatrices];
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fmat4x4>(
                asset, ibmAcc, [&](fastgltf::math::fmat4x4 m, size_t idx) {
                    if (idx < jointCount) {
                        glm::mat4 gm(1.0f);
                        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) gm[c][r] = m[c][r];
                        arms.rig.inverseBindMatrices[idx] = gm;
                    }
                });
        }
    }

    // Map mesh node world matrix -> compute natural reach scale & anchor shoulder midpoint ergonomically at (0, -0.22m, -0.05m) facing -Z
    glm::mat4 meshNodeMat(1.0f);
    const size_t sceneIdx = asset.defaultScene.value_or(0);
    if (sceneIdx < asset.scenes.size()) {
        bool found = false;
        fastgltf::iterateSceneNodes(asset, sceneIdx, fastgltf::math::fmat4x4(1.0f),
            [&](const fastgltf::Node& node, const fastgltf::math::fmat4x4& matrix) {
                if (!found && node.meshIndex.has_value()) {
                    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) meshNodeMat[c][r] = matrix[c][r];
                    found = true;
                }
            });
    }

    const glm::mat4 faceNegZMat = glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), {0.0f, 1.0f, 0.0f}) * meshNodeMat;
    arms.armatureToViewmodel = faceNegZMat;

    for (size_t mIdx = 0; mIdx < asset.meshes.size(); ++mIdx) {
        for (const auto& prim : asset.meshes[mIdx].primitives) {
            if (prim.type != fastgltf::PrimitiveType::Triangles) continue;
            const auto posIt = prim.findAttribute("POSITION");
            if (posIt == prim.attributes.end()) continue;
            const auto& posAcc = asset.accessors[posIt->accessorIndex];
            const size_t vertCount = posAcc.count;
            std::vector<Vertex> localVerts(vertCount);
            for (auto& v : localVerts) {
                v.normal = {0.0f, 1.0f, 0.0f};
                v.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                v.uv1 = {0.5f, 0.5f};
            }
            fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                asset, posAcc, [&](fastgltf::math::fvec3 p, size_t idx) { localVerts[idx].pos = {p.x(), p.y(), p.z()}; });
            if (const auto normIt = prim.findAttribute("NORMAL"); normIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
                    asset, asset.accessors[normIt->accessorIndex],
                    [&](fastgltf::math::fvec3 n, size_t idx) { localVerts[idx].normal = glm::normalize(glm::vec3(n.x(), n.y(), n.z())); });
            }
            if (const auto uvIt = prim.findAttribute("TEXCOORD_0"); uvIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
                    asset, asset.accessors[uvIt->accessorIndex],
                    [&](fastgltf::math::fvec2 uv, size_t idx) { localVerts[idx].uv0 = {uv.x(), uv.y()}; });
            }
            if (const auto jIt = prim.findAttribute("JOINTS_0"); jIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
                    asset, asset.accessors[jIt->accessorIndex], [&](fastgltf::math::u16vec4 j4, size_t idx) {
                        const u16 maxJ = static_cast<u16>(std::max<u32>(arms.rig.boneCount, 1u) - 1u);
                        localVerts[idx].joints = {
                            std::min<u16>(j4.x(), maxJ), std::min<u16>(j4.y(), maxJ),
                            std::min<u16>(j4.z(), maxJ), std::min<u16>(j4.w(), maxJ)
                        };
                    });
            }
            if (const auto wIt = prim.findAttribute("WEIGHTS_0"); wIt != prim.attributes.end()) {
                fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
                    asset, asset.accessors[wIt->accessorIndex],
                    [&](fastgltf::math::fvec4 w, size_t idx) { localVerts[idx].weights = {w.x(), w.y(), w.z(), w.w()}; });
            }
            std::vector<u32> localIndices;
            if (prim.indicesAccessor.has_value()) {
                const auto& idxAcc = asset.accessors[*prim.indicesAccessor];
                localIndices.reserve(idxAcc.count);
                fastgltf::iterateAccessor<u32>(asset, idxAcc, [&](u32 iv) { localIndices.push_back(iv); });
            }
            if (localIndices.empty()) continue;
            computeFallbackTangents(localVerts, localIndices, 0, static_cast<u32>(localIndices.size()));

            const u32 matIdx = prim.materialIndex.has_value() ? (matBase + static_cast<u32>(*prim.materialIndex)) : 0u;
            const u32 baseVert = static_cast<u32>(outScene.vertices.size());
            const u32 firstIdx = static_cast<u32>(outScene.indices.size());
            outScene.vertices.insert(outScene.vertices.end(), localVerts.begin(), localVerts.end());
            outScene.indices.insert(outScene.indices.end(), localIndices.begin(), localIndices.end());

            MeshSubmesh sub{};
            sub.firstIndex = firstIdx;
            sub.indexCount = static_cast<u32>(localIndices.size());
            sub.vertexOffset = static_cast<i32>(baseVert);
            sub.materialIndex = matIdx;
            sub.localBounds = computeLocalAABB(localVerts.data(), localVerts.size());
            const u32 subIdx = static_cast<u32>(outScene.submeshes.size());
            outScene.submeshes.push_back(sub);

            SceneInstance inst{};
            inst.model = glm::mat4(1.0f);
            inst.submeshIndex = subIdx;
            inst.materialIndex = matIdx;
            inst.worldBounds = sub.localBounds;
            inst.isViewmodel = true;
            inst.isSkinned = true;
            arms.parts.push_back(inst);
        }
    }

    auto mapFingerBones = [&](const char* prefix, std::array<i32, 15>& outFingers) {
        static constexpr const char* kFingers[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
        for (int f = 0; f < 5; ++f) {
            for (int ph = 1; ph <= 3; ++ph) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%s%s%d", prefix, kFingers[f], ph);
                outFingers[static_cast<size_t>(f * 3 + (ph - 1))] = arms.rig.findBoneByName(buf);
            }
        }
    };

    arms.leftArm.shoulderIdx = arms.rig.findBoneByName("LeftShoulder");
    arms.leftArm.upperArmIdx = arms.rig.findBoneByName("LeftArm");
    arms.leftArm.forearmIdx  = arms.rig.findBoneByName("LeftForeArm");
    arms.leftArm.handIdx     = arms.rig.findBoneByName("LeftHand");
    mapFingerBones("LeftHand", arms.leftArm.fingerBones);

    arms.rightArm.shoulderIdx = arms.rig.findBoneByName("RightShoulder");
    arms.rightArm.upperArmIdx = arms.rig.findBoneByName("RightArm");
    arms.rightArm.forearmIdx  = arms.rig.findBoneByName("RightForeArm");
    arms.rightArm.handIdx     = arms.rig.findBoneByName("RightHand");
    mapFingerBones("RightHand", arms.rightArm.fingerBones);

    SkeletalAnimator measureAnim;
    measureAnim.setRig(arms.rig);
    if (arms.leftArm.isValid() && arms.rightArm.isValid()) {
        const glm::vec3 lSh = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.leftArm.upperArmIdx)[3]);
        const glm::vec3 lEl = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.leftArm.forearmIdx)[3]);
        const glm::vec3 lHa = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.leftArm.handIdx)[3]);
        const glm::vec3 rSh = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.rightArm.upperArmIdx)[3]);
        const glm::vec3 rEl = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.rightArm.forearmIdx)[3]);
        const glm::vec3 rHa = glm::vec3(faceNegZMat * measureAnim.nodeGlobalMatrix(arms.rightArm.handIdx)[3]);
        const f32 rawReach = 0.5f * ((glm::length(lEl - lSh) + glm::length(lHa - lEl)) +
                                     (glm::length(rEl - rSh) + glm::length(rHa - rEl)));
        const f32 armScale = (rawReach > 1e-4f) ? (0.56f / rawReach) : 1.0f;
        const glm::vec3 shMidScaled = ((lSh + rSh) * 0.5f) * armScale;
        arms.armatureToViewmodel =
            glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.22f, -0.09f) - shMidScaled) *
            glm::scale(glm::mat4(1.0f), glm::vec3(armScale)) *
            faceNegZMat;
    }
    if (arms.leftArm.isValid()) {
        const glm::vec3 pA = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.leftArm.upperArmIdx)[3]);
        const glm::vec3 pB = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.leftArm.forearmIdx)[3]);
        const glm::vec3 pC = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.leftArm.handIdx)[3]);
        arms.leftArm.upperLen = glm::length(pB - pA);
        arms.leftArm.lowerLen = glm::length(pC - pB);
    }
    if (arms.rightArm.isValid()) {
        const glm::vec3 pA = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.rightArm.upperArmIdx)[3]);
        const glm::vec3 pB = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.rightArm.forearmIdx)[3]);
        const glm::vec3 pC = glm::vec3(arms.armatureToViewmodel * measureAnim.nodeGlobalMatrix(arms.rightArm.handIdx)[3]);
        arms.rightArm.upperLen = glm::length(pB - pA);
        arms.rightArm.lowerLen = glm::length(pC - pB);
    }

    arms.valid = (!arms.parts.empty() && arms.leftArm.isValid() && arms.rightArm.isValid());
    platform.logInfo("GltfLoader",
                     "[%s] MasterFP Arms ready (valid=%d joints=%u parts=%zu): "
                     "L_IK=(Sh:%d Up:%d Fo:%d Ha:%d reach=%.3fm) R_IK=(Sh:%d Up:%d Fo:%d Ha:%d reach=%.3fm)",
                     relativePath.c_str(), arms.valid ? 1 : 0, arms.rig.boneCount, arms.parts.size(),
                     arms.leftArm.shoulderIdx, arms.leftArm.upperArmIdx, arms.leftArm.forearmIdx, arms.leftArm.handIdx,
                     arms.leftArm.upperLen + arms.leftArm.lowerLen,
                     arms.rightArm.shoulderIdx, arms.rightArm.upperArmIdx, arms.rightArm.forearmIdx, arms.rightArm.handIdx,
                     arms.rightArm.upperLen + arms.rightArm.lowerLen);
    if (arms.valid) {
        outScene.masterFpArms = std::move(arms);
    }
    return arms.valid;
}

} // namespace g68
