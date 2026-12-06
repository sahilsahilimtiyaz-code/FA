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
#include "engine/gameplay/TelemetryHud.hpp"
#include "engine/renderer/ForwardRenderer.hpp"

namespace g68 {

class EngineApp {
public:
    bool init(const PlatformServices& platform, bool preferDiscreteGpu, bool preferFifo, bool isAndroid);
    void shutdown(const PlatformServices& platform);
    void onResize(Extent2D extent);
    void onPause();
    void onResume();
    void tick(f32 dt, InputState& input);

    Extent2D logicalExtent() const noexcept { return m_renderer.logicalExtent(); }
    u32 targetFrameRate() const noexcept { return m_renderer.qualityProfile().targetFrameRate; }
    bool isSettingsOpen() const noexcept { return m_settingsOpen; }

private:
    MapManifest m_manifest{};
    FpsController m_fps;
    WeaponViewmodel m_viewmodel;
    PhysicsWorld m_physics;
    BotSystem m_bots;
    BattleRoyaleSystem m_br;
    AudioEngine m_audio;
    TelemetryHud m_hud;
    ForwardRenderer m_renderer;

    bool m_isAndroid = false;
    bool m_initialized = false;
    bool m_telemetryExpanded = false;
    bool m_settingsOpen = false;
    i32 m_settingsFlashRow = -1;
    f32 m_settingsFlashTimer = 0.0f;

    // Player combat survival state (100 HP + 100 Armor Shield, 4.5s regen delay, BR match reset)
    static constexpr f32 kPlayerMaxHp = 100.0f;
    static constexpr f32 kPlayerMaxArmor = 100.0f;
    static constexpr f32 kRegenDelaySec = 4.5f;
    f32 m_playerHealth = kPlayerMaxHp;
    f32 m_playerArmor = 50.0f;
    f32 m_timeSinceLastHit = 10.0f;
    f32 m_playerRespawnTimer = 0.0f;
    f32 m_victoryResetTimer = 0.0f;
    f32 m_damageVignettePulse = 0.0f;
    f32 m_damageVignetteAngle = 0.0f;

    f32 m_totalTime = 0.0f;
    f32 m_fpsAccumTime = 0.0f;
    u32 m_fpsAccumFrames = 0;
    f32 m_smoothedFps = 60.0f;
    f32 m_smoothedFrameMs = 16.6f;
    f32 m_fireFlash = 0.0f;
    f32 m_reloadFlash = 0.0f;
    f32 m_swapFlash = 0.0f;
    f32 m_qualityFlash = 0.0f;
    u32 m_audioRng = 0x9E3779B9u;
};

} // namespace g68
