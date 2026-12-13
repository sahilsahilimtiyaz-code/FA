#pragma once

#include "engine/core/Types.hpp"
#include <array>
#include <cstddef>
#include <vector>

namespace g68 {

// Every independently customizable HUD control & widget matching the Warzone Mobile HUD layout.
enum class HudWidgetId : u8 {
    LeftFire = 0,       // Mid-left hip-fire circular bullet button
    MoveJoystick = 1,   // Lower-left virtual movement thumbstick
    Inspect = 2,        // Lower-left weapon inspect (gun + eye) circle
    Backpack = 3,       // Bottom-left tactical backpack / Armory button
    Ping = 4,           // Bottom-center-left map pin / ping button
    WeaponDock = 5,     // Bottom-center equipment, dual weapon cards, ammo & HP/armor strip
    Reload = 6,         // Bottom-center circular reload button
    ArmorPlate = 7,     // Bottom-center circular apply-plate button
    RightFire = 8,      // Lower-inner right primary fire circular bullet button
    AdsScope = 9,       // Upper-inner right large ADS / crosshair circle
    Scorestreak = 10,   // Upper-far-right UAV / tactical boost circle
    Jump = 11,          // Mid-far-right jump / mantle circle
    Crouch = 12,        // Bottom-far-right crouch / slide / prone circle
    MenuButton = 13,    // Top-right frosted hamburger menu (Settings / Pause) circle
    Minimap = 14,       // Top-right square tactical minimap + gas phase timer
    SquadPanel = 15,    // Top-left match counters + 3-player squad status roster
    Compass = 16,       // Top-center horizontal scrolling compass bar
    Count = 17
};

static constexpr u32 kHudWidgetCount = static_cast<u32>(HudWidgetId::Count);

enum class HudPresetId : u8 {
    WarzoneMobileDefault = 0, // 100% exact match to reference WZM 2-finger layout
    FourFingerClaw = 1,       // Top-left Fire, top-right ADS/Jump/Crouch pro claw layout
    CompactEdge = 2,          // Tighter lower-perimeter grouping for smaller phone screens
    Count = 3
};

// Normalized placement & visual customization for a single HUD widget.
// posX / posY represent the widget's center in normalized screen coordinates [0.02..0.98].
struct HudWidgetConfig {
    f32 posX = 0.5f;
    f32 posY = 0.5f;
    f32 scale = 1.0f;    // Clamped [0.55..1.65]
    f32 opacity = 0.90f; // Clamped [0.20..1.00]
    bool visible = true;
};

struct HudCustomizationConfig {
    static constexpr u32 kFormatVersion = 1u;

    HudPresetId activePreset = HudPresetId::WarzoneMobileDefault;
    bool snapToGrid = true;
    bool showTouchOnDesktop = true;  // Shows full WZM controllers HUD on desktop too (toggleable in Settings)
    std::array<HudWidgetConfig, kHudWidgetCount> widgets{};

    static HudCustomizationConfig makePreset(HudPresetId preset) noexcept;
    static const char* widgetLabel(HudWidgetId id) noexcept;
    static const char* presetLabel(HudPresetId preset) noexcept;
    static bool widgetCanHide(HudWidgetId id) noexcept;

    void clampAll() noexcept;
    void applyPreset(HudPresetId preset) noexcept;
    void setWidgetPosition(HudWidgetId id, f32 normX, f32 normY) noexcept;
    void adjustWidgetScale(HudWidgetId id, f32 delta) noexcept;
    void setWidgetScale(HudWidgetId id, f32 scale) noexcept;
    void adjustWidgetOpacity(HudWidgetId id, f32 delta) noexcept;
    void setWidgetOpacity(HudWidgetId id, f32 opacity) noexcept;
    void toggleWidgetVisible(HudWidgetId id) noexcept;

    // Compact, human-readable ASCII key-value serialization for PlatformServices cache storage
    std::vector<u8> serialize() const;
    bool deserialize(const u8* data, size_t size) noexcept;
};

} // namespace g68
