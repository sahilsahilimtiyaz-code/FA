#pragma once

#include "engine/assets/MapLoader.hpp"

namespace g68 {

class Drydock7Loader {
public:
    // Loads drydock7/assets/maps/drydock7_map.json (via maps/drydock7_map.json),
    // synthesizes coastal PBR materials/textures, builds static & instanced geometry
    // for StaticBatcher + SpatialCuller, registers all OBB colliders (including trench
    // ramps, catwalks, ladders, cover, and props), and populates nav graph & spawns.
    static bool load(const PlatformServices& platform,
                     i32 lightmapTexIdx,
                     LoadedSceneData& outScene,
                     MapManifest& outManifest);
};

} // namespace g68
