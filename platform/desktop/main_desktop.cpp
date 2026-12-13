#include "engine/EngineApp.hpp"
#include "platform/desktop/DesktopServices.hpp"

#include <GLFW/glfw3.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct DesktopInputContext {
    g68::InputState* input = nullptr;
    g68::EngineApp* app = nullptr;
    bool firstMouse = true;
    g68::f64 lastMouseX = 0.0;
    g68::f64 lastMouseY = 0.0;
    bool prevQ = false;
    bool prevR = false;
    bool prevE = false;
    bool prevI = false;
    bool prev1 = false;
    bool prev2 = false;
    bool prevF2 = false;
    bool prevF3 = false;
    bool prevB = false;
    bool prevEsc = false;
    bool prevEnter = false;
    bool prevSpace = false;
    bool prevLmb = false;
    bool prev7 = false;
    bool prev8 = false;
    bool prev9 = false;
    bool prev0 = false;
    bool prev4 = false;
    bool prevG = false;
    bool prevT = false;
    bool prevF = false;
    bool prevZ = false;
    bool prevX = false;
    bool prevH = false;
    bool prevV = false;
    bool prevU = false;
    bool prevUiInteractive = true;
};

void onFramebufferResize(GLFWwindow* win, int width, int height) {
    auto* ctx = static_cast<DesktopInputContext*>(glfwGetWindowUserPointer(win));
    if (ctx && ctx->app && width > 0 && height > 0) {
        ctx->app->onResize({static_cast<g68::u32>(width), static_cast<g68::u32>(height)});
    }
}

void onCursorPos(GLFWwindow* win, double xpos, double ypos) {
    auto* ctx = static_cast<DesktopInputContext*>(glfwGetWindowUserPointer(win));
    if (!ctx || !ctx->input) {
        return;
    }
    if (ctx->app && ctx->app->isUiInteractive()) {
        ctx->lastMouseX = xpos;
        ctx->lastMouseY = ypos;
        ctx->firstMouse = true;
        return;
    }
    if (ctx->firstMouse) {
        ctx->lastMouseX = xpos;
        ctx->lastMouseY = ypos;
        ctx->firstMouse = false;
        return;
    }
    constexpr double kSens = 0.0022;
    ctx->input->lookDeltaX += static_cast<g68::f32>((xpos - ctx->lastMouseX) * kSens);
    ctx->input->lookDeltaY += static_cast<g68::f32>((ypos - ctx->lastMouseY) * kSens);
    ctx->lastMouseX = xpos;
    ctx->lastMouseY = ypos;
}

} // namespace

int main(int argc, char** argv) {
    bool headlessCheck = false;
    int smokeFrames = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless-check") == 0) {
            headlessCheck = true;
        } else if (std::strncmp(argv[i], "--smoke-frames=", 15) == 0) {
            smokeFrames = std::atoi(argv[i] + 15);
        }
    }

    const char* displayEnv = std::getenv("DISPLAY");
    const char* waylandEnv = std::getenv("WAYLAND_DISPLAY");
    if (headlessCheck || ((!displayEnv || displayEnv[0] == '\0') && (!waylandEnv || waylandEnv[0] == '\0'))) {
        std::printf("G68 desktop_preview: no active X11/Wayland display; skipping live GLFW window.\n");
        return 0;
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to initialize GLFW\n");
        return 1;
    }
    if (!glfwVulkanSupported()) {
        std::fprintf(stderr, "GLFW reports Vulkan is not supported\n");
        glfwTerminate();
        return 1;
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(1280, 720, "G68 Mobile-First Vulkan FPS Engine", nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "Failed to create GLFW window\n");
        glfwTerminate();
        return 1;
    }

    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);

    g68::DesktopServices services(window, G68_ASSET_ROOT);
    g68::EngineApp app;
    if (!app.init(services, /*preferDiscreteGpu=*/true, /*preferFifo=*/false, /*isAndroid=*/false)) {
        std::fprintf(stderr, "Failed to initialize EngineApp\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    g68::InputState input;
    DesktopInputContext ctx;
    ctx.input = &input;
    ctx.app = &app;
    glfwSetWindowUserPointer(window, &ctx);
    glfwSetFramebufferSizeCallback(window, onFramebufferResize);
    glfwSetCursorPosCallback(window, onCursorPos);

    auto prevTime = std::chrono::steady_clock::now();
    int renderedFrames = 0;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const bool escNow = glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
        if (escNow && !ctx.prevEsc) {
            if (app.isHudEditorOpen()) {
                input.toggleHudEditorPressed = true;
            } else if (app.isArmoryOpen()) {
                input.toggleArmoryPressed = true;
            } else if (app.isSettingsOpen()) {
                input.toggleSettingsPressed = true;
            } else if (app.screen() == g68::AppScreen::MapSelect) {
                input.uiBackPressed = true;
            } else if (app.screen() == g68::AppScreen::Playing) {
                input.toggleSettingsPressed = true;
            } else {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            }
        }
        ctx.prevEsc = escNow;

        const bool enterNow = glfwGetKey(window, GLFW_KEY_ENTER) == GLFW_PRESS;
        if (enterNow && !ctx.prevEnter) {
            input.uiConfirmPressed = true;
        }
        ctx.prevEnter = enterNow;

        const bool f2Now = glfwGetKey(window, GLFW_KEY_F2) == GLFW_PRESS ||
                           glfwGetKey(window, GLFW_KEY_O) == GLFW_PRESS;
        input.settingsBtnHeld = f2Now;
        if (f2Now && !ctx.prevF2) {
            input.toggleSettingsPressed = true;
        }
        ctx.prevF2 = f2Now;

        const bool bNow = glfwGetKey(window, GLFW_KEY_B) == GLFW_PRESS;
        input.armoryBtnHeld = bNow;
        if (bNow && !ctx.prevB) {
            input.toggleArmoryPressed = true;
        }
        ctx.prevB = bNow;

        const bool hNow = glfwGetKey(window, GLFW_KEY_H) == GLFW_PRESS;
        if (hNow && !ctx.prevH) {
            input.toggleHudEditorPressed = true;
        }
        ctx.prevH = hNow;

        const bool vNow = glfwGetKey(window, GLFW_KEY_V) == GLFW_PRESS;
        if (vNow && !ctx.prevV) {
            input.pingPressed = true;
        }
        ctx.prevV = vNow;

        const bool uNow = glfwGetKey(window, GLFW_KEY_U) == GLFW_PRESS;
        if (uNow && !ctx.prevU) {
            input.scorestreakPressed = true;
        }
        ctx.prevU = uNow;

        const bool w = glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS;
        const bool s = glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS;
        const bool a = glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS;
        const bool d = glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS;
        input.moveY = (w ? 1.0f : 0.0f) - (s ? 1.0f : 0.0f);
        input.moveX = (d ? 1.0f : 0.0f) - (a ? 1.0f : 0.0f);
        input.sprint = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS;
        input.crouchOrSlide = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                              glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS;

        const bool spaceNow = glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS;
        input.jumpHeld = spaceNow;
        input.jumpPressed = spaceNow && !ctx.prevSpace;
        ctx.prevSpace = spaceNow;

        const bool qNow = glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS;
        if (qNow && !ctx.prevQ) {
            input.cycleQualityPressed = true;
        }
        ctx.prevQ = qNow;

        const bool rNow = glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS;
        input.reloadHeld = rNow;
        input.reloadPressed = rNow && !ctx.prevR;
        ctx.prevR = rNow;

        const bool k1Now = glfwGetKey(window, GLFW_KEY_1) == GLFW_PRESS;
        if (k1Now && !ctx.prev1) {
            input.selectWeaponSlot = 0;
        }
        ctx.prev1 = k1Now;

        const bool k2Now = glfwGetKey(window, GLFW_KEY_2) == GLFW_PRESS;
        if (k2Now && !ctx.prev2) {
            input.selectWeaponSlot = 1;
        }
        ctx.prev2 = k2Now;

        const bool k4Now = glfwGetKey(window, GLFW_KEY_4) == GLFW_PRESS;
        input.plateArmorHeld = k4Now;
        if (k4Now && !ctx.prev4) input.plateArmorPressed = true;
        ctx.prev4 = k4Now;

        const bool gNow = glfwGetKey(window, GLFW_KEY_G) == GLFW_PRESS;
        if (gNow && !ctx.prevG) input.throwFragPressed = true;
        ctx.prevG = gNow;

        const bool tNow = glfwGetKey(window, GLFW_KEY_T) == GLFW_PRESS;
        if (tNow && !ctx.prevT) input.throwSmokePressed = true;
        ctx.prevT = tNow;

        const bool fNow = glfwGetKey(window, GLFW_KEY_F) == GLFW_PRESS;
        if (fNow && !ctx.prevF) input.throwFlashPressed = true;
        ctx.prevF = fNow;

        const bool zNow = glfwGetKey(window, GLFW_KEY_Z) == GLFW_PRESS;
        if (zNow && !ctx.prevZ) input.pronePressed = true;
        ctx.prevZ = zNow;

        const bool xNow = glfwGetKey(window, GLFW_KEY_X) == GLFW_PRESS;
        if (xNow && !ctx.prevX) input.divePressed = true;
        ctx.prevX = xNow;

        const bool eNow = glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS;
        input.swapWeaponHeld = eNow;
        input.swapWeaponPressed = eNow && !ctx.prevE;
        ctx.prevE = eNow;

        const bool iNow = glfwGetKey(window, GLFW_KEY_I) == GLFW_PRESS ||
                          glfwGetKey(window, GLFW_KEY_Y) == GLFW_PRESS;
        input.inspectHeld = iNow;
        input.inspectPressed = iNow && !ctx.prevI;
        ctx.prevI = iNow;

        const bool f3Now = glfwGetKey(window, GLFW_KEY_F3) == GLFW_PRESS ||
                           glfwGetKey(window, GLFW_KEY_TAB) == GLFW_PRESS;
        input.telemetryPillHeld = f3Now;
        if (f3Now && !ctx.prevF3) {
            input.toggleTelemetryPressed = true;
        }
        ctx.prevF3 = f3Now;

        // Delta Force Firing Range hotkeys: 7=Armor Lv.0-6, 8=Moving Rail Speed, 9=30s Drill, 0=Reset
        const bool k7Now = glfwGetKey(window, GLFW_KEY_7) == GLFW_PRESS;
        if (k7Now && !ctx.prev7) input.rangeCycleArmorPressed = true;
        ctx.prev7 = k7Now;

        const bool k8Now = glfwGetKey(window, GLFW_KEY_8) == GLFW_PRESS;
        if (k8Now && !ctx.prev8) input.rangeCycleMovePressed = true;
        ctx.prev8 = k8Now;

        const bool k9Now = glfwGetKey(window, GLFW_KEY_9) == GLFW_PRESS;
        if (k9Now && !ctx.prev9) input.rangeToggleDrillPressed = true;
        ctx.prev9 = k9Now;

        const bool k0Now = glfwGetKey(window, GLFW_KEY_0) == GLFW_PRESS;
        if (k0Now && !ctx.prev0) input.rangeResetPressed = true;
        ctx.prev0 = k0Now;

        const bool lmbNow = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        const bool lmbJustPressed = lmbNow && !ctx.prevLmb;
        const bool lmbJustReleased = !lmbNow && ctx.prevLmb;
        ctx.prevLmb = lmbNow;

        if (app.isUiInteractive()) {
            input.adsHeld = false;
            input.fireHeld = false;
            input.rightFireHeld = false;
            input.fireJustPressed = false;
            double mx = 0.0, my = 0.0;
            int winW = 1, winH = 1;
            glfwGetCursorPos(window, &mx, &my);
            glfwGetWindowSize(window, &winW, &winH);
            const auto logExt = app.logicalExtent();
            const g68::f32 sx = (winW > 0) ? (static_cast<g68::f32>(logExt.width) / static_cast<g68::f32>(winW)) : 1.0f;
            const g68::f32 sy = (winH > 0) ? (static_cast<g68::f32>(logExt.height) / static_cast<g68::f32>(winH)) : 1.0f;
            const g68::f32 lx = static_cast<g68::f32>(mx) * sx;
            const g68::f32 ly = static_cast<g68::f32>(my) * sy;
            input.uiPointerDown = lmbNow;
            input.uiPointerJustReleased = lmbJustReleased;
            input.uiPointerX = lx;
            input.uiPointerY = ly;
            if (lmbJustPressed) {
                input.uiTapJustPressed = true;
                input.uiTapX = lx;
                input.uiTapY = ly;
            }
        } else {
            input.uiPointerDown = false;
            input.adsHeld = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
            input.fireHeld = lmbNow;
            input.rightFireHeld = lmbNow;
            input.fireJustPressed = lmbJustPressed;
        }

        const auto now = std::chrono::steady_clock::now();
        const g68::f32 dt = std::chrono::duration<g68::f32>(now - prevTime).count();
        prevTime = now;

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        if (fbW > 0 && fbH > 0) {
            if (smokeFrames > 0 && renderedFrames == 1) {
                input.fireJustPressed = true; // Exercise Jolt CastRay, tracer/sparks, shells, smoke, decals, flash
            }
            if (smokeFrames > 0 && renderedFrames == 2) {
                input.cycleQualityPressed = true; // Exercise Balanced 85% resolve pass
            }
            if (smokeFrames > 0 && renderedFrames == 3) {
                input.reloadPressed = true; // Exercise tactical reload state machine & audio cues
            }
            app.tick(dt, input);
            const bool uiNow = app.isUiInteractive();
            if (uiNow != ctx.prevUiInteractive) {
                glfwSetInputMode(window, GLFW_CURSOR, uiNow ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
                ctx.firstMouse = true;
                ctx.prevUiInteractive = uiNow;
            }
            ++renderedFrames;
            if (smokeFrames > 0 && renderedFrames >= smokeFrames) {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            }
        }
    }

    app.shutdown(services);
    glfwDestroyWindow(window);
    glfwTerminate();
    std::printf("G68 desktop_preview rendered %d frames cleanly.\n", renderedFrames);
    return 0;
}
