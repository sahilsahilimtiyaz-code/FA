#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-parameter"
#endif

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "engine/audio/AudioEngine.hpp"
#include <algorithm>
#include <cmath>

namespace g68 {

namespace {

f32 pseudoNoise(u32& state) noexcept {
    state = state * 1664525u + 1013904223u;
    return (static_cast<f32>((state >> 8) & 0x00FFFFFFu) / static_cast<f32>(0x00800000u)) - 1.0f;
}

} // namespace

struct AudioEngine::Impl {
    ma_device device{};
    bool deviceReady = false;
    const char* backendName = "NONE";
};

AudioEngine::AudioEngine() : m_impl(std::make_unique<Impl>()) {}

AudioEngine::~AudioEngine() {
    shutdown();
}

void AudioEngine::synthesizeFallbacks() {
    u32 rng = 0x51A7F00Du;

    // RifleShot (260 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::RifleShot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.26f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crack = std::exp(-t * 95.0f) * pseudoNoise(rng);
            const f32 body = std::exp(-t * 28.0f) * std::sin(2.0f * 3.14159265f * (150.0f * std::exp(-t * 14.0f) + 52.0f) * t);
            const f32 tail = std::exp(-t * 14.0f) * pseudoNoise(rng) * 0.35f;
            lp = lp * 0.65f + (crack * 0.8f + body * 0.75f + tail) * 0.35f;
            s[i] = std::tanh((crack * 0.65f + body * 0.70f + lp * 0.55f) * 1.6f) * 0.75f;
        }
    }

    // SmgShot: tighter, snappier 9mm tactical pop (180 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::SmgShot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.18f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crack = std::exp(-t * 135.0f) * pseudoNoise(rng);
            const f32 body = std::exp(-t * 42.0f) * std::sin(2.0f * 3.14159265f * (220.0f * std::exp(-t * 18.0f) + 85.0f) * t);
            lp = lp * 0.55f + (crack * 0.85f + body * 0.65f) * 0.45f;
            s[i] = std::tanh((crack * 0.70f + body * 0.58f + lp * 0.45f) * 1.5f) * 0.72f;
        }
    }

    // AdsClick (55 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::AdsClick)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.055f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 140.0f);
            s[i] = env * (std::sin(2.0f * 3.14159265f * 1650.0f * t) * 0.5f + pseudoNoise(rng) * 0.35f) * 0.45f;
        }
    }

    // SlideWhoosh (380 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::SlideWhoosh)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.38f);
        s.resize(n);
        f32 bp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::sin(std::min(1.0f, t / 0.38f) * 3.14159265f) * std::exp(-t * 2.5f);
            bp = bp * 0.86f + pseudoNoise(rng) * 0.14f;
            s[i] = bp * env * 1.1f;
        }
    }

    // Footstep (90 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::Footstep)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.09f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 58.0f);
            const f32 thump = std::sin(2.0f * 3.14159265f * 105.0f * std::exp(-t * 16.0f) * t);
            s[i] = env * (thump * 0.65f + pseudoNoise(rng) * 0.28f) * 0.38f;
        }
    }

    // ImpactConcrete (110 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ImpactConcrete)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.11f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 68.0f);
            s[i] = env * (pseudoNoise(rng) * 0.65f + std::sin(2.0f * 3.14159265f * 320.0f * t) * 0.25f) * 0.45f;
        }
    }

    // ImpactMetal (160 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ImpactMetal)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.16f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 28.0f);
            const f32 ring = std::sin(2.0f * 3.14159265f * 2450.0f * t) * 0.45f +
                             std::sin(2.0f * 3.14159265f * 3890.0f * t) * 0.30f;
            s[i] = env * (ring + pseudoNoise(rng) * 0.25f * std::exp(-t * 90.0f)) * 0.40f;
        }
    }

    // ImpactWood: hollow splinter knock (120 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ImpactWood)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.12f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 52.0f);
            const f32 knock = std::sin(2.0f * 3.14159265f * 410.0f * t) * 0.55f +
                              std::sin(2.0f * 3.14159265f * 780.0f * t) * 0.28f;
            s[i] = env * (knock + pseudoNoise(rng) * 0.35f * std::exp(-t * 110.0f)) * 0.48f;
        }
    }

    // ImpactDirt: muted earthen thud (130 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ImpactDirt)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.13f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 40.0f);
            lp = lp * 0.78f + pseudoNoise(rng) * 0.22f;
            s[i] = env * (lp * 0.85f + std::sin(2.0f * 3.14159265f * 115.0f * t) * 0.45f) * 0.52f;
        }
    }

    // ReloadMagOut (180 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ReloadMagOut)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.18f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 32.0f);
            s[i] = env * (pseudoNoise(rng) * 0.35f + std::sin(2.0f * 3.14159265f * 520.0f * t) * 0.40f) * 0.50f;
        }
    }

    // ReloadMagIn (140 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ReloadMagIn)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.14f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 44.0f);
            s[i] = env * (pseudoNoise(rng) * 0.45f + std::sin(2.0f * 3.14159265f * 280.0f * t) * 0.55f) * 0.65f;
        }
    }

    // ReloadBolt (240 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ReloadBolt)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.24f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 p1 = std::exp(-t * 60.0f);
            const f32 p2 = (t > 0.11f) ? std::exp(-(t - 0.11f) * 65.0f) : 0.0f;
            s[i] = (p1 + p2) * (std::sin(2.0f * 3.14159265f * 1350.0f * t) * 0.40f + pseudoNoise(rng) * 0.40f) * 0.55f;
        }
    }

    // ShellClink (140 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ShellClink)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.14f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 36.0f);
            s[i] = env * (std::sin(2.0f * 3.14159265f * 4120.0f * t) * 0.45f +
                          std::sin(2.0f * 3.14159265f * 6180.0f * t) * 0.25f) * 0.35f;
        }
    }

    // EmptyClick (60 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::EmptyClick)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.06f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 170.0f);
            s[i] = env * (std::sin(2.0f * 3.14159265f * 2100.0f * t) * 0.55f + pseudoNoise(rng) * 0.30f) * 0.50f;
        }
    }

    // WeaponSwap: tactical sling rustle + mechanical latch (210 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::WeaponSwap)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.21f);
        s.resize(n);
        f32 bp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 rustle = std::sin(std::min(1.0f, t / 0.21f) * 3.14159265f);
            bp = bp * 0.80f + pseudoNoise(rng) * 0.20f;
            const f32 latch = (t > 0.12f) ? std::exp(-(t - 0.12f) * 95.0f) * std::sin(2.0f * 3.14159265f * 1420.0f * t) : 0.0f;
            s[i] = (bp * rustle * 0.65f + latch * 0.55f) * 0.60f;
        }
    }

    // HitBody: crisp tactical hitmarker tick (70 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::HitBody)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.07f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 110.0f);
            s[i] = env * (std::sin(2.0f * 3.14159265f * 1850.0f * t) * 0.55f +
                          std::sin(2.0f * 3.14159265f * 920.0f * t) * 0.35f +
                          pseudoNoise(rng) * 0.25f) * 0.72f;
        }
    }

    // HitHeadshot: metallic helmet crunch + high harmonic ping (220 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::HitHeadshot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.22f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crunch = std::exp(-t * 85.0f) * pseudoNoise(rng) * 0.65f;
            const f32 ping = std::exp(-t * 20.0f) * (
                std::sin(2.0f * 3.14159265f * 2760.0f * t) * 0.52f +
                std::sin(2.0f * 3.14159265f * 4140.0f * t) * 0.28f);
            s[i] = std::tanh((crunch + ping) * 1.4f) * 0.75f;
        }
    }

    // KillConfirm: dual rising confirmation tone + punch (240 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::KillConfirm)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.24f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 p1 = std::exp(-t * 48.0f) * std::sin(2.0f * 3.14159265f * 1240.0f * t);
            const f32 p2 = (t > 0.055f) ? std::exp(-(t - 0.055f) * 26.0f) * std::sin(2.0f * 3.14159265f * 1860.0f * t) : 0.0f;
            s[i] = (p1 * 0.55f + p2 * 0.65f) * 0.70f;
        }
    }

    // BotShot: slightly band-limited distant rifle crack (220 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::BotShot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.22f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 raw = std::exp(-t * 46.0f) * pseudoNoise(rng) +
                            std::exp(-t * 26.0f) * std::sin(2.0f * 3.14159265f * 130.0f * t) * 0.5f;
            lp = lp * 0.72f + raw * 0.28f;
            s[i] = std::tanh(lp * 2.0f) * 0.62f;
        }
    }

    // PlayerHurt: low impact thump + armor hit (180 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::PlayerHurt)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.18f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 32.0f);
            const f32 thud = std::sin(2.0f * 3.14159265f * (95.0f * std::exp(-t * 10.0f) + 42.0f) * t);
            s[i] = env * (thud * 0.78f + pseudoNoise(rng) * 0.35f * std::exp(-t * 70.0f)) * 0.78f;
        }
    }

    // CryoFreeze: crystalline harmonic frost lock-in + icy crackle (280 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::CryoFreeze)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.28f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::min(1.0f, t / 0.015f) * std::exp(-t * 11.5f);
            const f32 sweep = 1480.0f + 1900.0f * (1.0f - std::exp(-t * 9.0f));
            const f32 chime = std::sin(2.0f * 3.14159265f * sweep * t) * 0.42f +
                              std::sin(2.0f * 3.14159265f * (sweep * 1.5f) * t) * 0.28f;
            const f32 crackle = (std::fabs(pseudoNoise(rng)) > 0.78f ? pseudoNoise(rng) : 0.0f) * 0.55f;
            s[i] = std::tanh((chime + crackle) * env * 1.5f) * 0.74f;
        }
    }

    // CryoShatter: crisp ice burst + sparkling crystalline shard scatter + sub impact (420 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::CryoShatter)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.42f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 burst = std::exp(-t * 58.0f) * pseudoNoise(rng) * 0.90f;
            const f32 sub = std::exp(-t * 24.0f) * std::sin(2.0f * 3.14159265f * (120.0f * std::exp(-t * 8.0f) + 48.0f) * t) * 0.55f;
            const f32 shardEnv = std::exp(-t * 9.5f);
            const f32 shards = (std::sin(2.0f * 3.14159265f * 3120.0f * t) * 0.35f +
                                std::sin(2.0f * 3.14159265f * 4680.0f * t) * 0.28f +
                                std::sin(2.0f * 3.14159265f * 6240.0f * t) * 0.22f) *
                               (0.55f + 0.45f * std::sin(2.0f * 3.14159265f * 34.0f * t)) * shardEnv;
            s[i] = std::tanh((burst + sub + shards) * 1.35f) * 0.80f;
        }
    }

    // DigitalDissolve: 16-bit descending square/stepped arpeggio + bitcrushed pixel scatter (360 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::DigitalDissolve)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.36f);
        s.resize(n);
        static constexpr f32 kArpNotes[6] = {1567.98f, 1318.51f, 1046.50f, 783.99f, 523.25f, 349.23f};
        f32 heldNoise = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const size_t stepIdx = std::min<size_t>(5, static_cast<size_t>(t / 0.055f));
            const f32 freq = kArpNotes[stepIdx];
            const f32 sq = (std::sin(2.0f * 3.14159265f * freq * t) >= 0.0f) ? 1.0f : -1.0f;
            const f32 subSq = (std::sin(2.0f * 3.14159265f * (freq * 0.5f) * t) >= 0.0f) ? 0.5f : -0.5f;
            if ((i % 10) == 0) {
                heldNoise = std::round(pseudoNoise(rng) * 4.0f) * 0.25f; // Sample-and-hold 16-bit glitch noise
            }
            const f32 env = std::exp(-t * 7.2f);
            s[i] = std::tanh((sq * 0.40f + subSq * 0.28f + heldNoise * 0.45f) * env * 1.4f) * 0.72f;
        }
    }

    // LightningZap: rapid crackling electric arc pulses + high-voltage plasma sweep (380 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::LightningZap)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.38f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 8.5f);
            const f32 arcMod = 0.5f + 0.5f * std::sin(2.0f * 3.14159265f * 68.0f * t);
            const f32 buzz = std::sin(2.0f * 3.14159265f * (210.0f + 140.0f * arcMod) * t);
            const f32 zapNoise = pseudoNoise(rng) * (0.45f + 0.55f * arcMod);
            const f32 plasmaSweep = std::sin(2.0f * 3.14159265f * (2200.0f * std::exp(-t * 6.0f) + 320.0f) * t) * 0.42f;
            s[i] = std::tanh((buzz * 0.45f + zapNoise * 0.65f + plasmaSweep) * env * 1.6f) * 0.78f;
        }
    }

    // InspectStart: Ice Drake dragon wings mechanical unfold + glacial resonance chime (450 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectStart)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.45f);
        s.resize(n);
        f32 bp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 swell = std::sin(std::min(1.0f, t / 0.45f) * 3.14159265f);
            bp = bp * 0.84f + pseudoNoise(rng) * 0.16f;
            const f32 chime = std::exp(-t * 6.5f) * (
                std::sin(2.0f * 3.14159265f * 880.0f * t) * 0.35f +
                std::sin(2.0f * 3.14159265f * 1318.5f * t) * 0.30f +
                std::sin(2.0f * 3.14159265f * 1760.0f * t) * 0.22f);
            const f32 latch = (t > 0.14f) ? std::exp(-(t - 0.14f) * 85.0f) * std::sin(2.0f * 3.14159265f * 1950.0f * t) * 0.45f : 0.0f;
            s[i] = std::tanh((bp * swell * 0.85f + chime + latch) * 1.25f) * 0.72f;
        }
    }

    // InspectBreath: icy dragon frost exhale whoosh + shimmering cryo harmonic chord (700 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectBreath)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.70f);
        s.resize(n);
        f32 lp = 0.0f;
        f32 hp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::min(1.0f, t / 0.09f) * std::exp(-std::max(0.0f, t - 0.15f) * 4.2f);
            const f32 white = pseudoNoise(rng);
            lp = lp * 0.88f + white * 0.12f;
            hp = white - lp;
            const f32 frostWind = (lp * 0.55f + hp * 0.48f) * (0.75f + 0.25f * std::sin(2.0f * 3.14159265f * 9.0f * t));
            const f32 cryoChord = (std::sin(2.0f * 3.14159265f * 587.33f * t) * 0.20f +
                                   std::sin(2.0f * 3.14159265f * 1174.66f * t) * 0.18f +
                                   std::sin(2.0f * 3.14159265f * 2349.32f * t) * 0.14f) * std::exp(-t * 3.2f);
            s[i] = std::tanh((frostWind * 0.95f + cryoChord) * env * 1.35f) * 0.74f;
        }
    }

    // BlueTracerPing: crisp subtle high-tech cryo energy layer mixed onto Blue Tracer gunfire (120 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::BlueTracerPing)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.12f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 42.0f);
            const f32 fSweep = 2600.0f * std::exp(-t * 22.0f) + 640.0f;
            const f32 chirp = std::sin(2.0f * 3.14159265f * fSweep * t) * 0.55f +
                              std::sin(2.0f * 3.14159265f * (fSweep * 1.5f) * t) * 0.25f;
            s[i] = chirp * env * 0.52f;
        }
    }
}

bool AudioEngine::tryLoadClip(const PlatformServices& platform, const char* path, SoundId id) {
    std::vector<u8> bytes;
    if (!platform.readBinaryAsset(path, bytes) || bytes.empty()) {
        return false;
    }

    ma_decoder_config decCfg = ma_decoder_config_init(ma_format_f32, 1, kSampleRate);
    ma_decoder decoder{};
    if (ma_decoder_init_memory(bytes.data(), bytes.size(), &decCfg, &decoder) != MA_SUCCESS) {
        return false;
    }

    ma_uint64 totalFrames = 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames) != MA_SUCCESS || totalFrames == 0) {
        totalFrames = kSampleRate * 2;
    }

    auto& dst = m_clips[static_cast<size_t>(id)].samples;
    dst.resize(static_cast<size_t>(totalFrames));
    ma_uint64 framesRead = 0;
    ma_decoder_read_pcm_frames(&decoder, dst.data(), totalFrames, &framesRead);
    dst.resize(static_cast<size_t>(framesRead));
    ma_decoder_uninit(&decoder);
    return !dst.empty();
}

void AudioEngine::audioCallback(void* pDeviceVoid, void* pOutputVoid, const void* /*pInput*/, u32 frameCount) {
    auto* dev = static_cast<ma_device*>(pDeviceVoid);
    auto* self = static_cast<AudioEngine*>(dev->pUserData);
    auto* out = static_cast<f32*>(pOutputVoid);

    for (u32 i = 0; i < frameCount * 2; ++i) {
        out[i] = 0.0f;
    }
    if (!self || self->m_paused.load(std::memory_order_acquire)) {
        return;
    }

    for (Voice& v : self->m_voices) {
        const u32 st = v.state.load(std::memory_order_acquire);
        if (st == VoiceFree) {
            continue;
        }
        if (st == VoiceStopping) {
            v.state.store(VoiceFree, std::memory_order_release);
            continue;
        }
        if (v.clipIndex >= static_cast<u32>(SoundId::Count)) {
            v.state.store(VoiceFree, std::memory_order_release);
            continue;
        }
        const auto& samples = self->m_clips[v.clipIndex].samples;
        if (samples.size() < 2) {
            v.state.store(VoiceFree, std::memory_order_release);
            continue;
        }

        const size_t maxIdx = samples.size() - 1;
        bool finished = false;
        for (u32 f = 0; f < frameCount; ++f) {
            const size_t idx0 = static_cast<size_t>(v.cursor);
            if (idx0 >= maxIdx) {
                finished = true;
                break;
            }
            const f32 frac = static_cast<f32>(v.cursor - static_cast<f64>(idx0));
            const f32 s = (samples[idx0] + (samples[idx0 + 1] - samples[idx0]) * frac) * v.volume;
            out[f * 2 + 0] += s;
            out[f * 2 + 1] += s;
            v.cursor += static_cast<f64>(v.pitch);
        }
        if (finished || v.state.load(std::memory_order_acquire) == VoiceStopping) {
            v.state.store(VoiceFree, std::memory_order_release);
        }
    }

    for (u32 i = 0; i < frameCount * 2; ++i) {
        out[i] = std::clamp(out[i], -0.95f, 0.95f);
    }
}

bool AudioEngine::init(const PlatformServices& platform) {
    synthesizeFallbacks();
    tryLoadClip(platform, "audio/shot.wav", SoundId::RifleShot);
    tryLoadClip(platform, "audio/smg_shot.wav", SoundId::SmgShot);
    tryLoadClip(platform, "audio/ads.wav", SoundId::AdsClick);
    tryLoadClip(platform, "audio/slide.wav", SoundId::SlideWhoosh);
    tryLoadClip(platform, "audio/step.wav", SoundId::Footstep);
    tryLoadClip(platform, "audio/impact_concrete.wav", SoundId::ImpactConcrete);
    tryLoadClip(platform, "audio/impact_metal.wav", SoundId::ImpactMetal);
    tryLoadClip(platform, "audio/impact_wood.wav", SoundId::ImpactWood);
    tryLoadClip(platform, "audio/impact_dirt.wav", SoundId::ImpactDirt);
    tryLoadClip(platform, "audio/reload_mag_out.wav", SoundId::ReloadMagOut);
    tryLoadClip(platform, "audio/reload_mag_in.wav", SoundId::ReloadMagIn);
    tryLoadClip(platform, "audio/reload_bolt.wav", SoundId::ReloadBolt);
    tryLoadClip(platform, "audio/shell_clink.wav", SoundId::ShellClink);
    tryLoadClip(platform, "audio/empty_click.wav", SoundId::EmptyClick);
    tryLoadClip(platform, "audio/weapon_swap.wav", SoundId::WeaponSwap);
    tryLoadClip(platform, "audio/hit_body.wav", SoundId::HitBody);
    tryLoadClip(platform, "audio/hit_headshot.wav", SoundId::HitHeadshot);
    tryLoadClip(platform, "audio/kill_confirm.wav", SoundId::KillConfirm);
    tryLoadClip(platform, "audio/bot_shot.wav", SoundId::BotShot);
    tryLoadClip(platform, "audio/player_hurt.wav", SoundId::PlayerHurt);

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = kSampleRate;
    cfg.periodSizeInFrames = 256; // Low-latency buffer
    cfg.dataCallback = reinterpret_cast<ma_device_data_proc>(audioCallback);
    cfg.pUserData = this;

    if (ma_device_init(nullptr, &cfg, &m_impl->device) != MA_SUCCESS) {
        platform.logInfo("AudioEngine", "No playback device available; continuing muted");
        m_impl->backendName = "DISABLED";
        m_active.store(false, std::memory_order_relaxed);
        return true;
    }

    m_impl->deviceReady = true;
    m_impl->backendName = ma_get_backend_name(m_impl->device.pContext->backend);

    if (ma_device_start(&m_impl->device) != MA_SUCCESS) {
        platform.logError("AudioEngine", "ma_device_start failed");
        ma_device_uninit(&m_impl->device);
        m_impl->deviceReady = false;
        m_impl->backendName = "FAILED";
        return true;
    }

    m_initialized = true;
    m_active.store(true, std::memory_order_relaxed);
    platform.logInfo("AudioEngine", "Initialized audio backend: %s (%u Hz)", m_impl->backendName, kSampleRate);
    return true;
}

void AudioEngine::shutdown() {
    if (m_impl && m_impl->deviceReady) {
        ma_device_uninit(&m_impl->device);
        m_impl->deviceReady = false;
    }
    m_initialized = false;
    m_active.store(false, std::memory_order_relaxed);
}

void AudioEngine::onPause() {
    m_paused.store(true, std::memory_order_release);
    if (m_impl && m_impl->deviceReady) {
        ma_device_stop(&m_impl->device);
        m_active.store(false, std::memory_order_relaxed);
    }
}

void AudioEngine::onResume() {
    m_paused.store(false, std::memory_order_release);
    if (m_impl && m_impl->deviceReady) {
        if (ma_device_start(&m_impl->device) == MA_SUCCESS) {
            m_active.store(true, std::memory_order_relaxed);
        }
    }
}

void AudioEngine::play(SoundId id, f32 volume, f32 pitch) noexcept {
    if (!m_initialized || m_paused.load(std::memory_order_acquire)) {
        return;
    }
    const u32 idx = static_cast<u32>(id);
    if (idx >= static_cast<u32>(SoundId::Count)) {
        return;
    }

    for (size_t attempt = 0; attempt < kMaxVoices; ++attempt) {
        const size_t slot = (m_nextVoice + attempt) % kMaxVoices;
        Voice& v = m_voices[slot];
        if (v.state.load(std::memory_order_acquire) == VoiceFree) {
            v.clipIndex = idx;
            v.cursor = 0.0;
            v.pitch = std::clamp(pitch, 0.5f, 1.8f);
            v.volume = std::clamp(volume, 0.0f, 1.5f);
            v.state.store(VoicePlaying, std::memory_order_release);
            m_nextVoice = static_cast<u32>((slot + 1) % kMaxVoices);
            return;
        }
    }

    Voice& oldest = m_voices[m_nextVoice];
    u32 expected = VoicePlaying;
    oldest.state.compare_exchange_strong(expected, VoiceStopping, std::memory_order_acq_rel);
    m_nextVoice = static_cast<u32>((m_nextVoice + 1) % kMaxVoices);
}

const char* AudioEngine::statusText() const noexcept {
    if (!m_impl) {
        return "DISABLED";
    }
    return m_active.load(std::memory_order_relaxed) ? m_impl->backendName : "PAUSED";
}

} // namespace g68
