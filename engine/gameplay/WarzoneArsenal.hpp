#pragma once

#include "engine/core/Types.hpp"
#include "engine/audio/AudioEngine.hpp"
#include <glm/glm.hpp>

namespace g68 {

enum class WeaponClass : u8 {
    AssaultRifle = 0,
    Smg = 1,
    Sniper = 2,
    Lmg = 3,
    Shotgun = 4,
    Pistol = 5,
    Count = 6,
};

enum class WeaponFireMode : u8 {
    FullAuto = 0,
    SemiAuto = 1,
    BoltAction = 2,
    PumpAction = 3,
};

// Complete 6-gun real animated GLB arsenal
enum class WarzoneWeaponId : u8 {
    M5kSmg = 0,       // SMG    - 9x19mm Roller-Delayed Submachine Gun (M5K_SMG.glb, primary black hands)
    Aks74 = 1,        // AR     - 5.45x39mm Folding-Stock Carbine + 1P Arms (stalker_aks-74_reanimation.glb, primary black hands)
    MicroUzi = 2,     // SMG    - 9mm Open-Bolt Machine Pistol + 1P Arms (uzi_2026_remake.glb, primary black hands)
    P50Heavy = 3,     // PISTOL - .50 AE Stainless Heavy Pistol (P50_Heavy_Pistol.glb, white pistol hands)
    BerettaM9 = 4,    // PISTOL - 9mm Tactical Service Pistol + 1P Arms (animated_pistol.glb, white pistol hands)
    P9Manny = 5,      // PISTOL - .45 ACP Tactical Sidearm + White Manny 1P Arms (p9_manny_fps_animations.glb)
    Count = 6,
};

static constexpr u32 kWarzoneArsenalCount = static_cast<u32>(WarzoneWeaponId::Count);

struct WarzoneWeaponDef {
    WarzoneWeaponId id = WarzoneWeaponId::M5kSmg;
    WeaponClass weaponClass = WeaponClass::Smg;
    WeaponFireMode fireMode = WeaponFireMode::FullAuto;
    const char* displayName = "M5K SMG";
    const char* shortCode = "M5K";
    const char* caliberLabel = "9MM PARA";
    const char* glbAssetPath = "weapons/M5K_SMG.glb";
    f32 targetLengthMeters = 0.68f;
    bool preferProceduralSilhouette = false;
    bool usesSmgInspectRig = true;
    bool hasSniperScopeOverlay = false;

    // Authentic Warzone Mobile ballistic stats
    u32 rpm = 750;
    u32 magCapacity = 30;
    u32 startingReserve = 150;
    f32 reloadTacticalSec = 1.95f;
    f32 reloadEmptySec = 2.45f;
    f32 headDamage = 85.0f;
    f32 bodyDamage = 32.0f;
    f32 limbDamage = 24.0f;
    f32 falloffStartDist = 35.0f;
    f32 falloffEndDist = 85.0f;
    u32 pelletsPerShot = 1;
    f32 pelletSpreadDeg = 0.0f;
    u32 ammoPenTier = 4; // Delta Force / Warzone armor penetration tier (2..6)
    f32 muzzleVelocityMps = 790.0f; // Ballistic muzzle speed (m/s) for drop & travel time

    // Handling, recoil & Warzone-calibrated muzzle smoke profile
    f32 recoilPosScale = 1.0f;
    f32 recoilRotScale = 1.0f;
    f32 cameraKickScale = 1.0f;
    f32 bloomPerShot = 0.16f;
    f32 adsFovDeg = 52.0f;
    f32 smokeIntensity = 0.24f; // Subtle Warzone clarity-first gas opacity
    u32 smokeEveryNShots = 2;   // Spawn wispy side jet every N shots (never obscures reticle)

    // Visual finish tint for distinct silhouette identity
    glm::vec3 receiverTint{0.18f, 0.19f, 0.21f};
    glm::vec3 furnitureTint{0.12f, 0.12f, 0.13f};

    // Dedicated real-recorded sound asset
    SoundId shotSound = SoundId::RifleShot;

    // HUD Armory bar ratings (0..100)
    u32 statDamage = 65;
    u32 statFireRate = 75;
    u32 statRange = 68;
    u32 statControl = 72;
};

class WarzoneArsenal {
public:
    static const WarzoneWeaponDef& get(WarzoneWeaponId id) noexcept;
    static const WarzoneWeaponDef& getByIndex(u32 idx) noexcept;
    static const char* classLabel(WeaponClass cls) noexcept;
    static const char* classShortTag(WeaponClass cls) noexcept;
    static const char* fireModeLabel(WeaponFireMode mode) noexcept;
    static u32 defaultPrimaryIndex() noexcept { return static_cast<u32>(WarzoneWeaponId::M5kSmg); }
    static u32 defaultSecondaryIndex() noexcept { return static_cast<u32>(WarzoneWeaponId::P50Heavy); }
};

} // namespace g68
