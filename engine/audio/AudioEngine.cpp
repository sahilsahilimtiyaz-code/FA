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
#include <cstddef>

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

    // RifleShot (290 ms): punchy bass-heavy sub-thump + supersonic crack + coastal open-air tail
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::RifleShot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.29f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crack = std::exp(-t * 105.0f) * pseudoNoise(rng);
            const f32 subPunch = std::exp(-t * 19.0f) * std::sin(2.0f * 3.14159265f * (88.0f * std::exp(-t * 16.0f) + 46.0f) * t);
            const f32 body = std::exp(-t * 32.0f) * std::sin(2.0f * 3.14159265f * (175.0f * std::exp(-t * 18.0f) + 64.0f) * t);
            const f32 tail = std::exp(-t * 12.5f) * pseudoNoise(rng) * 0.36f;
            lp = lp * 0.68f + (crack * 0.80f + subPunch * 0.85f + body * 0.65f + tail) * 0.32f;
            s[i] = std::tanh((crack * 0.62f + subPunch * 0.82f + body * 0.55f + lp * 0.58f) * 1.75f) * 0.82f;
        }
    }

    // SmgShot: snappy, punchy 9mm tactical pop with tight chest bass (195 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::SmgShot)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.195f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crack = std::exp(-t * 140.0f) * pseudoNoise(rng);
            const f32 sub = std::exp(-t * 28.0f) * std::sin(2.0f * 3.14159265f * (115.0f * std::exp(-t * 20.0f) + 58.0f) * t);
            const f32 body = std::exp(-t * 44.0f) * std::sin(2.0f * 3.14159265f * (230.0f * std::exp(-t * 22.0f) + 88.0f) * t);
            lp = lp * 0.58f + (crack * 0.85f + sub * 0.72f + body * 0.58f) * 0.42f;
            s[i] = std::tanh((crack * 0.68f + sub * 0.68f + body * 0.52f + lp * 0.46f) * 1.65f) * 0.78f;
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

    // ShellClink (210 ms): realistic multi-bounce brass casing clatter on concrete
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ShellClink)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.21f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 b1 = std::exp(-t * 54.0f);
            const f32 b2 = (t > 0.068f) ? std::exp(-(t - 0.068f) * 68.0f) * 0.65f : 0.0f;
            const f32 b3 = (t > 0.122f) ? std::exp(-(t - 0.122f) * 85.0f) * 0.38f : 0.0f;
            const f32 env = b1 + b2 + b3;
            const f32 brass = std::sin(2.0f * 3.14159265f * 4180.0f * t) * 0.44f +
                              std::sin(2.0f * 3.14159265f * 6340.0f * t) * 0.30f +
                              std::sin(2.0f * 3.14159265f * 8920.0f * t) * 0.18f;
            s[i] = env * (brass + pseudoNoise(rng) * 0.10f * b1) * 0.46f;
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

    // InspectLift: tactile glove/cordura sweep + anodized sling swivel click (260 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectLift)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.26f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 sweepEnv = std::sin(std::min(1.0f, t / 0.24f) * 3.14159265f);
            lp = lp * 0.84f + pseudoNoise(rng) * 0.16f;
            const f32 swivel = (t > 0.09f)
                ? std::exp(-(t - 0.09f) * 115.0f) * std::sin(2.0f * 3.14159265f * 1880.0f * t) * 0.34f
                : 0.0f;
            s[i] = (lp * sweepEnv * 0.58f + swivel) * 0.62f;
        }
    }

    // InspectBolt: crisp metallic charging-handle press-check pull + release snap (280 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectBolt)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.28f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 pullClick = std::exp(-t * 88.0f) *
                (std::sin(2.0f * 3.14159265f * 2340.0f * t) * 0.45f + pseudoNoise(rng) * 0.35f);
            const f32 slideScuff = (t > 0.03f && t < 0.18f)
                ? std::sin(((t - 0.03f) / 0.15f) * 3.14159265f) * pseudoNoise(rng) * 0.16f
                : 0.0f;
            const f32 lockSnap = (t > 0.17f)
                ? std::exp(-(t - 0.17f) * 95.0f) *
                    (std::sin(2.0f * 3.14159265f * 1680.0f * t) * 0.52f +
                     std::sin(2.0f * 3.14159265f * 3180.0f * t) * 0.24f +
                     pseudoNoise(rng) * 0.28f)
                : 0.0f;
            s[i] = (pullClick * 0.55f + slideScuff + lockSnap * 0.72f) * 0.68f;
        }
    }

    // InspectSlap: iconic open-palm tactical MP5 HK slap + heavy steel bolt-home slam (230 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectSlap)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.23f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            // Palm slap leather thwack (0..22 ms)
            const f32 palm = std::exp(-t * 145.0f) *
                (pseudoNoise(rng) * 0.65f + std::sin(2.0f * 3.14159265f * 265.0f * t) * 0.55f);
            // Spring-driven roller-delayed bolt slamming forward (16..180 ms)
            const f32 slamT = t - 0.016f;
            const f32 boltSlam = (slamT > 0.0f)
                ? std::exp(-slamT * 62.0f) *
                    (std::sin(2.0f * 3.14159265f * 1120.0f * slamT) * 0.48f +
                     std::sin(2.0f * 3.14159265f * 2680.0f * slamT) * 0.34f +
                     std::sin(2.0f * 3.14159265f * 175.0f * slamT) * 0.42f +
                     pseudoNoise(rng) * 0.36f * std::exp(-slamT * 120.0f))
                : 0.0f;
            s[i] = std::tanh((palm * 0.85f + boltSlam * 0.92f) * 1.35f) * 0.82f;
        }
    }

    // InspectSettle: crisp gloved hand re-grip on handguard + subtle polymer tap (150 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::InspectSettle)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.15f);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 48.0f);
            lp = lp * 0.74f + pseudoNoise(rng) * 0.26f;
            const f32 tap = std::exp(-t * 110.0f) * std::sin(2.0f * 3.14159265f * 340.0f * t) * 0.42f;
            s[i] = (lp * env * 0.62f + tap) * 0.56f;
        }
    }

    // Helper for realistic procedural gunshot fallbacks tailored to caliber & barrel acoustics
    auto synthGun = [&](SoundId id, f32 durSec, f32 baseHz, f32 dropHz, f32 crackDecay, f32 bodyDecay, f32 tailDecay, f32 punch) {
        auto& s = m_clips[static_cast<size_t>(id)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * durSec);
        s.resize(n);
        f32 lp = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 crack = std::exp(-t * crackDecay) * pseudoNoise(rng);
            const f32 body = std::exp(-t * bodyDecay) * std::sin(2.0f * 3.14159265f * (dropHz * std::exp(-t * 16.0f) + baseHz) * t);
            const f32 tail = std::exp(-t * tailDecay) * pseudoNoise(rng) * 0.36f;
            lp = lp * 0.62f + (crack * 0.85f + body * 0.82f + tail) * 0.38f;
            s[i] = std::tanh((crack * 0.68f + body * 0.72f + lp * 0.58f) * punch) * 0.80f;
        }
    };
    synthGun(SoundId::ShotMcw,         0.30f, 62.0f, 175.0f, 108.0f, 32.0f, 14.0f, 1.65f);
    synthGun(SoundId::ShotKastov762,   0.36f, 44.0f, 130.0f,  85.0f, 22.0f, 11.0f, 1.85f);
    synthGun(SoundId::ShotRam7,        0.26f, 68.0f, 195.0f, 122.0f, 35.0f, 16.0f, 1.60f);
    synthGun(SoundId::ShotHrm9,        0.18f, 92.0f, 245.0f, 155.0f, 48.0f, 22.0f, 1.48f);
    synthGun(SoundId::ShotStriker,     0.22f, 74.0f, 190.0f, 130.0f, 38.0f, 18.0f, 1.62f);
    synthGun(SoundId::ShotKattAmr,     0.78f, 34.0f, 110.0f,  58.0f, 12.0f,  4.8f, 2.15f);
    synthGun(SoundId::ShotKar98k,      0.56f, 48.0f, 150.0f,  76.0f, 16.0f,  6.5f, 1.95f);
    synthGun(SoundId::ShotBruenMk9,    0.34f, 52.0f, 148.0f,  92.0f, 25.0f, 12.0f, 1.78f);
    synthGun(SoundId::ShotLockwood680, 0.52f, 38.0f, 118.0f,  68.0f, 15.0f,  7.5f, 2.05f);
    synthGun(SoundId::ShotRenetti,     0.20f, 88.0f, 235.0f, 145.0f, 45.0f, 20.0f, 1.50f);
    synthGun(SoundId::ShotCor45,       0.28f, 58.0f, 165.0f, 112.0f, 30.0f, 14.0f, 1.72f);

    // ArmorCrack: crisp ceramic/glass shatter + high chime (280 ms)
    {
        auto& s = m_clips[static_cast<size_t>(SoundId::ArmorCrack)].samples;
        const size_t n = static_cast<size_t>(kSampleRate * 0.28f);
        s.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kSampleRate);
            const f32 env = std::exp(-t * 16.0f);
            const f32 shard = (std::sin(2.0f * 3.14159265f * 3420.0f * t) * 0.45f +
                               std::sin(2.0f * 3.14159265f * 5180.0f * t) * 0.35f +
                               pseudoNoise(rng) * 0.55f * std::exp(-t * 32.0f));
            s[i] = std::tanh(shard * env * 1.4f) * 0.78f;
        }
    }
}

size_t AudioEngine::trimLeadingSilence(std::vector<f32>& samples, u32 sampleRate) noexcept {
    if (samples.size() < 64) {
        return 0;
    }

    f32 peak = 0.0f;
    for (f32 v : samples) {
        peak = std::max(peak, std::abs(v));
    }
    if (peak < 1e-4f) {
        return 0;
    }

    // Find true transient attack onset (4.5% of peak) so 100ms+ DAW/SFX padding never lags gunshots
    const f32 threshold = peak * 0.045f;
    size_t onsetIdx = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (std::abs(samples[i]) >= threshold) {
            onsetIdx = i;
            break;
        }
    }

    // Keep a tight 1.5 ms pre-transient window (~72 samples @ 48 kHz) so attack is preserved without lag
    const size_t preSamples = static_cast<size_t>(std::max(1u, sampleRate) * 0.0015f);
    const size_t trimCount = (onsetIdx > preSamples) ? (onsetIdx - preSamples) : 0u;
    if (trimCount > 0 && trimCount + 64 < samples.size()) {
        samples.erase(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(trimCount));
    }

    // Tiny 0.8 ms raised-cosine fade-in eliminates any DC-offset pop at sample 0
    const size_t fadeInLen = std::min(samples.size(), static_cast<size_t>(std::max(1u, sampleRate) * 0.0008f));
    for (size_t i = 0; i < fadeInLen; ++i) {
        const f32 u = static_cast<f32>(i) / static_cast<f32>(std::max<size_t>(1, fadeInLen));
        const f32 w = 0.5f - 0.5f * std::cos(u * 3.14159265f);
        samples[i] *= w;
    }

    // Lift overly quiet mechanical clips gently toward 0.88 peak without clipping
    if (peak < 0.72f) {
        const f32 gain = std::min(2.2f, 0.88f / peak);
        for (f32& v : samples) {
            v = std::clamp(v * gain, -0.98f, 0.98f);
        }
    }
    return trimCount;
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

    const size_t trimmed = trimLeadingSilence(dst, kSampleRate);
    if (trimmed > 0) {
        platform.logInfo("AudioEngine", "Synced '%s': trimmed %.1f ms leading silence",
                         path, static_cast<f32>(trimmed) * 1000.0f / static_cast<f32>(kSampleRate));
    }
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
        if (st != VoicePlaying) {
            continue;
        }
        if (v.clipIndex >= static_cast<u32>(SoundId::Count)) {
            u32 expected = VoicePlaying;
            v.state.compare_exchange_strong(expected, VoiceFree, std::memory_order_acq_rel);
            continue;
        }
        const auto& samples = self->m_clips[v.clipIndex].samples;
        if (samples.size() < 2) {
            u32 expected = VoicePlaying;
            v.state.compare_exchange_strong(expected, VoiceFree, std::memory_order_acq_rel);
            continue;
        }

        const size_t maxIdx = samples.size() - 1;
        bool finished = false;
        for (u32 f = 0; f < frameCount; ++f) {
            if (v.state.load(std::memory_order_relaxed) != VoicePlaying) {
                break;
            }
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
        if (finished) {
            u32 expected = VoicePlaying;
            v.state.compare_exchange_strong(expected, VoiceFree, std::memory_order_acq_rel);
        }
    }

    // Soft-clip master mix so layered rapid-fire shots stay punchy without harsh digital clipping
    for (u32 i = 0; i < frameCount * 2; ++i) {
        const f32 x = out[i];
        out[i] = (std::abs(x) <= 0.85f) ? x : (std::tanh(x) * 0.96f);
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
    tryLoadClip(platform, "audio/inspect_lift.wav", SoundId::InspectLift);
    tryLoadClip(platform, "audio/inspect_bolt.wav", SoundId::InspectBolt);
    tryLoadClip(platform, "audio/inspect_slap.wav", SoundId::InspectSlap);
    tryLoadClip(platform, "audio/inspect_settle.wav", SoundId::InspectSettle);
    tryLoadClip(platform, "audio/shot_mcw.wav", SoundId::ShotMcw);
    tryLoadClip(platform, "audio/shot_kastov762.wav", SoundId::ShotKastov762);
    tryLoadClip(platform, "audio/shot_ram7.wav", SoundId::ShotRam7);
    tryLoadClip(platform, "audio/shot_hrm9.wav", SoundId::ShotHrm9);
    tryLoadClip(platform, "audio/shot_striker.wav", SoundId::ShotStriker);
    tryLoadClip(platform, "audio/shot_katt_amr.wav", SoundId::ShotKattAmr);
    tryLoadClip(platform, "audio/shot_kar98k.wav", SoundId::ShotKar98k);
    tryLoadClip(platform, "audio/shot_bruen_mk9.wav", SoundId::ShotBruenMk9);
    tryLoadClip(platform, "audio/shot_lockwood680.wav", SoundId::ShotLockwood680);
    tryLoadClip(platform, "audio/shot_renetti.wav", SoundId::ShotRenetti);
    tryLoadClip(platform, "audio/shot_cor45.wav", SoundId::ShotCor45);
    tryLoadClip(platform, "audio/armor_crack.wav", SoundId::ArmorCrack);

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = kSampleRate;
    cfg.periodSizeInFrames = 128; // Ultra-low 2.67 ms buffer for frame-accurate gunshot sync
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
    platform.logInfo("AudioEngine", "Initialized audio backend: %s (%u Hz, 128f low-latency)", m_impl->backendName, kSampleRate);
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

    const f32 clampedPitch = std::clamp(pitch, 0.5f, 1.8f);
    const f32 clampedVol = std::clamp(volume, 0.0f, 1.5f);
    const u64 token = ++m_playCounter;

    // 1. Fast path: claim a free voice slot
    for (size_t attempt = 0; attempt < kMaxVoices; ++attempt) {
        const size_t slot = (m_nextVoice + attempt) % kMaxVoices;
        Voice& v = m_voices[slot];
        u32 expected = VoiceFree;
        if (v.state.compare_exchange_strong(expected, VoiceUpdating, std::memory_order_acq_rel)) {
            v.clipIndex = idx;
            v.ageToken = token;
            v.cursor = 0.0;
            v.pitch = clampedPitch;
            v.volume = clampedVol;
            v.state.store(VoicePlaying, std::memory_order_release);
            m_nextVoice = static_cast<u32>((slot + 1) % kMaxVoices);
            return;
        }
    }

    // 2. Zero-drop steal path: recycle the oldest playing voice immediately so rapid fire never drops shots
    size_t victimSlot = m_nextVoice % kMaxVoices;
    u64 oldestToken = m_voices[victimSlot].ageToken;
    for (size_t i = 0; i < kMaxVoices; ++i) {
        if (m_voices[i].ageToken < oldestToken) {
            oldestToken = m_voices[i].ageToken;
            victimSlot = i;
        }
    }
    Voice& victim = m_voices[victimSlot];
    u32 expected = VoicePlaying;
    if (victim.state.compare_exchange_strong(expected, VoiceUpdating, std::memory_order_acq_rel) ||
        (expected == VoiceFree &&
         victim.state.compare_exchange_strong(expected, VoiceUpdating, std::memory_order_acq_rel))) {
        victim.clipIndex = idx;
        victim.ageToken = token;
        victim.cursor = 0.0;
        victim.pitch = clampedPitch;
        victim.volume = clampedVol;
        victim.state.store(VoicePlaying, std::memory_order_release);
        m_nextVoice = static_cast<u32>((victimSlot + 1) % kMaxVoices);
    }
}

const char* AudioEngine::statusText() const noexcept {
    if (!m_impl) {
        return "DISABLED";
    }
    return m_active.load(std::memory_order_relaxed) ? m_impl->backendName : "PAUSED";
}

} // namespace g68
