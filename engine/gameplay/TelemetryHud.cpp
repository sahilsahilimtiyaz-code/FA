#include "engine/gameplay/TelemetryHud.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace g68 {

namespace {

// Compact 5x7 font bitmaps (5 columns per glyph, LSB = top row) for ASCII 32..95 (uppercase/digits/symbols)
struct Glyph5x7 {
    u8 cols[5];
};

constexpr Glyph5x7 kFontTable[64] = {
    {{0x00,0x00,0x00,0x00,0x00}}, // ' ' (32)
    {{0x00,0x00,0x5F,0x00,0x00}}, // '!'
    {{0x00,0x07,0x00,0x07,0x00}}, // '"'
    {{0x14,0x7F,0x14,0x7F,0x14}}, // '#'
    {{0x24,0x2A,0x7F,0x2A,0x12}}, // '$'
    {{0x23,0x13,0x08,0x64,0x62}}, // '%'
    {{0x36,0x49,0x55,0x22,0x50}}, // '&'
    {{0x00,0x05,0x03,0x00,0x00}}, // '\''
    {{0x00,0x1C,0x22,0x41,0x00}}, // '('
    {{0x00,0x41,0x22,0x1C,0x00}}, // ')'
    {{0x14,0x08,0x3E,0x08,0x14}}, // '*'
    {{0x08,0x08,0x3E,0x08,0x08}}, // '+'
    {{0x00,0x50,0x30,0x00,0x00}}, // ','
    {{0x08,0x08,0x08,0x08,0x08}}, // '-'
    {{0x00,0x60,0x60,0x00,0x00}}, // '.'
    {{0x20,0x10,0x08,0x04,0x02}}, // '/'
    {{0x3E,0x51,0x49,0x45,0x3E}}, // '0'
    {{0x00,0x42,0x7F,0x40,0x00}}, // '1'
    {{0x42,0x61,0x51,0x49,0x46}}, // '2'
    {{0x21,0x41,0x45,0x4B,0x31}}, // '3'
    {{0x18,0x14,0x12,0x7F,0x10}}, // '4'
    {{0x27,0x45,0x45,0x45,0x39}}, // '5'
    {{0x3C,0x4A,0x49,0x49,0x30}}, // '6'
    {{0x01,0x71,0x09,0x05,0x03}}, // '7'
    {{0x36,0x49,0x49,0x49,0x36}}, // '8'
    {{0x06,0x49,0x49,0x29,0x1E}}, // '9'
    {{0x00,0x36,0x36,0x00,0x00}}, // ':'
    {{0x00,0x56,0x36,0x00,0x00}}, // ';'
    {{0x08,0x14,0x22,0x41,0x00}}, // '<'
    {{0x14,0x14,0x14,0x14,0x14}}, // '='
    {{0x00,0x41,0x22,0x14,0x08}}, // '>'
    {{0x02,0x01,0x51,0x09,0x06}}, // '?'
    {{0x32,0x49,0x79,0x41,0x3E}}, // '@'
    {{0x7E,0x11,0x11,0x11,0x7E}}, // 'A'
    {{0x7F,0x49,0x49,0x49,0x36}}, // 'B'
    {{0x3E,0x41,0x41,0x41,0x22}}, // 'C'
    {{0x7F,0x41,0x41,0x22,0x1C}}, // 'D'
    {{0x7F,0x49,0x49,0x49,0x41}}, // 'E'
    {{0x7F,0x09,0x09,0x09,0x01}}, // 'F'
    {{0x3E,0x41,0x49,0x49,0x7A}}, // 'G'
    {{0x7F,0x08,0x08,0x08,0x7F}}, // 'H'
    {{0x00,0x41,0x7F,0x41,0x00}}, // 'I'
    {{0x20,0x40,0x41,0x3F,0x01}}, // 'J'
    {{0x7F,0x08,0x14,0x22,0x41}}, // 'K'
    {{0x7F,0x40,0x40,0x40,0x40}}, // 'L'
    {{0x7F,0x02,0x0C,0x02,0x7F}}, // 'M'
    {{0x7F,0x04,0x08,0x10,0x7F}}, // 'N'
    {{0x3E,0x41,0x41,0x41,0x3E}}, // 'O'
    {{0x7F,0x09,0x09,0x09,0x06}}, // 'P'
    {{0x3E,0x41,0x51,0x21,0x5E}}, // 'Q'
    {{0x7F,0x09,0x19,0x29,0x46}}, // 'R'
    {{0x46,0x49,0x49,0x49,0x31}}, // 'S'
    {{0x01,0x01,0x7F,0x01,0x01}}, // 'T'
    {{0x3F,0x40,0x40,0x40,0x3F}}, // 'U'
    {{0x1F,0x20,0x40,0x20,0x1F}}, // 'V'
    {{0x3F,0x40,0x38,0x40,0x3F}}, // 'W'
    {{0x63,0x14,0x08,0x14,0x63}}, // 'X'
    {{0x07,0x08,0x70,0x08,0x07}}, // 'Y'
    {{0x61,0x51,0x49,0x45,0x43}}, // 'Z'
    {{0x00,0x7F,0x41,0x41,0x00}}, // '['
    {{0x02,0x04,0x08,0x10,0x20}}, // '\'
    {{0x00,0x41,0x41,0x7F,0x00}}, // ']'
    {{0x04,0x02,0x01,0x02,0x04}}, // '^'
    {{0x40,0x40,0x40,0x40,0x40}}, // '_'
};

u32 mapCharIndex(char c) noexcept {
    if (c >= 'a' && c <= 'z') {
        c = static_cast<char>(c - 'a' + 'A');
    }
    if (c < 32 || c > 95) {
        return 0;
    }
    return static_cast<u32>(c - 32);
}

f32 measureTextWidth(const char* text, f32 scale) noexcept {
    if (!text || text[0] == '\0') return 0.0f;
    const size_t len = std::strlen(text);
    return (static_cast<f32>(len) * 6.0f - 1.0f) * scale;
}

} // namespace

void TelemetryHud::init() {
    m_vertices.init(kMaxQuads * 4);
    m_indices.init(kMaxQuads * 6);
}

std::vector<u8> TelemetryHud::buildFontAtlasPixels() const {
    std::vector<u8> pixels(kAtlasWidth * kAtlasHeight, 0);
    for (u32 glyphIdx = 0; glyphIdx < 64; ++glyphIdx) {
        const u32 cellX = (glyphIdx % 16) * 8;
        const u32 cellY = (glyphIdx / 16) * 8;
        const Glyph5x7& g = kFontTable[glyphIdx];
        for (u32 col = 0; col < 5; ++col) {
            for (u32 row = 0; row < 7; ++row) {
                if ((g.cols[col] >> row) & 1u) {
                    pixels[(cellY + row) * kAtlasWidth + (cellX + col)] = 255;
                }
            }
        }
    }
    return pixels;
}

void TelemetryHud::pushSolidRect(f32 x, f32 y, f32 w, f32 h, glm::vec4 color) noexcept {
    if (m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
        return;
    }
    const u16 base = static_cast<u16>(m_vertices.size());
    const glm::vec2 noTex(-1.0f, -1.0f);
    m_vertices.push_back({{x, y}, noTex, color});
    m_vertices.push_back({{x + w, y}, noTex, color});
    m_vertices.push_back({{x + w, y + h}, noTex, color});
    m_vertices.push_back({{x, y + h}, noTex, color});

    m_indices.push_back(base + 0);
    m_indices.push_back(base + 1);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 3);
}

void TelemetryHud::pushRotatedRect(f32 cx, f32 cy, f32 length, f32 thickness, f32 angleRad, glm::vec4 color) noexcept {
    if (m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
        return;
    }
    const f32 c = std::cos(angleRad);
    const f32 s = std::sin(angleRad);
    const glm::vec2 ux(c * length * 0.5f, s * length * 0.5f);
    const glm::vec2 uy(-s * thickness * 0.5f, c * thickness * 0.5f);
    const glm::vec2 center(cx, cy);
    const glm::vec2 noTex(-1.0f, -1.0f);

    const u16 base = static_cast<u16>(m_vertices.size());
    m_vertices.push_back({center - ux - uy, noTex, color});
    m_vertices.push_back({center + ux - uy, noTex, color});
    m_vertices.push_back({center + ux + uy, noTex, color});
    m_vertices.push_back({center - ux + uy, noTex, color});

    m_indices.push_back(base + 0);
    m_indices.push_back(base + 1);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 3);
}

void TelemetryHud::pushRectOutline(f32 x, f32 y, f32 w, f32 h, f32 thickness, glm::vec4 color) noexcept {
    pushSolidRect(x, y, w, thickness, color);
    pushSolidRect(x, y + h - thickness, w, thickness, color);
    pushSolidRect(x, y + thickness, thickness, h - 2.0f * thickness, color);
    pushSolidRect(x + w - thickness, y + thickness, thickness, h - 2.0f * thickness, color);
}

void TelemetryHud::pushText(f32 x, f32 y, f32 scale, glm::vec4 color, const char* text) noexcept {
    if (!text) {
        return;
    }
    f32 cursorX = x;
    const f32 charW = 5.0f * scale;
    const f32 charH = 7.0f * scale;
    const f32 advance = 6.0f * scale;

    for (const char* p = text; *p != '\0'; ++p) {
        if (*p == '\n') {
            cursorX = x;
            y += 9.0f * scale;
            continue;
        }
        const u32 idx = mapCharIndex(*p);
        if (idx != 0) {
            if (m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
                return;
            }
            const f32 u0 = static_cast<f32>((idx % 16) * 8) / static_cast<f32>(kAtlasWidth);
            const f32 v0 = static_cast<f32>((idx / 16) * 8) / static_cast<f32>(kAtlasHeight);
            const f32 u1 = u0 + 5.0f / static_cast<f32>(kAtlasWidth);
            const f32 v1 = v0 + 7.0f / static_cast<f32>(kAtlasHeight);

            const u16 base = static_cast<u16>(m_vertices.size());
            m_vertices.push_back({{cursorX, y}, {u0, v0}, color});
            m_vertices.push_back({{cursorX + charW, y}, {u1, v0}, color});
            m_vertices.push_back({{cursorX + charW, y + charH}, {u1, v1}, color});
            m_vertices.push_back({{cursorX, y + charH}, {u0, v1}, color});

            m_indices.push_back(base + 0);
            m_indices.push_back(base + 1);
            m_indices.push_back(base + 2);
            m_indices.push_back(base + 0);
            m_indices.push_back(base + 2);
            m_indices.push_back(base + 3);
        }
        cursorX += advance;
    }
}

HudLayout TelemetryHud::computeLayout(f32 width, f32 height) noexcept {
    HudLayout L;
    L.screenWidth = std::max(width, 1.0f);
    L.screenHeight = std::max(height, 1.0f);
    L.uiScale = std::clamp(L.screenHeight / 720.0f, 0.85f, 2.0f);
    L.textScale = 1.60f * L.uiScale;
    L.margin = 18.0f * L.uiScale;

    // Top-left compact tappable FPS pill
    const f32 pillW = 128.0f * L.uiScale;
    const f32 pillH = 34.0f * L.uiScale;
    L.telemetryPill = {L.margin, L.margin, pillW, pillH};

    // Top-right QUALITY button
    const f32 qW = 136.0f * L.uiScale;
    const f32 qH = 40.0f * L.uiScale;
    L.qualityBtn = {L.screenWidth - L.margin - qW, L.margin, qW, qH};

    // Expanded telemetry diagnostic card directly beneath the FPS pill
    const f32 maxPanelRight = std::min(L.screenWidth * 0.62f, L.qualityBtn.x - L.margin);
    const f32 boxW = std::clamp(460.0f * L.uiScale, 240.0f * L.uiScale,
                                std::max(240.0f * L.uiScale, maxPanelRight - L.margin));
    const f32 boxH = 142.0f * L.uiScale;
    L.telemetryPanel = {L.margin, L.telemetryPill.y + L.telemetryPill.h + 8.0f * L.uiScale, boxW, boxH};

    // Bottom-right Android tactical combat touch cluster (FIRE, ADS, SLIDE, RELOAD, SWAP)
    const f32 btnSize = 86.0f * L.uiScale;
    const f32 btnGap = 14.0f * L.uiScale;
    L.fireBtn   = {L.screenWidth - L.margin - btnSize, L.screenHeight - L.margin - btnSize, btnSize, btnSize};
    L.adsBtn    = {L.fireBtn.x - btnSize - btnGap, L.fireBtn.y, btnSize, btnSize};
    L.slideBtn  = {L.fireBtn.x, L.fireBtn.y - btnSize - btnGap, btnSize, btnSize};
    L.reloadBtn = {L.adsBtn.x, L.slideBtn.y, btnSize, btnSize};
    const f32 swapW = 78.0f * L.uiScale;
    const f32 swapH = 66.0f * L.uiScale;
    L.swapBtn    = {L.reloadBtn.x - swapW - btnGap, L.reloadBtn.y + (btnSize - swapH) * 0.5f, swapW, swapH};

    // Centered interactive Graphics Settings modal (fits phones & desktop cleanly)
    const f32 modalW = std::min(L.screenWidth - 40.0f * L.uiScale, 520.0f * L.uiScale);
    const f32 modalH = std::min(L.screenHeight - 36.0f * L.uiScale, 508.0f * L.uiScale);
    L.settingsModal = {(L.screenWidth - modalW) * 0.5f, (L.screenHeight - modalH) * 0.5f, modalW, modalH};

    const f32 headerH = std::clamp(modalH * 0.105f, 34.0f * L.uiScale, 46.0f * L.uiScale);
    const f32 footerH = std::clamp(modalH * 0.068f, 20.0f * L.uiScale, 28.0f * L.uiScale);
    const f32 lobbyBtnH = std::clamp(modalH * 0.075f, 26.0f * L.uiScale, 34.0f * L.uiScale);
    const f32 closeW = 86.0f * L.uiScale;
    const f32 closeH = std::max(22.0f * L.uiScale, headerH - 12.0f * L.uiScale);
    L.settingsCloseBtn = {
        L.settingsModal.x + L.settingsModal.w - closeW - 10.0f * L.uiScale,
        L.settingsModal.y + (headerH - closeH) * 0.5f,
        closeW,
        closeH
    };

    const f32 rowPadX = 14.0f * L.uiScale;
    const f32 rowsTop = L.settingsModal.y + headerH + 6.0f * L.uiScale;
    const f32 rowsAvailH = std::max(80.0f, L.settingsModal.h - headerH - footerH - lobbyBtnH - 18.0f * L.uiScale);
    const f32 rowGap = 5.0f * L.uiScale;
    const f32 rowH = std::max(16.0f, (rowsAvailH - rowGap * static_cast<f32>(HudLayout::kSettingsRowCount - 1u)) /
                                     static_cast<f32>(HudLayout::kSettingsRowCount));
    for (u32 i = 0; i < HudLayout::kSettingsRowCount; ++i) {
        L.settingsRows[i] = {
            L.settingsModal.x + rowPadX,
            rowsTop + static_cast<f32>(i) * (rowH + rowGap),
            L.settingsModal.w - rowPadX * 2.0f,
            rowH
        };
    }

    L.settingsLobbyBtn = {
        L.settingsModal.x + rowPadX,
        L.settingsModal.y + L.settingsModal.h - footerH - lobbyBtnH - 4.0f * L.uiScale,
        L.settingsModal.w - rowPadX * 2.0f,
        lobbyBtnH
    };

    // -------------------------------------------------------------------------
    // Frontend Lobby hitboxes (bottom-left Loadout card + bottom-right Map/Start)
    // -------------------------------------------------------------------------
    const f32 loadoutW = std::min(308.0f * L.uiScale, L.screenWidth * 0.36f);
    const f32 loadoutH = 204.0f * L.uiScale;
    const f32 loadoutX = L.margin;
    const f32 loadoutY = L.screenHeight - L.margin - loadoutH;
    L.lobbyWeaponBtn = {
        loadoutX + 12.0f * L.uiScale,
        loadoutY + loadoutH - 74.0f * L.uiScale,
        loadoutW - 24.0f * L.uiScale,
        30.0f * L.uiScale
    };
    L.lobbyPerkBtn = {
        loadoutX + 12.0f * L.uiScale,
        loadoutY + loadoutH - 38.0f * L.uiScale,
        loadoutW - 24.0f * L.uiScale,
        30.0f * L.uiScale
    };

    const f32 startW = std::clamp(256.0f * L.uiScale, 190.0f * L.uiScale, L.screenWidth * 0.34f);
    const f32 startH = 56.0f * L.uiScale;
    L.lobbyStartBtn = {
        L.screenWidth - L.margin - startW,
        L.screenHeight - L.margin - startH,
        startW,
        startH
    };

    const f32 mapBoxH = 112.0f * L.uiScale;
    const f32 mapBoxY = L.lobbyStartBtn.y - 10.0f * L.uiScale - mapBoxH;
    L.lobbySelectMapBtn = {
        L.lobbyStartBtn.x + 10.0f * L.uiScale,
        mapBoxY + mapBoxH - 40.0f * L.uiScale,
        startW - 20.0f * L.uiScale,
        30.0f * L.uiScale
    };

    // -------------------------------------------------------------------------
    // Frontend Select Map screen hitboxes (3 tactical cards + Back / Start)
    // -------------------------------------------------------------------------
    const f32 backW = std::clamp(176.0f * L.uiScale, 130.0f * L.uiScale, L.screenWidth * 0.24f);
    const f32 navH = 50.0f * L.uiScale;
    L.mapBackBtn = {
        L.margin,
        L.screenHeight - L.margin - navH,
        backW,
        navH
    };
    const f32 mapStartW = std::clamp(242.0f * L.uiScale, 180.0f * L.uiScale, L.screenWidth * 0.34f);
    L.mapStartBtn = {
        L.screenWidth - L.margin - mapStartW,
        L.screenHeight - L.margin - navH,
        mapStartW,
        navH
    };

    const f32 cardsTop = L.margin + 66.0f * L.uiScale;
    const f32 cardsBot = L.mapStartBtn.y - 16.0f * L.uiScale;
    const f32 cardsAvailH = std::max(170.0f * L.uiScale, cardsBot - cardsTop);
    const f32 cardH = std::min(388.0f * L.uiScale, cardsAvailH);
    const f32 cardGap = 14.0f * L.uiScale;
    const f32 maxRowW = std::min(L.screenWidth - L.margin * 2.0f, 1020.0f * L.uiScale);
    const f32 cardW = (maxRowW - cardGap * static_cast<f32>(kGameMapCount - 1u)) / static_cast<f32>(kGameMapCount);
    const f32 rowStartX = (L.screenWidth - (cardW * static_cast<f32>(kGameMapCount) + cardGap * static_cast<f32>(kGameMapCount - 1u))) * 0.5f;
    const f32 cardY = cardsTop + (cardsAvailH - cardH) * 0.5f;
    for (u32 i = 0; i < kGameMapCount; ++i) {
        L.mapCards[i] = {
            rowStartX + static_cast<f32>(i) * (cardW + cardGap),
            cardY,
            cardW,
            cardH
        };
    }

    return L;
}

void TelemetryHud::buildFrame(const TelemetrySnapshot& stats, const InputState& input) noexcept {
    m_vertices.clear();
    m_indices.clear();

    const HudLayout L = computeLayout(input.screenWidth, input.screenHeight);
    const f32 W = L.screenWidth;
    const f32 H = L.screenHeight;
    const f32 uiScale = L.uiScale;
    const f32 textScale = L.textScale;
    const f32 cx = W * 0.5f;
    const f32 cy = H * 0.5f;

    // -------------------------------------------------------------------------
    // 0. MAIN LOADING SCREEN (Full-screen staged loader on boot / map switch)
    // -------------------------------------------------------------------------
    if (stats.screen == AppScreen::Loading) {
        pushSolidRect(0.0f, 0.0f, W, H, {0.025f, 0.040f, 0.068f, 1.0f});
        // Subtle horizon band & tactical corner framing brackets
        pushSolidRect(0.0f, cy - 110.0f * uiScale, W, 220.0f * uiScale, {0.035f, 0.062f, 0.102f, 0.65f});
        pushSolidRect(0.0f, cy - 110.0f * uiScale, W, 1.5f * uiScale, {0.18f, 0.58f, 0.78f, 0.42f});
        pushSolidRect(0.0f, cy + 110.0f * uiScale, W, 1.5f * uiScale, {0.18f, 0.58f, 0.78f, 0.42f});

        const f32 brLen = 36.0f * uiScale;
        const f32 brThick = 2.5f * uiScale;
        const glm::vec4 brCol(0.28f, 0.84f, 0.98f, 0.75f);
        pushSolidRect(L.margin, L.margin, brLen, brThick, brCol);
        pushSolidRect(L.margin, L.margin, brThick, brLen, brCol);
        pushSolidRect(W - L.margin - brLen, L.margin, brLen, brThick, brCol);
        pushSolidRect(W - L.margin - brThick, L.margin, brThick, brLen, brCol);
        pushSolidRect(L.margin, H - L.margin - brThick, brLen, brThick, brCol);
        pushSolidRect(L.margin, H - L.margin - brLen, brThick, brLen, brCol);
        pushSolidRect(W - L.margin - brLen, H - L.margin - brThick, brLen, brThick, brCol);
        pushSolidRect(W - L.margin - brThick, H - L.margin - brLen, brThick, brLen, brCol);

        // Center card
        const f32 cardW = std::min(W - 48.0f * uiScale, 620.0f * uiScale);
        const f32 cardH = 224.0f * uiScale;
        const f32 cardX = cx - cardW * 0.5f;
        const f32 cardY = cy - cardH * 0.5f;
        pushSolidRect(cardX, cardY, cardW, cardH, {0.04f, 0.068f, 0.108f, 0.92f});
        pushSolidRect(cardX, cardY, cardW, 3.5f * uiScale, {0.26f, 0.86f, 1.00f, 0.96f});
        pushRectOutline(cardX, cardY, cardW, cardH, 1.5f * uiScale, {0.28f, 0.74f, 0.92f, 0.70f});

        const char* brandTxt = "G68 // TACTICAL ENGINE";
        const f32 brandScale = textScale * 1.55f;
        pushText(cx - measureTextWidth(brandTxt, brandScale) * 0.5f, cardY + 26.0f * uiScale,
                 brandScale, {0.96f, 0.99f, 1.00f, 1.0f}, brandTxt);

        const char* subTxt = "VULKAN 1.1 TBDR  /  PBR COMBAT SANDBOX";
        const f32 subScale = textScale * 0.80f;
        pushText(cx - measureTextWidth(subTxt, subScale) * 0.5f, cardY + 56.0f * uiScale,
                 subScale, {0.56f, 0.84f, 0.96f, 0.92f}, subTxt);

        char secBuf[64];
        std::snprintf(secBuf, sizeof(secBuf), "TARGET SECTOR: %s (%s)",
                      MapLoader::mapDisplayName(stats.selectedMapId),
                      MapLoader::mapModeLabel(stats.selectedMapId));
        const f32 secScale = textScale * 0.78f;
        pushText(cx - measureTextWidth(secBuf, secScale) * 0.5f, cardY + 86.0f * uiScale,
                 secScale, {0.98f, 0.82f, 0.36f, 0.96f}, secBuf);

        // Staged progress bar
        const f32 barW = cardW - 60.0f * uiScale;
        const f32 barH = 18.0f * uiScale;
        const f32 barX = cx - barW * 0.5f;
        const f32 barY = cardY + 124.0f * uiScale;
        const f32 prog = std::clamp(stats.loadProgress, 0.0f, 1.0f);

        pushSolidRect(barX, barY, barW, barH, {0.02f, 0.04f, 0.06f, 0.95f});
        const f32 fillW = std::max(0.0f, (barW - 4.0f * uiScale) * prog);
        if (fillW > 0.5f) {
            pushSolidRect(barX + 2.0f * uiScale, barY + 2.0f * uiScale, fillW, barH - 4.0f * uiScale,
                          stats.loadReady ? glm::vec4(0.24f, 0.94f, 0.62f, 0.98f)
                                          : glm::vec4(0.24f, 0.82f, 0.98f, 0.96f));
            // Animated scan shimmer inside filled progress
            const f32 scanPhase = std::fmod(stats.timeSec * 0.85f, 1.0f);
            const f32 pulseW = std::min(44.0f * uiScale, fillW * 0.35f);
            const f32 pulseX = barX + 2.0f * uiScale + std::max(0.0f, fillW - pulseW) * scanPhase;
            pushSolidRect(pulseX, barY + 2.0f * uiScale, pulseW, barH - 4.0f * uiScale,
                          {0.84f, 0.98f, 1.00f, 0.35f});
        }
        pushRectOutline(barX, barY, barW, barH, 1.4f * uiScale, {0.36f, 0.84f, 0.98f, 0.88f});

        // Stage text + percentage
        const f32 stScale = textScale * 0.78f;
        pushText(barX, barY + barH + 10.0f * uiScale, stScale,
                 {0.88f, 0.94f, 0.98f, 0.95f},
                 stats.loadStageText ? stats.loadStageText : "LOADING ASSETS...");

        char pctBuf[16];
        std::snprintf(pctBuf, sizeof(pctBuf), "%3d%%", static_cast<int>(prog * 100.0f + 0.5f));
        pushText(barX + barW - measureTextWidth(pctBuf, stScale), barY + barH + 10.0f * uiScale,
                 stScale, {0.42f, 0.96f, 0.78f, 1.0f}, pctBuf);

        const char* tipTxt = "TIP: AIM HEADSHOT FOR CRITICAL DOUBLE-HITMARKERS  |  SLIDE TIGHTENS HIPFIRE";
        const f32 tipScale = textScale * 0.68f;
        pushText(cx - measureTextWidth(tipTxt, tipScale) * 0.5f, H - L.margin - 22.0f * uiScale,
                 tipScale, {0.58f, 0.68f, 0.78f, 0.88f}, tipTxt);
        return;
    }

    // -------------------------------------------------------------------------
    // 1. Top-Left Compact FPS Pill (tap / F3 toggles expanded telemetry panel)
    // -------------------------------------------------------------------------
    {
        const HudRect& p = L.telemetryPill;
        const bool active = stats.telemetryExpanded || input.telemetryPillHeld;
        const glm::vec4 bg = active
            ? glm::vec4(0.06f, 0.11f, 0.16f, 0.84f)
            : glm::vec4(0.04f, 0.06f, 0.09f, 0.68f);
        const glm::vec4 border = active
            ? glm::vec4(0.32f, 0.86f, 0.98f, 0.90f)
            : glm::vec4(0.42f, 0.50f, 0.58f, 0.55f);
        pushSolidRect(p.x, p.y, p.w, p.h, bg);
        pushRectOutline(p.x, p.y, p.w, p.h, 1.5f * uiScale, border);

        const glm::vec4 fpsCol = (stats.fps >= 54.0f)
            ? glm::vec4(0.32f, 0.96f, 0.56f, 1.0f)
            : (stats.fps >= 34.0f ? glm::vec4(0.98f, 0.78f, 0.24f, 1.0f) : glm::vec4(0.98f, 0.30f, 0.24f, 1.0f));

        char pillBuf[32];
        std::snprintf(pillBuf, sizeof(pillBuf), "FPS %3.0f %c", stats.fps, stats.telemetryExpanded ? '-' : '+');
        const f32 ps = textScale * 0.95f;
        const f32 tw = measureTextWidth(pillBuf, ps);
        pushText(p.x + (p.w - tw) * 0.5f, p.y + (p.h - 7.0f * ps) * 0.5f, ps, fpsCol, pillBuf);
    }

    // Expanded telemetry diagnostic card (hidden by default for clean tactical screen)
    if (stats.telemetryExpanded) {
        const HudRect& box = L.telemetryPanel;
        pushSolidRect(box.x, box.y, box.w, box.h, {0.03f, 0.05f, 0.08f, 0.78f});
        pushRectOutline(box.x, box.y, box.w, box.h, 1.5f * uiScale, {0.26f, 0.78f, 0.94f, 0.72f});

        const f32 fitScale = std::min(1.0f, (box.w - 20.0f * uiScale) / (46.0f * 6.0f * textScale));
        const f32 tScale = textScale * fitScale;
        const f32 tx = box.x + 12.0f * uiScale;
        const f32 rowStep = 19.0f * uiScale;

        char lineBuf[128];
        std::snprintf(lineBuf, sizeof(lineBuf), "FRAME: %.2f MS  SCALE: %d%% [%s]",
                      stats.frameTimeMs, static_cast<int>(stats.resolutionScale * 100.0f + 0.5f), stats.qualityName);
        pushText(tx, box.y + 9.0f * uiScale, tScale * 0.90f, {0.96f, 0.84f, 0.38f, 1.0f}, lineBuf);

        std::snprintf(lineBuf, sizeof(lineBuf), "DRAWS: %u  CULLED: %u/%u  HLOD: %u",
                      stats.drawCalls, stats.culledObjects, stats.totalObjects, stats.hlodSwappedClusters);
        pushText(tx, box.y + 9.0f * uiScale + rowStep * 1.0f, tScale * 0.90f, {0.92f, 0.95f, 0.98f, 1.0f}, lineBuf);

        std::snprintf(lineBuf, sizeof(lineBuf), "JOLT: %u  HIT: %.1FM  ASTC: %s  AUD: %s",
                      stats.physicsBodies, stats.lastHitDist, stats.astcActive ? "ON" : "OFF",
                      stats.audioStatus ? stats.audioStatus : "OFF");
        pushText(tx, box.y + 9.0f * uiScale + rowStep * 2.0f, tScale * 0.88f, {0.62f, 0.95f, 0.88f, 1.0f}, lineBuf);

        std::snprintf(lineBuf, sizeof(lineBuf), "BOTS: %u/%u  KILLS: %u  MAP: %.16s",
                      stats.aliveBots, stats.totalBots, stats.playerKills, stats.mapName ? stats.mapName : "?");
        pushText(tx, box.y + 9.0f * uiScale + rowStep * 3.0f, tScale * 0.88f, {0.92f, 0.94f, 0.98f, 1.0f}, lineBuf);

        std::snprintf(lineBuf, sizeof(lineBuf), "GPU: %.38s", stats.gpuName ? stats.gpuName : "UNKNOWN");
        pushText(tx, box.y + 9.0f * uiScale + rowStep * 4.0f, tScale * 0.86f, {0.72f, 0.84f, 0.96f, 1.0f}, lineBuf);

        pushText(tx, box.y + 9.0f * uiScale + rowStep * 5.0f, tScale * 0.80f, {0.62f, 0.68f, 0.76f, 1.0f},
                 stats.isAndroid ? "TAP FPS TO HIDE | SETTINGS FOR GRAPHICS" : "1/2=SWAP | R=RELOAD | F2=SETTINGS | F3=STATS");
    }

    // -------------------------------------------------------------------------
    // 1B. Top-Right SETTINGS Button (visible on Lobby, MapSelect, and Playing)
    // -------------------------------------------------------------------------
    {
        const HudRect& sb = L.qualityBtn;
        const bool active = stats.settingsOpen || input.settingsBtnHeld || input.qualityHeld;
        const f32 hl = active ? 1.0f : std::clamp(stats.qualityFlash, 0.0f, 1.0f);
        const glm::vec4 bg = glm::mix(
            glm::vec4(0.04f, 0.06f, 0.09f, 0.72f),
            glm::vec4(0.14f, 0.36f, 0.46f, 0.90f),
            hl);
        const glm::vec4 border = glm::mix(
            glm::vec4(0.35f, 0.82f, 0.96f, 0.78f),
            glm::vec4(1.0f, 1.0f, 1.0f, 0.98f),
            hl * 0.65f);
        pushSolidRect(sb.x, sb.y, sb.w, sb.h, bg);
        pushRectOutline(sb.x, sb.y, sb.w, sb.h, glm::mix(1.5f, 2.6f, hl) * uiScale, border);

        const char* sLabel = stats.isAndroid ? "SETTINGS" : "[F2] GFX";
        const f32 ls = textScale * 0.88f;
        const f32 lw = measureTextWidth(sLabel, ls);
        pushText(sb.x + (sb.w - lw) * 0.5f, sb.y + (sb.h - 7.0f * ls) * 0.5f, ls,
                 {0.96f, 0.98f, 1.0f, 0.98f}, sLabel);
    }

    // -------------------------------------------------------------------------
    // Helper: Draw a small top-down vector map preview inside any HudRect
    // -------------------------------------------------------------------------
    auto drawCardMapArt = [&](GameMapId id, const HudRect& box) {
        if (id == GameMapId::ArborValeBr) {
            pushSolidRect(box.x, box.y, box.w, box.h, {0.04f, 0.14f, 0.24f, 0.95f});
            const f32 pad = box.w * 0.08f;
            const f32 lw = box.w - pad * 2.0f;
            const f32 lh = box.h - pad * 2.0f;
            pushSolidRect(box.x + pad, box.y + pad, lw, lh, {0.20f, 0.29f, 0.18f, 0.95f});
            pushSolidRect(box.x + pad, box.y + pad, lw, lh * 0.25f, {0.32f, 0.32f, 0.30f, 0.75f});
            pushSolidRect(box.x + pad, box.y + pad + lh * 0.78f, lw, lh * 0.22f, {0.48f, 0.42f, 0.28f, 0.78f});
            // River + bridges + Safe Zone circle
            pushRotatedRect(box.x + box.w * 0.5f, box.y + box.h * 0.56f, lw * 0.98f, 5.0f * uiScale,
                            -0.08f, {0.10f, 0.54f, 0.70f, 0.95f});
            pushSolidRect(box.x + box.w * 0.30f, box.y + box.h * 0.52f, 4.0f * uiScale, 8.0f * uiScale, {0.86f, 0.78f, 0.62f, 0.96f});
            pushSolidRect(box.x + box.w * 0.50f, box.y + box.h * 0.53f, 4.0f * uiScale, 8.0f * uiScale, {0.86f, 0.78f, 0.62f, 0.96f});
            pushSolidRect(box.x + box.w * 0.70f, box.y + box.h * 0.50f, 4.0f * uiScale, 8.0f * uiScale, {0.86f, 0.78f, 0.62f, 0.96f});
            const f32 cr = std::min(box.w, box.h) * 0.34f;
            const f32 mcx = box.x + box.w * 0.5f;
            const f32 mcy = box.y + box.h * 0.5f;
            for (u32 s = 0; s < 20u; ++s) {
                const f32 a0 = 6.2831853f * (static_cast<f32>(s) / 20.0f);
                const f32 a1 = 6.2831853f * (static_cast<f32>(s + 1u) / 20.0f);
                const glm::vec2 p0(mcx + std::cos(a0) * cr, mcy + std::sin(a0) * cr);
                const glm::vec2 p1(mcx + std::cos(a1) * cr, mcy + std::sin(a1) * cr);
                const glm::vec2 d = p1 - p0;
                pushRotatedRect((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f, glm::length(d) + 1.0f, 1.6f * uiScale,
                                std::atan2(d.y, d.x), {0.20f, 0.86f, 1.00f, 0.90f});
            }
        } else if (id == GameMapId::BlacksiteArena) {
            pushSolidRect(box.x, box.y, box.w, box.h, {0.10f, 0.12f, 0.16f, 0.96f});
            // 3-lane symmetry blocks & central plaza + 4 corner towers
            const f32 pw = box.w * 0.18f;
            const f32 ph = box.h * 0.56f;
            pushSolidRect(box.x + box.w * 0.14f, box.y + box.h * 0.22f, pw, ph, {0.22f, 0.26f, 0.32f, 0.95f});
            pushSolidRect(box.x + box.w * 0.68f, box.y + box.h * 0.22f, pw, ph, {0.22f, 0.26f, 0.32f, 0.95f});
            pushSolidRect(box.x + box.w * 0.38f, box.y + box.h * 0.38f, box.w * 0.24f, box.h * 0.24f, {0.30f, 0.34f, 0.40f, 0.95f});
            pushRectOutline(box.x + box.w * 0.38f, box.y + box.h * 0.38f, box.w * 0.24f, box.h * 0.24f, 1.4f * uiScale,
                            {0.98f, 0.72f, 0.24f, 0.85f});
            const f32 tw = box.w * 0.10f;
            pushSolidRect(box.x + box.w * 0.08f, box.y + box.h * 0.10f, tw, tw, {0.96f, 0.44f, 0.22f, 0.90f});
            pushSolidRect(box.x + box.w * 0.82f, box.y + box.h * 0.10f, tw, tw, {0.96f, 0.44f, 0.22f, 0.90f});
            pushSolidRect(box.x + box.w * 0.08f, box.y + box.h * 0.78f, tw, tw, {0.24f, 0.84f, 0.98f, 0.90f});
            pushSolidRect(box.x + box.w * 0.82f, box.y + box.h * 0.78f, tw, tw, {0.24f, 0.84f, 0.98f, 0.90f});
        } else {
            // Port Tempera Blitz: Harbor basin + southern coast + blitz ring around port
            pushSolidRect(box.x, box.y, box.w, box.h, {0.05f, 0.16f, 0.28f, 0.96f});
            pushSolidRect(box.x + box.w * 0.08f, box.y + box.h * 0.24f, box.w * 0.84f, box.h * 0.66f, {0.34f, 0.32f, 0.24f, 0.92f});
            pushSolidRect(box.x + box.w * 0.22f, box.y + box.h * 0.34f, box.w * 0.18f, box.h * 0.26f, {0.42f, 0.46f, 0.52f, 0.95f});
            pushSolidRect(box.x + box.w * 0.50f, box.y + box.h * 0.40f, box.w * 0.22f, box.h * 0.20f, {0.42f, 0.46f, 0.52f, 0.95f});
            pushSolidRect(box.x + box.w * 0.74f, box.y + box.h * 0.52f, 9.0f * uiScale, 9.0f * uiScale, {1.0f, 0.88f, 0.34f, 0.96f});
            const f32 cr = std::min(box.w, box.h) * 0.30f;
            const f32 mcx = box.x + box.w * 0.48f;
            const f32 mcy = box.y + box.h * 0.54f;
            for (u32 s = 0; s < 18u; ++s) {
                const f32 a0 = 6.2831853f * (static_cast<f32>(s) / 18.0f);
                const f32 a1 = 6.2831853f * (static_cast<f32>(s + 1u) / 18.0f);
                const glm::vec2 p0(mcx + std::cos(a0) * cr, mcy + std::sin(a0) * cr);
                const glm::vec2 p1(mcx + std::cos(a1) * cr, mcy + std::sin(a1) * cr);
                const glm::vec2 d = p1 - p0;
                pushRotatedRect((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f, glm::length(d) + 1.0f, 1.8f * uiScale,
                                std::atan2(d.y, d.x), {1.00f, 0.52f, 0.18f, 0.94f});
            }
        }
        pushRectOutline(box.x, box.y, box.w, box.h, 1.2f * uiScale, {0.36f, 0.62f, 0.78f, 0.72f});
    };

    // -------------------------------------------------------------------------
    // 1C-FRONTEND. LOBBY SCREEN (Over live 3D preview camera)
    // -------------------------------------------------------------------------
    if (stats.screen == AppScreen::Lobby) {
        // Subtle top-center Lobby banner
        {
            const char* hdrTxt = "G68 // PRE-DEPLOYMENT LOBBY";
            const f32 hs = textScale * 0.92f;
            const f32 hw = measureTextWidth(hdrTxt, hs) + 32.0f * uiScale;
            const f32 hh = 34.0f * uiScale;
            pushSolidRect(cx - hw * 0.5f, L.margin, hw, hh, {0.03f, 0.05f, 0.09f, 0.78f});
            pushSolidRect(cx - hw * 0.5f, L.margin, hw, 2.5f * uiScale, {0.26f, 0.86f, 0.98f, 0.92f});
            pushRectOutline(cx - hw * 0.5f, L.margin, hw, hh, 1.2f * uiScale, {0.32f, 0.74f, 0.90f, 0.65f});
            pushText(cx - measureTextWidth(hdrTxt, hs) * 0.5f, L.margin + (hh - 7.0f * hs) * 0.5f,
                     hs, {0.94f, 0.98f, 1.00f, 1.0f}, hdrTxt);
        }

        // Bottom-left OPERATOR LOADOUT card (with Armor Perk: Standard 3-Plate vs Tempered 2-Plate)
        {
            const f32 cardW = std::min(308.0f * uiScale, W * 0.36f);
            const f32 cardH = 204.0f * uiScale;
            const f32 cardX = L.margin;
            const f32 cardY = H - L.margin - cardH;
            pushSolidRect(cardX, cardY, cardW, cardH, {0.03f, 0.055f, 0.09f, 0.84f});
            pushSolidRect(cardX, cardY, cardW, 2.5f * uiScale,
                          stats.temperedPerkEnabled ? glm::vec4(1.00f, 0.58f, 0.14f, 0.96f)
                                                    : glm::vec4(0.20f, 0.84f, 1.00f, 0.94f));
            pushRectOutline(cardX, cardY, cardW, cardH, 1.4f * uiScale, {0.28f, 0.76f, 0.96f, 0.74f});

            const f32 hdrS = textScale * 0.78f;
            pushText(cardX + 12.0f * uiScale, cardY + 11.0f * uiScale, hdrS,
                     {0.58f, 0.88f, 1.00f, 0.98f}, "OPERATOR LOADOUT");
            const char* perkTag = stats.temperedPerkEnabled ? "TEMPERED 2P" : "3-PLATE ARMOR";
            const f32 bpS = textScale * 0.62f;
            pushText(cardX + cardW - measureTextWidth(perkTag, bpS) - 12.0f * uiScale, cardY + 13.0f * uiScale, bpS,
                     stats.temperedPerkEnabled ? glm::vec4(1.00f, 0.64f, 0.18f, 0.98f)
                                               : glm::vec4(0.28f, 0.82f, 1.00f, 0.96f), perkTag);

            const char* slotNames[2] = {
                stats.primaryWeaponName ? stats.primaryWeaponName : "M4A1",
                stats.secondaryWeaponName ? stats.secondaryWeaponName : "MP5-9MM"
            };
            const char* slotRoles[2] = {"PRIMARY", "SECONDARY"};
            for (u32 s = 0; s < 2u; ++s) {
                const bool active = (stats.weaponSlot == s);
                const f32 ry = cardY + (34.0f + static_cast<f32>(s) * 40.0f) * uiScale;
                const f32 rh = 34.0f * uiScale;
                const f32 rw = cardW - 24.0f * uiScale;
                pushSolidRect(cardX + 12.0f * uiScale, ry, rw, rh,
                              active ? glm::vec4(0.10f, 0.28f, 0.38f, 0.90f)
                                     : glm::vec4(0.06f, 0.09f, 0.13f, 0.84f));
                pushRectOutline(cardX + 12.0f * uiScale, ry, rw, rh, 1.2f * uiScale,
                                active ? glm::vec4(0.32f, 0.90f, 1.00f, 0.95f)
                                       : glm::vec4(0.28f, 0.36f, 0.44f, 0.62f));
                char wb[48];
                std::snprintf(wb, sizeof(wb), "[%u] %s", s + 1u, slotNames[s]);
                const f32 ws = textScale * 0.78f;
                pushText(cardX + 20.0f * uiScale, ry + (rh - 7.0f * ws) * 0.5f, ws,
                         active ? glm::vec4(0.96f, 1.0f, 1.0f, 1.0f) : glm::vec4(0.76f, 0.82f, 0.88f, 0.90f), wb);
                const f32 rs = textScale * 0.62f;
                const char* rtag = active ? "EQUIPPED" : slotRoles[s];
                pushText(cardX + 12.0f * uiScale + rw - measureTextWidth(rtag, rs) - 8.0f * uiScale,
                         ry + (rh - 7.0f * rs) * 0.5f, rs,
                         active ? glm::vec4(0.36f, 0.96f, 0.72f, 1.0f) : glm::vec4(0.56f, 0.64f, 0.72f, 0.85f), rtag);
            }

            // SWAP ACTIVE button
            const HudRect& wb = L.lobbyWeaponBtn;
            const f32 wFlash = (stats.frontendFlashBtn == 0 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            pushSolidRect(wb.x, wb.y, wb.w, wb.h,
                          glm::mix(glm::vec4(0.08f, 0.16f, 0.24f, 0.92f), glm::vec4(0.20f, 0.52f, 0.66f, 0.96f), wFlash));
            pushRectOutline(wb.x, wb.y, wb.w, wb.h, 1.3f * uiScale, {0.34f, 0.82f, 0.98f, 0.85f});
            const char* swapTxt = "SWAP ACTIVE WEAPON";
            const f32 sws = textScale * 0.72f;
            pushText(wb.x + (wb.w - measureTextWidth(swapTxt, sws)) * 0.5f,
                     wb.y + (wb.h - 7.0f * sws) * 0.5f, sws, {0.92f, 0.98f, 1.0f, 1.0f}, swapTxt);

            // ARMOR PERK toggle button (Standard 3-Plate Blue vs Tempered 2-Plate Orange)
            const HudRect& pb = L.lobbyPerkBtn;
            const f32 pFlash = (stats.frontendFlashBtn == 3 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            const bool tempered = stats.temperedPerkEnabled;
            pushSolidRect(pb.x, pb.y, pb.w, pb.h,
                          glm::mix(tempered ? glm::vec4(0.30f, 0.16f, 0.04f, 0.94f) : glm::vec4(0.06f, 0.20f, 0.34f, 0.92f),
                                   tempered ? glm::vec4(0.76f, 0.42f, 0.10f, 0.98f) : glm::vec4(0.18f, 0.62f, 0.86f, 0.98f), pFlash));
            pushRectOutline(pb.x, pb.y, pb.w, pb.h, 1.3f * uiScale,
                            tempered ? glm::vec4(1.00f, 0.60f, 0.16f, 0.94f) : glm::vec4(0.24f, 0.78f, 1.00f, 0.92f));
            char perkLbl[48];
            std::snprintf(perkLbl, sizeof(perkLbl), "PERK: %s", armorPerkLabel(tempered));
            const f32 pFit = std::min(1.0f, (pb.w - 16.0f * uiScale) / std::max(1.0f, measureTextWidth(perkLbl, sws)));
            const f32 ps = sws * pFit;
            pushText(pb.x + (pb.w - measureTextWidth(perkLbl, ps)) * 0.5f,
                     pb.y + (pb.h - 7.0f * ps) * 0.5f, ps,
                     tempered ? glm::vec4(1.00f, 0.86f, 0.62f, 1.0f) : glm::vec4(0.76f, 0.95f, 1.00f, 1.0f), perkLbl);
        }

        // Bottom-right DEPLOYMENT MAP SUMMARY + SELECT MAP button + PRIMARY START CTA
        {
            const f32 mapBoxW = L.lobbyStartBtn.w;
            const f32 mapBoxH = 112.0f * uiScale;
            const f32 mapBoxX = L.lobbyStartBtn.x;
            const f32 mapBoxY = L.lobbyStartBtn.y - 10.0f * uiScale - mapBoxH;

            pushSolidRect(mapBoxX, mapBoxY, mapBoxW, mapBoxH, {0.03f, 0.055f, 0.09f, 0.86f});
            pushSolidRect(mapBoxX, mapBoxY, mapBoxW, 2.5f * uiScale, {0.98f, 0.76f, 0.26f, 0.92f});
            pushRectOutline(mapBoxX, mapBoxY, mapBoxW, mapBoxH, 1.4f * uiScale, {0.36f, 0.76f, 0.92f, 0.74f});

            const f32 lblS = textScale * 0.68f;
            pushText(mapBoxX + 12.0f * uiScale, mapBoxY + 10.0f * uiScale, lblS,
                     {0.98f, 0.80f, 0.36f, 0.96f}, "DEPLOYMENT ZONE");

            const f32 nameS = textScale * 0.95f;
            const char* mName = MapLoader::mapDisplayName(stats.selectedMapId);
            pushText(mapBoxX + 12.0f * uiScale, mapBoxY + 26.0f * uiScale, nameS,
                     {0.96f, 0.99f, 1.00f, 1.0f}, mName);

            char metaBuf[48];
            std::snprintf(metaBuf, sizeof(metaBuf), "%s  -  %s",
                          MapLoader::mapModeLabel(stats.selectedMapId),
                          MapLoader::mapSizeLabel(stats.selectedMapId));
            const f32 metaS = textScale * 0.68f;
            pushText(mapBoxX + 12.0f * uiScale, mapBoxY + 46.0f * uiScale, metaS,
                     {0.66f, 0.82f, 0.92f, 0.92f}, metaBuf);

            // SELECT MAP button
            const HudRect& smb = L.lobbySelectMapBtn;
            const f32 mFlash = (stats.frontendFlashBtn == 1 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            pushSolidRect(smb.x, smb.y, smb.w, smb.h,
                          glm::mix(glm::vec4(0.10f, 0.18f, 0.26f, 0.94f), glm::vec4(0.24f, 0.56f, 0.70f, 0.98f), mFlash));
            pushRectOutline(smb.x, smb.y, smb.w, smb.h, 1.4f * uiScale, {0.38f, 0.86f, 1.00f, 0.90f});
            const char* smTxt = "SELECT MAP >";
            const f32 sms = textScale * 0.78f;
            pushText(smb.x + (smb.w - measureTextWidth(smTxt, sms)) * 0.5f,
                     smb.y + (smb.h - 7.0f * sms) * 0.5f, sms, {0.94f, 0.99f, 1.0f, 1.0f}, smTxt);

            // Prominent START CTA button
            const HudRect& sb = L.lobbyStartBtn;
            const f32 sFlash = (stats.frontendFlashBtn == 2 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            const f32 pulse = 0.86f + 0.14f * std::sin(stats.timeSec * 3.8f);
            pushSolidRect(sb.x, sb.y, sb.w, sb.h,
                          glm::mix(glm::vec4(0.08f, 0.44f, 0.34f, 0.96f), glm::vec4(0.20f, 0.72f, 0.54f, 0.98f), sFlash));
            pushSolidRect(sb.x, sb.y, sb.w, 3.0f * uiScale, {0.42f, 1.00f, 0.74f, 0.98f});
            pushRectOutline(sb.x, sb.y, sb.w, sb.h, 2.0f * uiScale,
                            glm::vec4(0.36f, 0.98f, 0.72f, 0.94f * pulse));

            const char* startTxt = "START";
            const f32 stS = textScale * 1.45f;
            pushText(sb.x + (sb.w - measureTextWidth(startTxt, stS)) * 0.5f,
                     sb.y + 11.0f * uiScale, stS, {0.98f, 1.00f, 0.98f, 1.0f}, startTxt);

            const char* deployTxt = "DEPLOY INTO MATCH";
            const f32 dpS = textScale * 0.66f;
            pushText(sb.x + (sb.w - measureTextWidth(deployTxt, dpS)) * 0.5f,
                     sb.y + sb.h - 16.0f * uiScale, dpS, {0.74f, 0.98f, 0.86f, 0.95f}, deployTxt);
        }
    }

    // -------------------------------------------------------------------------
    // 1C-MAPSELECT. SELECT MAP SCREEN (3 Interactive Map Cards + Back & Start)
    // -------------------------------------------------------------------------
    if (stats.screen == AppScreen::MapSelect) {
        pushSolidRect(0.0f, 0.0f, W, H, {0.02f, 0.035f, 0.06f, 0.58f});

        // Header banner
        {
            const char* hdrTxt = "SELECT DEPLOYMENT ZONE";
            const f32 hs = textScale * 1.12f;
            pushText(cx - measureTextWidth(hdrTxt, hs) * 0.5f, L.margin + 6.0f * uiScale,
                     hs, {0.96f, 0.99f, 1.0f, 1.0f}, hdrTxt);
            const char* subTxt = "CHOOSE YOUR BATTLEGROUND THEN PRESS START";
            const f32 ss = textScale * 0.74f;
            pushText(cx - measureTextWidth(subTxt, ss) * 0.5f, L.margin + 30.0f * uiScale,
                     ss, {0.64f, 0.84f, 0.96f, 0.92f}, subTxt);
        }

        // 3 Map Cards
        for (u32 i = 0; i < kGameMapCount; ++i) {
            const GameMapId mapId = static_cast<GameMapId>(i);
            const HudRect& c = L.mapCards[i];
            const bool selected = (stats.selectedMapId == mapId);
            const bool loaded = (stats.loadedMapId == mapId);

            pushSolidRect(c.x, c.y, c.w, c.h,
                          selected ? glm::vec4(0.05f, 0.11f, 0.17f, 0.94f)
                                   : glm::vec4(0.03f, 0.055f, 0.09f, 0.88f));
            pushSolidRect(c.x, c.y, c.w, selected ? 4.0f * uiScale : 2.5f * uiScale,
                          selected ? glm::vec4(0.28f, 0.94f, 0.72f, 0.98f)
                                   : glm::vec4(0.32f, 0.52f, 0.68f, 0.72f));
            pushRectOutline(c.x, c.y, c.w, c.h, (selected ? 2.2f : 1.3f) * uiScale,
                            selected ? glm::vec4(0.32f, 0.94f, 0.72f, 0.96f)
                                     : glm::vec4(0.28f, 0.42f, 0.54f, 0.70f));

            const f32 innerPad = 12.0f * uiScale;
            const f32 artH = std::min(c.h * 0.48f, (c.w - innerPad * 2.0f) * 0.64f);
            const HudRect artBox{c.x + innerPad, c.y + innerPad + 2.0f * uiScale, c.w - innerPad * 2.0f, artH};
            drawCardMapArt(mapId, artBox);

            // Tag badge inside top-left of art preview
            const char* shortTag = MapLoader::mapShortTag(mapId);
            const f32 tagS = textScale * 0.66f;
            const f32 tagW = measureTextWidth(shortTag, tagS) + 12.0f * uiScale;
            pushSolidRect(artBox.x + 6.0f * uiScale, artBox.y + 6.0f * uiScale, tagW, 17.0f * uiScale,
                          {0.03f, 0.06f, 0.10f, 0.88f});
            pushText(artBox.x + 12.0f * uiScale, artBox.y + 10.0f * uiScale, tagS,
                     {0.98f, 0.84f, 0.36f, 1.0f}, shortTag);

            if (loaded) {
                const char* ldTxt = "LOADED";
                const f32 ldW = measureTextWidth(ldTxt, tagS) + 12.0f * uiScale;
                pushSolidRect(artBox.x + artBox.w - ldW - 6.0f * uiScale, artBox.y + 6.0f * uiScale, ldW, 17.0f * uiScale,
                              {0.08f, 0.34f, 0.24f, 0.92f});
                pushText(artBox.x + artBox.w - ldW, artBox.y + 10.0f * uiScale, tagS,
                         {0.46f, 1.00f, 0.74f, 1.0f}, ldTxt);
            }

            // Text info below map art
            const f32 infoY = artBox.y + artBox.h + 12.0f * uiScale;
            const f32 titleFit = std::min(1.0f, (c.w - innerPad * 2.0f) /
                std::max(1.0f, measureTextWidth(MapLoader::mapDisplayName(mapId), textScale * 0.98f)));
            const f32 titleS = textScale * 0.98f * titleFit;
            pushText(c.x + innerPad, infoY, titleS,
                     selected ? glm::vec4(0.98f, 1.00f, 1.00f, 1.0f) : glm::vec4(0.86f, 0.92f, 0.96f, 0.95f),
                     MapLoader::mapDisplayName(mapId));

            char msBuf[48];
            std::snprintf(msBuf, sizeof(msBuf), "%s  /  %s",
                          MapLoader::mapModeLabel(mapId), MapLoader::mapSizeLabel(mapId));
            const f32 msFit = std::min(1.0f, (c.w - innerPad * 2.0f) / std::max(1.0f, measureTextWidth(msBuf, textScale * 0.72f)));
            const f32 msS = textScale * 0.72f * msFit;
            pushText(c.x + innerPad, infoY + 22.0f * uiScale, msS,
                     {0.42f, 0.86f, 0.98f, 0.95f}, msBuf);

            const char* subDesc = MapLoader::mapSubtitle(mapId);
            const f32 descFit = std::min(1.0f, (c.w - innerPad * 2.0f) / std::max(1.0f, measureTextWidth(subDesc, textScale * 0.66f)));
            const f32 descS = textScale * 0.66f * descFit;
            pushText(c.x + innerPad, infoY + 42.0f * uiScale, descS,
                     {0.72f, 0.78f, 0.86f, 0.90f}, subDesc);

            // Card footer selection status bar
            const f32 footH = 28.0f * uiScale;
            const f32 footY = c.y + c.h - footH - innerPad;
            pushSolidRect(c.x + innerPad, footY, c.w - innerPad * 2.0f, footH,
                          selected ? glm::vec4(0.10f, 0.40f, 0.30f, 0.94f)
                                   : glm::vec4(0.08f, 0.12f, 0.18f, 0.86f));
            const char* stTxt = selected ? "SELECTED" : "SELECT ZONE";
            const f32 stS = textScale * 0.74f;
            pushText(c.x + (c.w - measureTextWidth(stTxt, stS)) * 0.5f,
                     footY + (footH - 7.0f * stS) * 0.5f, stS,
                     selected ? glm::vec4(0.68f, 1.00f, 0.84f, 1.0f) : glm::vec4(0.74f, 0.82f, 0.90f, 0.92f),
                     stTxt);
        }

        // Bottom-left BACK button
        {
            const HudRect& bb = L.mapBackBtn;
            pushSolidRect(bb.x, bb.y, bb.w, bb.h, {0.06f, 0.09f, 0.14f, 0.90f});
            pushRectOutline(bb.x, bb.y, bb.w, bb.h, 1.5f * uiScale, {0.42f, 0.58f, 0.72f, 0.82f});
            const char* bTxt = "< BACK";
            const f32 bs = textScale * 0.95f;
            pushText(bb.x + (bb.w - measureTextWidth(bTxt, bs)) * 0.5f,
                     bb.y + (bb.h - 7.0f * bs) * 0.5f, bs, {0.90f, 0.95f, 1.0f, 0.98f}, bTxt);
        }

        // Bottom-right START button
        {
            const HudRect& msb = L.mapStartBtn;
            const bool instant = (stats.selectedMapId == stats.loadedMapId);
            pushSolidRect(msb.x, msb.y, msb.w, msb.h, {0.09f, 0.44f, 0.34f, 0.96f});
            pushSolidRect(msb.x, msb.y, msb.w, 3.0f * uiScale, {0.42f, 1.00f, 0.74f, 0.98f});
            pushRectOutline(msb.x, msb.y, msb.w, msb.h, 2.0f * uiScale, {0.36f, 0.98f, 0.72f, 0.95f});
            const char* sTxt = "START";
            const f32 ss = textScale * 1.30f;
            pushText(msb.x + (msb.w - measureTextWidth(sTxt, ss)) * 0.5f,
                     msb.y + 9.0f * uiScale, ss, {0.98f, 1.00f, 0.98f, 1.0f}, sTxt);
            const char* sub = instant ? "DEPLOY NOW" : "LOAD & DEPLOY";
            const f32 subs = textScale * 0.64f;
            pushText(msb.x + (msb.w - measureTextWidth(sub, subs)) * 0.5f,
                     msb.y + msb.h - 15.0f * uiScale, subs, {0.74f, 0.98f, 0.86f, 0.95f}, sub);
        }
    }

    // -------------------------------------------------------------------------
    // Combat HUD (Sections 1C..8) shown ONLY while Playing
    // -------------------------------------------------------------------------
    if (stats.screen == AppScreen::Playing) {

    // -------------------------------------------------------------------------
    // 1C. Top-Left Tactical Minimap (shown when telemetry card is collapsed)
    // -------------------------------------------------------------------------
    if (!stats.telemetryExpanded) {
        const f32 mapSize = std::clamp(146.0f * uiScale, 112.0f, H * 0.28f);
        const f32 mx = L.margin;
        const f32 my = L.telemetryPill.y + L.telemetryPill.h + 8.0f * uiScale;
        const f32 halfW = std::max(stats.br.worldHalfExtent, 10.0f);

        auto worldToMap = [&](f32 wx, f32 wz) -> glm::vec2 {
            const f32 u = std::clamp((wx + halfW) / (halfW * 2.0f), 0.02f, 0.98f);
            const f32 v = std::clamp((wz + halfW) / (halfW * 2.0f), 0.02f, 0.98f);
            return {mx + u * mapSize, my + v * mapSize};
        };

        if (stats.br.hasStormZone) {
            // Ocean backdrop + frame
            pushSolidRect(mx, my, mapSize, mapSize, {0.04f, 0.14f, 0.22f, 0.82f});
            // Island landmass + biome tint bands (north alpine ridge, central olive hills, south sand coast)
            const f32 pad = mapSize * 0.09f;
            const f32 landW = mapSize - pad * 2.0f;
            const f32 landH = mapSize - pad * 2.0f;
            pushSolidRect(mx + pad, my + pad, landW, landH, {0.20f, 0.27f, 0.18f, 0.88f});
            pushSolidRect(mx + pad, my + pad, landW, landH * 0.26f, {0.30f, 0.30f, 0.28f, 0.55f});
            pushSolidRect(mx + pad, my + pad + landH * 0.78f, landW, landH * 0.22f, {0.42f, 0.38f, 0.26f, 0.50f});

            // Curved East-West turquoise river + 3 bridge crossings
            constexpr u32 kRiverSegs = 18;
            for (u32 s = 0; s < kRiverSegs; ++s) {
                const f32 t0 = static_cast<f32>(s) / static_cast<f32>(kRiverSegs);
                const f32 t1 = static_cast<f32>(s + 1u) / static_cast<f32>(kRiverSegs);
                const f32 x0 = glm::mix(-halfW * 0.92f, halfW * 0.92f, t0);
                const f32 x1 = glm::mix(-halfW * 0.92f, halfW * 0.92f, t1);
                const glm::vec2 p0 = worldToMap(x0, MapLoader::sampleArborRiverZ(x0));
                const glm::vec2 p1 = worldToMap(x1, MapLoader::sampleArborRiverZ(x1));
                const glm::vec2 d = p1 - p0;
                const f32 len = glm::length(d);
                if (len > 0.5f) {
                    pushRotatedRect((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f,
                                    len + 1.2f * uiScale, 4.2f * uiScale, std::atan2(d.y, d.x),
                                    {0.10f, 0.48f, 0.62f, 0.92f});
                }
            }
            const f32 bridgeXs[3] = {-62.0f, 0.0f, 62.0f};
            for (f32 bx : bridgeXs) {
                const glm::vec2 bp = worldToMap(bx, MapLoader::sampleArborRiverZ(bx));
                pushSolidRect(bp.x - 2.0f * uiScale, bp.y - 4.0f * uiScale,
                              4.0f * uiScale, 8.0f * uiScale, {0.82f, 0.76f, 0.62f, 0.94f});
            }

            // Helper to draw clipped Safe Zone rings inside the minimap box
            auto drawMapRing = [&](glm::vec2 centerXZ, f32 radiusM, u32 segs, f32 thick, glm::vec4 col) {
                const f32 rPx = (radiusM / (halfW * 2.0f)) * mapSize;
                const f32 cxm = mx + ((centerXZ.x + halfW) / (halfW * 2.0f)) * mapSize;
                const f32 cym = my + ((centerXZ.y + halfW) / (halfW * 2.0f)) * mapSize;
                constexpr f32 kTwoPi = 6.28318530718f;
                for (u32 i = 0; i < segs; ++i) {
                    const f32 a0 = kTwoPi * (static_cast<f32>(i) / static_cast<f32>(segs));
                    const f32 a1 = kTwoPi * (static_cast<f32>(i + 1u) / static_cast<f32>(segs));
                    const glm::vec2 p0(cxm + std::cos(a0) * rPx, cym + std::sin(a0) * rPx);
                    const glm::vec2 p1(cxm + std::cos(a1) * rPx, cym + std::sin(a1) * rPx);
                    const glm::vec2 mid = 0.5f * (p0 + p1);
                    if (mid.x < mx + 2.0f || mid.x > mx + mapSize - 2.0f ||
                        mid.y < my + 2.0f || mid.y > my + mapSize - 2.0f) {
                        continue;
                    }
                    const glm::vec2 d = p1 - p0;
                    const f32 len = glm::length(d);
                    if (len > 0.4f) {
                        pushRotatedRect(mid.x, mid.y, len + 0.8f * uiScale, thick, std::atan2(d.y, d.x), col);
                    }
                }
            };

            // Next Safe Zone ring (crisp ivory-white) & Current Safe Zone ring (colorblind-safe electric cyan)
            if (stats.br.nextZoneRevealed && stats.br.nextZoneRadius > 1.0f) {
                drawMapRing(stats.br.nextZoneCenter, stats.br.nextZoneRadius, 24u, 1.3f * uiScale,
                            {0.96f, 0.96f, 0.92f, 0.62f});
            }
            drawMapRing(stats.br.currentZoneCenter, stats.br.currentZoneRadius, 28u, 2.0f * uiScale,
                        stats.br.playerInStorm ? glm::vec4(1.0f, 0.62f, 0.16f, 0.96f)
                                               : glm::vec4(0.18f, 0.84f, 1.00f, 0.94f));
        } else {
            // Blacksite 3-Lane CQB Arena radar backdrop (no Arbor river or storm ring)
            pushSolidRect(mx, my, mapSize, mapSize, {0.07f, 0.09f, 0.12f, 0.86f});
            pushSolidRect(mx + mapSize * 0.15f, my + mapSize * 0.22f, mapSize * 0.17f, mapSize * 0.56f,
                          {0.18f, 0.22f, 0.28f, 0.85f});
            pushSolidRect(mx + mapSize * 0.68f, my + mapSize * 0.22f, mapSize * 0.17f, mapSize * 0.56f,
                          {0.18f, 0.22f, 0.28f, 0.85f});
            pushSolidRect(mx + mapSize * 0.39f, my + mapSize * 0.39f, mapSize * 0.22f, mapSize * 0.22f,
                          {0.24f, 0.28f, 0.34f, 0.88f});
        }

        // 3-letter POI labels
        if (stats.br.pois && stats.br.poiCount > 0) {
            const f32 tagScale = textScale * 0.46f;
            for (u32 i = 0; i < stats.br.poiCount; ++i) {
                const PoiHudInfo& poi = stats.br.pois[i];
                const glm::vec2 pp = worldToMap(poi.centerXZ.x, poi.centerXZ.y);
                const f32 tw = measureTextWidth(poi.shortTag, tagScale);
                pushText(std::clamp(pp.x - tw * 0.5f, mx + 3.0f, mx + mapSize - tw - 3.0f),
                         std::clamp(pp.y - 3.5f * tagScale, my + 10.0f, my + mapSize - 9.0f),
                         tagScale, {0.90f, 0.92f, 0.86f, 0.82f}, poi.shortTag);
            }
        }

        // Active Supply Caches (amber-orange) & Recon Beacons (electric cyan diamonds)
        if (stats.br.lootItems && stats.br.lootCount > 0) {
            for (u32 i = 0; i < stats.br.lootCount; ++i) {
                const LootRuntimeItem& item = stats.br.lootItems[i];
                if (!item.active) continue;
                const glm::vec2 lp = worldToMap(item.pos.x, item.pos.z);
                if (item.type == LootType::ReconBeacon) {
                    pushRotatedRect(lp.x, lp.y, 5.2f * uiScale, 5.2f * uiScale, 0.785398f,
                                    {0.18f, 0.92f, 1.00f, 0.96f});
                } else {
                    const f32 sz = 3.2f * uiScale;
                    pushSolidRect(lp.x - sz * 0.5f, lp.y - sz * 0.5f, sz, sz,
                                  {0.98f, 0.68f, 0.20f, 0.90f});
                }
            }
        }

        // Player position & rotated directional arrow
        const glm::vec2 pl = worldToMap(stats.br.playerPosXZ.x, stats.br.playerPosXZ.y);
        const f32 fx = -std::sin(stats.br.playerYawRad);
        const f32 fz = -std::cos(stats.br.playerYawRad);
        const f32 dirAng = std::atan2(fz, fx);
        pushRotatedRect(pl.x + fx * 4.5f * uiScale, pl.y + fz * 4.5f * uiScale,
                        9.0f * uiScale, 2.4f * uiScale, dirAng, {1.0f, 0.96f, 0.72f, 1.0f});
        const f32 dotSz = 5.0f * uiScale;
        pushSolidRect(pl.x - dotSz * 0.5f, pl.y - dotSz * 0.5f, dotSz, dotSz, {1.0f, 1.0f, 1.0f, 1.0f});

        // Minimap crisp border & North badge
        pushRectOutline(mx, my, mapSize, mapSize, 1.5f * uiScale,
                        stats.br.playerInStorm ? glm::vec4(1.0f, 0.58f, 0.14f, 0.92f)
                                               : glm::vec4(0.32f, 0.78f, 0.94f, 0.78f));
        const f32 nScale = textScale * 0.55f;
        pushSolidRect(mx + mapSize * 0.5f - 7.0f * uiScale, my - 1.0f, 14.0f * uiScale, 10.0f * uiScale,
                      {0.04f, 0.08f, 0.12f, 0.90f});
        pushText(mx + mapSize * 0.5f - measureTextWidth("N", nScale) * 0.5f, my + 1.0f * uiScale,
                 nScale, {0.96f, 0.86f, 0.44f, 1.0f}, "N");
    }

    // -------------------------------------------------------------------------
    // 1D. Top-Center Compass + Safe Zone Timer + Alive Counter + POI/Storm Banners
    // -------------------------------------------------------------------------
    {
        const f32 maxHeaderW = std::max(210.0f * uiScale, L.qualityBtn.x - (L.telemetryPill.x + L.telemetryPill.w) - 24.0f * uiScale);
        const f32 hdrW = std::min(388.0f * uiScale, maxHeaderW);
        const f32 hdrH = 34.0f * uiScale;
        const f32 hdrX = cx - hdrW * 0.5f;
        const f32 hdrY = L.margin;

        // Compute clockwise compass bearing from North (yaw = 0 -> North -Z)
        f32 bearingDeg = std::fmod(-glm::degrees(stats.br.playerYawRad), 360.0f);
        if (bearingDeg < 0.0f) bearingDeg += 360.0f;
        const u32 bearingInt = static_cast<u32>(std::lround(bearingDeg)) % 360u;
        static constexpr const char* kCardinals[8] = {"N ", "NE", "E ", "SE", "S ", "SW", "W ", "NW"};
        const u32 cardIdx = ((bearingInt + 22u) / 45u) % 8u;

        const u32 timerTotal = static_cast<u32>(std::max(0.0f, std::ceil(stats.br.zoneTimerSec)));
        const u32 mins = timerTotal / 60u;
        const u32 secs = timerTotal % 60u;
        const u32 totalAlive = stats.aliveBots + (stats.playerHealth > 0.0f ? 1u : 0u);

        const glm::vec4 hdrBorder = stats.br.playerInStorm
            ? glm::vec4(1.0f, 0.58f, 0.14f, 0.92f)
            : (stats.br.zoneShrinking ? glm::vec4(0.24f, 0.86f, 1.0f, 0.88f)
                                      : glm::vec4(0.40f, 0.50f, 0.60f, 0.65f));
        pushSolidRect(hdrX, hdrY, hdrW, hdrH, {0.03f, 0.05f, 0.09f, 0.76f});
        pushRectOutline(hdrX, hdrY, hdrW, hdrH, 1.4f * uiScale, hdrBorder);

        char hdrBuf[64];
        if (stats.br.hasStormZone) {
            std::snprintf(hdrBuf, sizeof(hdrBuf), "%s %03u  /  ALIVE %02u  /  %s%u %u:%02u",
                          kCardinals[cardIdx], bearingInt, totalAlive,
                          stats.br.zoneShrinking ? "CLOSE Z" : "ZONE ",
                          stats.br.zonePhase, mins, secs);
        } else {
            std::snprintf(hdrBuf, sizeof(hdrBuf), "%s %03u  /  ALIVE %02u  /  CQB SKIRMISH",
                          kCardinals[cardIdx], bearingInt, totalAlive);
        }
        const f32 fitHdr = std::min(1.0f, (hdrW - 16.0f * uiScale) / std::max(1.0f, measureTextWidth(hdrBuf, textScale * 0.82f)));
        const f32 hs = textScale * 0.82f * fitHdr;
        const glm::vec4 hdrTextCol = stats.br.playerInStorm
            ? glm::vec4(1.0f, 0.78f, 0.34f, 1.0f)
            : (stats.br.zoneShrinking ? glm::vec4(0.62f, 0.94f, 1.0f, 1.0f)
                                      : glm::vec4(0.94f, 0.96f, 0.98f, 0.98f));
        pushText(cx - measureTextWidth(hdrBuf, hs) * 0.5f, hdrY + (hdrH - 7.0f * hs) * 0.5f, hs, hdrTextCol, hdrBuf);

        f32 bannerY = hdrY + hdrH + 6.0f * uiScale;

        // Named POI arrival banner (fades cleanly after arrival)
        if (stats.br.poiBannerAlpha > 0.02f && stats.br.currentPoiName && stats.br.currentPoiName[0] != '\0') {
            const f32 a = std::clamp(stats.br.poiBannerAlpha, 0.0f, 1.0f);
            const f32 ps = textScale * 0.86f;
            const f32 pw = measureTextWidth(stats.br.currentPoiName, ps) + 28.0f * uiScale;
            const f32 ph = 24.0f * uiScale;
            pushSolidRect(cx - pw * 0.5f, bannerY, pw, ph, {0.03f, 0.05f, 0.08f, 0.66f * a});
            pushSolidRect(cx - pw * 0.5f, bannerY + ph - 2.0f * uiScale, pw, 2.0f * uiScale, {0.94f, 0.80f, 0.38f, 0.90f * a});
            pushText(cx - measureTextWidth(stats.br.currentPoiName, ps) * 0.5f,
                     bannerY + (ph - 7.0f * ps) * 0.5f, ps, {0.98f, 0.94f, 0.78f, a}, stats.br.currentPoiName);
            bannerY += ph + 5.0f * uiScale;
        }

        // Priority alert banner: Victory -> Storm Warning -> Contract/Loot Toast
        if (stats.br.victoryAchieved) {
            const char* vicTxt = "VICTORY - MATCH CHAMPION";
            const f32 vs = textScale * 1.05f;
            const f32 vw = measureTextWidth(vicTxt, vs) + 32.0f * uiScale;
            const f32 vh = 32.0f * uiScale;
            pushSolidRect(cx - vw * 0.5f, bannerY, vw, vh, {0.12f, 0.09f, 0.02f, 0.88f});
            pushRectOutline(cx - vw * 0.5f, bannerY, vw, vh, 2.0f * uiScale, {1.0f, 0.82f, 0.24f, 0.98f});
            pushText(cx - measureTextWidth(vicTxt, vs) * 0.5f, bannerY + (vh - 7.0f * vs) * 0.5f,
                     vs, {1.0f, 0.92f, 0.46f, 1.0f}, vicTxt);
        } else if (stats.br.playerInStorm) {
            const f32 pulse = 0.62f + 0.38f * std::sin(stats.timeSec * 8.0f);
            const char* stTxt = "OUTSIDE SAFE ZONE - MOVE TO CIRCLE";
            const f32 ss = textScale * 0.78f;
            const f32 sw = measureTextWidth(stTxt, ss) + 24.0f * uiScale;
            const f32 sh = 24.0f * uiScale;
            pushSolidRect(cx - sw * 0.5f, bannerY, sw, sh, {0.26f, 0.12f, 0.02f, 0.84f * pulse});
            pushRectOutline(cx - sw * 0.5f, bannerY, sw, sh, 1.5f * uiScale, {1.0f, 0.64f, 0.16f, 0.96f * pulse});
            pushText(cx - measureTextWidth(stTxt, ss) * 0.5f, bannerY + (sh - 7.0f * ss) * 0.5f,
                     ss, {1.0f, 0.90f, 0.62f, 1.0f}, stTxt);
        } else if (stats.br.statusBannerAlpha > 0.02f && stats.br.statusBannerText && stats.br.statusBannerText[0] != '\0') {
            const f32 a = std::clamp(stats.br.statusBannerAlpha, 0.0f, 1.0f);
            const f32 ss = textScale * 0.76f;
            const f32 sw = measureTextWidth(stats.br.statusBannerText, ss) + 22.0f * uiScale;
            const f32 sh = 22.0f * uiScale;
            pushSolidRect(cx - sw * 0.5f, bannerY, sw, sh, {0.03f, 0.10f, 0.15f, 0.80f * a});
            pushRectOutline(cx - sw * 0.5f, bannerY, sw, sh, 1.3f * uiScale, {0.22f, 0.86f, 1.0f, 0.90f * a});
            pushText(cx - measureTextWidth(stats.br.statusBannerText, ss) * 0.5f,
                     bannerY + (sh - 7.0f * ss) * 0.5f, ss, {0.78f, 0.96f, 1.0f, a}, stats.br.statusBannerText);
        }
    }

    // -------------------------------------------------------------------------
    // 2. Center Dynamic Hip-Fire Crosshair (expands with speed/recoil,
    //    contracts on crouch/slide, fades cleanly to 0 in ADS)
    // -------------------------------------------------------------------------
    const f32 hipAlpha = std::clamp(1.0f - stats.adsBlend * 1.55f, 0.0f, 1.0f);
    if (hipAlpha > 0.02f) {
        const f32 crouchTighten = stats.isCrouchingOrSliding ? -3.4f : 0.0f;
        const f32 dynamicSpread = std::max(4.5f,
            8.0f + crouchTighten + stats.moveSpeedNorm * 11.0f + stats.recoilBloom * 22.0f + stats.fireFlash * 4.0f);
        const f32 gap = dynamicSpread * uiScale;
        const f32 arm = 10.5f * uiScale;
        const f32 thick = 2.0f * uiScale;
        const glm::vec4 shadowCol(0.02f, 0.03f, 0.05f, 0.52f * hipAlpha);
        const glm::vec4 crossCol(0.95f, 0.98f, 1.0f, 0.90f * hipAlpha);

        // Subtle dark backing for readability against sunlit sky & bright concrete
        const f32 pad = 1.0f * uiScale;
        pushSolidRect(cx - gap - arm - pad, cy - thick * 0.5f - pad, arm + pad * 2.0f, thick + pad * 2.0f, shadowCol);
        pushSolidRect(cx + gap - pad, cy - thick * 0.5f - pad, arm + pad * 2.0f, thick + pad * 2.0f, shadowCol);
        pushSolidRect(cx - thick * 0.5f - pad, cy - gap - arm - pad, thick + pad * 2.0f, arm + pad * 2.0f, shadowCol);
        pushSolidRect(cx - thick * 0.5f - pad, cy + gap - pad, thick + pad * 2.0f, arm + pad * 2.0f, shadowCol);

        pushSolidRect(cx - gap - arm, cy - thick * 0.5f, arm, thick, crossCol);
        pushSolidRect(cx + gap, cy - thick * 0.5f, arm, thick, crossCol);
        pushSolidRect(cx - thick * 0.5f, cy - gap - arm, thick, arm, crossCol);
        pushSolidRect(cx - thick * 0.5f, cy + gap, thick, arm, crossCol);
        pushSolidRect(cx - thick * 0.5f, cy - thick * 0.5f, thick, thick, {0.98f, 0.98f, 1.0f, 0.78f * hipAlpha});
    }

    // -------------------------------------------------------------------------
    // 3. Crisp 45-Degree Diagonal Hitmarkers (Standard White / Critical Crimson)
    // -------------------------------------------------------------------------
    if (stats.hitMarkerAlpha > 0.01f) {
        const f32 hmA = std::clamp(stats.hitMarkerAlpha, 0.0f, 1.0f);
        const f32 punch = (1.0f - hmA) * 5.0f * uiScale;
        const f32 dist = (11.0f + punch) * uiScale;
        const f32 len = (stats.hitMarkerCritical ? 11.5f : 9.0f) * uiScale;
        const f32 thick = (stats.hitMarkerCritical ? 2.6f : 2.1f) * uiScale;
        const glm::vec4 hmCol = stats.hitMarkerCritical
            ? glm::vec4(1.0f, 0.16f, 0.14f, hmA)
            : glm::vec4(0.98f, 0.99f, 1.0f, hmA);

        constexpr f32 kDiag = 0.70710678f;
        constexpr f32 kAng1 = 0.78539816f;  // +45 deg
        constexpr f32 kAng2 = -0.78539816f; // -45 deg

        pushRotatedRect(cx - dist * kDiag, cy - dist * kDiag, len, thick, kAng1, hmCol);
        pushRotatedRect(cx + dist * kDiag, cy + dist * kDiag, len, thick, kAng1, hmCol);
        pushRotatedRect(cx + dist * kDiag, cy - dist * kDiag, len, thick, kAng2, hmCol);
        pushRotatedRect(cx - dist * kDiag, cy + dist * kDiag, len, thick, kAng2, hmCol);

        // Outer double-tick echo for headshots and lethal eliminations
        if (stats.hitMarkerCritical) {
            const f32 outerDist = dist + 7.5f * uiScale;
            const f32 outerLen = 6.5f * uiScale;
            const glm::vec4 outerCol(1.0f, 0.28f, 0.18f, hmA * 0.90f);
            pushRotatedRect(cx - outerDist * kDiag, cy - outerDist * kDiag, outerLen, thick * 0.85f, kAng1, outerCol);
            pushRotatedRect(cx + outerDist * kDiag, cy + outerDist * kDiag, outerLen, thick * 0.85f, kAng1, outerCol);
            pushRotatedRect(cx + outerDist * kDiag, cy - outerDist * kDiag, outerLen, thick * 0.85f, kAng2, outerCol);
            pushRotatedRect(cx - outerDist * kDiag, cy + outerDist * kDiag, outerLen, thick * 0.85f, kAng2, outerCol);
        }
    }

    // -------------------------------------------------------------------------
    // 3B. Warzone Directional Armor / Flesh Damage Indicator Arcs ("Gestures")
    //     - Blue   = Standard 3-Plate Armor hit (base health protected)
    //     - Orange = Tempered Perk 2-Plate Armor hit
    //     - Red    = Flesh / Base Health hit (or Classic Red visibility mode)
    // -------------------------------------------------------------------------
    if (stats.damageArcs && stats.damageArcCount > 0) {
        const f32 baseR = std::clamp(118.0f * uiScale, 82.0f, std::min(W, H) * 0.24f);
        constexpr u32 kArcSegs = 9u;

        for (u32 i = 0; i < stats.damageArcCount; ++i) {
            const DamageIndicatorArc& arc = stats.damageArcs[i];
            if (!arc.active) {
                continue;
            }
            const f32 dur = std::max(arc.durationSec, 0.05f);
            const f32 tNorm = std::clamp(arc.ageSec / dur, 0.0f, 1.0f);
            const f32 fade = (tNorm < 0.28f)
                ? 1.0f
                : std::pow(std::max(0.0f, 1.0f - (tNorm - 0.28f) / 0.72f), 1.35f);
            if (fade <= 0.01f) {
                continue;
            }

            const f32 theta = computeRelativeThreatAngleRad(
                arc.attackerDirX, arc.attackerDirZ,
                stats.playerFwdXZ.x, stats.playerFwdXZ.y,
                stats.playerRightXZ.x, stats.playerRightXZ.y);

            const f32 freshFlash = 1.0f - std::clamp(arc.ageSec / 0.16f, 0.0f, 1.0f);
            const f32 r = baseR + freshFlash * 13.0f * uiScale + (arc.armorBrokenOnHit ? 5.0f * uiScale : 0.0f);
            const f32 halfSpan = arc.armorBrokenOnHit ? 0.47f : 0.41f;
            const f32 segLen = (2.0f * halfSpan * r / static_cast<f32>(kArcSegs)) * 1.24f;
            const f32 apexThick = (11.5f * arc.strength + freshFlash * 3.0f) * uiScale;
            const DamageColorRgb rgb = damageIndicatorRgb(arc.hitType, stats.damageIndicatorMode);

            // Subtle dark contrast backing halo so Blue/Orange arcs stay legible against bright sky
            for (u32 s = 0; s < kArcSegs; ++s) {
                const f32 u = ((static_cast<f32>(s) + 0.5f) / static_cast<f32>(kArcSegs)) * 2.0f - 1.0f;
                const f32 a = theta + u * halfSpan;
                const f32 taper = std::max(0.10f, std::cos(u * 1.46f));
                const f32 segThick = apexThick * (0.20f + 0.80f * taper);
                const f32 px = cx + std::sin(a) * r;
                const f32 py = cy - std::cos(a) * r;
                pushRotatedRect(px, py, segLen + 4.5f * uiScale, segThick + 5.0f * uiScale, a,
                                {0.02f, 0.04f, 0.07f, 0.46f * fade * taper});
            }

            // Main colored curved directional arc + luminous core ridge
            for (u32 s = 0; s < kArcSegs; ++s) {
                const f32 u = ((static_cast<f32>(s) + 0.5f) / static_cast<f32>(kArcSegs)) * 2.0f - 1.0f;
                const f32 a = theta + u * halfSpan;
                const f32 taper = std::max(0.10f, std::cos(u * 1.46f));
                const f32 segThick = apexThick * (0.20f + 0.80f * taper);
                const f32 px = cx + std::sin(a) * r;
                const f32 py = cy - std::cos(a) * r;
                pushRotatedRect(px, py, segLen, segThick, a,
                                {rgb.r, rgb.g, rgb.b, 0.95f * fade * (0.34f + 0.66f * taper)});

                if (taper > 0.38f) {
                    const f32 coreR = std::min(1.0f, rgb.r + 0.42f);
                    const f32 coreG = std::min(1.0f, rgb.g + 0.42f);
                    const f32 coreB = std::min(1.0f, rgb.b + 0.42f);
                    pushRotatedRect(px, py, segLen * 0.92f, segThick * 0.36f, a,
                                    {coreR, coreG, coreB, (0.32f + 0.56f * freshFlash) * fade * taper});
                }
            }

            // Outward-pointing directional apex chevron pointing directly at the shooter
            const f32 apexR = r + apexThick * 0.58f;
            const f32 chevLen = 11.5f * uiScale;
            const f32 chevThick = 3.0f * uiScale;
            const f32 tipX = cx + std::sin(theta) * (apexR + 5.0f * uiScale);
            const f32 tipY = cy - std::cos(theta) * (apexR + 5.0f * uiScale);
            const glm::vec2 radOut(std::sin(theta), -std::cos(theta));
            const glm::vec2 tanDir(std::cos(theta), std::sin(theta));
            const glm::vec2 leftWing = glm::vec2(tipX, tipY) - radOut * (3.2f * uiScale) - tanDir * (4.2f * uiScale);
            const glm::vec2 rightWing = glm::vec2(tipX, tipY) - radOut * (3.2f * uiScale) + tanDir * (4.2f * uiScale);
            pushRotatedRect(leftWing.x, leftWing.y, chevLen + 2.5f * uiScale, chevThick + 2.5f * uiScale,
                            theta - 0.62f, {0.02f, 0.04f, 0.07f, 0.45f * fade});
            pushRotatedRect(rightWing.x, rightWing.y, chevLen + 2.5f * uiScale, chevThick + 2.5f * uiScale,
                            theta + 0.62f, {0.02f, 0.04f, 0.07f, 0.45f * fade});
            pushRotatedRect(leftWing.x, leftWing.y, chevLen, chevThick,
                            theta - 0.62f, {rgb.r, rgb.g, rgb.b, 0.98f * fade});
            pushRotatedRect(rightWing.x, rightWing.y, chevLen, chevThick,
                            theta + 0.62f, {rgb.r, rgb.g, rgb.b, 0.98f * fade});

            // Ceramic plate crack ticks when the incoming shot shattered armor
            if (arc.armorBrokenOnHit) {
                const f32 crackAlpha = std::clamp(fade * 1.15f, 0.0f, 1.0f);
                const glm::vec4 crackCol = stats.temperedPerkEnabled
                    ? glm::vec4(1.00f, 0.78f, 0.32f, crackAlpha)
                    : glm::vec4(0.56f, 0.90f, 1.00f, crackAlpha);
                const f32 offsets[2] = {-0.23f, 0.23f};
                for (f32 off : offsets) {
                    const f32 ca = theta + off;
                    const f32 cr = r + apexThick * 0.75f + (1.0f - fade) * 9.0f * uiScale;
                    const f32 sx = cx + std::sin(ca) * cr;
                    const f32 sy = cy - std::cos(ca) * cr;
                    pushRotatedRect(sx, sy, 9.5f * uiScale, 2.4f * uiScale, ca + (off > 0.0f ? 0.45f : -0.45f), crackCol);
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 4. Reload Progress Bar Under Reticle & Perk / Mode Toggle Toast
    // -------------------------------------------------------------------------
    if (stats.reloading) {
        const f32 barW = 140.0f * uiScale;
        const f32 barH = 7.0f * uiScale;
        const f32 bx = cx - barW * 0.5f;
        const f32 by = cy + 36.0f * uiScale;
        pushSolidRect(bx, by, barW, barH, {0.03f, 0.05f, 0.08f, 0.78f});
        pushSolidRect(bx + 1.5f * uiScale, by + 1.5f * uiScale,
                      std::max(0.0f, (barW - 3.0f * uiScale) * std::clamp(stats.reloadProgress, 0.0f, 1.0f)),
                      barH - 3.0f * uiScale, {0.98f, 0.78f, 0.26f, 0.96f});
        pushRectOutline(bx, by, barW, barH, 1.2f * uiScale, {0.86f, 0.90f, 0.95f, 0.72f});

        const f32 rs = textScale * 0.74f;
        const char* rTxt = "RELOADING";
        pushText(cx - measureTextWidth(rTxt, rs) * 0.5f, by + barH + 5.0f * uiScale, rs,
                 {1.0f, 0.90f, 0.58f, 0.96f}, rTxt);
    }

    // Crisp HUD toast on Tempered perk / Damage Indicator mode toggle
    if (stats.hudToastAlpha > 0.02f && stats.hudToastText && stats.hudToastText[0] != '\0') {
        const f32 a = std::clamp(stats.hudToastAlpha, 0.0f, 1.0f);
        const f32 ts = textScale * 0.76f;
        const f32 tw = measureTextWidth(stats.hudToastText, ts) + 24.0f * uiScale;
        const f32 th = 24.0f * uiScale;
        const f32 ty = cy + 72.0f * uiScale;
        const glm::vec4 toastBorder = stats.temperedPerkEnabled
            ? glm::vec4(1.00f, 0.60f, 0.16f, 0.94f * a)
            : glm::vec4(0.22f, 0.80f, 1.00f, 0.92f * a);
        const glm::vec4 toastBg = stats.temperedPerkEnabled
            ? glm::vec4(0.18f, 0.09f, 0.02f, 0.86f * a)
            : glm::vec4(0.03f, 0.10f, 0.18f, 0.84f * a);
        pushSolidRect(cx - tw * 0.5f, ty, tw, th, toastBg);
        pushRectOutline(cx - tw * 0.5f, ty, tw, th, 1.3f * uiScale, toastBorder);
        pushText(cx - measureTextWidth(stats.hudToastText, ts) * 0.5f, ty + (th - 7.0f * ts) * 0.5f,
                 ts, {0.96f, 0.98f, 1.00f, a}, stats.hudToastText);
    }

    // -------------------------------------------------------------------------
    // 5. Bottom-Left Player Survival Panel (3-Plate Blue OR 2-Plate Tempered Orange Armor + HP)
    // -------------------------------------------------------------------------
    {
        const f32 hpRatio = std::clamp(stats.playerHealth / std::max(stats.playerMaxHealth, 1.0f), 0.0f, 1.0f);
        const f32 armorRatio = std::clamp(stats.br.playerArmor / std::max(stats.br.playerMaxArmor, 1.0f), 0.0f, 1.0f);
        const u32 plateCount = armorPlateCount(stats.temperedPerkEnabled);
        const f32 hpW = 216.0f * uiScale;
        const f32 hpH = 44.0f * uiScale;
        const f32 armH = 16.0f * uiScale;
        const f32 armGap = 4.0f * uiScale;
        // On Android, place cleanly to the right of the left joystick; on desktop, bottom-left corner
        const f32 hpX = stats.isAndroid ? (L.margin + 196.0f * uiScale) : L.margin;
        const f32 hpY = H - L.margin - hpH;
        const f32 armY = hpY - armH - armGap;

        const bool lowHp = hpRatio <= 0.25f;
        const f32 pulse = lowHp ? (0.55f + 0.45f * std::sin(stats.timeSec * 12.0f)) : 1.0f;
        const glm::vec4 barCol = lowHp
            ? glm::vec4(0.98f, 0.20f, 0.16f, 0.95f * pulse)
            : (hpRatio <= 0.48f ? glm::vec4(0.98f, 0.74f, 0.22f, 0.95f) : glm::vec4(0.86f, 0.94f, 0.92f, 0.95f));

        // Compact ELIMS / CONTRACTS header strip cleanly above the Armor Shield bar
        char matchBuf[48];
        std::snprintf(matchBuf, sizeof(matchBuf), "ELIMS %02u  CTR %u  HOSTILES %u",
                      stats.playerKills, stats.br.contractsCompleted, stats.aliveBots);
        const f32 ms = textScale * 0.72f;
        pushText(hpX + 2.0f * uiScale, armY - 13.0f * uiScale, ms, {0.80f, 0.88f, 0.94f, 0.92f}, matchBuf);

        // Brief "ARMOR BROKEN" warning pill directly above the header strip when plates shatter
        if (stats.armorBrokenBannerAlpha > 0.02f) {
            const f32 ba = std::clamp(stats.armorBrokenBannerAlpha, 0.0f, 1.0f);
            const char* brkTxt = "ARMOR BROKEN";
            const f32 bs = textScale * 0.66f;
            const f32 bw = measureTextWidth(brkTxt, bs) + 14.0f * uiScale;
            const f32 bh = 16.0f * uiScale;
            const f32 by = armY - 32.0f * uiScale;
            pushSolidRect(hpX, by, bw, bh, {0.34f, 0.06f, 0.06f, 0.88f * ba});
            pushRectOutline(hpX, by, bw, bh, 1.2f * uiScale, {1.00f, 0.24f, 0.18f, 0.96f * ba});
            pushText(hpX + 7.0f * uiScale, by + (bh - 7.0f * bs) * 0.5f, bs, {1.00f, 0.88f, 0.84f, ba}, brkTxt);
        }

        // Standard 3-Plate Blue OR Tempered 2-Plate Orange Armor Bar
        const glm::vec4 plateFillCol = stats.temperedPerkEnabled
            ? glm::vec4(1.00f, 0.56f, 0.10f, 0.96f)
            : glm::vec4(0.16f, 0.68f, 1.00f, 0.96f);
        const glm::vec4 plateBorderCol = armorRatio > 0.01f
            ? (stats.temperedPerkEnabled ? glm::vec4(1.00f, 0.62f, 0.18f, 0.88f)
                                         : glm::vec4(0.24f, 0.78f, 1.00f, 0.84f))
            : (stats.armorBrokenBannerAlpha > 0.02f
                   ? glm::vec4(1.00f, 0.24f, 0.18f, 0.92f)
                   : glm::vec4(0.32f, 0.40f, 0.48f, 0.50f));
        const glm::vec4 plateTextCol = stats.temperedPerkEnabled
            ? glm::vec4(1.00f, 0.80f, 0.46f, 0.98f)
            : glm::vec4(0.62f, 0.90f, 1.00f, 0.96f);

        pushSolidRect(hpX, armY, hpW, armH, {0.03f, 0.06f, 0.10f, 0.80f});
        pushRectOutline(hpX, armY, hpW, armH, 1.2f * uiScale, plateBorderCol);
        const f32 platePad = 6.0f * uiScale;
        const f32 plateGap = 4.0f * uiScale;
        const f32 platesTotalW = hpW - 44.0f * uiScale - platePad;
        const f32 plateW = (platesTotalW - plateGap * static_cast<f32>(plateCount - 1u)) / static_cast<f32>(plateCount);
        const f32 plateH = armH - 6.0f * uiScale;
        const f32 plateY = armY + 3.0f * uiScale;
        for (u32 p = 0; p < plateCount; ++p) {
            const f32 px = hpX + platePad + static_cast<f32>(p) * (plateW + plateGap);
            const f32 segFill = std::clamp(armorRatio * static_cast<f32>(plateCount) - static_cast<f32>(p), 0.0f, 1.0f);
            pushSolidRect(px, plateY, plateW, plateH, {0.10f, 0.16f, 0.22f, 0.88f});
            if (segFill > 0.01f) {
                pushSolidRect(px, plateY, plateW * segFill, plateH, plateFillCol);
            }
        }
        char armBuf[12];
        std::snprintf(armBuf, sizeof(armBuf), "%3.0f", std::ceil(std::max(0.0f, stats.br.playerArmor)));
        const f32 as = textScale * 0.66f;
        pushText(hpX + hpW - measureTextWidth(armBuf, as) - 6.0f * uiScale,
                 armY + (armH - 7.0f * as) * 0.5f, as, plateTextCol, armBuf);

        // Main Health Bar
        pushSolidRect(hpX, hpY, hpW, hpH, {0.03f, 0.05f, 0.08f, 0.76f});
        pushRectOutline(hpX, hpY, hpW, hpH, 1.5f * uiScale,
                        lowHp ? glm::vec4(0.98f, 0.24f, 0.18f, 0.85f * pulse) : glm::vec4(0.38f, 0.48f, 0.56f, 0.62f));

        char hpBuf[16];
        std::snprintf(hpBuf, sizeof(hpBuf), "+ %3.0f", std::ceil(std::max(0.0f, stats.playerHealth)));
        pushText(hpX + 10.0f * uiScale, hpY + 8.0f * uiScale, textScale * 0.95f, barCol, hpBuf);

        if (stats.temperedPerkEnabled) {
            const char* tmpBadge = "TEMPERED";
            const f32 tbs = textScale * 0.60f;
            pushText(hpX + hpW - measureTextWidth(tmpBadge, tbs) - 10.0f * uiScale,
                     hpY + 10.0f * uiScale, tbs, {1.00f, 0.64f, 0.18f, 0.96f}, tmpBadge);
        }

        const f32 fillX = hpX + 10.0f * uiScale;
        const f32 fillY = hpY + hpH - 12.0f * uiScale;
        const f32 fillMaxW = hpW - 20.0f * uiScale;
        const f32 fillH = 6.0f * uiScale;
        pushSolidRect(fillX, fillY, fillMaxW, fillH, {0.14f, 0.18f, 0.22f, 0.85f});
        pushSolidRect(fillX, fillY, fillMaxW * hpRatio, fillH, barCol);
    }

    // -------------------------------------------------------------------------
    // 6. Bottom-Right Ammo & Active Weapon Counter (amber/red pulse at <= 25%)
    // -------------------------------------------------------------------------
    {
        const u32 cap = std::max(stats.magCapacity, 1u);
        const f32 magRatio = static_cast<f32>(stats.magAmmo) / static_cast<f32>(cap);
        const bool lowAmmo = (magRatio <= 0.25f);
        const bool emptyAmmo = (stats.magAmmo == 0);
        const f32 pulse = lowAmmo ? (0.52f + 0.48f * std::sin(stats.timeSec * 10.0f)) : 1.0f;

        const f32 abW = 216.0f * uiScale;
        const f32 abH = 54.0f * uiScale;
        const f32 abX = W - L.margin - abW;
        const f32 abY = stats.isAndroid
            ? (L.slideBtn.y - abH - 14.0f * uiScale)
            : (H - L.margin - abH);

        const glm::vec4 borderCol = emptyAmmo
            ? glm::vec4(1.0f, 0.22f, 0.16f, 0.95f * pulse)
            : (lowAmmo ? glm::vec4(0.98f, 0.62f, 0.16f, 0.92f * pulse) : glm::vec4(0.38f, 0.48f, 0.56f, 0.62f));

        pushSolidRect(abX, abY, abW, abH, {0.03f, 0.05f, 0.08f, 0.74f});
        pushRectOutline(abX, abY, abW, abH, 1.5f * uiScale, borderCol);

        // Weapon slot & name header
        char wpnBuf[40];
        std::snprintf(wpnBuf, sizeof(wpnBuf), "[%u] %.14s", stats.weaponSlot + 1u,
                      stats.weaponName ? stats.weaponName : "RIFLE");
        pushText(abX + 10.0f * uiScale, abY + 7.0f * uiScale, textScale * 0.76f,
                 {0.68f, 0.84f, 0.96f, 0.95f}, wpnBuf);

        if (!stats.isAndroid) {
            const char* hintTxt = stats.temperedPerkEnabled ? "[T] PERK: TEMPERED 2P" : "[T] PERK: STANDARD 3P";
            const f32 hs = textScale * 0.60f;
            pushText(abX + abW - measureTextWidth(hintTxt, hs), abY - 12.0f * uiScale, hs,
                     stats.temperedPerkEnabled ? glm::vec4(1.00f, 0.68f, 0.26f, 0.88f)
                                               : glm::vec4(0.56f, 0.82f, 0.94f, 0.82f), hintTxt);
        }

        // Crisp ammo readout
        char magBuf[16];
        char resBuf[16];
        std::snprintf(magBuf, sizeof(magBuf), "%02u", stats.magAmmo);
        std::snprintf(resBuf, sizeof(resBuf), "/ %03u", stats.reserveAmmo);

        const glm::vec4 magCol = emptyAmmo
            ? glm::vec4(1.0f, 0.24f, 0.18f, 0.98f * pulse)
            : (lowAmmo ? glm::vec4(1.0f, 0.68f, 0.18f, 0.98f * pulse) : glm::vec4(0.96f, 0.98f, 1.0f, 1.0f));

        const f32 bigScale = textScale * 1.45f;
        const f32 resScale = textScale * 0.92f;
        const f32 resW = measureTextWidth(resBuf, resScale);
        const f32 magW = measureTextWidth(magBuf, bigScale);
        const f32 rightPad = abX + abW - 12.0f * uiScale;
        pushText(rightPad - resW, abY + 28.0f * uiScale, resScale, {0.64f, 0.70f, 0.76f, 0.92f}, resBuf);
        pushText(rightPad - resW - 10.0f * uiScale - magW, abY + 23.0f * uiScale, bigScale, magCol, magBuf);
    }

    // -------------------------------------------------------------------------
    // 7. Top-Right Compact Kill Feed (up to 4 entries, fades out cleanly after 4.5s)
    // -------------------------------------------------------------------------
    if (stats.killFeed && stats.killFeedCount > 0) {
        const f32 kfScale = textScale * 0.78f;
        const f32 rowH = 22.0f * uiScale;
        const f32 rowGap = 5.0f * uiScale;
        f32 yCursor = L.qualityBtn.y + L.qualityBtn.h + 10.0f * uiScale;
        u32 shown = 0;

        for (u32 i = 0; i < stats.killFeedCount && shown < 4u; ++i) {
            const KillFeedEntry& e = stats.killFeed[i];
            if (!e.active) continue;

            const f32 fade = std::clamp((BotSystem::kKillFeedLifetimeSec - e.ageSec) / 0.85f, 0.0f, 1.0f);
            if (fade <= 0.01f) continue;

            char kfBuf[80];
            if (e.headshot) {
                std::snprintf(kfBuf, sizeof(kfBuf), "%s [%s HS] %s", e.killer, e.weapon, e.victim);
            } else {
                std::snprintf(kfBuf, sizeof(kfBuf), "%s [%s] %s", e.killer, e.weapon, e.victim);
            }

            const f32 tw = measureTextWidth(kfBuf, kfScale);
            const f32 bgW = tw + 18.0f * uiScale;
            const f32 bgX = W - L.margin - bgW;

            const glm::vec4 accent = e.headshot
                ? glm::vec4(0.98f, 0.24f, 0.18f, 0.92f * fade)
                : glm::vec4(0.32f, 0.82f, 0.96f, 0.85f * fade);

            pushSolidRect(bgX, yCursor, bgW, rowH, {0.03f, 0.05f, 0.08f, 0.72f * fade});
            pushSolidRect(bgX + bgW - 3.0f * uiScale, yCursor, 3.0f * uiScale, rowH, accent);

            const glm::vec4 txtCol = e.headshot
                ? glm::vec4(1.0f, 0.86f, 0.82f, fade)
                : glm::vec4(0.92f, 0.95f, 0.98f, fade);
            pushText(bgX + 8.0f * uiScale, yCursor + (rowH - 7.0f * kfScale) * 0.5f, kfScale, txtCol, kfBuf);

            yCursor += rowH + rowGap;
            ++shown;
        }
    }

    // -------------------------------------------------------------------------
    // 8. Android Multi-Touch Tactical Controls Overlay
    // -------------------------------------------------------------------------
    if (stats.isAndroid) {
        auto drawButton = [&](const HudRect& r, const char* label, glm::vec3 accent, bool active, f32 flash) {
            const f32 highlight = active ? 1.0f : std::clamp(flash, 0.0f, 1.0f);
            const glm::vec4 fillColor = glm::mix(
                glm::vec4(0.08f, 0.11f, 0.15f, 0.50f),
                glm::vec4(accent.r, accent.g, accent.b, 0.82f),
                highlight);
            const glm::vec4 borderColor = glm::mix(
                glm::vec4(accent.r, accent.g, accent.b, 0.82f),
                glm::vec4(1.0f, 1.0f, 1.0f, 1.0f),
                highlight * 0.65f);
            const f32 borderThick = glm::mix(1.8f, 3.4f, highlight) * uiScale;

            pushSolidRect(r.x, r.y, r.w, r.h, fillColor);
            pushRectOutline(r.x, r.y, r.w, r.h, borderThick, borderColor);

            const f32 labelScale = textScale * 0.88f;
            const f32 textW = measureTextWidth(label, labelScale);
            const f32 textH = 7.0f * labelScale;
            pushText(r.x + (r.w - textW) * 0.5f, r.y + (r.h - textH) * 0.5f, labelScale,
                     {1.0f, 1.0f, 1.0f, 0.98f}, label);
        };

        drawButton(L.fireBtn,    "FIRE",    {0.96f, 0.28f, 0.18f}, input.fireHeld,       stats.fireFlash);
        drawButton(L.adsBtn,     "ADS",     {0.28f, 0.72f, 1.00f}, input.adsHeld,        0.0f);
        drawButton(L.slideBtn,   "SLIDE",   {0.96f, 0.75f, 0.22f}, input.crouchOrSlide,  0.0f);
        drawButton(L.reloadBtn,  "RELOAD",  {0.34f, 0.92f, 0.52f}, input.reloadHeld,     stats.reloadFlash);
        drawButton(L.swapBtn,    "SWAP",    {0.78f, 0.62f, 0.98f}, input.swapWeaponHeld, stats.swapFlash);

        // Left virtual joystick indicator
        const f32 stickBaseX = input.leftStickActive ? input.leftStickOriginX : (L.margin + 88.0f * uiScale);
        const f32 stickBaseY = input.leftStickActive ? input.leftStickOriginY : (H - L.margin - 88.0f * uiScale);
        const f32 outerR = 68.0f * uiScale;
        pushRectOutline(stickBaseX - outerR, stickBaseY - outerR, outerR * 2.0f, outerR * 2.0f, 1.8f * uiScale, {0.80f, 0.88f, 0.96f, 0.36f});
        const f32 knobX = input.leftStickActive ? input.leftStickCurrX : stickBaseX;
        const f32 knobY = input.leftStickActive ? input.leftStickCurrY : stickBaseY;
        const f32 knobR = 22.0f * uiScale;
        pushSolidRect(knobX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f, {0.85f, 0.92f, 1.0f, 0.44f});
    }

    } // end if (stats.screen == AppScreen::Playing)

    // -------------------------------------------------------------------------
    // 9. Interactive Live Graphics Settings Modal (drawn last over dark scrim)
    // -------------------------------------------------------------------------
    if (stats.settingsOpen) {
        // Fullscreen dark tactical scrim
        pushSolidRect(0.0f, 0.0f, W, H, {0.02f, 0.03f, 0.05f, 0.72f});

        const HudRect& m = L.settingsModal;
        const f32 headerH = std::clamp(m.h * 0.105f, 34.0f * uiScale, 46.0f * uiScale);
        const f32 footerH = std::clamp(m.h * 0.068f, 20.0f * uiScale, 28.0f * uiScale);

        // Modal container & top tactical accent strip
        pushSolidRect(m.x, m.y, m.w, m.h, {0.04f, 0.06f, 0.09f, 0.95f});
        pushSolidRect(m.x, m.y, m.w, headerH, {0.07f, 0.11f, 0.16f, 0.96f});
        pushSolidRect(m.x, m.y, m.w, 3.0f * uiScale, {0.28f, 0.84f, 0.98f, 0.96f});
        pushRectOutline(m.x, m.y, m.w, m.h, 1.8f * uiScale, {0.30f, 0.78f, 0.94f, 0.88f});

        // Header title
        const f32 titleScale = textScale * 0.96f;
        pushText(m.x + 16.0f * uiScale, m.y + (headerH - 7.0f * titleScale) * 0.5f + 1.0f * uiScale,
                 titleScale, {0.94f, 0.98f, 1.0f, 1.0f}, "GRAPHICS SETTINGS");

        // Close button
        const HudRect& cb = L.settingsCloseBtn;
        pushSolidRect(cb.x, cb.y, cb.w, cb.h, {0.42f, 0.12f, 0.12f, 0.86f});
        pushRectOutline(cb.x, cb.y, cb.w, cb.h, 1.4f * uiScale, {0.98f, 0.36f, 0.32f, 0.90f});
        const f32 closeScale = textScale * 0.78f;
        const char* closeTxt = "X CLOSE";
        pushText(cb.x + (cb.w - measureTextWidth(closeTxt, closeScale)) * 0.5f,
                 cb.y + (cb.h - 7.0f * closeScale) * 0.5f, closeScale, {1.0f, 0.92f, 0.92f, 1.0f}, closeTxt);

        // Live values from current GraphicsQualityProfile
        const GraphicsQualityProfile& gp = stats.qualityProfile;
        char resBuf[16];
        char shdBuf[16];
        char fpsBuf[16];
        std::snprintf(resBuf, sizeof(resBuf), "%d%%", static_cast<int>(gp.resolutionScale * 100.0f + 0.5f));
        std::snprintf(shdBuf, sizeof(shdBuf), "%u", gp.shadowMapResolution);
        std::snprintf(fpsBuf, sizeof(fpsBuf), "%u FPS", gp.targetFrameRate);

        const char* rowLabels[HudLayout::kSettingsRowCount] = {
            "QUALITY PRESET",
            "RENDER SCALE",
            "SHADOW MAP",
            "HORIZON SSAO",
            "HDR BLOOM",
            "FXAA 3.11",
            "COLOR GRADE",
            "TARGET FPS",
            "ARMOR PERK",
            "DMG INDICATOR"
        };
        const char* rowValues[HudLayout::kSettingsRowCount] = {
            gp.displayLabel(),
            resBuf,
            shdBuf,
            gp.ssaoEnabled ? "ON" : "OFF",
            gp.bloomEnabled ? "ON" : "OFF",
            gp.fxaaEnabled ? "ON" : "OFF",
            gp.colorGradeEnabled ? "TACTICAL" : "NEUTRAL",
            fpsBuf,
            armorPerkLabel(stats.temperedPerkEnabled),
            damageIndicatorModeLabel(stats.damageIndicatorMode)
        };
        const bool rowActive[HudLayout::kSettingsRowCount] = {
            !gp.isCustom && gp.tier == QualityTier::Ultra_Flagship_120FPS,
            gp.resolutionScale >= 0.95f,
            gp.shadowMapResolution >= 2048u,
            gp.ssaoEnabled,
            gp.bloomEnabled,
            gp.fxaaEnabled,
            gp.colorGradeEnabled,
            gp.targetFrameRate >= 90u,
            stats.temperedPerkEnabled,
            stats.damageIndicatorMode == DamageIndicatorMode::WarzoneColor
        };

        for (u32 i = 0; i < HudLayout::kSettingsRowCount; ++i) {
            const HudRect& r = L.settingsRows[i];
            const bool flashed = (stats.settingsFlashRow == static_cast<i32>(i)) && (stats.settingsFlashTimer > 0.0f);
            const f32 flashAmt = flashed ? std::clamp(stats.settingsFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;

            const glm::vec4 rowBg = glm::mix(
                (i % 2u == 0u) ? glm::vec4(0.07f, 0.10f, 0.14f, 0.86f) : glm::vec4(0.05f, 0.08f, 0.11f, 0.86f),
                glm::vec4(0.18f, 0.44f, 0.56f, 0.94f),
                flashAmt);
            const glm::vec4 rowBorder = glm::mix(
                glm::vec4(0.24f, 0.34f, 0.44f, 0.52f),
                glm::vec4(0.50f, 0.95f, 1.00f, 0.98f),
                flashAmt);

            pushSolidRect(r.x, r.y, r.w, r.h, rowBg);
            pushRectOutline(r.x, r.y, r.w, r.h, 1.2f * uiScale, rowBorder);

            const f32 rowTxtScale = std::min(textScale * 0.86f, (r.h - 6.0f * uiScale) / 7.5f);
            const f32 textY = r.y + (r.h - 7.0f * rowTxtScale) * 0.5f;
            pushText(r.x + 12.0f * uiScale, textY, rowTxtScale, {0.86f, 0.92f, 0.96f, 0.98f}, rowLabels[i]);

            // Value pill badge on the right side of the row
            const f32 badgeW = std::min(168.0f * uiScale, r.w * 0.40f);
            const f32 badgeH = std::max(14.0f, r.h - 6.0f * uiScale);
            const f32 badgeX = r.x + r.w - badgeW - 6.0f * uiScale;
            const f32 badgeY = r.y + (r.h - badgeH) * 0.5f;

            glm::vec4 badgeFill = rowActive[i]
                ? glm::vec4(0.10f, 0.36f, 0.30f, 0.92f)
                : glm::vec4(0.14f, 0.17f, 0.22f, 0.90f);
            glm::vec4 badgeBorder = rowActive[i]
                ? glm::vec4(0.32f, 0.92f, 0.66f, 0.90f)
                : glm::vec4(0.46f, 0.54f, 0.64f, 0.72f);
            glm::vec4 valCol = rowActive[i]
                ? glm::vec4(0.84f, 1.0f, 0.92f, 1.0f)
                : glm::vec4(0.86f, 0.90f, 0.94f, 0.95f);

            if (i == 8u) {
                if (stats.temperedPerkEnabled) {
                    badgeFill = {0.36f, 0.18f, 0.04f, 0.94f};
                    badgeBorder = {1.00f, 0.60f, 0.16f, 0.96f};
                    valCol = {1.00f, 0.88f, 0.66f, 1.0f};
                } else {
                    badgeFill = {0.06f, 0.24f, 0.42f, 0.94f};
                    badgeBorder = {0.22f, 0.78f, 1.00f, 0.96f};
                    valCol = {0.78f, 0.95f, 1.00f, 1.0f};
                }
            } else if (i == 9u) {
                if (stats.damageIndicatorMode == DamageIndicatorMode::ClassicRed) {
                    badgeFill = {0.38f, 0.08f, 0.08f, 0.94f};
                    badgeBorder = {1.00f, 0.24f, 0.18f, 0.96f};
                    valCol = {1.00f, 0.86f, 0.84f, 1.0f};
                } else {
                    badgeFill = {0.06f, 0.26f, 0.44f, 0.94f};
                    badgeBorder = {0.22f, 0.82f, 1.00f, 0.96f};
                    valCol = {0.78f, 0.96f, 1.00f, 1.0f};
                }
            } else if (i == 0u && gp.isCustom) {
                badgeFill = {0.38f, 0.26f, 0.08f, 0.92f};
                badgeBorder = {0.98f, 0.76f, 0.26f, 0.92f};
                valCol = {1.0f, 0.92f, 0.64f, 1.0f};
            }

            pushSolidRect(badgeX, badgeY, badgeW, badgeH, badgeFill);
            pushRectOutline(badgeX, badgeY, badgeW, badgeH, 1.2f * uiScale, badgeBorder);

            const f32 valFit = std::min(1.0f, (badgeW - 10.0f * uiScale) / std::max(1.0f, measureTextWidth(rowValues[i], rowTxtScale)));
            const f32 valScale = rowTxtScale * valFit;
            const f32 valW = measureTextWidth(rowValues[i], valScale);
            pushText(badgeX + (badgeW - valW) * 0.5f, r.y + (r.h - 7.0f * valScale) * 0.5f, valScale, valCol, rowValues[i]);
        }

        // Return to Lobby button (during active combat) or Resume/Apply button (in Lobby/MapSelect)
        {
            const HudRect& lb = L.settingsLobbyBtn;
            const bool inMatch = (stats.screen == AppScreen::Playing);
            pushSolidRect(lb.x, lb.y, lb.w, lb.h,
                          inMatch ? glm::vec4(0.28f, 0.14f, 0.06f, 0.92f)
                                  : glm::vec4(0.09f, 0.24f, 0.30f, 0.92f));
            pushRectOutline(lb.x, lb.y, lb.w, lb.h, 1.3f * uiScale,
                            inMatch ? glm::vec4(0.98f, 0.62f, 0.22f, 0.90f)
                                    : glm::vec4(0.32f, 0.84f, 0.96f, 0.86f));
            const char* lbTxt = inMatch ? "RETURN TO LOBBY" : "APPLY & CLOSE";
            const f32 lbs = textScale * 0.82f;
            pushText(lb.x + (lb.w - measureTextWidth(lbTxt, lbs)) * 0.5f,
                     lb.y + (lb.h - 7.0f * lbs) * 0.5f, lbs,
                     inMatch ? glm::vec4(1.0f, 0.90f, 0.72f, 1.0f) : glm::vec4(0.92f, 0.98f, 1.0f, 1.0f), lbTxt);
        }

        // Subtle footer instruction bar
        const f32 footScale = textScale * 0.70f;
        const char* footTxt = stats.isAndroid
            ? "TAP ANY ROW TO TOGGLE | CHANGES APPLY LIVE"
            : "CLICK ANY ROW TO TOGGLE | F2 OR ESC TO CLOSE";
        pushText(m.x + (m.w - measureTextWidth(footTxt, footScale)) * 0.5f,
                 m.y + m.h - footerH + (footerH - 7.0f * footScale) * 0.5f,
                 footScale, {0.60f, 0.72f, 0.82f, 0.90f}, footTxt);
    }
}

} // namespace g68
