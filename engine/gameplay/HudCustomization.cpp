#include "engine/gameplay/HudCustomization.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace g68 {

namespace {

constexpr f32 kMinNormX = 0.035f;
constexpr f32 kMaxNormX = 0.965f;
constexpr f32 kMinNormY = 0.045f;
constexpr f32 kMaxNormY = 0.955f;
constexpr f32 kMinScale = 0.55f;
constexpr f32 kMaxScale = 1.65f;
constexpr f32 kMinOpacity = 0.20f;
constexpr f32 kMaxOpacity = 1.00f;

f32 snapCoord(f32 value, bool snapEnabled) noexcept {
    if (!snapEnabled) {
        return value;
    }
    constexpr f32 kGridStep = 0.01f; // 1% screen precision grid
    return std::round(value / kGridStep) * kGridStep;
}

} // namespace

const char* HudCustomizationConfig::widgetLabel(HudWidgetId id) noexcept {
    switch (id) {
        case HudWidgetId::LeftFire:     return "LEFT FIRE";
        case HudWidgetId::MoveJoystick: return "MOVE JOYSTICK";
        case HudWidgetId::Inspect:      return "WEAPON INSPECT";
        case HudWidgetId::Backpack:     return "BACKPACK / ARMORY";
        case HudWidgetId::Ping:         return "PING / MARKER";
        case HudWidgetId::WeaponDock:   return "WEAPON & AMMO DOCK";
        case HudWidgetId::Reload:       return "RELOAD";
        case HudWidgetId::ArmorPlate:   return "ARMOR PLATE";
        case HudWidgetId::RightFire:    return "RIGHT FIRE";
        case HudWidgetId::AdsScope:     return "ADS / SCOPE";
        case HudWidgetId::Scorestreak:  return "UAV / TAC BOOST";
        case HudWidgetId::Jump:         return "JUMP / MANTLE";
        case HudWidgetId::Crouch:       return "CROUCH / SLIDE";
        case HudWidgetId::MenuButton:   return "MENU / SETTINGS";
        case HudWidgetId::Minimap:      return "TACTICAL MINIMAP";
        case HudWidgetId::SquadPanel:   return "SQUAD & STATS";
        case HudWidgetId::Compass:      return "TOP COMPASS";
        default:                        return "HUD ELEMENT";
    }
}

const char* HudCustomizationConfig::presetLabel(HudPresetId preset) noexcept {
    switch (preset) {
        case HudPresetId::WarzoneMobileDefault: return "WZM 2-FINGER";
        case HudPresetId::FourFingerClaw:       return "4-FINGER CLAW";
        case HudPresetId::CompactEdge:          return "COMPACT EDGE";
        default:                                return "WZM 2-FINGER";
    }
}

bool HudCustomizationConfig::widgetCanHide(HudWidgetId id) noexcept {
    // Keep core Menu button and WeaponDock always accessible so players cannot soft-lock themselves
    return id != HudWidgetId::MenuButton && id != HudWidgetId::WeaponDock;
}

HudCustomizationConfig HudCustomizationConfig::makePreset(HudPresetId preset) noexcept {
    HudCustomizationConfig cfg;
    cfg.activePreset = preset;
    cfg.snapToGrid = true;
    cfg.showTouchOnDesktop = true;

    auto setW = [&](HudWidgetId id, f32 x, f32 y, f32 sc, f32 op, bool vis = true) {
        cfg.widgets[static_cast<size_t>(id)] = {x, y, sc, op, vis};
    };

    // -------------------------------------------------------------------------
    // Preset 0: 100% Exact Warzone Mobile Screenshot Default Layout
    // (Calibrated directly against the uploaded reference proportions)
    // -------------------------------------------------------------------------
    setW(HudWidgetId::SquadPanel,   0.135f, 0.145f, 1.00f, 0.94f); // Top-left stats + 3 squad bars
    setW(HudWidgetId::Compass,      0.495f, 0.042f, 1.00f, 0.94f); // Top-center scrolling compass
    setW(HudWidgetId::MenuButton,   0.782f, 0.048f, 1.00f, 0.90f); // Frosted hamburger circle left of minimap
    setW(HudWidgetId::Minimap,      0.880f, 0.175f, 1.00f, 0.94f); // Top-right square minimap + gas timer

    // Left-side touch controls (Left Fire, Virtual Joystick, Inspect, Backpack/Armory)
    setW(HudWidgetId::LeftFire,     0.075f, 0.565f, 1.00f, 0.88f);
    setW(HudWidgetId::MoveJoystick, 0.155f, 0.745f, 1.00f, 0.78f);
    setW(HudWidgetId::Inspect,      0.068f, 0.835f, 1.00f, 0.88f);
    setW(HudWidgetId::Backpack,     0.068f, 0.945f, 1.00f, 0.90f);

    // Bottom-center unified Warzone Mobile dock (Ping + Equip + Weapon Cards + Ammo + Reload + Plate)
    setW(HudWidgetId::Ping,         0.282f, 0.945f, 0.96f, 0.90f);
    setW(HudWidgetId::WeaponDock,   0.488f, 0.918f, 1.00f, 0.94f);
    setW(HudWidgetId::Reload,       0.668f, 0.922f, 0.98f, 0.90f);
    setW(HudWidgetId::ArmorPlate,   0.718f, 0.942f, 0.92f, 0.90f);

    // Right-side touch controls (ADS, Right Fire, UAV/Scorestreak, Jump, Crouch/Slide)
    setW(HudWidgetId::AdsScope,     0.854f, 0.525f, 1.08f, 0.90f);
    setW(HudWidgetId::RightFire,    0.838f, 0.742f, 1.10f, 0.90f);
    setW(HudWidgetId::Scorestreak,  0.926f, 0.488f, 0.96f, 0.86f);
    setW(HudWidgetId::Jump,         0.926f, 0.752f, 0.98f, 0.90f);
    setW(HudWidgetId::Crouch,       0.926f, 0.892f, 0.98f, 0.90f);

    if (preset == HudPresetId::FourFingerClaw) {
        // Competitive 4-Finger Claw layout:
        // Left Index = Top-Left Fire, Right Index = Top-Right ADS + Jump + Crouch
        setW(HudWidgetId::SquadPanel,   0.235f, 0.145f, 0.88f, 0.86f);
        setW(HudWidgetId::LeftFire,     0.088f, 0.245f, 1.24f, 0.92f);
        setW(HudWidgetId::MoveJoystick, 0.135f, 0.755f, 1.00f, 0.76f);
        setW(HudWidgetId::Inspect,      0.062f, 0.840f, 0.90f, 0.84f);
        setW(HudWidgetId::Backpack,     0.062f, 0.942f, 0.92f, 0.88f);

        setW(HudWidgetId::AdsScope,     0.915f, 0.435f, 1.18f, 0.92f);
        setW(HudWidgetId::Jump,         0.842f, 0.435f, 1.06f, 0.90f);
        setW(HudWidgetId::Crouch,       0.915f, 0.625f, 1.06f, 0.90f);
        setW(HudWidgetId::RightFire,    0.835f, 0.765f, 1.04f, 0.86f);
        setW(HudWidgetId::Reload,       0.915f, 0.805f, 1.00f, 0.90f);
        setW(HudWidgetId::ArmorPlate,   0.755f, 0.922f, 0.94f, 0.90f);
        setW(HudWidgetId::Scorestreak,  0.768f, 0.560f, 0.88f, 0.84f);
    } else if (preset == HudPresetId::CompactEdge) {
        // Tighter perimeter grouping for compact displays with maximum center visibility
        setW(HudWidgetId::SquadPanel,   0.125f, 0.135f, 0.86f, 0.84f);
        setW(HudWidgetId::Minimap,      0.892f, 0.160f, 0.88f, 0.88f);
        setW(HudWidgetId::MenuButton,   0.804f, 0.048f, 0.92f, 0.86f);
        setW(HudWidgetId::LeftFire,     0.066f, 0.585f, 0.92f, 0.82f);
        setW(HudWidgetId::MoveJoystick, 0.145f, 0.770f, 0.92f, 0.70f);
        setW(HudWidgetId::Inspect,      0.060f, 0.845f, 0.86f, 0.82f);
        setW(HudWidgetId::Backpack,     0.060f, 0.945f, 0.88f, 0.84f);
        setW(HudWidgetId::WeaponDock,   0.488f, 0.926f, 0.92f, 0.90f);
        setW(HudWidgetId::Ping,         0.296f, 0.945f, 0.88f, 0.84f);
        setW(HudWidgetId::Reload,       0.658f, 0.926f, 0.90f, 0.86f);
        setW(HudWidgetId::ArmorPlate,   0.706f, 0.944f, 0.86f, 0.86f);
        setW(HudWidgetId::AdsScope,     0.862f, 0.560f, 0.96f, 0.84f);
        setW(HudWidgetId::RightFire,    0.848f, 0.765f, 1.00f, 0.86f);
        setW(HudWidgetId::Scorestreak,  0.935f, 0.520f, 0.86f, 0.80f);
        setW(HudWidgetId::Jump,         0.935f, 0.770f, 0.90f, 0.84f);
        setW(HudWidgetId::Crouch,       0.935f, 0.900f, 0.90f, 0.84f);
    }

    cfg.clampAll();
    return cfg;
}

void HudCustomizationConfig::clampAll() noexcept {
    if (static_cast<u8>(activePreset) >= static_cast<u8>(HudPresetId::Count)) {
        activePreset = HudPresetId::WarzoneMobileDefault;
    }
    for (u32 i = 0; i < kHudWidgetCount; ++i) {
        HudWidgetConfig& w = widgets[i];
        w.posX = std::clamp(w.posX, kMinNormX, kMaxNormX);
        w.posY = std::clamp(w.posY, kMinNormY, kMaxNormY);
        w.scale = std::clamp(w.scale, kMinScale, kMaxScale);
        w.opacity = std::clamp(w.opacity, kMinOpacity, kMaxOpacity);
        if (!widgetCanHide(static_cast<HudWidgetId>(i))) {
            w.visible = true;
        }
    }
}

void HudCustomizationConfig::applyPreset(HudPresetId preset) noexcept {
    const bool keepSnap = snapToGrid;
    const bool keepDesktopTouch = showTouchOnDesktop;
    *this = makePreset(preset);
    snapToGrid = keepSnap;
    showTouchOnDesktop = keepDesktopTouch;
}

void HudCustomizationConfig::setWidgetPosition(HudWidgetId id, f32 normX, f32 normY) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    widgets[idx].posX = std::clamp(snapCoord(normX, snapToGrid), kMinNormX, kMaxNormX);
    widgets[idx].posY = std::clamp(snapCoord(normY, snapToGrid), kMinNormY, kMaxNormY);
}

void HudCustomizationConfig::adjustWidgetScale(HudWidgetId id, f32 delta) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    setWidgetScale(id, widgets[idx].scale + delta);
}

void HudCustomizationConfig::setWidgetScale(HudWidgetId id, f32 scale) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    widgets[idx].scale = std::clamp(std::round(scale * 20.0f) / 20.0f, kMinScale, kMaxScale);
}

void HudCustomizationConfig::adjustWidgetOpacity(HudWidgetId id, f32 delta) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    setWidgetOpacity(id, widgets[idx].opacity + delta);
}

void HudCustomizationConfig::setWidgetOpacity(HudWidgetId id, f32 opacity) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    widgets[idx].opacity = std::clamp(std::round(opacity * 20.0f) / 20.0f, kMinOpacity, kMaxOpacity);
}

void HudCustomizationConfig::toggleWidgetVisible(HudWidgetId id) noexcept {
    const u32 idx = static_cast<u32>(id);
    if (idx >= kHudWidgetCount) return;
    if (!widgetCanHide(id)) {
        widgets[idx].visible = true;
        return;
    }
    widgets[idx].visible = !widgets[idx].visible;
}

std::vector<u8> HudCustomizationConfig::serialize() const {
    char buf[2048];
    int offset = std::snprintf(
        buf, sizeof(buf),
        "G68HUD %u %u %u %u\n",
        kFormatVersion,
        static_cast<u32>(activePreset),
        snapToGrid ? 1u : 0u,
        showTouchOnDesktop ? 1u : 0u);
    if (offset < 0) {
        return {};
    }
    for (u32 i = 0; i < kHudWidgetCount; ++i) {
        const HudWidgetConfig& w = widgets[i];
        const int written = std::snprintf(
            buf + offset,
            sizeof(buf) - static_cast<size_t>(offset),
            "W %u %.4f %.4f %.3f %.3f %u\n",
            i,
            static_cast<double>(w.posX),
            static_cast<double>(w.posY),
            static_cast<double>(w.scale),
            static_cast<double>(w.opacity),
            w.visible ? 1u : 0u);
        if (written <= 0 || static_cast<size_t>(offset + written) >= sizeof(buf)) {
            break;
        }
        offset += written;
    }
    const auto* raw = reinterpret_cast<const u8*>(buf);
    return std::vector<u8>(raw, raw + offset);
}

bool HudCustomizationConfig::deserialize(const u8* data, size_t size) noexcept {
    if (!data || size < 8u || size > 16384u) {
        return false;
    }
    // Parse line-by-line safely without heap allocation
    const char* cur = reinterpret_cast<const char*>(data);
    const char* end = cur + size;

    auto readLine = [&](char* out, size_t outCap) -> bool {
        if (cur >= end) return false;
        size_t len = 0;
        while (cur < end && *cur != '\n') {
            if (*cur != '\r' && len + 1 < outCap) {
                out[len++] = *cur;
            }
            ++cur;
        }
        if (cur < end && *cur == '\n') {
            ++cur;
        }
        out[len] = '\0';
        return true;
    };

    char line[160];
    if (!readLine(line, sizeof(line))) {
        return false;
    }
    u32 ver = 0;
    u32 preset = 0;
    u32 snap = 1;
    u32 showDesk = 0;
    if (std::sscanf(line, "G68HUD %u %u %u %u", &ver, &preset, &snap, &showDesk) < 3 || ver != kFormatVersion) {
        return false;
    }

    HudCustomizationConfig loaded = makePreset(
        (preset < static_cast<u32>(HudPresetId::Count))
            ? static_cast<HudPresetId>(preset)
            : HudPresetId::WarzoneMobileDefault);
    loaded.snapToGrid = (snap != 0u);
    loaded.showTouchOnDesktop = (showDesk != 0u);

    u32 parsedWidgets = 0;
    while (readLine(line, sizeof(line))) {
        if (line[0] != 'W') continue;
        u32 idx = 0;
        float px = 0.5f, py = 0.5f, sc = 1.0f, op = 0.9f;
        u32 vis = 1u;
        if (std::sscanf(line, "W %u %f %f %f %f %u", &idx, &px, &py, &sc, &op, &vis) == 6 &&
            idx < kHudWidgetCount) {
            loaded.widgets[idx] = {px, py, sc, op, vis != 0u};
            ++parsedWidgets;
        }
    }

    if (parsedWidgets == 0u) {
        return false;
    }
    loaded.clampAll();
    *this = loaded;
    return true;
}

} // namespace g68
