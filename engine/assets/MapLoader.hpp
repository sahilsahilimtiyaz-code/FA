#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/GltfLoader.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace drydock7 {
struct DrydockMapData;
}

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

struct PoiDescriptor {
    std::string name;
    std::string shortTag; // 3-char minimap tag (e.g. "PRT", "MON", "FRT")
    glm::vec3 center{0.0f};
    f32 radius = 24.0f;
    u32 lootTier = 1; // 1 = standard, 2 = medium, 3 = high-tier
};

enum class LootType : u8 {
    ArmorPlate = 0,
    AmmoCache = 1,
    MedKit = 2,
    ReconBeacon = 3,
};

struct LootSpawnPoint {
    glm::vec3 pos{0.0f};
    LootType type = LootType::ArmorPlate;
    u32 tier = 1;
};

enum class GameMapId : u8 {
    ArborValeBr = 0,
    BlacksiteArena = 1,
    PortTemperaBlitz = 2,
    DeltaFiringRange = 3,
    Drydock7 = 4,
};

static constexpr u32 kGameMapCount = 5;

struct DrydockLightingParams {
    bool hasOverride = false;
    glm::vec3 sunDir{0.44f, 0.81f, 0.39f};
    glm::vec3 sunColor{1.0f, 0.96f, 0.88f};
    f32 sunIntensity = 4.6f;
    glm::vec3 skyHemisphere{0.46f, 0.72f, 0.98f};
    glm::vec3 groundHemisphere{0.44f, 0.42f, 0.38f};
    f32 ambientIntensity = 0.68f;
    glm::vec3 fogColor{0.74f, 0.87f, 0.97f};
    f32 fogDensity = 0.0085f;
    f32 fogHeightFalloff = 0.14f;
};

struct NavGraphNode {
    glm::vec3 pos{0.0f};
    std::vector<u32> neighbors;
};

struct TeamSpawnInfo {
    glm::vec3 pos{0.0f};
    f32 yawRad = 0.0f;
    i32 team = 0; // 0 = North, 1 = South
};

struct MapManifest {
    glm::vec3 playerSpawn{-28.0f, 1.0f, 76.0f};
    f32 playerSpawnYaw = 0.0f;
    f32 worldHalfExtent = 160.0f;
    f32 riverBaseZ = 22.0f;
    bool hasStormZone = true;
    bool isFiringRange = false;
    glm::vec2 initialZoneCenter{0.0f, 6.0f};
    f32 initialZoneRadius = 168.0f;
    u32 recommendedBotCount = 12;
    std::vector<glm::vec3> botSpawns;
    std::vector<CoverNode> coverNodes;
    std::vector<glm::vec3> patrolWaypoints;
    std::vector<HlodCluster> hlodClusters;
    std::vector<PoiDescriptor> pois;
    std::vector<LootSpawnPoint> lootSpawns;
    std::vector<NavGraphNode> navGraph;
    std::vector<TeamSpawnInfo> teamSpawns;
    DrydockLightingParams coastalLighting{};
    std::shared_ptr<const drydock7::DrydockMapData> drydockData;
    f32 playerEyeHeight = 1.8f;
    bool useAntiSpawnTrap = false;
    bool isTeamSkirmish = false;
    std::string lightmapPath;
};

class MapLoader {
public:
    // Analytical terrain height helper for Arbor Vale (shared by map builder, minimap, and gameplay)
    static f32 sampleArborValeHeight(f32 x, f32 z) noexcept;
    static f32 sampleArborRiverZ(f32 x) noexcept;

    // Metadata for Frontend Lobby & Select Map UI
    static const char* mapDisplayName(GameMapId id) noexcept;
    static const char* mapShortTag(GameMapId id) noexcept;
    static const char* mapModeLabel(GameMapId id) noexcept;
    static const char* mapSizeLabel(GameMapId id) noexcept;
    static const char* mapSubtitle(GameMapId id) noexcept;

    // Loads the selected playable map into outScene and outManifest.
    static bool loadMap(GameMapId mapId,
                        const PlatformServices& platform,
                        bool astcSupported,
                        i32 defaultLightmapTexIdx,
                        LoadedSceneData& outScene,
                        MapManifest& outManifest);

    // Loads Arbor Vale Mediterranean Battle Royale island (or external map_visual.glb if packaged).
    static bool loadUrbanDistrict(const PlatformServices& platform,
                                  bool astcSupported,
                                  i32 defaultLightmapTexIdx,
                                  LoadedSceneData& outScene,
                                  MapManifest& outManifest);

private:
    static bool parseManifestJson(const std::string& jsonText, MapManifest& outManifest);
    static void populateDefaultUrbanManifest(MapManifest& outManifest);
    static void populateBlacksiteManifest(MapManifest& outManifest);
    static void populateDeltaRangeManifest(MapManifest& outManifest);
    static void applyPortTemperaBlitzOverrides(MapManifest& outManifest);
    static void buildArborValeIsland(const PlatformServices& platform,
                                     bool astcSupported,
                                     i32 lightmapTexIdx,
                                     LoadedSceneData& outScene,
                                     MapManifest& outManifest);
    static void buildDeltaForceFiringRange(const PlatformServices& platform,
                                           bool astcSupported,
                                           i32 lightmapTexIdx,
                                           LoadedSceneData& outScene,
                                           MapManifest& outManifest);
};

} // namespace g68
