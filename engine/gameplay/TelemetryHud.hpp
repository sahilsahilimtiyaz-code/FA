#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/InputState.hpp"
#include "engine/core/LinearArena.hpp"
#include "engine/assets/MapLoader.hpp"
#include "engine/gameplay/BotSystem.hpp"
#include "engine/gameplay/BattleRoyaleSystem.hpp"
#include "engine/gameplay/DamageIndicator.hpp"
#include "engine/gameplay/FiringRangeSystem.hpp"
#include "engine/gameplay/HudCustomization.hpp"
#include "engine/gameplay/WarzoneArsenal.hpp"
#include "engine/renderer/QualityProfile.hpp"
#include <glm/glm.hpp>
#include <vector>

namespace g68 {

enum class AppScreen : u8 {
    Loading = 0,
    Lobby = 1,
    MapSelect = 2,
    Playing = 3,
};

struct HudVertex {
    glm::vec2 posPx;
    glm::vec2 uv;
    glm::vec4 color;
};

struct HudRect {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;

    constexpr bool contains(f32 px, f32 py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }

    constexpr f32 centerX() const noexcept { return x + w * 0.5f; }
    constexpr f32 centerY() const noexcept { return y + h * 0.5f; }
};

struct HudLayout {
    f32 screenWidth = 1280.0f;
    f32 screenHeight = 720.0f;
    f32 uiScale = 1.0f;
    f32 textScale = 1.6f;
    f32 margin = 20.0f;

    // All 17 customizable Warzone Mobile HUD widget bounding boxes
    HudRect widgetRects[kHudWidgetCount]{};

    // Named gameplay hitboxes synced 1:1 with widgetRects
    HudRect telemetryPill{};
    HudRect telemetryPanel{};
    HudRect leftFireBtn{};
    HudRect fireBtn{};
    HudRect adsBtn{};
    HudRect jumpBtn{};
    HudRect slideBtn{};
    HudRect reloadBtn{};
    HudRect swapBtn{};
    HudRect inspectBtn{};
    HudRect plateBtn{};
    HudRect fragBtn{};
    HudRect smokeBtn{};
    HudRect flashBtn{};
    HudRect proneBtn{};
    HudRect pingBtn{};
    HudRect scorestreakBtn{};
    HudRect moveStickRect{};
    HudRect minimapRect{};
    HudRect squadPanelRect{};
    HudRect compassRect{};
    HudRect weaponDockRect{};
    HudRect qualityBtn{};     // Top-right frosted Hamburger Menu (≡) / Settings button

    // Warzone Mobile quick Armory (Backpack) & Dual Weapon Slot Dock hitboxes
    HudRect hudArmoryBtn{};
    HudRect hudSlot0Btn{};
    HudRect hudSlot1Btn{};

    // Interactive Graphics, Combat & HUD Settings modal layout
    static constexpr u32 kSettingsRowCount = 12;
    HudRect settingsModal{};
    HudRect settingsCloseBtn{};
    HudRect settingsRows[kSettingsRowCount]{};
    HudRect settingsLobbyBtn{};

    // Interactive 12-Gun Warzone Mobile Armory / Loadout modal layout
    static constexpr u32 kArmoryClassTabCount = 7; // ALL, AR, SMG, SNP, LMG, SG, HG
    HudRect armoryModal{};
    HudRect armoryCloseBtn{};
    HudRect armorySlotTabs[2]{};
    HudRect armoryClassTabs[kArmoryClassTabCount]{};
    HudRect armoryCards[kWarzoneArsenalCount]{};

    // Interactive Warzone Mobile HUD Customizer floating inspector toolbar
    HudRect hudEditorPanel{};
    HudRect hudEditorScaleMinus{};
    HudRect hudEditorScaleTrack{};
    HudRect hudEditorScalePlus{};
    HudRect hudEditorAlphaMinus{};
    HudRect hudEditorAlphaTrack{};
    HudRect hudEditorAlphaPlus{};
    HudRect hudEditorVisBtn{};
    HudRect hudEditorGridBtn{};
    HudRect hudEditorPresetBtns[static_cast<u32>(HudPresetId::Count)]{};
    HudRect hudEditorResetBtn{};
    HudRect hudEditorCancelBtn{};
    HudRect hudEditorSaveBtn{};

    // Frontend Lobby & Select Map hitboxes (shared between render & touch/mouse hit-test)
    HudRect lobbyWeaponBtn{};
    HudRect lobbyArmoryBtn{};
    HudRect lobbyPerkBtn{};
    HudRect lobbyRangeBtn{};
    HudRect lobbySelectMapBtn{};
    HudRect lobbyStartBtn{};
    HudRect mapCards[kGameMapCount]{};
    HudRect mapBackBtn{};
    HudRect mapStartBtn{};

    // Delta Force Firing Range interactive control buttons (positioned cleanly below Warzone compass)
    HudRect rangeArmorBtn{};
    HudRect rangeMoveBtn{};
    HudRect rangeDrillBtn{};
    HudRect rangeResetBtn{};
};

struct FloatingXpPopup {
    char text[32] = {};
    f32 timer = 0.0f;
    f32 duration = 1.25f;
    bool active = false;
};

struct TelemetrySnapshot {
    AppScreen screen = AppScreen::Playing;
    f32 loadProgress = 1.0f;
    const char* loadStageText = "READY";
    bool loadReady = true;
    GameMapId selectedMapId = GameMapId::ArborValeBr;
    GameMapId loadedMapId = GameMapId::ArborValeBr;
    const char* primaryWeaponName = "M5K SMG";
    const char* secondaryWeaponName = "P50 PISTOL";
    WarzoneWeaponId primaryWeaponId = WarzoneWeaponId::M5kSmg;
    WarzoneWeaponId secondaryWeaponId = WarzoneWeaponId::P50Heavy;
    u32 primaryMagAmmo = 30;
    u32 primaryReserveAmmo = 150;
    u32 secondaryMagAmmo = 30;
    u32 secondaryReserveAmmo = 150;
    i32 frontendFlashBtn = -1;
    f32 frontendFlashTimer = 0.0f;

    f32 fps = 0.0f;
    f32 frameTimeMs = 0.0f;
    u32 drawCalls = 0;
    u32 culledObjects = 0;
    u32 hlodSwappedClusters = 0;
    u32 totalObjects = 0;
    f32 resolutionScale = 1.0f;
    const char* qualityName = "Ultra_Flagship_120FPS";
    const char* gpuName = "Unknown GPU";
    u32 physicsBodies = 0;
    f32 lastHitDist = 0.0f;
    const char* audioStatus = "OFF";
    const char* mapName = "URBAN_DISTRICT_3LANE";
    const char* weaponName = "M5K SMG";
    u32 weaponSlot = 0; // Active loadout slot: 0 = Primary, 1 = Secondary
    u32 magAmmo = 30;
    u32 magCapacity = 30;
    u32 reserveAmmo = 150;
    f32 reloadProgress = 0.0f;
    bool reloading = false;
    f32 fireFlash = 0.0f;
    f32 reloadFlash = 0.0f;
    f32 swapFlash = 0.0f;
    f32 inspectFlash = 0.0f;
    f32 qualityFlash = 0.0f;
    bool inspecting = false;
    f32 adsBlend = 0.0f;
    f32 sniperScopeBlend = 0.0f;
    f32 moveSpeedNorm = 0.0f;
    f32 recoilBloom = 0.0f;
    bool isCrouchingOrSliding = false;
    bool isTacSprinting = false;
    bool isProne = false;
    bool isDiving = false;
    bool isMantling = false;
    f32 tacSprintStamina = 1.0f;
    bool isPlating = false;
    f32 plateProgress = 0.0f;
    u32 armorPlatesReserve = 2;
    u32 fragCount = 2;
    u32 smokeCount = 1;
    u32 flashCount = 1;
    f32 fragFlash = 0.0f;
    f32 plateFlash = 0.0f;
    f32 pingFlash = 0.0f;
    f32 uavFlash = 0.0f;
    bool uavSweepActive = false;
    u32 playerCash = 16550;
    bool astcActive = false;
    bool isAndroid = false;
    bool telemetryExpanded = false;

    // Phase 3 Combat HUD state
    f32 playerHealth = 100.0f;
    f32 playerMaxHealth = 100.0f;
    u32 playerKills = 0;
    u32 aliveBots = 0;
    u32 totalBots = 0;
    f32 hitMarkerAlpha = 0.0f;
    bool hitMarkerCritical = false; // Headshot or lethal kill -> double-tick
    bool hitMarkerLethal = false;
    bool hitMarkerArmorBreak = false; // Blue X + shattered shield icon
    const FloatingXpPopup* xpPopups = nullptr;
    u32 xpPopupCount = 0;
    const KillFeedEntry* killFeed = nullptr;
    u32 killFeedCount = 0;
    f32 timeSec = 0.0f;

    // Warzone Directional Armor Damage Indicator & Tempered Perk HUD state
    const DamageIndicatorArc* damageArcs = nullptr;
    u32 damageArcCount = 0;
    glm::vec2 playerFwdXZ{0.0f, -1.0f};
    glm::vec2 playerRightXZ{1.0f, 0.0f};
    bool temperedPerkEnabled = false;
    DamageIndicatorMode damageIndicatorMode = DamageIndicatorMode::WarzoneColor;
    f32 armorBrokenBannerAlpha = 0.0f;
    const char* hudToastText = nullptr;
    f32 hudToastAlpha = 0.0f;

    // Interactive Graphics Settings modal state
    bool settingsOpen = false;
    GraphicsQualityProfile qualityProfile{};
    i32 settingsFlashRow = -1;
    f32 settingsFlashTimer = 0.0f;

    // Interactive 12-Gun Warzone Mobile Armory modal state
    bool armoryOpen = false;
    u32 armoryTargetSlot = 0;  // 0 = Primary, 1 = Secondary
    u32 armoryClassFilter = 0; // 0 = ALL, 1..6 = WeaponClass + 1
    i32 armoryFlashWeapon = -1;
    f32 armoryFlashTimer = 0.0f;

    // Interactive Warzone Mobile HUD Customizer state
    const HudCustomizationConfig* hudConfig = nullptr;
    bool hudEditorOpen = false;
    HudWidgetId hudEditorSelected = HudWidgetId::RightFire;
    bool hudEditorDragging = false;

    // Arbor Vale Battle Royale state (Minimap, Safe Zone, Armor, POI Banner, Contracts)
    BrHudState br{};

    // Delta Force Black Site Firing Range state & projected floating damage numbers
    bool firingRangeActive = false;
    RangeTelemetry range{};
    const RangeHitPopup* rangePopups = nullptr;
    u32 rangePopupCount = 0;
    glm::mat4 viewProj{1.0f};
};

class TelemetryHud {
public:
    static constexpr u32 kAtlasWidth = 128;
    static constexpr u32 kAtlasHeight = 64;
    static constexpr size_t kMaxQuads = 6144;

    // Single source of truth for HUD panels and virtual touch button rects in logical coordinates
    static HudLayout computeLayout(f32 width, f32 height,
                                   const HudCustomizationConfig* customCfg = nullptr) noexcept;

    void init();

    // Generates a 128x64 R8_UNORM bitmap font atlas (ASCII 32..95, 8x8 cells).
    std::vector<u8> buildFontAtlasPixels() const;

    // Builds quads & indices for the current frame with zero heap allocations.
    void buildFrame(const TelemetrySnapshot& stats, const InputState& input) noexcept;

    const HudVertex* vertices() const noexcept { return m_vertices.data(); }
    u32 vertexCount() const noexcept { return static_cast<u32>(m_vertices.size()); }
    const u16* indices() const noexcept { return m_indices.data(); }
    u32 indexCount() const noexcept { return static_cast<u32>(m_indices.size()); }

private:
    void pushSolidRect(f32 x, f32 y, f32 w, f32 h, glm::vec4 color) noexcept;
    void pushRotatedRect(f32 cx, f32 cy, f32 length, f32 thickness, f32 angleRad, glm::vec4 color) noexcept;
    void pushRectOutline(f32 x, f32 y, f32 w, f32 h, f32 thickness, glm::vec4 color) noexcept;
    void pushDisc(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept;
    void pushRing(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept;
    void pushRadialGlow(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept;
    void pushText(f32 x, f32 y, f32 scale, glm::vec4 color, const char* text) noexcept;

    void pushFrostedCircleButton(f32 cx, f32 cy, f32 radius, f32 opacity,
                                 bool active, f32 flash, glm::vec3 accent) noexcept;
    void drawBulletIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawScopeReticleIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawUavPlaneIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawJumpOperatorIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawCrouchOperatorIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawReloadBulletsIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawArmorPlateIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawInspectIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawBackpackIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawMapPinIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawHamburgerIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept;
    void drawTacticalCanisterIcon(f32 cx, f32 cy, f32 s, glm::vec4 col) noexcept;
    void drawLethalGrenadeIcon(f32 cx, f32 cy, f32 s, glm::vec4 col) noexcept;
    void drawWeaponSilhouette(f32 x, f32 y, f32 w, f32 h, WeaponClass cls, glm::vec4 col) noexcept;

    FixedFrameBuffer<HudVertex> m_vertices;
    FixedFrameBuffer<u16> m_indices;
};

} // namespace g68
