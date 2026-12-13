#pragma once

#include "engine/core/Types.hpp"

namespace g68 {

struct InputState {
    // Normalized movement axes [-1, 1]
    f32 moveX = 0.0f; // Strafe right (+), left (-)
    f32 moveY = 0.0f; // Forward (+), backward (-)

    // Look delta in radians (accumulated per frame and consumed)
    f32 lookDeltaX = 0.0f; // Yaw
    f32 lookDeltaY = 0.0f; // Pitch

    bool sprint = false;
    bool tacSprint = false;
    bool crouchOrSlide = false;
    bool pronePressed = false;
    bool divePressed = false;
    bool jumpPressed = false;
    bool jumpHeld = false;
    bool adsHeld = false;
    bool fireHeld = false;
    bool leftFireHeld = false;
    bool rightFireHeld = false;
    bool fireJustPressed = false;
    bool reloadPressed = false;
    bool reloadHeld = false;
    bool qualityHeld = false;
    bool swapWeaponPressed = false;
    bool swapWeaponHeld = false;
    bool inspectPressed = false;
    bool inspectHeld = false;
    bool plateArmorPressed = false;
    bool plateArmorHeld = false;
    bool throwFragPressed = false;
    bool throwSmokePressed = false;
    bool throwFlashPressed = false;
    bool pingPressed = false;
    bool scorestreakPressed = false;
    i32 selectWeaponSlot = -1; // -1 = none, 0 = primary, 1 = secondary
    bool toggleTelemetryPressed = false;
    bool telemetryPillHeld = false;

    // Cycle quality profile debug trigger, Graphics Settings, Warzone Armory & HUD Customizer modals
    bool cycleQualityPressed = false;
    bool toggleSettingsPressed = false;
    bool settingsBtnHeld = false;
    bool toggleArmoryPressed = false;
    bool armoryBtnHeld = false;
    bool toggleHudEditorPressed = false;
    bool uiTapJustPressed = false;
    f32 uiTapX = 0.0f;
    f32 uiTapY = 0.0f;
    bool uiPointerDown = false;
    bool uiPointerJustReleased = false;
    f32 uiPointerX = 0.0f;
    f32 uiPointerY = 0.0f;
    bool uiConfirmPressed = false;
    bool uiBackPressed = false;

    // Delta Force Firing Range quick-action triggers (desktop keys 7/8/9/0 or HUD touch buttons)
    bool rangeCycleArmorPressed = false;
    bool rangeCycleMovePressed = false;
    bool rangeToggleDrillPressed = false;
    bool rangeResetPressed = false;

    // Logical screen dimensions (in pixels, post-orientation) for touch HUD
    f32 screenWidth = 1280.0f;
    f32 screenHeight = 720.0f;

    // Touch feedback coordinates (for HUD visualization on Android)
    bool leftStickActive = false;
    f32 leftStickOriginX = 0.0f;
    f32 leftStickOriginY = 0.0f;
    f32 leftStickCurrX = 0.0f;
    f32 leftStickCurrY = 0.0f;
};

} // namespace g68
