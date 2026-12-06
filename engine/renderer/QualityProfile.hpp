#pragma once

#include "engine/core/Types.hpp"

namespace g68 {

enum class QualityTier : u32 {
    Ultra_Flagship_120FPS = 0,
    Balanced_60FPS = 1,
    Low_Mobile_60FPS = 2,
};

struct GraphicsQualityProfile {
    QualityTier tier = QualityTier::Ultra_Flagship_120FPS;
    const char* name = "ULTRA";
    f32 resolutionScale = 1.0f;     // 1.00, 0.85, 0.70
    u32 shadowMapResolution = 2048; // 2048, 1024, 512
    f32 maxAnisotropy = 8.0f;       // 8.0, 4.0, 1.0
    u32 targetFrameRate = 120;      // 120, 60
    bool ssaoEnabled = true;        // Half-res Horizon-Based SSAO (Ultra = ON, Balanced/Low = OFF)
    bool bloomEnabled = true;       // 2-pass quarter-res Kawase HDR Bloom
    bool fxaaEnabled = true;        // Single-pass FXAA 3.11 edge smoothing
    bool colorGradeEnabled = true;  // Gritty military tactical split-tone & S-curve
    bool isCustom = false;

    static constexpr GraphicsQualityProfile fromTier(QualityTier t) noexcept {
        switch (t) {
            case QualityTier::Ultra_Flagship_120FPS:
                return {t, "ULTRA", 1.0f, 2048, 8.0f, 120, true, true, true, true, false};
            case QualityTier::Balanced_60FPS:
                return {t, "BALANCED", 0.85f, 1024, 4.0f, 60, false, true, true, true, false};
            case QualityTier::Low_Mobile_60FPS:
            default:
                return {QualityTier::Low_Mobile_60FPS, "LOW", 0.70f, 512, 1.0f, 60, false, false, false, true, false};
        }
    }

    static constexpr QualityTier nextTier(QualityTier t) noexcept {
        return static_cast<QualityTier>((static_cast<u32>(t) + 1u) % 3u);
    }

    const char* displayLabel() const noexcept {
        return isCustom ? "CUSTOM" : name;
    }
};

} // namespace g68
