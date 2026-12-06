#pragma once

#include "engine/core/Types.hpp"
#include "engine/core/PlatformServices.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace g68 {

enum class SoundId : u32 {
    RifleShot = 0,
    SmgShot = 1,
    AdsClick = 2,
    SlideWhoosh = 3,
    Footstep = 4,
    ImpactConcrete = 5,
    ImpactMetal = 6,
    ImpactWood = 7,
    ImpactDirt = 8,
    ReloadMagOut = 9,
    ReloadMagIn = 10,
    ReloadBolt = 11,
    ShellClink = 12,
    EmptyClick = 13,
    WeaponSwap = 14,
    HitBody = 15,
    HitHeadshot = 16,
    KillConfirm = 17,
    BotShot = 18,
    PlayerHurt = 19,
    CryoFreeze = 20,
    CryoShatter = 21,
    DigitalDissolve = 22,
    LightningZap = 23,
    InspectStart = 24,
    InspectBreath = 25,
    BlueTracerPing = 26,
    Count = 27,
};

class AudioEngine {
public:
    static constexpr u32 kSampleRate = 48000;
    static constexpr size_t kMaxVoices = 32;

    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init(const PlatformServices& platform);
    void shutdown();

    void onPause();
    void onResume();

    // Zero-allocation trigger using pre-allocated voice slots
    void play(SoundId id, f32 volume = 1.0f, f32 pitch = 1.0f) noexcept;

    bool isActive() const noexcept { return m_active.load(std::memory_order_relaxed); }
    const char* statusText() const noexcept;

private:
    struct SoundClip {
        std::vector<f32> samples; // Mono 48 kHz float PCM
    };

    enum VoiceState : u32 {
        VoiceFree = 0,
        VoicePlaying = 1,
        VoiceStopping = 2,
    };

    struct Voice {
        std::atomic<u32> state{VoiceFree};
        u32 clipIndex = 0;
        f64 cursor = 0.0;
        f32 pitch = 1.0f;
        f32 volume = 1.0f;
    };

    void synthesizeFallbacks();
    bool tryLoadClip(const PlatformServices& platform, const char* path, SoundId id);
    static void audioCallback(void* pDevice, void* pOutput, const void* pInput, u32 frameCount);

    struct Impl;
    std::unique_ptr<Impl> m_impl;

    std::array<SoundClip, static_cast<size_t>(SoundId::Count)> m_clips;
    std::array<Voice, kMaxVoices> m_voices;
    std::atomic<bool> m_active{false};
    std::atomic<bool> m_paused{false};
    bool m_initialized = false;
    u32 m_nextVoice = 0;
};

} // namespace g68
