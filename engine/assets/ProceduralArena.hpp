#pragma once

#include "engine/assets/GltfLoader.hpp"
#include "engine/gameplay/WarzoneArsenal.hpp"

namespace g68 {

class ProceduralArena {
public:
    // Generates shared dark tactical glove, carbon knuckle & Ripstop sleeve textures once in outScene.handTextures.
    static void ensureHandTextures(LoadedSceneData& outScene);

    // Builds default PBR textures + procedural lightmap + shared brass shell casing mesh.
    // Optionally builds fallback weapon slots (0 = carbine, 1 = compact SMG).
    static void buildEnvironment(bool buildFallbackMap,
                                 bool buildFallbackWeapon,
                                 LoadedSceneData& outScene,
                                 i32& outLightmapTexIdx);

    // Builds a procedural fallback weapon into the given weapon slot (0 = carbine, 1 = compact SMG).
    static void buildFallbackWeaponSlot(u32 slotIdx, LoadedSceneData& outScene);

    // Builds a bespoke multi-part PBR weapon silhouette tailored to a specific Warzone Mobile firearm
    // (MCW, RAM-7, HRM-9, Striker, KATT-AMR, Kar98k, Bruen MK9, or fallback for GLB weapons).
    static void buildWarzoneWeaponSilhouette(u32 slotIdx, const WarzoneWeaponDef& def, LoadedSceneData& outScene);

    // Attaches the tactical EOTech-style holographic red-dot optic (with unlit center reticle aligned to ADS)
    // and sculpted first-person tactical gloved hands & forearms to the specified weapon slot.
    static void buildWeaponAttachments(LoadedSceneData& outScene, u32 slotIdx = 0);

    // Builds TBDR-friendly hierarchical tactical operator submeshes (helmet, visor, torso, plate-carrier,
    // arms, legs, carried rifle) into outScene.botMeshes for instanced AI bot rendering.
    static void buildBotOperatorMeshes(LoadedSceneData& outScene);
};

} // namespace g68
