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

// Complete 12-gun iconic Call of Duty: Warzone Mobile arsenal spanning all 6 weapon classes
enum class WarzoneWeaponId : u8 {
    Mcw = 0,          // AR  - 5.56 ACR (laser low-recoil meta AR)
    M4A1 = 1,         // AR  - 5.56 Classic Carbine (balanced all-rounder)
    Kastov762 = 2,    // AR  - 7.62x39 AK (heavy punch & armor shred)
    Ram7 = 3,         // AR  - 5.56 Bullpup (835 RPM aggressive CQB AR)
    Hrm9 = 4,         // SMG - 9mm Compact Meta SMG (900 RPM shredder)
    LachmannSub = 5,  // SMG - 9mm MP5 Classic (HK slap inspect)
    Striker = 6,      // SMG - .45 ACP Heavy SMG (hard-hitting CQB)
    KattAmr = 7,      // SNIPER - .50 BMG Anti-Materiel (1-shot HS, 6x optic)
    Kar98k = 8,       // SNIPER - 7.92mm Marksman (fast ADS quickscope, 4x optic)
    BruenMk9 = 9,     // LMG - 5.56 SAW (60-round box mag suppression)
    Lockwood680 = 10, // SG  - 12GA Pump Shotgun (8-pellet devastating close burst)
    Renetti = 11,     // PISTOL - 9mm Tactical Sidearm (instant ADS & swap)
    Count = 12,
};

static constexpr u32 kWarzoneArsenalCount = static_cast<u32>(WarzoneWeaponId::Count);

struct WarzoneWeaponDef {
    WarzoneWeaponId id = WarzoneWeaponId::M4A1;
    WeaponClass weaponClass = WeaponClass::AssaultRifle;
    WeaponFireMode fireMode = WeaponFireMode::FullAuto;
    const char* displayName = "M4A1";
    const char* shortCode = "M4";
    const char* caliberLabel = "5.56 NATO";
    const char* glbAssetPath = "weapons/rifle.glb";
    f32 targetLengthMeters = 0.80f;
    bool preferProceduralSilhouette = false; // True for bespoke silhouettes (KATT-AMR, Kar98k, Bruen, RAM-7, etc.)
    bool usesSmgInspectRig = false;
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
    static u32 defaultPrimaryIndex() noexcept { return static_cast<u32>(WarzoneWeaponId::Mcw); }
    static u32 defaultSecondaryIndex() noexcept { return static_cast<u32>(WarzoneWeaponId::LachmannSub); }
};

} // namespace g68
