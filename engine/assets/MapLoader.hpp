#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/GltfLoader.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace g68 {

struct CoverNode {
    glm::vec3 pos{0.0f};
    glm::vec3 coverNormal{0.0f, 0.0f, 1.0f}; // Points from cover toward the threat / exposed side
    f32 height = 1.25f;
};

struct HlodCluster {
    AABB bounds{};
    u32 proxyInstanceIndex = UINT32_MAX;
};

struct MapManifest {
    glm::vec3 playerSpawn{0.0f, 0.0f, 26.0f};
    f32 playerSpawnYaw = 0.0f;
    std::vector<glm::vec3> botSpawns;
    std::vector<CoverNode> coverNodes;
    std::vector<glm::vec3> patrolWaypoints;
    std::vector<HlodCluster> hlodClusters;
    std::string lightmapPath;
};

class MapLoader {
public:
    // Loads assets/maps/urban_district/map_visual.glb + optional map_manifest.json.
    // If no external .glb map is packaged yet, builds the full 3-lane tactical urban district
    // with per-surface collision materials, HLOD building clusters, and complete tactical MapManifest.
    static bool loadUrbanDistrict(const PlatformServices& platform,
                                  bool astcSupported,
                                  i32 defaultLightmapTexIdx,
                                  LoadedSceneData& outScene,
                                  MapManifest& outManifest);

private:
    static bool parseManifestJson(const std::string& jsonText, MapManifest& outManifest);
    static void populateDefaultUrbanManifest(MapManifest& outManifest);
    static void buildProceduralUrbanDistrict(const PlatformServices& platform,
                                             bool astcSupported,
                                             i32 lightmapTexIdx,
                                             LoadedSceneData& outScene,
                                             MapManifest& outManifest);
};

} // namespace g68
