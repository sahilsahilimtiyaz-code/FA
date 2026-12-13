#include "engine/EngineApp.hpp"
#include "platform/android/AndroidServices.hpp"

#include <game-activity/native_app_glue/android_native_app_glue.h>
#include <android/window.h>
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace {

using PFN_ANativeWindow_setFrameRate = int32_t (*)(ANativeWindow*, float, int8_t);
using PFN_ANativeWindow_setFrameRateWithChangeStrategy = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);

void applyFrameRateHint(ANativeWindow* window, g68::u32 targetFps) {
    if (!window) {
        return;
    }
    // API 31+ constants:
    // ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT = 0, FIXED_SOURCE = 1
    // ANATIVEWINDOW_CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS = 0, ALWAYS = 1
    const int8_t compatibility = (targetFps >= 90u) ? 1 : 0;
    const int8_t changeStrategy = (targetFps >= 90u) ? 1 : 0;

    static auto fnSetFrameRateStrategy = reinterpret_cast<PFN_ANativeWindow_setFrameRateWithChangeStrategy>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRateWithChangeStrategy"));
    if (fnSetFrameRateStrategy) {
        fnSetFrameRateStrategy(window, static_cast<float>(targetFps), compatibility, changeStrategy);
        return;
    }
    static auto fnSetFrameRate = reinterpret_cast<PFN_ANativeWindow_setFrameRate>(
        dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate"));
    if (fnSetFrameRate) {
        fnSetFrameRate(window, static_cast<float>(targetFps), compatibility);
    }
}

struct TouchState {
    int32_t uiPointerId = -1;
    int32_t movePointerId = -1;
    int32_t lookPointerId = -1;
    int32_t leftFirePointerId = -1;
    int32_t firePointerId = -1;
    int32_t adsPointerId = -1;
    int32_t jumpPointerId = -1;
    int32_t slidePointerId = -1;
    int32_t reloadPointerId = -1;
    int32_t swapPointerId = -1;
    int32_t inspectPointerId = -1;
    int32_t platePointerId = -1;
    int32_t qualityPointerId = -1;
    int32_t armoryPointerId = -1;
    int32_t telemetryPointerId = -1;

    g68::f32 moveOriginX = 0.0f;
    g68::f32 moveOriginY = 0.0f;
    g68::f32 lookLastX = 0.0f;
    g68::f32 lookLastY = 0.0f;
};

struct AThermalManager;
using PFN_AThermal_acquireManager = AThermalManager* (*)();
using PFN_AThermal_releaseManager = void (*)(AThermalManager*);
using PFN_AThermal_getThermalHeadroom = float (*)(AThermalManager*, int32_t);

struct AndroidRuntime {
    std::unique_ptr<g68::AndroidServices> services;
    std::unique_ptr<g68::EngineApp> engine;
    g68::InputState input;
    TouchState touch;
    AThermalManager* thermalMgr = nullptr;
    PFN_AThermal_releaseManager fnReleaseThermal = nullptr;
    PFN_AThermal_getThermalHeadroom fnGetThermalHeadroom = nullptr;
    g68::f32 thermalPollTimer = 10.0f;
    g68::u32 lastAppliedFps = 0;
    bool animating = false;
    bool initialized = false;
};

void processMotionEvent(AndroidRuntime& rt, const GameActivityMotionEvent& ev,
                        g68::f32 viewW, g68::f32 viewH) {
    if (!rt.engine) {
        return;
    }
    const g68::Extent2D logExt = rt.engine->logicalExtent();
    const g68::f32 W = static_cast<g68::f32>(std::max(1u, logExt.width));
    const g68::f32 H = static_cast<g68::f32>(std::max(1u, logExt.height));
    const g68::f32 scaleX = (viewW > 1.0f) ? (W / viewW) : 1.0f;
    const g68::f32 scaleY = (viewH > 1.0f) ? (H / viewH) : 1.0f;

    // Single source of truth shared with TelemetryHud rendering (tracks live custom positions/scales)
    const g68::HudCustomizationConfig& hcfg = rt.engine->hudConfig();
    const g68::HudLayout layout = g68::TelemetryHud::computeLayout(W, H, &hcfg);
    auto isVis = [&](g68::HudWidgetId id) -> bool {
        return hcfg.widgets[static_cast<size_t>(id)].visible;
    };

    const int32_t action = ev.action & AMOTION_EVENT_ACTION_MASK;
    const int32_t actionIndex = (ev.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                                AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

    if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        if (actionIndex >= 0 && actionIndex < static_cast<int32_t>(ev.pointerCount)) {
            const auto& ptr = ev.pointers[actionIndex];
            const g68::f32 x = GameActivityPointerAxes_getX(&ptr) * scaleX;
            const g68::f32 y = GameActivityPointerAxes_getY(&ptr) * scaleY;

            // When menus, Settings, Armory, or HUD Customizer are open, route taps & drags to UI hit-testing
            if (rt.engine->isUiInteractive()) {
                if (rt.touch.uiPointerId == -1) {
                    rt.touch.uiPointerId = ptr.id;
                }
                rt.input.uiTapJustPressed = true;
                rt.input.uiTapX = x;
                rt.input.uiTapY = y;
                rt.input.uiPointerDown = true;
                rt.input.uiPointerX = x;
                rt.input.uiPointerY = y;
            } else if (layout.qualityBtn.contains(x, y)) {
                rt.touch.qualityPointerId = ptr.id;
                rt.input.qualityHeld = true;
                rt.input.settingsBtnHeld = true;
                rt.input.toggleSettingsPressed = true;
            } else if (isVis(g68::HudWidgetId::SquadPanel) && layout.telemetryPill.contains(x, y)) {
                rt.touch.telemetryPointerId = ptr.id;
                rt.input.telemetryPillHeld = true;
                rt.input.toggleTelemetryPressed = true;
            } else if (isVis(g68::HudWidgetId::Backpack) && layout.hudArmoryBtn.contains(x, y)) {
                rt.touch.armoryPointerId = ptr.id;
                rt.input.armoryBtnHeld = true;
                rt.input.toggleArmoryPressed = true;
            } else if (layout.hudSlot0Btn.contains(x, y)) {
                rt.input.selectWeaponSlot = 0;
            } else if (layout.hudSlot1Btn.contains(x, y)) {
                rt.input.selectWeaponSlot = 1;
            } else if (rt.engine->isFiringRangeActive() && layout.rangeArmorBtn.contains(x, y)) {
                rt.input.rangeCycleArmorPressed = true;
            } else if (rt.engine->isFiringRangeActive() && layout.rangeMoveBtn.contains(x, y)) {
                rt.input.rangeCycleMovePressed = true;
            } else if (rt.engine->isFiringRangeActive() && layout.rangeDrillBtn.contains(x, y)) {
                rt.input.rangeToggleDrillPressed = true;
            } else if (rt.engine->isFiringRangeActive() && layout.rangeResetBtn.contains(x, y)) {
                rt.input.rangeResetPressed = true;
            } else if (isVis(g68::HudWidgetId::LeftFire) && layout.leftFireBtn.contains(x, y)) {
                rt.touch.leftFirePointerId = ptr.id;
                rt.input.leftFireHeld = true;
                rt.input.fireHeld = true;
                rt.input.fireJustPressed = true;
            } else if (isVis(g68::HudWidgetId::RightFire) && layout.fireBtn.contains(x, y)) {
                rt.touch.firePointerId = ptr.id;
                rt.input.rightFireHeld = true;
                rt.input.fireHeld = true;
                rt.input.fireJustPressed = true;
            } else if (isVis(g68::HudWidgetId::AdsScope) && layout.adsBtn.contains(x, y)) {
                rt.touch.adsPointerId = ptr.id;
                rt.input.adsHeld = true;
            } else if (isVis(g68::HudWidgetId::Jump) && layout.jumpBtn.contains(x, y)) {
                rt.touch.jumpPointerId = ptr.id;
                rt.input.jumpHeld = true;
                rt.input.jumpPressed = true;
            } else if (isVis(g68::HudWidgetId::Crouch) && layout.slideBtn.contains(x, y)) {
                rt.touch.slidePointerId = ptr.id;
                rt.input.crouchOrSlide = true;
            } else if (isVis(g68::HudWidgetId::Reload) && layout.reloadBtn.contains(x, y)) {
                rt.touch.reloadPointerId = ptr.id;
                rt.input.reloadHeld = true;
                rt.input.reloadPressed = true;
            } else if (isVis(g68::HudWidgetId::Inspect) && layout.inspectBtn.contains(x, y)) {
                rt.touch.inspectPointerId = ptr.id;
                rt.input.inspectHeld = true;
                rt.input.inspectPressed = true;
            } else if (isVis(g68::HudWidgetId::ArmorPlate) && layout.plateBtn.contains(x, y)) {
                rt.touch.platePointerId = ptr.id;
                rt.input.plateArmorHeld = true;
                rt.input.plateArmorPressed = true;
            } else if (isVis(g68::HudWidgetId::Ping) && layout.pingBtn.contains(x, y)) {
                rt.input.pingPressed = true;
            } else if (isVis(g68::HudWidgetId::Scorestreak) && layout.scorestreakBtn.contains(x, y)) {
                rt.input.scorestreakPressed = true;
            } else if (layout.fragBtn.contains(x, y)) {
                rt.input.throwFragPressed = true;
            } else if (layout.smokeBtn.contains(x, y)) {
                rt.input.throwSmokePressed = true;
            } else if ((layout.moveStickRect.contains(x, y) || x < W * 0.45f) && rt.touch.movePointerId == -1) {
                rt.touch.movePointerId = ptr.id;
                rt.touch.moveOriginX = x;
                rt.touch.moveOriginY = y;
                rt.input.leftStickActive = true;
                rt.input.leftStickOriginX = x;
                rt.input.leftStickOriginY = y;
                rt.input.leftStickCurrX = x;
                rt.input.leftStickCurrY = y;
            } else if (rt.touch.lookPointerId == -1) {
                rt.touch.lookPointerId = ptr.id;
                rt.touch.lookLastX = x;
                rt.touch.lookLastY = y;
            }
        }
    } else if (action == AMOTION_EVENT_ACTION_MOVE) {
        for (uint32_t i = 0; i < ev.pointerCount; ++i) {
            const auto& ptr = ev.pointers[i];
            const g68::f32 x = GameActivityPointerAxes_getX(&ptr) * scaleX;
            const g68::f32 y = GameActivityPointerAxes_getY(&ptr) * scaleY;

            if (ptr.id == rt.touch.uiPointerId && rt.engine->isUiInteractive()) {
                rt.input.uiPointerDown = true;
                rt.input.uiPointerX = x;
                rt.input.uiPointerY = y;
            } else if (ptr.id == rt.touch.movePointerId) {
                const g68::f32 maxRadius = std::max(44.0f, layout.moveStickRect.w * 0.48f);
                const g68::f32 dx = x - rt.touch.moveOriginX;
                const g68::f32 dy = y - rt.touch.moveOriginY;
                const g68::f32 dist = std::sqrt(dx * dx + dy * dy);
                const g68::f32 clampedDist = std::min(dist, maxRadius);
                const g68::f32 nx = (dist > 1.0f) ? (dx / dist) * (clampedDist / maxRadius) : 0.0f;
                const g68::f32 ny = (dist > 1.0f) ? (dy / dist) * (clampedDist / maxRadius) : 0.0f;
                rt.input.moveX = nx;
                rt.input.moveY = -ny;
                rt.input.sprint = (ny < -0.74f);
                rt.input.tacSprint = (ny < -0.92f);
                rt.input.leftStickCurrX = rt.touch.moveOriginX + (dist > 1.0f ? (dx / dist) * clampedDist : 0.0f);
                rt.input.leftStickCurrY = rt.touch.moveOriginY + (dist > 1.0f ? (dy / dist) * clampedDist : 0.0f);
            } else if (ptr.id == rt.touch.lookPointerId) {
                const g68::f32 sens = 0.0028f;
                rt.input.lookDeltaX += (x - rt.touch.lookLastX) * sens;
                rt.input.lookDeltaY += (y - rt.touch.lookLastY) * sens;
                rt.touch.lookLastX = x;
                rt.touch.lookLastY = y;
            }
        }
    } else if (action == AMOTION_EVENT_ACTION_UP ||
               action == AMOTION_EVENT_ACTION_POINTER_UP ||
               action == AMOTION_EVENT_ACTION_CANCEL) {
        auto releaseId = [&](int32_t id) {
            if (id < 0) {
                return;
            }
            if (id == rt.touch.uiPointerId) {
                rt.touch.uiPointerId = -1;
                rt.input.uiPointerDown = false;
                rt.input.uiPointerJustReleased = true;
            }
            if (id == rt.touch.movePointerId) {
                rt.touch.movePointerId = -1;
                rt.input.moveX = 0.0f;
                rt.input.moveY = 0.0f;
                rt.input.sprint = false;
                rt.input.tacSprint = false;
                rt.input.leftStickActive = false;
            }
            if (id == rt.touch.lookPointerId) {
                rt.touch.lookPointerId = -1;
            }
            if (id == rt.touch.leftFirePointerId) {
                rt.touch.leftFirePointerId = -1;
                rt.input.leftFireHeld = false;
                rt.input.fireHeld = rt.input.rightFireHeld;
            }
            if (id == rt.touch.firePointerId) {
                rt.touch.firePointerId = -1;
                rt.input.rightFireHeld = false;
                rt.input.fireHeld = rt.input.leftFireHeld;
            }
            if (id == rt.touch.adsPointerId) {
                rt.touch.adsPointerId = -1;
                rt.input.adsHeld = false;
            }
            if (id == rt.touch.jumpPointerId) {
                rt.touch.jumpPointerId = -1;
                rt.input.jumpHeld = false;
            }
            if (id == rt.touch.slidePointerId) {
                rt.touch.slidePointerId = -1;
                rt.input.crouchOrSlide = false;
            }
            if (id == rt.touch.reloadPointerId) {
                rt.touch.reloadPointerId = -1;
                rt.input.reloadHeld = false;
            }
            if (id == rt.touch.swapPointerId) {
                rt.touch.swapPointerId = -1;
                rt.input.swapWeaponHeld = false;
            }
            if (id == rt.touch.inspectPointerId) {
                rt.touch.inspectPointerId = -1;
                rt.input.inspectHeld = false;
            }
            if (id == rt.touch.platePointerId) {
                rt.touch.platePointerId = -1;
                rt.input.plateArmorHeld = false;
            }
            if (id == rt.touch.qualityPointerId) {
                rt.touch.qualityPointerId = -1;
                rt.input.qualityHeld = false;
                rt.input.settingsBtnHeld = false;
            }
            if (id == rt.touch.armoryPointerId) {
                rt.touch.armoryPointerId = -1;
                rt.input.armoryBtnHeld = false;
            }
            if (id == rt.touch.telemetryPointerId) {
                rt.touch.telemetryPointerId = -1;
                rt.input.telemetryPillHeld = false;
            }
        };

        if (action == AMOTION_EVENT_ACTION_CANCEL || action == AMOTION_EVENT_ACTION_UP) {
            releaseId(rt.touch.uiPointerId);
            releaseId(rt.touch.movePointerId);
            releaseId(rt.touch.lookPointerId);
            releaseId(rt.touch.leftFirePointerId);
            releaseId(rt.touch.firePointerId);
            releaseId(rt.touch.adsPointerId);
            releaseId(rt.touch.jumpPointerId);
            releaseId(rt.touch.slidePointerId);
            releaseId(rt.touch.reloadPointerId);
            releaseId(rt.touch.swapPointerId);
            releaseId(rt.touch.inspectPointerId);
            releaseId(rt.touch.platePointerId);
            releaseId(rt.touch.qualityPointerId);
            releaseId(rt.touch.armoryPointerId);
            releaseId(rt.touch.telemetryPointerId);
        } else if (actionIndex >= 0 && actionIndex < static_cast<int32_t>(ev.pointerCount)) {
            releaseId(ev.pointers[actionIndex].id);
        }
    }
}

void onAppCmd(struct android_app* app, int32_t cmd) {
    auto* rt = static_cast<AndroidRuntime*>(app->userData);
    if (!rt) {
        return;
    }
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window != nullptr) {
                rt->services->setWindow(app->window);
                if (!rt->initialized) {
                    rt->initialized = rt->engine->init(*rt->services, /*preferDiscreteGpu=*/false,
                                                       /*preferFifo=*/true, /*isAndroid=*/true);
                    if (rt->initialized) {
                        rt->lastAppliedFps = rt->engine->targetFrameRate();
                        applyFrameRateHint(app->window, rt->lastAppliedFps);
                    }
                } else {
                    rt->engine->onResize(rt->services->getWindowExtent());
                    rt->lastAppliedFps = rt->engine->targetFrameRate();
                    applyFrameRateHint(app->window, rt->lastAppliedFps);
                }
                rt->animating = rt->initialized;
            }
            break;
        case APP_CMD_TERM_WINDOW:
            rt->animating = false;
            if (rt->initialized) {
                rt->engine->shutdown(*rt->services);
                rt->initialized = false;
            }
            rt->services->setWindow(nullptr);
            break;
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONFIG_CHANGED:
            if (rt->initialized && app->window != nullptr) {
                rt->engine->onResize(rt->services->getWindowExtent());
            }
            break;
        case APP_CMD_GAINED_FOCUS:
        case APP_CMD_RESUME:
            rt->animating = rt->initialized;
            if (rt->initialized) {
                rt->engine->onResume();
                if (app->window != nullptr) {
                    rt->lastAppliedFps = rt->engine->targetFrameRate();
                    applyFrameRateHint(app->window, rt->lastAppliedFps);
                }
            }
            break;
        case APP_CMD_LOST_FOCUS:
        case APP_CMD_PAUSE:
            rt->animating = false;
            if (rt->initialized) {
                rt->engine->onPause();
            }
            break;
        default:
            break;
    }
}

} // namespace

void android_main(struct android_app* app) {
    AndroidRuntime rt;
    const char* dataPath = (app->activity && app->activity->internalDataPath)
        ? app->activity->internalDataPath
        : "";
    rt.services = std::make_unique<g68::AndroidServices>(app->activity->assetManager, dataPath);
    rt.engine = std::make_unique<g68::EngineApp>();

    if (auto fnAcquire = reinterpret_cast<PFN_AThermal_acquireManager>(
            dlsym(RTLD_DEFAULT, "AThermal_acquireManager"))) {
        rt.fnReleaseThermal = reinterpret_cast<PFN_AThermal_releaseManager>(
            dlsym(RTLD_DEFAULT, "AThermal_releaseManager"));
        rt.fnGetThermalHeadroom = reinterpret_cast<PFN_AThermal_getThermalHeadroom>(
            dlsym(RTLD_DEFAULT, "AThermal_getThermalHeadroom"));
        if (rt.fnGetThermalHeadroom) {
            rt.thermalMgr = fnAcquire();
        }
    }

    app->userData = &rt;
    app->onAppCmd = onAppCmd;

    if (app->activity) {
        GameActivity_setWindowFlags(
            app->activity,
            AWINDOW_FLAG_KEEP_SCREEN_ON | AWINDOW_FLAG_FULLSCREEN,
            0);
    }

    auto prevTime = std::chrono::steady_clock::now();

    while (!app->destroyRequested) {
        int events = 0;
        android_poll_source* source = nullptr;

        while (ALooper_pollOnce(rt.animating ? 0 : -1, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) {
                source->process(app, source);
            }
            if (app->destroyRequested) {
                break;
            }
        }
        if (app->destroyRequested) {
            break;
        }

        // Consume touch events from GameActivity input buffer
        android_input_buffer* inputBuffer = android_app_swap_input_buffers(app);
        if (inputBuffer) {
            g68::f32 viewW = static_cast<g68::f32>(app->contentRect.right - app->contentRect.left);
            g68::f32 viewH = static_cast<g68::f32>(app->contentRect.bottom - app->contentRect.top);
            if (rt.engine) {
                const auto ext = rt.engine->logicalExtent();
                const bool viewLandscape = viewW >= viewH;
                const bool logiLandscape = ext.width >= ext.height;
                if (viewW <= 1.0f || viewH <= 1.0f || viewLandscape != logiLandscape) {
                    viewW = static_cast<g68::f32>(ext.width);
                    viewH = static_cast<g68::f32>(ext.height);
                }
            }
            for (uint64_t i = 0; i < inputBuffer->motionEventsCount; ++i) {
                processMotionEvent(rt, inputBuffer->motionEvents[i], viewW, viewH);
            }
            android_app_clear_motion_events(inputBuffer);
            android_app_clear_key_events(inputBuffer);
        }

        if (rt.animating && rt.initialized) {
            const auto now = std::chrono::steady_clock::now();
            const g68::f32 dt = std::chrono::duration<g68::f32>(now - prevTime).count();
            prevTime = now;

            // ADPF Thermal Governance: poll single-threaded at most once per 10s (Android power guideline)
            if (rt.thermalMgr && rt.fnGetThermalHeadroom) {
                rt.thermalPollTimer += dt;
                if (rt.thermalPollTimer >= 10.0f) {
                    rt.thermalPollTimer = 0.0f;
                    const float headroom = rt.fnGetThermalHeadroom(rt.thermalMgr, 5);
                    if (!std::isnan(headroom)) {
                        rt.engine->setAdpfThermalHeadroom(headroom);
                    }
                }
            }

            rt.engine->tick(dt, rt.input);

            const g68::u32 desiredFps = rt.engine->targetFrameRate();
            if (desiredFps != rt.lastAppliedFps && app->window != nullptr) {
                rt.lastAppliedFps = desiredFps;
                applyFrameRateHint(app->window, desiredFps);
            }
        }
    }

    if (rt.initialized) {
        rt.engine->shutdown(*rt.services);
        rt.initialized = false;
    }
    if (rt.thermalMgr && rt.fnReleaseThermal) {
        rt.fnReleaseThermal(rt.thermalMgr);
        rt.thermalMgr = nullptr;
    }
}
