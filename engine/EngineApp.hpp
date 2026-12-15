#pragma once

#include "engine/core/InputState.hpp"
#include "engine/core/PlatformServices.hpp"
#include "engine/assets/MapLoader.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/gameplay/FpsController.hpp"
#include "engine/gameplay/WeaponViewmodel.hpp"
#include "engine/gameplay/BotSystem.hpp"
#include "engine/gameplay/BattleRoyaleSystem.hpp"
#include "engine/gameplay/DamageIndicator.hpp"
#include "engine/gameplay/FiringRangeSystem.hpp"
#include "engine/gameplay/TelemetryHud.hpp"
#include "engine/renderer/ForwardRenderer.hpp"
#include <memory>

namespace g68 {

class EngineApp {
public:
    bool init(const PlatformServices& platform, bool preferDiscreteGpu, bool preferFifo, bool isAndroid);
    void shutdown(const PlatformServices& platform);
    void onResize(Extent2D extent);
    void onPause();
    void onResume();
    void tick(f32 dt, InputState& input);
    void setAdpfThermalHeadroom(f32 headroom) noexcept;

    Extent2D logicalExtent() const noexcept { return m_renderer.logicalExtent(); }
    u32 targetFrameRate() const noexcept { return m_renderer.qualityProfile().targetFrameRate; }
    AppScreen screen() const noexcept { return m_screen; }
    bool isSettingsOpen() const noexcept { return m_settingsOpen; }
    bool isArmoryOpen() const noexcept { return m_armoryOpen; }
    bool isHudEditorOpen() const noexcept { return m_hudEditorOpen; }
    const HudCustomizationConfig& hudConfig() const noexcept { return m_hudConfig; }
    bool isUiInteractive() const noexcept {
        return m_settingsOpen || m_armoryOpen || m_hudEditorOpen || m_screen != AppScreen::Playing;
    }
    bool isFiringRangeActive() const noexcept { return m_range.isEnabled() && m_screen == AppScreen::Playing; }

private:
    void beginAsyncLoad(GameMapId mapId, AppScreen targetScreen);
    void stepLoadingStage(f32 dt);
    void resetMatchForCurrentMap();
    void computeLobbyCamera(glm::vec3& outPos, glm::vec3& outTarget) const noexcept;
    void handleArmoryTap(f32 tx, f32 ty, f32 screenW, f32 screenH);
    void openHudEditor();
    void saveHudConfig() const;
    void handleHudEditorInput(const InputState& input);

    const PlatformServices* m_platform = nullptr;
    MapManifest m_manifest{};
    FpsController m_fps;
    WeaponViewmodel m_viewmodel;
    PhysicsWorld m_physics;
    BotSystem m_bots;
    BattleRoyaleSystem m_br;
    FiringRangeSystem m_range;
    AudioEngine m_audio;
    TelemetryHud m_hud;
    ForwardRenderer m_renderer;

    AppScreen m_screen = AppScreen::Loading;
    AppScreen m_loadingTargetScreen = AppScreen::Lobby;
    GameMapId m_selectedMapId = GameMapId::ArborValeBr;
    GameMapId m_loadedMapId = GameMapId::ArborValeBr;
    GameMapId m_pendingMapId = GameMapId::ArborValeBr;
    u32 m_loadStage = 0;
    u32 m_loadWeaponCursor = 0;
    i32 m_pendingLightmapIdx = -1;
    f32 m_loadTargetProgress = 0.08f;
    f32 m_loadVisualProgress = 0.04f;
    const char* m_loadStageText = "INITIALIZING ENGINE CORE...";
    bool m_loadReady = false;
    f32 m_loadReadyHoldTimer = 0.0f;
    std::unique_ptr<LoadedSceneData> m_pendingScene;

    char m_primaryWeaponName[24] = "M5K SMG";
    char m_secondaryWeaponName[24] = "P50 PISTOL";
    i32 m_frontendFlashBtn = -1;
    f32 m_frontendFlashTimer = 0.0f;

    bool m_isAndroid = false;
    bool m_initialized = false;
    bool m_telemetryExpanded = false;
    bool m_settingsOpen = false;
    i32 m_settingsFlashRow = -1;
    f32 m_settingsFlashTimer = 0.0f;

    bool m_armoryOpen = false;
    u32 m_armoryTargetSlot = 0;
    u32 m_armoryClassFilter = 0;
    i32 m_armoryFlashWeapon = -1;
    f32 m_armoryFlashTimer = 0.0f;

    // 100% Customizable Warzone Mobile HUD state & persistence
    HudCustomizationConfig m_hudConfig = HudCustomizationConfig::makePreset(HudPresetId::WarzoneMobileDefault);
    HudCustomizationConfig m_hudEditBackup = HudCustomizationConfig::makePreset(HudPresetId::WarzoneMobileDefault);
    bool m_hudEditorOpen = false;
    HudWidgetId m_hudEditorSelected = HudWidgetId::RightFire;
    bool m_hudEditorDragging = false;
    i32 m_hudEditorDragSlider = -1; // -1 none, 0 scale track, 1 opacity track
    glm::vec2 m_hudDragOffsetPx{0.0f, 0.0f};
    u32 m_playerCash = 16550;
    f32 m_pingFlash = 0.0f;
    f32 m_uavFlash = 0.0f;
    f32 m_uavSweepTimer = 0.0f;

    GraphicsQualityProfile m_unthrottledProfile{};
    u32 m_thermalThrottleLevel = 0;

    // Player combat survival state (100 HP + 150 Armor [3x50 plates], 4.5s regen delay, BR match reset)
    static constexpr f32 kPlayerMaxHp = 100.0f;
    static constexpr f32 kPlayerMaxArmor = 150.0f;
    static constexpr u32 kMaxReservePlates = 5;
    static constexpr f32 kRegenDelaySec = 4.5f;
    f32 m_playerHealth = kPlayerMaxHp;
    f32 m_playerArmor = 100.0f;
    u32 m_armorPlatesReserve = 2;
    u32 m_fragCount = 2;
    u32 m_smokeCount = 1;
    u32 m_flashCount = 1;
    f32 m_flashbangBlind = 0.0f;
    f32 m_fragFlash = 0.0f;
    f32 m_plateFlash = 0.0f;
    f32 m_timeSinceLastHit = 10.0f;
    f32 m_playerRespawnTimer = 0.0f;
    f32 m_victoryResetTimer = 0.0f;
    f32 m_damageVignettePulse = 0.0f;
    f32 m_damageVignetteAngle = 0.0f;
    DamageIndicatorPool m_damageIndicators;
    FixedFrameBuffer<ProjectileHitEvent> m_projHits;
    FixedFrameBuffer<GrenadeExplosionEvent> m_grenEvents;
    bool m_temperedPerkEnabled = false;
    DamageIndicatorMode m_damageIndicatorMode = DamageIndicatorMode::WarzoneColor;
    f32 m_armorBrokenBannerTimer = 0.0f;
    f32 m_hitMarkerArmorBreakTimer = 0.0f;
    static constexpr u32 kMaxXpPopups = 4;
    FloatingXpPopup m_xpPopups[kMaxXpPopups]{};
    void pushXpPopup(const char* label) noexcept;
    f32 m_hudToastTimer = 0.0f;
    char m_hudToastBuf[48] = {};

    f32 m_totalTime = 0.0f;
    f32 m_fpsAccumTime = 0.0f;
    u32 m_fpsAccumFrames = 0;
    f32 m_smoothedFps = 60.0f;
    f32 m_smoothedFrameMs = 16.6f;
    f32 m_fireFlash = 0.0f;
    f32 m_reloadFlash = 0.0f;
    f32 m_swapFlash = 0.0f;
    f32 m_inspectFlash = 0.0f;
    f32 m_qualityFlash = 0.0f;
    u32 m_audioRng = 0x9E3779B9u;
};

} // namespace g68
