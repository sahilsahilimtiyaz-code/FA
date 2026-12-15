#include "engine/gameplay/WarzoneArsenal.hpp"
#include <array>

namespace g68 {

namespace {

// 6-weapon animated GLB arsenal (M5K SMG, AKS-74U, Micro UZI, P50 Heavy, M9 Beretta, P9 Tactical)
constexpr std::array<WarzoneWeaponDef, kWarzoneArsenalCount> kArsenal = {{
    // 0: M5K SMG (9x19mm roller-delayed compact SMG — 11 node-TRS mechanical clips)
    {
        WarzoneWeaponId::M5kSmg, WeaponClass::Smg, WeaponFireMode::FullAuto,
        "M5K SMG", "M5K", "9MM PARA", "weapons/M5K_SMG.glb", 0.68f, false, true, false,
        800u, 30u, 150u, 2.20f, 3.07f,
        72.0f, 29.0f, 22.0f, 20.0f, 54.0f, 1u, 0.0f, 3u, 420.0f,
        0.78f, 0.76f, 0.74f, 0.13f, 56.0f, 0.17f, 3u,
        {0.14f, 0.15f, 0.17f}, {0.09f, 0.09f, 0.10f},
        SoundId::SmgShot,
        62u, 82u, 48u, 86u
    },
    // 1: AKM RIFLE (7.62x39mm assault rifle + character arms — skinned reload + procedural Fire/Inspect)
    {
        WarzoneWeaponId::Aks74, WeaponClass::AssaultRifle, WeaponFireMode::FullAuto,
        "AKM RIFLE", "AKM", "7.62x39", "weapons/akm_reload_animation.glb", 0.86f, false, false, false,
        600u, 30u, 150u, 3.10f, 4.35f,
        98.0f, 39.0f, 29.0f, 42.0f, 95.0f, 1u, 0.0f, 5u, 735.0f,
        1.16f, 1.18f, 1.10f, 0.19f, 50.0f, 0.25f, 2u,
        {0.16f, 0.16f, 0.17f}, {0.34f, 0.22f, 0.13f},
        SoundId::ShotKastov762,
        82u, 68u, 76u, 66u
    },
    // 2: MICRO UZI (9mm open-bolt machine pistol + 1P arms — 13 skinned clips)
    {
        WarzoneWeaponId::MicroUzi, WeaponClass::Smg, WeaponFireMode::FullAuto,
        "MICRO UZI", "UZI", "9MM PARA", "weapons/uzi_2026_remake.glb", 0.48f, false, true, false,
        950u, 32u, 160u, 2.03f, 3.70f,
        64.0f, 26.0f, 20.0f, 16.0f, 44.0f, 1u, 0.0f, 3u, 400.0f,
        0.72f, 0.74f, 0.68f, 0.14f, 56.0f, 0.16f, 3u,
        {0.16f, 0.17f, 0.18f}, {0.10f, 0.10f, 0.11f},
        SoundId::ShotHrm9,
        58u, 94u, 42u, 80u
    },
    // 3: P50 HEAVY (.50 AE stainless heavy pistol — 13 node-TRS mechanical clips)
    {
        WarzoneWeaponId::P50Heavy, WeaponClass::Pistol, WeaponFireMode::SemiAuto,
        "P50 HEAVY", "P50", ".50 AE", "weapons/P50_Heavy_Pistol.glb", 0.27f, false, true, false,
        320u, 7u, 49u, 1.87f, 2.27f,
        138.0f, 58.0f, 42.0f, 22.0f, 62.0f, 1u, 0.0f, 5u, 470.0f,
        1.35f, 1.45f, 1.25f, 0.24f, 60.0f, 0.26f, 1u,
        {0.76f, 0.78f, 0.80f}, {0.10f, 0.10f, 0.11f},
        SoundId::ShotCor45,
        90u, 46u, 52u, 64u
    },
    // 4: M9 BERETTA (9mm service pistol + white 1P arms — 5 sliced clips)
    {
        WarzoneWeaponId::BerettaM9, WeaponClass::Pistol, WeaponFireMode::SemiAuto,
        "M9 BERETTA", "M9", "9MM PARA", "weapons/animated_pistol.glb", 0.22f, false, true, false,
        480u, 15u, 75u, 1.88f, 2.50f,
        74.0f, 32.0f, 24.0f, 16.0f, 42.0f, 1u, 0.0f, 2u, 380.0f,
        0.72f, 0.78f, 0.65f, 0.13f, 58.0f, 0.22f, 1u,
        {0.16f, 0.17f, 0.19f}, {0.11f, 0.11f, 0.12f},
        SoundId::ShotRenetti,
        56u, 66u, 36u, 88u
    },
    // 5: P9 TACTICAL (.45 ACP sidearm + white Manny 1P arms — 6 skinned clips)
    {
        WarzoneWeaponId::P9Manny, WeaponClass::Pistol, WeaponFireMode::SemiAuto,
        "P9 TACTICAL", "P9", ".45 ACP", "weapons/p9_manny_fps_animations.glb", 0.23f, false, true, false,
        420u, 10u, 70u, 2.15f, 2.67f,
        88.0f, 38.0f, 28.0f, 18.0f, 48.0f, 1u, 0.0f, 3u, 405.0f,
        0.86f, 0.90f, 0.78f, 0.15f, 58.0f, 0.24f, 1u,
        {0.15f, 0.16f, 0.18f}, {0.10f, 0.10f, 0.12f},
        SoundId::ShotMcw,
        68u, 60u, 42u, 82u
    },
}};

} // namespace

const WarzoneWeaponDef& WarzoneArsenal::get(WarzoneWeaponId id) noexcept {
    return getByIndex(static_cast<u32>(id));
}

const WarzoneWeaponDef& WarzoneArsenal::getByIndex(u32 idx) noexcept {
    return kArsenal[(idx < kWarzoneArsenalCount) ? idx : 0u];
}

const char* WarzoneArsenal::classLabel(WeaponClass cls) noexcept {
    switch (cls) {
        case WeaponClass::AssaultRifle: return "ASSAULT RIFLE";
        case WeaponClass::Smg:          return "SMG";
        case WeaponClass::Sniper:       return "SNIPER RIFLE";
        case WeaponClass::Lmg:          return "LMG";
        case WeaponClass::Shotgun:      return "SHOTGUN";
        case WeaponClass::Pistol:       return "HANDGUN";
        default:                        return "WEAPON";
    }
}

const char* WarzoneArsenal::classShortTag(WeaponClass cls) noexcept {
    switch (cls) {
        case WeaponClass::AssaultRifle: return "AR";
        case WeaponClass::Smg:          return "SMG";
        case WeaponClass::Sniper:       return "SNP";
        case WeaponClass::Lmg:          return "LMG";
        case WeaponClass::Shotgun:      return "SG";
        case WeaponClass::Pistol:       return "HG";
        default:                        return "WPN";
    }
}

const char* WarzoneArsenal::fireModeLabel(WeaponFireMode mode) noexcept {
    switch (mode) {
        case WeaponFireMode::FullAuto:   return "AUTO";
        case WeaponFireMode::SemiAuto:   return "SEMI";
        case WeaponFireMode::BoltAction: return "BOLT";
        case WeaponFireMode::PumpAction: return "PUMP";
        default:                         return "AUTO";
    }
}

} // namespace g68
