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
    f32 resolutionScale = 0.88f;    // 0.88 (TU2X->100%), 0.78 (TU2X->100%), 0.68
    u32 shadowMapResolution = 2048; // 2048, 1024, 512
    f32 maxAnisotropy = 8.0f;       // 8.0, 4.0, 1.0
    u32 targetFrameRate = 120;      // 120, 60
    bool ssaoEnabled = true;        // Half-res Analytical GTAO + Contact Shadows
    bool bloomEnabled = true;       // 13-tap Karis HDR Bloom pyramid
    bool fxaaEnabled = true;        // Edge smoothing + RCAS sharpening
    bool colorGradeEnabled = true;  // Lifted IW9 ACES Filmic + perceptual split-tone
    bool temporalEnabled = true;    // Arm ASR / Filmic TU2X Temporal Upscaler
    bool isCustom = false;

    static constexpr GraphicsQualityProfile fromTier(QualityTier t) noexcept {
        switch (t) {
            case QualityTier::Ultra_Flagship_120FPS:
                return {t, "ULTRA", 0.88f, 2048, 8.0f, 120, true, true, true, true, true, false};
            case QualityTier::Balanced_60FPS:
                return {t, "BALANCED", 0.78f, 1024, 4.0f, 60, true, true, true, true, true, false};
            case QualityTier::Low_Mobile_60FPS:
            default:
                return {QualityTier::Low_Mobile_60FPS, "LOW", 0.68f, 512, 1.0f, 60, false, false, false, true, false, false};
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
