#include "engine/gameplay/WarzoneArsenal.hpp"
#include <array>

namespace g68 {

namespace {

// Complete 12-weapon Warzone Mobile Arsenal table calibrated to real WZM/MWIII meta stats
constexpr std::array<WarzoneWeaponDef, kWarzoneArsenalCount> kArsenal = {{
    // 0: MCW (ACR 5.56 — Warzone Mobile laser-beam meta AR)
    {
        WarzoneWeaponId::Mcw, WeaponClass::AssaultRifle, WeaponFireMode::FullAuto,
        "MCW", "MCW", "5.56 NATO", "weapons/rifle.glb", 0.80f, false, false, false,
        715u, 30u, 150u, 1.85f, 2.30f,
        82.0f, 33.0f, 25.0f, 40.0f, 92.0f, 1u, 0.0f, 4u, 820.0f,
        0.82f, 0.78f, 0.78f, 0.13f, 50.0f, 0.22f, 2u,
        {0.26f, 0.25f, 0.23f}, {0.42f, 0.37f, 0.29f}, // FDE tan / tungsten furniture
        SoundId::ShotMcw,
        70u, 72u, 78u, 88u
    },
    // 1: M4A1 (Classic 5.56 Carbine — balanced all-rounder)
    {
        WarzoneWeaponId::M4A1, WeaponClass::AssaultRifle, WeaponFireMode::FullAuto,
        "M4A1", "M4A1", "5.56 NATO", "weapons/rifle.glb", 0.80f, false, false, false,
        780u, 30u, 150u, 1.92f, 2.40f,
        84.0f, 32.0f, 24.0f, 36.0f, 86.0f, 1u, 0.0f, 4u, 790.0f,
        0.95f, 0.94f, 0.92f, 0.16f, 52.0f, 0.23f, 2u,
        {0.16f, 0.17f, 0.19f}, {0.10f, 0.10f, 0.11f},
        SoundId::RifleShot,
        68u, 78u, 72u, 76u
    },
    // 2: KASTOV 762 (AK-103 / Tactical Suppressed AK 7.62x39 — heavy punch & Lv.5 armor pen)
    {
        WarzoneWeaponId::Kastov762, WeaponClass::AssaultRifle, WeaponFireMode::FullAuto,
        "KASTOV 762", "AK762", "7.62x39", "weapons/ak_rifle.glb", 0.86f, false, false, false,
        600u, 30u, 120u, 2.10f, 2.65f,
        104.0f, 42.0f, 31.0f, 42.0f, 95.0f, 1u, 0.0f, 5u, 740.0f,
        1.28f, 1.32f, 1.24f, 0.22f, 52.0f, 0.30f, 2u,
        {0.15f, 0.15f, 0.16f}, {0.38f, 0.22f, 0.12f}, // Stamped steel + laminated walnut
        SoundId::ShotKastov762,
        84u, 60u, 76u, 58u
    },
    // 3: RAM-7 (5.56 Bullpup — 835 RPM aggressive TTK, realistic P90/Bullpup PBR chassis)
    {
        WarzoneWeaponId::Ram7, WeaponClass::AssaultRifle, WeaponFireMode::FullAuto,
        "RAM-7", "RAM7", "5.56 NATO", "weapons/p90_smg.glb", 0.66f, false, false, false,
        835u, 30u, 150u, 1.82f, 2.28f,
        78.0f, 30.0f, 23.0f, 30.0f, 76.0f, 1u, 0.0f, 4u, 810.0f,
        0.96f, 1.02f, 0.94f, 0.17f, 54.0f, 0.22f, 2u,
        {0.19f, 0.21f, 0.18f}, {0.14f, 0.15f, 0.13f}, // Olive-drab bullpup chassis
        SoundId::ShotRam7,
        66u, 85u, 64u, 70u
    },
    // 4: HRM-9 (Compact Meta PDW/SMG — 900 RPM close-quarters shredder, P90 PBR model)
    {
        WarzoneWeaponId::Hrm9, WeaponClass::Smg, WeaponFireMode::FullAuto,
        "HRM-9", "HRM9", "9MM PARA", "weapons/p90_smg.glb", 0.58f, false, true, false,
        900u, 30u, 150u, 1.48f, 1.92f,
        64.0f, 27.0f, 21.0f, 16.0f, 44.0f, 1u, 0.0f, 3u, 430.0f,
        0.74f, 0.72f, 0.68f, 0.12f, 58.0f, 0.16f, 3u,
        {0.17f, 0.18f, 0.20f}, {0.26f, 0.25f, 0.22f}, // Compact grey/fde tactical chassis
        SoundId::ShotHrm9,
        58u, 92u, 42u, 82u
    },
    // 5: LACHMANN SUB (Classic MP5 9mm — iconic HK slap inspect)
    {
        WarzoneWeaponId::LachmannSub, WeaponClass::Smg, WeaponFireMode::FullAuto,
        "LACHMANN SUB", "MP5", "9MM PARA", "weapons/smg.glb", 0.62f, false, true, false,
        800u, 30u, 150u, 1.58f, 2.02f,
        68.0f, 28.0f, 22.0f, 18.0f, 48.0f, 1u, 0.0f, 3u, 410.0f,
        0.78f, 0.76f, 0.72f, 0.13f, 58.0f, 0.17f, 3u,
        {0.13f, 0.14f, 0.16f}, {0.09f, 0.09f, 0.10f},
        SoundId::SmgShot,
        60u, 82u, 46u, 84u
    },
    // 6: STRIKER (.45 ACP Tactical SMG — hard-hitting controllable SMG)
    {
        WarzoneWeaponId::Striker, WeaponClass::Smg, WeaponFireMode::FullAuto,
        "STRIKER", "STRK", ".45 ACP", "weapons/smg.glb", 0.64f, false, true, false,
        640u, 30u, 120u, 1.68f, 2.12f,
        78.0f, 34.0f, 26.0f, 22.0f, 56.0f, 1u, 0.0f, 3u, 380.0f,
        0.84f, 0.80f, 0.80f, 0.14f, 56.0f, 0.20f, 3u,
        {0.18f, 0.19f, 0.21f}, {0.22f, 0.23f, 0.25f},
        SoundId::ShotStriker,
        70u, 66u, 55u, 80u
    },
    // 7: KATT-AMR (.50 BMG Heavy Bolt-Action Sniper — 1-shot headshot, Lv.6 pen, 6x optic, Scoped Bolt Rifle PBR)
    {
        WarzoneWeaponId::KattAmr, WeaponClass::Sniper, WeaponFireMode::BoltAction,
        "KATT-AMR", "KATT", ".50 BMG", "weapons/sniper.glb", 1.12f, false, false, true,
        38u, 5u, 30u, 2.85f, 3.45f,
        280.0f, 124.0f, 88.0f, 85.0f, 240.0f, 1u, 0.0f, 6u, 960.0f,
        2.15f, 2.35f, 2.40f, 0.42f, 20.0f, 0.36f, 1u,
        {0.20f, 0.21f, 0.19f}, {0.34f, 0.31f, 0.24f}, // Heavy fluted barrel + tan chassis
        SoundId::ShotKattAmr,
        100u, 16u, 100u, 42u
    },
    // 8: KAR98K (7.92mm Bolt-Action Marksman/Sniper — Poly Haven CC0 Scoped 7.62 Bolt Rifle)
    {
        WarzoneWeaponId::Kar98k, WeaponClass::Sniper, WeaponFireMode::BoltAction,
        "KAR98K", "KAR98", "7.92 MAUSER", "weapons/sniper.glb", 1.04f, false, false, true,
        55u, 5u, 35u, 2.35f, 2.95f,
        235.0f, 98.0f, 68.0f, 68.0f, 190.0f, 1u, 0.0f, 5u, 880.0f,
        1.75f, 1.85f, 1.80f, 0.32f, 28.0f, 0.32f, 1u,
        {0.17f, 0.18f, 0.20f}, {0.42f, 0.25f, 0.13f}, // Classic oiled walnut stock
        SoundId::ShotKar98k,
        94u, 26u, 90u, 62u
    },
    // 9: BRUEN MK9 (5.56 Heavy Suppressor Support Rifle — 60-round magazine, heavy sustained suppression)
    {
        WarzoneWeaponId::BruenMk9, WeaponClass::Lmg, WeaponFireMode::FullAuto,
        "BRUEN MK9", "BRUEN", "5.56 SAW", "weapons/ak_rifle.glb", 0.94f, false, false, false,
        750u, 60u, 240u, 2.95f, 3.65f,
        82.0f, 34.0f, 26.0f, 48.0f, 115.0f, 1u, 0.0f, 4u, 840.0f,
        1.08f, 1.04f, 1.02f, 0.18f, 48.0f, 0.26f, 2u,
        {0.15f, 0.16f, 0.17f}, {0.20f, 0.22f, 0.18f},
        SoundId::ShotBruenMk9,
        76u, 75u, 86u, 66u
    },
    // 10: LOCKWOOD 680 (12-Gauge Pump Shotgun — 8 pellets, devastating close-quarters burst)
    {
        WarzoneWeaponId::Lockwood680, WeaponClass::Shotgun, WeaponFireMode::PumpAction,
        "LOCKWOOD 680", "LW680", "12 GAUGE", "weapons/shotgun.glb", 0.88f, false, false, false,
        68u, 8u, 40u, 2.15f, 2.75f,
        36.0f, 26.0f, 19.0f, 8.0f, 22.0f, 8u, 3.4f, 3u, 385.0f,
        1.95f, 2.05f, 1.90f, 0.45f, 60.0f, 0.34f, 1u,
        {0.16f, 0.16f, 0.17f}, {0.14f, 0.14f, 0.15f},
        SoundId::ShotLockwood680,
        92u, 30u, 24u, 52u
    },
    // 11: RENETTI (9mm Tactical Service Pistol — fast ADS, lightning swap, backup finisher)
    {
        WarzoneWeaponId::Renetti, WeaponClass::Pistol, WeaponFireMode::SemiAuto,
        "RENETTI", "RNETI", "9MM PARA", "weapons/pistol.glb", 0.22f, false, true, false,
        480u, 15u, 75u, 1.28f, 1.65f,
        68.0f, 30.0f, 22.0f, 14.0f, 38.0f, 1u, 0.0f, 2u, 370.0f,
        0.65f, 0.72f, 0.60f, 0.12f, 62.0f, 0.15f, 3u,
        {0.16f, 0.17f, 0.19f}, {0.11f, 0.11f, 0.12f},
        SoundId::ShotRenetti,
        52u, 64u, 34u, 88u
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
