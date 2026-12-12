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

    // Top-right SETTINGS & ARMORY quick-access buttons (zero overlap)
    const f32 qW = 128.0f * L.uiScale;
    const f32 qH = 38.0f * L.uiScale;
    L.qualityBtn = {L.screenWidth - L.margin - qW, L.margin, qW, qH};
    const f32 armW = 122.0f * L.uiScale;
    L.hudArmoryBtn = {L.qualityBtn.x - armW - 8.0f * L.uiScale, L.margin, armW, qH};

    // Expanded telemetry diagnostic card directly beneath the FPS pill
    const f32 maxPanelRight = std::min(L.screenWidth * 0.60f, L.hudArmoryBtn.x - L.margin);
    const f32 boxW = std::clamp(440.0f * L.uiScale, 240.0f * L.uiScale,
                                std::max(240.0f * L.uiScale, maxPanelRight - L.margin));
    const f32 boxH = 142.0f * L.uiScale;
    L.telemetryPanel = {L.margin, L.telemetryPill.y + L.telemetryPill.h + 8.0f * L.uiScale, boxW, boxH};

    // Bottom-right Android tactical combat touch cluster (curved Warzone Mobile thumb arc)
    const f32 btnSize = 84.0f * L.uiScale;
    const f32 btnGap = 12.0f * L.uiScale;
    L.fireBtn   = {L.screenWidth - L.margin - btnSize, L.screenHeight - L.margin - btnSize, btnSize, btnSize};
    L.adsBtn    = {L.fireBtn.x - btnSize - btnGap, L.fireBtn.y, btnSize, btnSize};
    L.slideBtn  = {L.fireBtn.x, L.fireBtn.y - btnSize - btnGap, btnSize, btnSize};
    L.reloadBtn = {L.adsBtn.x, L.slideBtn.y, btnSize, btnSize};
    const f32 swapW = 76.0f * L.uiScale;
    const f32 swapH = 62.0f * L.uiScale;
    L.swapBtn    = {L.reloadBtn.x - swapW - btnGap, L.reloadBtn.y + (btnSize - swapH) * 0.5f, swapW, swapH};
    L.inspectBtn = {L.swapBtn.x, L.adsBtn.y + (btnSize - swapH) * 0.5f, swapW, swapH};

    // Tactical Utility Strip (Armor Plate Up, Frag, Smoke, Flash) + Prone/Dive button
    const f32 leftDockX = L.margin + 196.0f * L.uiScale;
    const f32 utilY = L.screenHeight - L.margin - 56.0f * L.uiScale - 42.0f * L.uiScale;
    const f32 utilH = 34.0f * L.uiScale;
    const f32 utilGap = 6.0f * L.uiScale;
    L.plateBtn = {leftDockX, utilY, 72.0f * L.uiScale, utilH};
    L.fragBtn  = {L.plateBtn.x + L.plateBtn.w + utilGap, utilY, 64.0f * L.uiScale, utilH};
    L.smokeBtn = {L.fragBtn.x + L.fragBtn.w + utilGap, utilY, 64.0f * L.uiScale, utilH};
    L.flashBtn = {L.smokeBtn.x + L.smokeBtn.w + utilGap, utilY, 64.0f * L.uiScale, utilH};
    L.proneBtn = {L.swapBtn.x - 66.0f * L.uiScale - btnGap, L.inspectBtn.y, 66.0f * L.uiScale, swapH};

    // Bottom-right Warzone Mobile Dual Primary/Secondary Weapon Slot Dock cards (1-tap swap)
    {
        const f32 dockW = 248.0f * L.uiScale;
        const f32 dockX = L.screenWidth - L.margin - dockW;
        const f32 slotGap = 6.0f * L.uiScale;
        const f32 slotW = (dockW - slotGap) * 0.5f;
        const f32 slotH = 26.0f * L.uiScale;
        const f32 dockBotY = L.screenHeight - L.margin;
        L.hudSlot0Btn = {dockX, dockBotY - slotH, slotW, slotH};
        L.hudSlot1Btn = {dockX + slotW + slotGap, dockBotY - slotH, slotW, slotH};
    }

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
    // Interactive 12-Gun Warzone Mobile Armory / Loadout Modal
    // -------------------------------------------------------------------------
    {
        const f32 armModalW = std::min(L.screenWidth - 32.0f * L.uiScale, 860.0f * L.uiScale);
        const f32 armModalH = std::min(L.screenHeight - 28.0f * L.uiScale, 560.0f * L.uiScale);
        L.armoryModal = {(L.screenWidth - armModalW) * 0.5f, (L.screenHeight - armModalH) * 0.5f, armModalW, armModalH};

        const f32 aHdrH = std::clamp(armModalH * 0.088f, 34.0f * L.uiScale, 46.0f * L.uiScale);
        const f32 aCloseW = 88.0f * L.uiScale;
        const f32 aCloseH = std::max(22.0f * L.uiScale, aHdrH - 12.0f * L.uiScale);
        L.armoryCloseBtn = {
            L.armoryModal.x + L.armoryModal.w - aCloseW - 10.0f * L.uiScale,
            L.armoryModal.y + (aHdrH - aCloseH) * 0.5f,
            aCloseW,
            aCloseH
        };

        const f32 aPad = 14.0f * L.uiScale;
        const f32 slotTabY = L.armoryModal.y + aHdrH + 8.0f * L.uiScale;
        const f32 slotTabH = 30.0f * L.uiScale;
        const f32 slotTabGap = 8.0f * L.uiScale;
        const f32 slotTabW = (L.armoryModal.w - aPad * 2.0f - slotTabGap) * 0.5f;
        L.armorySlotTabs[0] = {L.armoryModal.x + aPad, slotTabY, slotTabW, slotTabH};
        L.armorySlotTabs[1] = {L.armoryModal.x + aPad + slotTabW + slotTabGap, slotTabY, slotTabW, slotTabH};

        const f32 clsTabY = slotTabY + slotTabH + 6.0f * L.uiScale;
        const f32 clsTabH = 24.0f * L.uiScale;
        const f32 clsGap = 5.0f * L.uiScale;
        const f32 clsW = (L.armoryModal.w - aPad * 2.0f - clsGap * static_cast<f32>(HudLayout::kArmoryClassTabCount - 1u)) /
                         static_cast<f32>(HudLayout::kArmoryClassTabCount);
        for (u32 c = 0; c < HudLayout::kArmoryClassTabCount; ++c) {
            L.armoryClassTabs[c] = {
                L.armoryModal.x + aPad + static_cast<f32>(c) * (clsW + clsGap),
                clsTabY,
                clsW,
                clsTabH
            };
        }

        const f32 gridTop = clsTabY + clsTabH + 8.0f * L.uiScale;
        const f32 gridBot = L.armoryModal.y + L.armoryModal.h - 24.0f * L.uiScale;
        const f32 gridAvailH = std::max(140.0f, gridBot - gridTop);
        constexpr u32 kCols = 2u;
        constexpr u32 kRows = 6u;
        const f32 colGap = 10.0f * L.uiScale;
        const f32 rowGapG = 6.0f * L.uiScale;
        const f32 cardW = (L.armoryModal.w - aPad * 2.0f - colGap) / static_cast<f32>(kCols);
        const f32 cardH = std::max(28.0f, (gridAvailH - rowGapG * static_cast<f32>(kRows - 1u)) / static_cast<f32>(kRows));
        for (u32 i = 0; i < kWarzoneArsenalCount; ++i) {
            const u32 col = i % kCols;
            const u32 row = i / kCols;
            L.armoryCards[i] = {
                L.armoryModal.x + aPad + static_cast<f32>(col) * (cardW + colGap),
                gridTop + static_cast<f32>(row) * (cardH + rowGapG),
                cardW,
                cardH
            };
        }
    }

    // -------------------------------------------------------------------------
    // Frontend Lobby hitboxes (bottom-left Loadout card + bottom-right Map/Start)
    // -------------------------------------------------------------------------
    const f32 loadoutW = std::min(308.0f * L.uiScale, L.screenWidth * 0.35f);
    const f32 loadoutH = 166.0f * L.uiScale;
    const f32 loadoutX = L.margin;
    const f32 loadoutY = L.screenHeight - L.margin - loadoutH;
    const f32 lBtnGap = 8.0f * L.uiScale;
    const f32 lBtnHalfW = (loadoutW - 24.0f * L.uiScale - lBtnGap) * 0.5f;
    L.lobbyWeaponBtn = {
        loadoutX + 12.0f * L.uiScale,
        loadoutY + loadoutH - 42.0f * L.uiScale,
        lBtnHalfW,
        32.0f * L.uiScale
    };
    L.lobbyArmoryBtn = {
        L.lobbyWeaponBtn.x + lBtnHalfW + lBtnGap,
        loadoutY + loadoutH - 42.0f * L.uiScale,
        lBtnHalfW,
        32.0f * L.uiScale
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

    // 1-tap Delta Force Firing Range quick-launch button right above Deployment Zone box
    const f32 rangeBtnH = 38.0f * L.uiScale;
    L.lobbyRangeBtn = {
        L.lobbyStartBtn.x,
        mapBoxY - 10.0f * L.uiScale - rangeBtnH,
        startW,
        rangeBtnH
    };

    // -------------------------------------------------------------------------
    // Delta Force Firing Range 4-button tactical control bar (cleanly below Warzone Compass)
    // -------------------------------------------------------------------------
    {
        const f32 barLeft = L.telemetryPill.x + L.telemetryPill.w + 18.0f * L.uiScale;
        const f32 barRight = L.hudArmoryBtn.x - 18.0f * L.uiScale;
        const f32 availW = std::max(280.0f * L.uiScale, barRight - barLeft);
        const f32 totalW = std::min(availW, 560.0f * L.uiScale);
        const f32 gap = 8.0f * L.uiScale;
        const f32 btnW = (totalW - gap * 3.0f) * 0.25f;
        const f32 btnH = 30.0f * L.uiScale;
        const f32 startX = barLeft + (availW - totalW) * 0.5f;
        const f32 y = L.margin + 54.0f * L.uiScale;
        L.rangeArmorBtn = {startX + 0.0f * (btnW + gap), y, btnW, btnH};
        L.rangeMoveBtn  = {startX + 1.0f * (btnW + gap), y, btnW, btnH};
        L.rangeDrillBtn = {startX + 2.0f * (btnW + gap), y, btnW, btnH};
        L.rangeResetBtn = {startX + 3.0f * (btnW + gap), y, btnW, btnH};
    }

    // -------------------------------------------------------------------------
    // Frontend Select Map screen hitboxes (4 tactical cards + Back / Start)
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
    const f32 cardH = std::min(378.0f * L.uiScale, cardsAvailH);
    const f32 cardGap = 12.0f * L.uiScale;
    const f32 maxRowW = std::min(L.screenWidth - L.margin * 2.0f, 1180.0f * L.uiScale);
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
                 stats.isAndroid ? "TAP FPS TO HIDE | INSP TO INSPECT" : "1/2=SWAP | I=INSPECT | R=RELOAD | F2=GFX");
    }

    // -------------------------------------------------------------------------
    // 1B. Top-Right ARMORY & SETTINGS Buttons (visible on Lobby, MapSelect, and Playing)
    // -------------------------------------------------------------------------
    {
        const HudRect& ab = L.hudArmoryBtn;
        const bool armActive = stats.armoryOpen || input.armoryBtnHeld;
        const glm::vec4 armBg = armActive
            ? glm::vec4(0.32f, 0.22f, 0.06f, 0.92f)
            : glm::vec4(0.04f, 0.06f, 0.09f, 0.74f);
        const glm::vec4 armBorder = armActive
            ? glm::vec4(1.00f, 0.84f, 0.34f, 0.98f)
            : glm::vec4(0.96f, 0.74f, 0.24f, 0.78f);
        pushSolidRect(ab.x, ab.y, ab.w, ab.h, armBg);
        pushRectOutline(ab.x, ab.y, ab.w, ab.h, (armActive ? 2.2f : 1.4f) * uiScale, armBorder);
        const char* aLabel = stats.isAndroid ? "ARMORY" : "[B] ARMORY";
        const f32 als = textScale * 0.82f;
        pushText(ab.x + (ab.w - measureTextWidth(aLabel, als)) * 0.5f,
                 ab.y + (ab.h - 7.0f * als) * 0.5f, als,
                 {1.00f, 0.92f, 0.68f, 0.98f}, aLabel);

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
        const f32 ls = textScale * 0.86f;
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
        } else if (id == GameMapId::DeltaFiringRange) {
            // Delta Force Black Site Firing Range: 10m-100m lanes, gantry rails, spray board & firing bench
            pushSolidRect(box.x, box.y, box.w, box.h, {0.06f, 0.08f, 0.11f, 0.98f});
            const f32 padX = box.w * 0.12f;
            const f32 bayW = box.w - padX * 2.0f;
            pushSolidRect(box.x + padX, box.y + box.h * 0.08f, bayW, box.h * 0.84f, {0.13f, 0.15f, 0.18f, 0.96f});
            // Distance lines at 100m, 75m, 50m, 30m, 20m, 10m
            const f32 laneFracs[6] = {0.16f, 0.28f, 0.42f, 0.55f, 0.67f, 0.78f};
            for (u32 k = 0; k < 6u; ++k) {
                const f32 ly = box.y + box.h * laneFracs[k];
                const glm::vec4 lineCol = (k == 0u || k == 2u || k == 5u)
                    ? glm::vec4(0.96f, 0.78f, 0.18f, 0.86f)
                    : glm::vec4(0.16f, 0.88f, 0.76f, 0.78f);
                pushSolidRect(box.x + padX + 4.0f * uiScale, ly, bayW - 8.0f * uiScale, 1.8f * uiScale, lineCol);
                // Staggered lane silhouette target dot
                const f32 tx = box.x + padX + bayW * (0.20f + static_cast<f32>(5u - k) * 0.12f);
                pushSolidRect(tx - 3.0f * uiScale, ly - 3.0f * uiScale, 6.0f * uiScale, 6.0f * uiScale, {0.98f, 0.34f, 0.24f, 0.96f});
            }
            // Right-side 10m white Spray-Pattern Board
            pushSolidRect(box.x + padX + bayW * 0.74f, box.y + box.h * 0.74f, bayW * 0.20f, 4.0f * uiScale, {0.94f, 0.96f, 0.98f, 0.98f});
            // Firing bench bar at bottom
            pushSolidRect(box.x + padX + bayW * 0.16f, box.y + box.h * 0.86f, bayW * 0.68f, 4.0f * uiScale, {0.68f, 0.50f, 0.30f, 0.96f});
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

        // Bottom-left OPERATOR LOADOUT card
        {
            const f32 cardW = std::min(308.0f * uiScale, W * 0.35f);
            const f32 cardH = 166.0f * uiScale;
            const f32 cardX = L.margin;
            const f32 cardY = H - L.margin - cardH;
            pushSolidRect(cardX, cardY, cardW, cardH, {0.03f, 0.055f, 0.09f, 0.86f});
            pushSolidRect(cardX, cardY, cardW, 2.5f * uiScale, {0.96f, 0.74f, 0.24f, 0.94f});
            pushRectOutline(cardX, cardY, cardW, cardH, 1.4f * uiScale, {0.32f, 0.74f, 0.92f, 0.72f});

            const f32 hdrS = textScale * 0.80f;
            pushText(cardX + 12.0f * uiScale, cardY + 12.0f * uiScale, hdrS,
                     {0.98f, 0.86f, 0.48f, 0.98f}, "WARZONE LOADOUT");

            const char* slotNames[2] = {
                stats.primaryWeaponName ? stats.primaryWeaponName : "MCW",
                stats.secondaryWeaponName ? stats.secondaryWeaponName : "LACHMANN SUB"
            };
            const WarzoneWeaponDef& pDef = WarzoneArsenal::get(stats.primaryWeaponId);
            const WarzoneWeaponDef& sDef = WarzoneArsenal::get(stats.secondaryWeaponId);
            const char* slotTags[2] = {
                WarzoneArsenal::classShortTag(pDef.weaponClass),
                WarzoneArsenal::classShortTag(sDef.weaponClass)
            };
            for (u32 s = 0; s < 2u; ++s) {
                const bool active = (stats.weaponSlot == s);
                const f32 ry = cardY + (36.0f + static_cast<f32>(s) * 40.0f) * uiScale;
                const f32 rh = 34.0f * uiScale;
                const f32 rw = cardW - 24.0f * uiScale;
                pushSolidRect(cardX + 12.0f * uiScale, ry, rw, rh,
                              active ? glm::vec4(0.10f, 0.28f, 0.38f, 0.90f)
                                     : glm::vec4(0.06f, 0.09f, 0.13f, 0.84f));
                pushRectOutline(cardX + 12.0f * uiScale, ry, rw, rh, 1.2f * uiScale,
                                active ? glm::vec4(0.32f, 0.90f, 1.00f, 0.95f)
                                       : glm::vec4(0.28f, 0.36f, 0.44f, 0.62f));
                char wb[48];
                std::snprintf(wb, sizeof(wb), "[%u] %.13s", s + 1u, slotNames[s]);
                const f32 ws = textScale * 0.76f;
                pushText(cardX + 18.0f * uiScale, ry + (rh - 7.0f * ws) * 0.5f, ws,
                         active ? glm::vec4(0.96f, 1.0f, 1.0f, 1.0f) : glm::vec4(0.76f, 0.82f, 0.88f, 0.90f), wb);
                const f32 rs = textScale * 0.62f;
                const char* rtag = slotTags[s];
                pushText(cardX + 12.0f * uiScale + rw - measureTextWidth(rtag, rs) - 8.0f * uiScale,
                         ry + (rh - 7.0f * rs) * 0.5f, rs,
                         active ? glm::vec4(0.36f, 0.96f, 0.72f, 1.0f) : glm::vec4(0.96f, 0.78f, 0.34f, 0.88f), rtag);
            }

            // SWAP button + ARMORY (12 GUNS) button
            const HudRect& wb = L.lobbyWeaponBtn;
            const f32 wFlash = (stats.frontendFlashBtn == 0 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            pushSolidRect(wb.x, wb.y, wb.w, wb.h,
                          glm::mix(glm::vec4(0.08f, 0.16f, 0.24f, 0.92f), glm::vec4(0.20f, 0.52f, 0.66f, 0.96f), wFlash));
            pushRectOutline(wb.x, wb.y, wb.w, wb.h, 1.3f * uiScale, {0.34f, 0.82f, 0.98f, 0.85f});
            const char* swapTxt = "SWAP SLOT";
            const f32 sws = textScale * 0.70f;
            pushText(wb.x + (wb.w - measureTextWidth(swapTxt, sws)) * 0.5f,
                     wb.y + (wb.h - 7.0f * sws) * 0.5f, sws, {0.92f, 0.98f, 1.0f, 1.0f}, swapTxt);

            const HudRect& ab = L.lobbyArmoryBtn;
            pushSolidRect(ab.x, ab.y, ab.w, ab.h, {0.26f, 0.18f, 0.05f, 0.94f});
            pushRectOutline(ab.x, ab.y, ab.w, ab.h, 1.4f * uiScale, {0.98f, 0.76f, 0.26f, 0.92f});
            const char* armTxt = "ARMORY (12)";
            pushText(ab.x + (ab.w - measureTextWidth(armTxt, sws)) * 0.5f,
                     ab.y + (ab.h - 7.0f * sws) * 0.5f, sws, {1.00f, 0.92f, 0.64f, 1.0f}, armTxt);
        }

        // Bottom-right FIRING RANGE shortcut + DEPLOYMENT MAP SUMMARY + SELECT MAP + PRIMARY START CTA
        {
            // 1-tap Delta Force Firing Range quick-launch button
            const HudRect& rb = L.lobbyRangeBtn;
            const f32 rFlash = (stats.frontendFlashBtn == 3 && stats.frontendFlashTimer > 0.0f)
                ? std::clamp(stats.frontendFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;
            pushSolidRect(rb.x, rb.y, rb.w, rb.h,
                          glm::mix(glm::vec4(0.04f, 0.14f, 0.16f, 0.90f), glm::vec4(0.14f, 0.52f, 0.48f, 0.98f), rFlash));
            pushSolidRect(rb.x, rb.y, rb.w, 2.5f * uiScale, {0.18f, 0.94f, 0.80f, 0.96f});
            pushRectOutline(rb.x, rb.y, rb.w, rb.h, 1.5f * uiScale, {0.20f, 0.90f, 0.78f, 0.88f});
            const char* rngTxt = "FIRING RANGE  [10M-100M]";
            const f32 rngS = textScale * 0.76f;
            pushText(rb.x + (rb.w - measureTextWidth(rngTxt, rngS)) * 0.5f,
                     rb.y + (rb.h - 7.0f * rngS) * 0.5f, rngS, {0.82f, 1.00f, 0.94f, 1.0f}, rngTxt);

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
    // 1D. Top-Center Authentic Warzone Mobile Scrolling Horizontal Compass + Match Status Strip
    // -------------------------------------------------------------------------
    {
        const f32 leftBound = L.telemetryPill.x + L.telemetryPill.w + 18.0f * uiScale;
        const f32 rightBound = L.hudArmoryBtn.x - 18.0f * uiScale;
        const f32 maxCompassW = std::max(220.0f * uiScale, rightBound - leftBound);
        const f32 compW = std::min(430.0f * uiScale, maxCompassW);
        const f32 compH = 26.0f * uiScale;
        const f32 compX = cx - compW * 0.5f;
        const f32 compY = L.margin;

        // Clockwise heading from North (yaw = 0 -> North -Z)
        f32 bearingDeg = std::fmod(-glm::degrees(stats.br.playerYawRad), 360.0f);
        if (bearingDeg < 0.0f) bearingDeg += 360.0f;
        const u32 bearingInt = static_cast<u32>(std::lround(bearingDeg)) % 360u;

        // Sleek translucent Warzone compass bar
        pushSolidRect(compX, compY, compW, compH, {0.02f, 0.035f, 0.055f, 0.58f});
        pushSolidRect(compX, compY + compH - 1.2f * uiScale, compW, 1.2f * uiScale, {0.72f, 0.80f, 0.88f, 0.28f});

        // Scrolling degree ticks & cardinal labels across +/- 65 deg FOV span
        constexpr f32 kHalfSpanDeg = 65.0f;
        const f32 pxPerDeg = (compW - 18.0f * uiScale) / (kHalfSpanDeg * 2.0f);
        const i32 startStep = static_cast<i32>(std::floor((bearingDeg - kHalfSpanDeg) / 5.0f));
        const i32 endStep   = static_cast<i32>(std::ceil((bearingDeg + kHalfSpanDeg) / 5.0f));
        const f32 lblScale = textScale * 0.66f;
        const f32 degScale = textScale * 0.54f;

        for (i32 step = startStep; step <= endStep; ++step) {
            const f32 degRaw = static_cast<f32>(step) * 5.0f;
            const f32 diff = degRaw - bearingDeg;
            if (std::abs(diff) > kHalfSpanDeg - 2.0f) continue;

            const f32 tx = cx + diff * pxPerDeg;
            const f32 edgeFade = std::clamp(1.0f - (std::abs(diff) / kHalfSpanDeg) * 0.85f, 0.15f, 1.0f);
            i32 normDeg = (step * 5) % 360;
            if (normDeg < 0) normDeg += 360;

            const bool isCardinal = (normDeg % 45 == 0);
            const bool isMajor15  = (normDeg % 15 == 0);
            const f32 tickH = isCardinal ? (6.5f * uiScale) : (isMajor15 ? (4.8f * uiScale) : (2.8f * uiScale));
            const f32 tickW = isCardinal ? (1.8f * uiScale) : (1.1f * uiScale);
            pushSolidRect(tx - tickW * 0.5f, compY + compH - tickH - 1.5f * uiScale, tickW, tickH,
                          {0.92f, 0.96f, 1.0f, (isCardinal ? 0.90f : 0.45f) * edgeFade});

            if (isCardinal) {
                static constexpr const char* kCardNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                const char* cStr = kCardNames[(normDeg / 45) % 8];
                const glm::vec4 cCol = (normDeg == 0)
                    ? glm::vec4(1.00f, 0.82f, 0.30f, 0.98f * edgeFade)
                    : glm::vec4(0.95f, 0.98f, 1.00f, 0.94f * edgeFade);
                pushText(tx - measureTextWidth(cStr, lblScale) * 0.5f, compY + 4.0f * uiScale, lblScale, cCol, cStr);
            } else if (normDeg % 30 == 0) {
                char dBuf[8];
                std::snprintf(dBuf, sizeof(dBuf), "%03d", normDeg);
                pushText(tx - measureTextWidth(dBuf, degScale) * 0.5f, compY + 6.0f * uiScale, degScale,
                         {0.72f, 0.80f, 0.88f, 0.78f * edgeFade}, dBuf);
            }
        }

        // Center white Warzone heading caret & compact digital bearing readout
        pushSolidRect(cx - 1.5f * uiScale, compY - 2.0f * uiScale, 3.0f * uiScale, 6.0f * uiScale, {1.0f, 0.92f, 0.42f, 0.98f});
        char bearBuf[12];
        std::snprintf(bearBuf, sizeof(bearBuf), "%03u", bearingInt);
        const f32 bS = textScale * 0.64f;
        const f32 bBoxW = measureTextWidth(bearBuf, bS) + 12.0f * uiScale;
        const f32 bBoxH = 15.0f * uiScale;
        const f32 stripY = compY + compH + 3.0f * uiScale;
        pushSolidRect(cx - bBoxW * 0.5f, stripY, bBoxW, bBoxH, {0.03f, 0.05f, 0.08f, 0.84f});
        pushRectOutline(cx - bBoxW * 0.5f, stripY, bBoxW, bBoxH, 1.0f * uiScale, {0.86f, 0.92f, 0.98f, 0.60f});
        pushText(cx - measureTextWidth(bearBuf, bS) * 0.5f, stripY + (bBoxH - 7.0f * bS) * 0.5f, bS,
                 {0.98f, 0.99f, 1.0f, 1.0f}, bearBuf);

        // Compact Warzone Match Telemetry chips beside center heading (ALIVE / ELIMS / GAS TIMER)
        const u32 timerTotal = static_cast<u32>(std::max(0.0f, std::ceil(stats.br.zoneTimerSec)));
        const u32 mins = timerTotal / 60u;
        const u32 secs = timerTotal % 60u;
        const u32 totalAlive = stats.aliveBots + (stats.playerHealth > 0.0f ? 1u : 0u);
        char leftChip[32];
        char rightChip[32];
        if (stats.firingRangeActive) {
            std::snprintf(leftChip, sizeof(leftChip), "BLACK SITE RANGE");
            std::snprintf(rightChip, sizeof(rightChip), "DOWN %02u", stats.range.targetsDown);
        } else if (stats.br.hasStormZone) {
            std::snprintf(leftChip, sizeof(leftChip), "%s%u %u:%02u",
                          stats.br.zoneShrinking ? "GAS Z" : "ZONE ", stats.br.zonePhase, mins, secs);
            std::snprintf(rightChip, sizeof(rightChip), "ALIVE %02u | KILLS %02u", totalAlive, stats.playerKills);
        } else {
            std::snprintf(leftChip, sizeof(leftChip), "CQB SKIRMISH");
            std::snprintf(rightChip, sizeof(rightChip), "ALIVE %02u | KILLS %02u", totalAlive, stats.playerKills);
        }
        const f32 chipS = textScale * 0.62f;
        const f32 lcW = measureTextWidth(leftChip, chipS) + 12.0f * uiScale;
        const f32 rcW = measureTextWidth(rightChip, chipS) + 12.0f * uiScale;
        pushSolidRect(cx - bBoxW * 0.5f - lcW - 6.0f * uiScale, stripY, lcW, bBoxH, {0.03f, 0.05f, 0.08f, 0.72f});
        pushText(cx - bBoxW * 0.5f - lcW, stripY + (bBoxH - 7.0f * chipS) * 0.5f, chipS,
                 stats.br.playerInStorm ? glm::vec4(1.0f, 0.68f, 0.22f, 1.0f) : glm::vec4(0.62f, 0.92f, 1.0f, 0.96f), leftChip);
        pushSolidRect(cx + bBoxW * 0.5f + 6.0f * uiScale, stripY, rcW, bBoxH, {0.03f, 0.05f, 0.08f, 0.72f});
        pushText(cx + bBoxW * 0.5f + 12.0f * uiScale, stripY + (bBoxH - 7.0f * chipS) * 0.5f, chipS,
                 {0.94f, 0.97f, 1.0f, 0.96f}, rightChip);

        f32 bannerY = (stats.firingRangeActive ? (L.rangeArmorBtn.y + L.rangeArmorBtn.h) : (stripY + bBoxH)) + 6.0f * uiScale;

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

        // Priority alert banner: Victory -> Storm Warning -> HUD Toast -> Contract/Loot Toast
        if (stats.br.victoryAchieved) {
            const char* vicTxt = "WARZONE VICTORY - CHAMPION";
            const f32 vs = textScale * 1.05f;
            const f32 vw = measureTextWidth(vicTxt, vs) + 32.0f * uiScale;
            const f32 vh = 32.0f * uiScale;
            pushSolidRect(cx - vw * 0.5f, bannerY, vw, vh, {0.12f, 0.09f, 0.02f, 0.88f});
            pushRectOutline(cx - vw * 0.5f, bannerY, vw, vh, 2.0f * uiScale, {1.0f, 0.82f, 0.24f, 0.98f});
            pushText(cx - measureTextWidth(vicTxt, vs) * 0.5f, bannerY + (vh - 7.0f * vs) * 0.5f,
                     vs, {1.0f, 0.92f, 0.46f, 1.0f}, vicTxt);
        } else if (stats.br.playerInStorm) {
            const f32 pulse = 0.62f + 0.38f * std::sin(stats.timeSec * 8.0f);
            const char* stTxt = "GAS CLOSING - MOVE TO SAFE ZONE";
            const f32 ss = textScale * 0.78f;
            const f32 sw = measureTextWidth(stTxt, ss) + 24.0f * uiScale;
            const f32 sh = 24.0f * uiScale;
            pushSolidRect(cx - sw * 0.5f, bannerY, sw, sh, {0.26f, 0.12f, 0.02f, 0.84f * pulse});
            pushRectOutline(cx - sw * 0.5f, bannerY, sw, sh, 1.5f * uiScale, {1.0f, 0.64f, 0.16f, 0.96f * pulse});
            pushText(cx - measureTextWidth(stTxt, ss) * 0.5f, bannerY + (sh - 7.0f * ss) * 0.5f,
                     ss, {1.0f, 0.90f, 0.62f, 1.0f}, stTxt);
        } else if (stats.hudToastAlpha > 0.02f && stats.hudToastText && stats.hudToastText[0] != '\0') {
            const f32 a = std::clamp(stats.hudToastAlpha, 0.0f, 1.0f);
            const f32 ss = textScale * 0.78f;
            const f32 sw = measureTextWidth(stats.hudToastText, ss) + 24.0f * uiScale;
            const f32 sh = 24.0f * uiScale;
            pushSolidRect(cx - sw * 0.5f, bannerY, sw, sh, {0.06f, 0.12f, 0.18f, 0.84f * a});
            pushRectOutline(cx - sw * 0.5f, bannerY, sw, sh, 1.3f * uiScale, {0.98f, 0.80f, 0.30f, 0.92f * a});
            pushText(cx - measureTextWidth(stats.hudToastText, ss) * 0.5f,
                     bannerY + (sh - 7.0f * ss) * 0.5f, ss, {1.0f, 0.95f, 0.78f, a}, stats.hudToastText);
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
    // 3. Crisp 45-Degree Diagonal Hitmarkers (white 140ms body, crimson double-tick 220ms headshot/kill)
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

        // Authentic Warzone Blue Shattered-Plate indicator beside crosshair when enemy armor breaks
        if (stats.hitMarkerArmorBreak) {
            const f32 px = cx + 22.0f * uiScale;
            const f32 py = cy - 9.0f * uiScale;
            const glm::vec4 plateCol(0.18f, 0.78f, 1.00f, hmA);
            pushSolidRect(px, py, 7.0f * uiScale, 15.0f * uiScale, plateCol);
            pushSolidRect(px + 9.0f * uiScale, py + 2.0f * uiScale, 7.0f * uiScale, 15.0f * uiScale, plateCol);
            pushRotatedRect(px + 8.0f * uiScale, py + 8.0f * uiScale, 16.0f * uiScale, 1.8f * uiScale, 0.55f, {0.96f, 0.99f, 1.0f, hmA});
        }
    }

    // -------------------------------------------------------------------------
    // 3B. Warzone Sniper Scope Mil-Dot Reticle (KATT-AMR 6x / Kar98k 4x)
    // -------------------------------------------------------------------------
    if (stats.sniperScopeBlend > 0.30f) {
        const f32 sa = std::clamp((stats.sniperScopeBlend - 0.30f) / 0.55f, 0.0f, 1.0f);
        const f32 scopeR = H * 0.388f;
        const glm::vec4 hairCol(0.04f, 0.05f, 0.06f, 0.94f * sa);
        const glm::vec4 heavyCol(0.02f, 0.03f, 0.04f, 0.98f * sa);

        // Fine inner hairlines + heavy outer stadia posts
        pushSolidRect(cx - scopeR, cy - 0.8f * uiScale, scopeR * 2.0f, 1.6f * uiScale, hairCol);
        pushSolidRect(cx - 0.8f * uiScale, cy - scopeR, 1.6f * uiScale, scopeR * 2.0f, hairCol);
        pushSolidRect(cx - scopeR, cy - 2.6f * uiScale, scopeR * 0.44f, 5.2f * uiScale, heavyCol);
        pushSolidRect(cx + scopeR * 0.56f, cy - 2.6f * uiScale, scopeR * 0.44f, 5.2f * uiScale, heavyCol);
        pushSolidRect(cx - 2.6f * uiScale, cy + scopeR * 0.56f, 5.2f * uiScale, scopeR * 0.44f, heavyCol);

        // Mil-dot rangefinder ticks along horizontal & lower vertical axes
        for (i32 m = 1; m <= 4; ++m) {
            const f32 off = static_cast<f32>(m) * 26.0f * uiScale;
            const f32 th = (m % 2 == 0) ? (9.0f * uiScale) : (5.5f * uiScale);
            pushSolidRect(cx - off - 0.8f * uiScale, cy - th * 0.5f, 1.6f * uiScale, th, hairCol);
            pushSolidRect(cx + off - 0.8f * uiScale, cy - th * 0.5f, 1.6f * uiScale, th, hairCol);
            pushSolidRect(cx - th * 0.5f, cy + off - 0.8f * uiScale, th, 1.6f * uiScale, hairCol);
        }

        // Illuminated crisp crimson center aiming dot + magnification readout
        const f32 dotSz = 3.2f * uiScale;
        pushSolidRect(cx - dotSz * 0.5f, cy - dotSz * 0.5f, dotSz, dotSz, {1.00f, 0.14f, 0.10f, sa});
        const WarzoneWeaponId activeId = (stats.weaponSlot == 0u) ? stats.primaryWeaponId : stats.secondaryWeaponId;
        const char* magLbl = (activeId == WarzoneWeaponId::KattAmr) ? "6.0X" : "4.0X";
        pushText(cx + scopeR * 0.46f, cy + scopeR * 0.56f, textScale * 0.68f, {0.42f, 0.96f, 0.82f, 0.86f * sa}, magLbl);
    }

    // -------------------------------------------------------------------------
    // 3C. Authentic Warzone Directional Armor Damage Indicator Arcs
    //     (Blue = Armor Plates, Orange = Tempered 2-Plate, Red = Base Health)
    // -------------------------------------------------------------------------
    if (stats.damageArcs && stats.damageArcCount > 0u) {
        const f32 ringR = 112.0f * uiScale;
        for (u32 i = 0; i < stats.damageArcCount; ++i) {
            const DamageIndicatorArc& arc = stats.damageArcs[i];
            if (!arc.active || arc.ageSec >= arc.durationSec) continue;

            const f32 rem = std::max(0.0f, arc.durationSec - arc.ageSec);
            const f32 alpha = std::clamp(rem / std::max(arc.durationSec, 0.05f), 0.0f, 1.0f);
            // Relative threat angle: 0 = top (ahead), +PI/2 = right, -PI/2 = left, +/-PI = bottom
            const f32 threatAng = computeRelativeThreatAngleRad(
                arc.attackerDirX, arc.attackerDirZ,
                stats.playerFwdXZ.x, stats.playerFwdXZ.y,
                stats.playerRightXZ.x, stats.playerRightXZ.y);
            const f32 screenAngle = threatAng - 1.5707963f;
            const f32 ax = cx + std::cos(screenAngle) * ringR;
            const f32 ay = cy + std::sin(screenAngle) * ringR;

            const DamageColorRgb rgb = damageIndicatorRgb(arc.hitType, stats.damageIndicatorMode);
            const glm::vec4 col(rgb.r, rgb.g, rgb.b, alpha * 0.94f);
            const f32 tangentAngle = screenAngle + 1.5707963f;
            const f32 arcLen = (arc.armorBrokenOnHit ? 54.0f : 46.0f) * uiScale * std::clamp(arc.strength, 0.75f, 1.25f);
            pushRotatedRect(ax, ay, arcLen, 8.5f * uiScale, tangentAngle, col);
            pushRotatedRect(ax, ay, arcLen * 0.72f, 3.2f * uiScale, tangentAngle, {1.0f, 1.0f, 1.0f, alpha * 0.45f});
        }
    }

    if (stats.armorBrokenBannerAlpha > 0.02f) {
        const f32 ba = std::clamp(stats.armorBrokenBannerAlpha, 0.0f, 1.0f);
        const char* abTxt = "ARMOR BROKEN";
        const f32 abs = textScale * 0.92f;
        const f32 abw = measureTextWidth(abTxt, abs) + 26.0f * uiScale;
        const f32 abh = 24.0f * uiScale;
        const f32 aby = cy - 78.0f * uiScale;
        pushSolidRect(cx - abw * 0.5f, aby, abw, abh, {0.06f, 0.14f, 0.24f, 0.80f * ba});
        pushRectOutline(cx - abw * 0.5f, aby, abw, abh, 1.5f * uiScale, {0.22f, 0.78f, 1.00f, 0.94f * ba});
        pushText(cx - measureTextWidth(abTxt, abs) * 0.5f, aby + (abh - 7.0f * abs) * 0.5f, abs,
                 {0.76f, 0.96f, 1.0f, ba}, abTxt);
    }

    // -------------------------------------------------------------------------
    // 4. Reload Progress Bar Directly Under Reticle
    // -------------------------------------------------------------------------
    if (stats.reloading || stats.isPlating) {
        const bool plating = stats.isPlating;
        const f32 barW = 148.0f * uiScale;
        const f32 barH = 7.0f * uiScale;
        const f32 bx = cx - barW * 0.5f;
        const f32 by = cy + 36.0f * uiScale;
        const f32 prog = std::clamp(plating ? stats.plateProgress : stats.reloadProgress, 0.0f, 1.0f);
        const glm::vec4 fillCol = plating ? glm::vec4(0.22f, 0.78f, 1.0f, 0.96f) : glm::vec4(0.98f, 0.78f, 0.26f, 0.96f);
        pushSolidRect(bx, by, barW, barH, {0.03f, 0.05f, 0.08f, 0.78f});
        pushSolidRect(bx + 1.5f * uiScale, by + 1.5f * uiScale,
                      std::max(0.0f, (barW - 3.0f * uiScale) * prog),
                      barH - 3.0f * uiScale, fillCol);
        pushRectOutline(bx, by, barW, barH, 1.2f * uiScale, {0.86f, 0.90f, 0.95f, 0.72f});

        const f32 rs = textScale * 0.74f;
        const char* rTxt = plating ? "PLATING ARMOR" : "RELOADING";
        pushText(cx - measureTextWidth(rTxt, rs) * 0.5f, by + barH + 5.0f * uiScale, rs,
                 plating ? glm::vec4(0.55f, 0.92f, 1.0f, 0.98f) : glm::vec4(1.0f, 0.90f, 0.58f, 0.96f), rTxt);
    }

    // -------------------------------------------------------------------------
    // 5. Bottom-Left Iconic Warzone Mobile Survival Plate Dock
    //    (3 Blue Armor Plates OR 2 Orange Tempered Plates stacked over crisp White Health Bar)
    // -------------------------------------------------------------------------
    {
        const f32 hpRatio = std::clamp(stats.playerHealth / std::max(stats.playerMaxHealth, 1.0f), 0.0f, 1.0f);
        const f32 armorRatio = std::clamp(stats.br.playerArmor / std::max(stats.br.playerMaxArmor, 1.0f), 0.0f, 1.0f);
        const u32 plateCount = stats.temperedPerkEnabled ? 2u : 3u;
        const f32 dockW = 234.0f * uiScale;
        const f32 dockH = 56.0f * uiScale;
        const f32 hpX = stats.isAndroid ? (L.margin + 196.0f * uiScale) : L.margin;
        const f32 dockY = H - L.margin - dockH;

        const bool lowHp = hpRatio <= 0.25f;
        const f32 pulse = lowHp ? (0.55f + 0.45f * std::sin(stats.timeSec * 12.0f)) : 1.0f;

        // Sleek Warzone dark-slate left-accent plate card
        pushSolidRect(hpX, dockY, dockW, dockH, {0.03f, 0.045f, 0.07f, 0.76f});
        pushSolidRect(hpX, dockY, 3.5f * uiScale, dockH,
                      stats.temperedPerkEnabled ? glm::vec4(1.00f, 0.58f, 0.12f, 0.96f)
                                                : glm::vec4(0.16f, 0.72f, 1.00f, 0.96f));

        // Top row: Operator callsign + Stance badge + Tempered badge
        const f32 topS = textScale * 0.64f;
        pushText(hpX + 10.0f * uiScale, dockY + 6.0f * uiScale, topS,
                 {0.88f, 0.94f, 0.98f, 0.94f}, stats.temperedPerkEnabled ? "OPERATOR [TEMPERED]" : "OPERATOR");
        const char* stanceTxt = stats.isDiving ? "DIVE"
            : (stats.isMantling ? "MANTLE"
                : (stats.isProne ? "PRONE"
                    : (stats.isTacSprinting ? "TAC SPRT"
                        : (stats.isCrouchingOrSliding ? "CROUCH" : "STAND"))));
        const glm::vec4 stanceCol = stats.isTacSprinting
            ? glm::vec4(0.98f, 0.80f, 0.28f, 0.96f)
            : glm::vec4(0.62f, 0.78f, 0.88f, 0.90f);
        pushText(hpX + dockW - measureTextWidth(stanceTxt, topS) - 10.0f * uiScale, dockY + 6.0f * uiScale,
                 topS, stanceCol, stanceTxt);
        // Subtle Tactical Sprint stamina gauge along top edge of Plate Dock
        pushSolidRect(hpX + 4.0f * uiScale, dockY, (dockW - 4.0f * uiScale) * std::clamp(stats.tacSprintStamina, 0.0f, 1.0f),
                      2.0f * uiScale, stats.isTacSprinting ? glm::vec4(1.0f, 0.78f, 0.24f, 0.95f) : glm::vec4(0.45f, 0.78f, 0.95f, 0.45f));

        // Middle row: Iconic Segmented Blue (or Orange Tempered) Armor Plates
        const f32 plateX0 = hpX + 10.0f * uiScale;
        const f32 plateY = dockY + 21.0f * uiScale;
        const f32 plateH = 11.0f * uiScale;
        const f32 plateGap = 4.0f * uiScale;
        const f32 platesTotalW = dockW - 56.0f * uiScale;
        const f32 plateW = (platesTotalW - plateGap * static_cast<f32>(plateCount - 1u)) / static_cast<f32>(plateCount);
        const glm::vec4 plateCol = stats.temperedPerkEnabled
            ? glm::vec4(1.00f, 0.58f, 0.14f, 0.98f)
            : glm::vec4(0.18f, 0.72f, 1.00f, 0.98f);

        for (u32 p = 0; p < plateCount; ++p) {
            const f32 px = plateX0 + static_cast<f32>(p) * (plateW + plateGap);
            const f32 segFill = std::clamp(armorRatio * static_cast<f32>(plateCount) - static_cast<f32>(p), 0.0f, 1.0f);
            pushSolidRect(px, plateY, plateW, plateH, {0.10f, 0.14f, 0.20f, 0.90f});
            if (segFill > 0.01f) {
                pushSolidRect(px, plateY, plateW * segFill, plateH, plateCol);
                pushSolidRect(px, plateY, plateW * segFill, 2.0f * uiScale, {0.92f, 0.98f, 1.0f, 0.45f});
            }
        }

        // Armor numeric readout on right
        char armBuf[12];
        std::snprintf(armBuf, sizeof(armBuf), "%3.0f", std::ceil(std::max(0.0f, stats.br.playerArmor)));
        const f32 numS = textScale * 0.66f;
        pushText(hpX + dockW - measureTextWidth(armBuf, numS) - 10.0f * uiScale, plateY + 1.0f * uiScale,
                 numS, plateCol, armBuf);

        // Bottom row: Crisp Warzone White Health Bar
        const f32 hpBarY = dockY + 37.0f * uiScale;
        const f32 hpBarH = 10.0f * uiScale;
        const glm::vec4 hpCol = lowHp
            ? glm::vec4(0.98f, 0.22f, 0.18f, 0.96f * pulse)
            : glm::vec4(0.96f, 0.98f, 1.00f, 0.98f);
        pushSolidRect(plateX0, hpBarY, platesTotalW, hpBarH, {0.12f, 0.14f, 0.18f, 0.88f});
        pushSolidRect(plateX0, hpBarY, platesTotalW * hpRatio, hpBarH, hpCol);

        char hpBuf[12];
        std::snprintf(hpBuf, sizeof(hpBuf), "%3.0f", std::ceil(std::max(0.0f, stats.playerHealth)));
        pushText(hpX + dockW - measureTextWidth(hpBuf, numS) - 10.0f * uiScale, hpBarY + 0.5f * uiScale,
                 numS, hpCol, hpBuf);
    }

    // -------------------------------------------------------------------------
    // 6. Bottom-Right Authentic Warzone Mobile Weapon & Ammo Dock
    //    (Large Mag / Reserve + Weapon Name + Class & Fire Mode + Dual Slot Cards)
    // -------------------------------------------------------------------------
    {
        const u32 cap = std::max(stats.magCapacity, 1u);
        const f32 magRatio = static_cast<f32>(stats.magAmmo) / static_cast<f32>(cap);
        const bool lowAmmo = (magRatio <= 0.25f);
        const bool emptyAmmo = (stats.magAmmo == 0);
        const f32 pulse = lowAmmo ? (0.52f + 0.48f * std::sin(stats.timeSec * 10.0f)) : 1.0f;

        const WarzoneWeaponId activeId = (stats.weaponSlot == 0u) ? stats.primaryWeaponId : stats.secondaryWeaponId;
        const WarzoneWeaponDef& activeDef = WarzoneArsenal::get(activeId);

        const f32 abW = 248.0f * uiScale;
        const f32 abH = 62.0f * uiScale;
        const f32 abX = W - L.margin - abW;
        const f32 abY = stats.isAndroid
            ? (L.slideBtn.y - abH - 14.0f * uiScale)
            : (L.hudSlot0Btn.y - abH - 6.0f * uiScale);

        const glm::vec4 accentCol = emptyAmmo
            ? glm::vec4(1.0f, 0.22f, 0.16f, 0.96f * pulse)
            : (lowAmmo ? glm::vec4(0.98f, 0.66f, 0.16f, 0.94f * pulse) : glm::vec4(0.96f, 0.80f, 0.28f, 0.92f));

        pushSolidRect(abX, abY, abW, abH, {0.03f, 0.045f, 0.07f, 0.78f});
        pushSolidRect(abX + abW - 3.5f * uiScale, abY, 3.5f * uiScale, abH, accentCol);
        pushRectOutline(abX, abY, abW, abH, 1.2f * uiScale, {0.36f, 0.46f, 0.56f, 0.55f});

        // Left side: Weapon Name, Class tag, Caliber & Fire Mode
        const f32 nameS = textScale * 0.82f;
        pushText(abX + 10.0f * uiScale, abY + 8.0f * uiScale, nameS,
                 {0.96f, 0.99f, 1.00f, 1.0f}, stats.weaponName ? stats.weaponName : activeDef.displayName);

        char metaBuf[36];
        std::snprintf(metaBuf, sizeof(metaBuf), "%s | %s",
                      WarzoneArsenal::classShortTag(activeDef.weaponClass),
                      WarzoneArsenal::fireModeLabel(activeDef.fireMode));
        const f32 metaS = textScale * 0.62f;
        pushText(abX + 10.0f * uiScale, abY + 26.0f * uiScale, metaS,
                 {0.96f, 0.80f, 0.34f, 0.92f}, metaBuf);

        pushText(abX + 10.0f * uiScale, abY + 42.0f * uiScale, textScale * 0.58f,
                 {0.62f, 0.74f, 0.84f, 0.88f}, activeDef.caliberLabel);

        // Right side: Huge bold Warzone Mag readout + Reserve count
        char magBuf[16];
        char resBuf[16];
        std::snprintf(magBuf, sizeof(magBuf), "%02u", stats.magAmmo);
        std::snprintf(resBuf, sizeof(resBuf), "%03u", stats.reserveAmmo);

        const glm::vec4 magCol = emptyAmmo
            ? glm::vec4(1.0f, 0.24f, 0.18f, 0.98f * pulse)
            : (lowAmmo ? glm::vec4(1.0f, 0.68f, 0.18f, 0.98f * pulse) : glm::vec4(0.98f, 0.99f, 1.0f, 1.0f));

        const f32 bigScale = textScale * 1.65f;
        const f32 resScale = textScale * 0.86f;
        const f32 rightPad = abX + abW - 14.0f * uiScale;
        const f32 resW = measureTextWidth(resBuf, resScale);
        const f32 magW = measureTextWidth(magBuf, bigScale);
        pushText(rightPad - resW, abY + 34.0f * uiScale, resScale, {0.64f, 0.72f, 0.78f, 0.94f}, resBuf);
        pushSolidRect(rightPad - resW - 7.0f * uiScale, abY + 18.0f * uiScale, 1.5f * uiScale, 28.0f * uiScale, {0.58f, 0.66f, 0.74f, 0.45f});
        pushText(rightPad - resW - 14.0f * uiScale - magW, abY + 18.0f * uiScale, bigScale, magCol, magBuf);

        // Interactive Dual Primary/Secondary Weapon Slot Cards (Desktop; Android has dedicated SWAP button)
        if (!stats.isAndroid) {
            const HudRect slotRects[2] = {L.hudSlot0Btn, L.hudSlot1Btn};
            const char* slotNames[2] = {
                stats.primaryWeaponName ? stats.primaryWeaponName : "MCW",
                stats.secondaryWeaponName ? stats.secondaryWeaponName : "LACHMANN SUB"
            };
            for (u32 s = 0; s < 2u; ++s) {
                const bool active = (stats.weaponSlot == s);
                const HudRect& sr = slotRects[s];
                pushSolidRect(sr.x, sr.y, sr.w, sr.h,
                              active ? glm::vec4(0.10f, 0.22f, 0.30f, 0.88f)
                                     : glm::vec4(0.03f, 0.045f, 0.07f, 0.70f));
                pushSolidRect(sr.x, sr.y, sr.w, active ? 2.5f * uiScale : 1.0f * uiScale,
                              active ? glm::vec4(0.98f, 0.80f, 0.28f, 0.98f)
                                     : glm::vec4(0.32f, 0.40f, 0.48f, 0.55f));
                char sBuf[28];
                std::snprintf(sBuf, sizeof(sBuf), "[%u] %.10s", s + 1u, slotNames[s]);
                const f32 sS = textScale * 0.60f;
                pushText(sr.x + 6.0f * uiScale, sr.y + (sr.h - 7.0f * sS) * 0.5f, sS,
                         active ? glm::vec4(0.98f, 0.99f, 1.0f, 1.0f) : glm::vec4(0.68f, 0.74f, 0.80f, 0.88f), sBuf);
            }

            const char* inspCue = stats.inspecting ? "INSPECTING" : "[I] INSPECT  |  [B] ARMORY";
            const f32 cueScale = textScale * 0.62f;
            const glm::vec4 cueCol = stats.inspecting
                ? glm::vec4(0.38f, 0.94f, 1.0f, 0.96f)
                : glm::vec4(0.68f, 0.78f, 0.86f, 0.82f);
            pushText(abX + 2.0f * uiScale, abY - 13.0f * uiScale, cueScale, cueCol, inspCue);
        }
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

            char kfBuf[72];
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

            pushSolidRect(bgX, yCursor, bgW, rowH, {0.03f, 0.05f, 0.08f, 0.70f * fade});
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
        drawButton(L.inspectBtn, "INSP",    {0.34f, 0.88f, 0.98f}, input.inspectHeld || stats.inspecting, stats.inspectFlash);

        // Left virtual joystick indicator
        const f32 stickBaseX = input.leftStickActive ? input.leftStickOriginX : (L.margin + 88.0f * uiScale);
        const f32 stickBaseY = input.leftStickActive ? input.leftStickOriginY : (H - L.margin - 88.0f * uiScale);
        const f32 outerR = 68.0f * uiScale;
        pushRectOutline(stickBaseX - outerR, stickBaseY - outerR, outerR * 2.0f, outerR * 2.0f, 1.8f * uiScale, {0.80f, 0.88f, 0.96f, 0.36f});
        const f32 knobX = input.leftStickActive ? input.leftStickCurrX : stickBaseX;
        const f32 knobY = input.leftStickActive ? input.leftStickCurrY : stickBaseY;
        const f32 knobR = 22.0f * uiScale;
        pushSolidRect(knobX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f, {0.85f, 0.92f, 1.0f, 0.44f});

        // Tactical utility touch pills (Armor Plate, Frag, Smoke, Flash) + Prone/Dive
        char plateLbl[20], fragLbl[16], smokeLbl[16], flashLbl[16];
        std::snprintf(plateLbl, sizeof(plateLbl), "PLT %u", stats.armorPlatesReserve);
        std::snprintf(fragLbl,  sizeof(fragLbl),  "FRG %u", stats.fragCount);
        std::snprintf(smokeLbl, sizeof(smokeLbl), "SMK %u", stats.smokeCount);
        std::snprintf(flashLbl, sizeof(flashLbl), "FLS %u", stats.flashCount);
        drawButton(L.plateBtn, plateLbl, {0.20f, 0.76f, 1.00f}, stats.isPlating, stats.plateFlash);
        drawButton(L.fragBtn,  fragLbl,  {0.96f, 0.44f, 0.22f}, false, stats.fragFlash);
        drawButton(L.smokeBtn, smokeLbl, {0.72f, 0.82f, 0.92f}, false, 0.0f);
        drawButton(L.flashBtn, flashLbl, {0.98f, 0.86f, 0.34f}, false, 0.0f);
        drawButton(L.proneBtn, stats.isTacSprinting ? "DIVE" : (stats.isProne ? "STAND" : "PRONE"),
                   {0.70f, 0.80f, 0.90f}, stats.isProne || stats.isDiving, 0.0f);
    } else {
        // Desktop crisp tactical utility strip right above the bottom-left Plate Dock
        char stripBuf[96];
        std::snprintf(stripBuf, sizeof(stripBuf),
                      "[4] PLT:%u   [G] FRG:%u   [T] SMK:%u   [F] FLS:%u   [Z/X] PRN/DIVE",
                      stats.armorPlatesReserve, stats.fragCount, stats.smokeCount, stats.flashCount);
        const f32 stS = textScale * 0.62f;
        const f32 sy = H - L.margin - 56.0f * uiScale - 16.0f * uiScale;
        pushText(L.margin + 2.0f * uiScale, sy, stS, {0.72f, 0.84f, 0.94f, 0.86f}, stripBuf);
    }

    // -------------------------------------------------------------------------
    // 8B. DELTA FORCE BLACK SITE FIRING RANGE HUD (Control Bar + Ballistics Board + Floating Damage Numbers)
    // -------------------------------------------------------------------------
    if (stats.firingRangeActive) {
        const RangeTelemetry& rt = stats.range;
        const glm::vec4 armorCol = FiringRangeSystem::armorTierColor(rt.armorTier);

        // 1. Top-Center 4-Button Tactical Control Bar (works via touch & desktop keys 7/8/9/0)
        auto drawRangeBtn = [&](const HudRect& r, const char* label, glm::vec4 accent, bool active) {
            pushSolidRect(r.x, r.y, r.w, r.h,
                          active ? glm::vec4(accent.r * 0.28f, accent.g * 0.28f, accent.b * 0.28f, 0.90f)
                                 : glm::vec4(0.035f, 0.055f, 0.085f, 0.80f));
            pushSolidRect(r.x, r.y, r.w, 2.5f * uiScale, accent);
            pushRectOutline(r.x, r.y, r.w, r.h, (active ? 1.8f : 1.2f) * uiScale, accent);
            const f32 fit = std::min(1.0f, (r.w - 10.0f * uiScale) / std::max(1.0f, measureTextWidth(label, textScale * 0.72f)));
            const f32 ls = textScale * 0.72f * fit;
            pushText(r.x + (r.w - measureTextWidth(label, ls)) * 0.5f,
                     r.y + (r.h - 7.0f * ls) * 0.5f, ls, {0.96f, 0.99f, 1.0f, 1.0f}, label);
        };

        char armorBtnLbl[32];
        char moveBtnLbl[32];
        char drillBtnLbl[32];
        std::snprintf(armorBtnLbl, sizeof(armorBtnLbl), "%s%s", stats.isAndroid ? "" : "[7] ", FiringRangeSystem::armorTierLabel(rt.armorTier));
        std::snprintf(moveBtnLbl, sizeof(moveBtnLbl), "%sRAIL: %s", stats.isAndroid ? "" : "[8] ", FiringRangeSystem::moveModeLabel(rt.moveMode));
        if (rt.drillActive) {
            std::snprintf(drillBtnLbl, sizeof(drillBtnLbl), "DRILL %04.1FS", rt.drillTimeRemainingSec);
        } else {
            std::snprintf(drillBtnLbl, sizeof(drillBtnLbl), "%s30S DRILL", stats.isAndroid ? "" : "[9] ");
        }
        const char* resetBtnLbl = stats.isAndroid ? "RESET RANGE" : "[0] RESET";

        drawRangeBtn(L.rangeArmorBtn, armorBtnLbl, armorCol, rt.armorTier > 0u);
        drawRangeBtn(L.rangeMoveBtn,  moveBtnLbl,  {0.20f, 0.88f, 0.96f, 0.92f}, rt.moveMode != RangeMoveMode::Static);
        drawRangeBtn(L.rangeDrillBtn, drillBtnLbl, rt.drillActive ? glm::vec4(1.00f, 0.74f, 0.16f, 0.98f) : glm::vec4(0.18f, 0.94f, 0.76f, 0.92f), rt.drillActive);
        drawRangeBtn(L.rangeResetBtn, resetBtnLbl, {0.72f, 0.78f, 0.86f, 0.86f}, false);

        // 2. Left-Side Live Ballistics Telemetry Board (DPS / TTK / Armor Pen / Accuracy / Drill Score)
        const f32 boardW = std::min(286.0f * uiScale, W * 0.30f);
        const f32 boardH = (rt.drillActive || rt.drillBestScore > 0u) ? (186.0f * uiScale) : (152.0f * uiScale);
        const f32 boardX = L.margin;
        const f32 boardY = stats.telemetryExpanded
            ? (L.telemetryPanel.y + L.telemetryPanel.h + 10.0f * uiScale)
            : (L.telemetryPill.y + L.telemetryPill.h + 10.0f * uiScale);

        pushSolidRect(boardX, boardY, boardW, boardH, {0.03f, 0.052f, 0.082f, 0.82f});
        pushSolidRect(boardX, boardY, boardW, 2.8f * uiScale, {0.16f, 0.92f, 0.78f, 0.96f});
        pushRectOutline(boardX, boardY, boardW, boardH, 1.3f * uiScale, {0.22f, 0.72f, 0.80f, 0.72f});

        const f32 bx = boardX + 10.0f * uiScale;
        const f32 hdrS = textScale * 0.74f;
        const f32 rowS = textScale * 0.72f;
        const f32 bigS = textScale * 0.94f;
        pushText(bx, boardY + 9.0f * uiScale, hdrS, {0.22f, 0.96f, 0.82f, 1.0f}, "DELTA RANGE // BALLISTICS");

        char line[72];
        std::snprintf(line, sizeof(line), "DPS %4.0f   TTK %4.0fMS", rt.dps, rt.lastTtkMs);
        pushText(bx, boardY + 28.0f * uiScale, bigS, {0.98f, 0.99f, 1.00f, 1.0f}, line);

        std::snprintf(line, sizeof(line), "LAST: %.0f DMG  %s  %.0fM",
                      rt.lastShotDamage,
                      FiringRangeSystem::hitZoneLabel(rt.lastShotZone),
                      rt.lastShotDistanceM);
        pushText(bx, boardY + 52.0f * uiScale, rowS, {0.98f, 0.84f, 0.36f, 0.98f}, line);

        std::snprintf(line, sizeof(line), "PEN: %s  |  ARMOR: %s",
                      FiringRangeSystem::penResultLabel(rt.lastShotPen),
                      FiringRangeSystem::armorTierLabel(rt.armorTier));
        const f32 penFit = std::min(1.0f, (boardW - 20.0f * uiScale) / std::max(1.0f, measureTextWidth(line, rowS)));
        pushText(bx, boardY + 72.0f * uiScale, rowS * penFit, armorCol, line);

        std::snprintf(line, sizeof(line), "ACC: %4.1f%%  HS: %4.1f%%  DOWN: %u",
                      rt.accuracyPercent(), rt.headshotPercent(), rt.targetsDown);
        const f32 accFit = std::min(1.0f, (boardW - 20.0f * uiScale) / std::max(1.0f, measureTextWidth(line, rowS)));
        pushText(bx, boardY + 92.0f * uiScale, rowS * accFit, {0.86f, 0.92f, 0.96f, 0.96f}, line);

        std::snprintf(line, sizeof(line), "TOTAL DMG: %.0f   BEST TTK: %.0fMS",
                      rt.totalDamage, rt.bestTtkMs);
        const f32 totFit = std::min(1.0f, (boardW - 20.0f * uiScale) / std::max(1.0f, measureTextWidth(line, rowS)));
        pushText(bx, boardY + 112.0f * uiScale, rowS * totFit, {0.66f, 0.84f, 0.94f, 0.92f}, line);

        pushText(bx, boardY + 132.0f * uiScale, textScale * 0.64f, {0.58f, 0.70f, 0.78f, 0.88f},
                 "LANES: 10M-100M  |  10M SPRAY WALL RIGHT");

        if (rt.drillActive || rt.drillBestScore > 0u) {
            pushSolidRect(bx, boardY + 150.0f * uiScale, boardW - 20.0f * uiScale, 26.0f * uiScale,
                          rt.drillActive ? glm::vec4(0.28f, 0.20f, 0.04f, 0.90f) : glm::vec4(0.06f, 0.14f, 0.16f, 0.86f));
            std::snprintf(line, sizeof(line), "DRILL SCORE: %u   BEST: %u", rt.drillScore, rt.drillBestScore);
            pushText(bx + 8.0f * uiScale, boardY + 157.0f * uiScale, rowS,
                     rt.drillActive ? glm::vec4(1.00f, 0.88f, 0.34f, 1.0f) : glm::vec4(0.42f, 0.96f, 0.80f, 1.0f), line);
        }

        // 3. Projected Floating World-Space Damage Numbers over Struck Targets
        if (stats.rangePopups && stats.rangePopupCount > 0u) {
            for (u32 i = 0; i < stats.rangePopupCount; ++i) {
                const RangeHitPopup& p = stats.rangePopups[i];
                if (!p.active) continue;

                const glm::vec4 clip = stats.viewProj * glm::vec4(p.worldPos, 1.0f);
                if (clip.w <= 0.15f) continue;
                const glm::vec3 ndc = glm::vec3(clip) / clip.w;
                if (ndc.x < -0.96f || ndc.x > 0.96f || ndc.y < -0.96f || ndc.y > 0.96f || ndc.z < 0.0f || ndc.z > 1.0f) {
                    continue;
                }

                const f32 sx = (ndc.x * 0.5f + 0.5f) * W;
                const f32 sy = (ndc.y * 0.5f + 0.5f) * H;
                const f32 alpha = std::clamp(1.0f - (p.age / std::max(0.05f, p.maxLife)), 0.0f, 1.0f);

                glm::vec4 popCol(0.98f, 0.99f, 1.00f, alpha);
                char popBuf[24];
                if (p.penResult == RangePenResult::ArmorShatter) {
                    popCol = {1.00f, 0.62f, 0.16f, alpha};
                    std::snprintf(popBuf, sizeof(popBuf), "%.0f BREAK!", p.damage);
                } else if (p.zone == RangeHitZone::Head) {
                    popCol = {1.00f, 0.84f, 0.18f, alpha};
                    std::snprintf(popBuf, sizeof(popBuf), "%.0f!", p.damage);
                } else if (p.armorDamage > 0.5f) {
                    popCol = {0.32f, 0.82f, 1.00f, alpha};
                    std::snprintf(popBuf, sizeof(popBuf), "%.0f", p.damage);
                } else {
                    std::snprintf(popBuf, sizeof(popBuf), "%.0f", p.damage);
                }

                const f32 popScale = textScale * (p.zone == RangeHitZone::Head ? 1.18f : 0.96f);
                const f32 pw = measureTextWidth(popBuf, popScale);
                pushText(sx - pw * 0.5f + 1.5f * uiScale, sy + 1.5f * uiScale, popScale, {0.0f, 0.0f, 0.0f, alpha * 0.78f}, popBuf);
                pushText(sx - pw * 0.5f, sy, popScale, popCol, popBuf);
            }
        }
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
            "TEMPERED PERK",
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
            stats.temperedPerkEnabled ? "2-PLATE" : "3-PLATE",
            stats.damageIndicatorMode == DamageIndicatorMode::WarzoneColor ? "WARZONE" : "CLASSIC"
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
            const f32 badgeW = std::min(148.0f * uiScale, r.w * 0.36f);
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

            if (i == 0u && gp.isCustom) {
                badgeFill = {0.38f, 0.26f, 0.08f, 0.92f};
                badgeBorder = {0.98f, 0.76f, 0.26f, 0.92f};
                valCol = {1.0f, 0.92f, 0.64f, 1.0f};
            }

            pushSolidRect(badgeX, badgeY, badgeW, badgeH, badgeFill);
            pushRectOutline(badgeX, badgeY, badgeW, badgeH, 1.2f * uiScale, badgeBorder);

            const f32 valW = measureTextWidth(rowValues[i], rowTxtScale);
            pushText(badgeX + (badgeW - valW) * 0.5f, textY, rowTxtScale, valCol, rowValues[i]);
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

    // -------------------------------------------------------------------------
    // 10. Interactive 12-Gun Warzone Mobile Armory / Loadout Modal
    // -------------------------------------------------------------------------
    if (stats.armoryOpen) {
        pushSolidRect(0.0f, 0.0f, W, H, {0.015f, 0.025f, 0.042f, 0.78f});

        const HudRect& m = L.armoryModal;
        const f32 aHdrH = std::clamp(m.h * 0.088f, 34.0f * uiScale, 46.0f * uiScale);
        pushSolidRect(m.x, m.y, m.w, m.h, {0.032f, 0.048f, 0.072f, 0.96f});
        pushSolidRect(m.x, m.y, m.w, aHdrH, {0.06f, 0.088f, 0.128f, 0.98f});
        pushSolidRect(m.x, m.y, m.w, 3.0f * uiScale, {0.98f, 0.76f, 0.24f, 0.98f});
        pushRectOutline(m.x, m.y, m.w, m.h, 1.8f * uiScale, {0.96f, 0.74f, 0.24f, 0.86f});

        const f32 titleS = textScale * 0.94f;
        pushText(m.x + 16.0f * uiScale, m.y + (aHdrH - 7.0f * titleS) * 0.5f, titleS,
                 {0.98f, 0.96f, 0.88f, 1.0f}, "WARZONE MOBILE // ARMORY (12 WEAPONS)");

        const HudRect& cb = L.armoryCloseBtn;
        pushSolidRect(cb.x, cb.y, cb.w, cb.h, {0.42f, 0.12f, 0.12f, 0.88f});
        pushRectOutline(cb.x, cb.y, cb.w, cb.h, 1.3f * uiScale, {0.98f, 0.36f, 0.32f, 0.92f});
        const f32 closeS = textScale * 0.76f;
        pushText(cb.x + (cb.w - measureTextWidth("X CLOSE", closeS)) * 0.5f,
                 cb.y + (cb.h - 7.0f * closeS) * 0.5f, closeS, {1.0f, 0.92f, 0.92f, 1.0f}, "X CLOSE");

        // Primary / Secondary Target Slot Selector Tabs
        const char* curNames[2] = {
            stats.primaryWeaponName ? stats.primaryWeaponName : "MCW",
            stats.secondaryWeaponName ? stats.secondaryWeaponName : "LACHMANN SUB"
        };
        for (u32 s = 0; s < 2u; ++s) {
            const HudRect& st = L.armorySlotTabs[s];
            const bool active = (stats.armoryTargetSlot == s);
            pushSolidRect(st.x, st.y, st.w, st.h,
                          active ? glm::vec4(0.18f, 0.34f, 0.44f, 0.96f)
                                 : glm::vec4(0.05f, 0.08f, 0.12f, 0.90f));
            pushRectOutline(st.x, st.y, st.w, st.h, (active ? 1.8f : 1.1f) * uiScale,
                            active ? glm::vec4(0.98f, 0.82f, 0.32f, 0.98f)
                                   : glm::vec4(0.30f, 0.40f, 0.50f, 0.65f));
            char stBuf[48];
            std::snprintf(stBuf, sizeof(stBuf), "%s: %s", s == 0u ? "EQUIP PRIMARY [1]" : "EQUIP SECONDARY [2]", curNames[s]);
            const f32 sts = textScale * 0.72f;
            pushText(st.x + (st.w - measureTextWidth(stBuf, sts)) * 0.5f,
                     st.y + (st.h - 7.0f * sts) * 0.5f, sts,
                     active ? glm::vec4(1.0f, 0.96f, 0.76f, 1.0f) : glm::vec4(0.76f, 0.84f, 0.90f, 0.90f), stBuf);
        }

        // 7 Weapon Class Filter Tabs
        static constexpr const char* kClassTabs[HudLayout::kArmoryClassTabCount] = {
            "ALL", "AR", "SMG", "SNIPER", "LMG", "SHOTGUN", "PISTOL"
        };
        for (u32 c = 0; c < HudLayout::kArmoryClassTabCount; ++c) {
            const HudRect& ct = L.armoryClassTabs[c];
            const bool active = (stats.armoryClassFilter == c);
            pushSolidRect(ct.x, ct.y, ct.w, ct.h,
                          active ? glm::vec4(0.34f, 0.24f, 0.06f, 0.96f)
                                 : glm::vec4(0.05f, 0.075f, 0.11f, 0.88f));
            pushRectOutline(ct.x, ct.y, ct.w, ct.h, 1.1f * uiScale,
                            active ? glm::vec4(0.98f, 0.80f, 0.28f, 0.96f)
                                   : glm::vec4(0.28f, 0.36f, 0.46f, 0.55f));
            const f32 cts = textScale * 0.64f;
            pushText(ct.x + (ct.w - measureTextWidth(kClassTabs[c], cts)) * 0.5f,
                     ct.y + (ct.h - 7.0f * cts) * 0.5f, cts,
                     active ? glm::vec4(1.0f, 0.94f, 0.66f, 1.0f) : glm::vec4(0.76f, 0.82f, 0.88f, 0.88f), kClassTabs[c]);
        }

        // 12 Interactive Warzone Mobile Weapon Cards (2x6 grid)
        for (u32 i = 0; i < kWarzoneArsenalCount; ++i) {
            const WarzoneWeaponDef& def = WarzoneArsenal::getByIndex(i);
            const HudRect& r = L.armoryCards[i];
            const bool matchesFilter = (stats.armoryClassFilter == 0u) ||
                                       (static_cast<u32>(def.weaponClass) + 1u == stats.armoryClassFilter);
            const bool isPrimary = (stats.primaryWeaponId == def.id);
            const bool isSecondary = (stats.secondaryWeaponId == def.id);
            const bool flashed = (stats.armoryFlashWeapon == static_cast<i32>(i)) && (stats.armoryFlashTimer > 0.0f);
            const f32 dim = matchesFilter ? 1.0f : 0.34f;

            glm::vec4 bg = (isPrimary || isSecondary)
                ? glm::vec4(0.08f, 0.20f, 0.28f, 0.94f * dim)
                : glm::vec4(0.055f, 0.08f, 0.115f, 0.90f * dim);
            if (flashed) {
                bg = {0.26f, 0.44f, 0.30f, 0.98f};
            }
            const glm::vec4 border = (isPrimary || isSecondary)
                ? glm::vec4(0.32f, 0.94f, 0.72f, 0.96f * dim)
                : glm::vec4(0.28f, 0.38f, 0.48f, 0.68f * dim);

            pushSolidRect(r.x, r.y, r.w, r.h, bg);
            pushRectOutline(r.x, r.y, r.w, r.h, ((isPrimary || isSecondary) ? 1.7f : 1.1f) * uiScale, border);

            // Weapon name + Class tag + Equipped badge
            const f32 ws = std::min(textScale * 0.76f, (r.h * 0.28f) / 6.5f);
            pushText(r.x + 8.0f * uiScale, r.y + 6.0f * uiScale, ws,
                     {0.96f, 0.98f, 1.0f, dim}, def.displayName);

            char meta[44];
            std::snprintf(meta, sizeof(meta), "%s  %uRPM  %uRD",
                          WarzoneArsenal::classShortTag(def.weaponClass), def.rpm, def.magCapacity);
            const f32 ms = ws * 0.78f;
            pushText(r.x + 8.0f * uiScale, r.y + 6.0f * uiScale + 9.0f * ws, ms,
                     {0.66f, 0.80f, 0.90f, 0.92f * dim}, meta);

            if (isPrimary || isSecondary) {
                const char* eqTag = isPrimary ? "SLOT 1" : "SLOT 2";
                const f32 eqW = measureTextWidth(eqTag, ms) + 10.0f * uiScale;
                pushSolidRect(r.x + r.w - eqW - 6.0f * uiScale, r.y + 5.0f * uiScale, eqW, 14.0f * uiScale,
                              {0.10f, 0.42f, 0.30f, 0.95f});
                pushText(r.x + r.w - eqW - 1.0f * uiScale, r.y + 7.5f * uiScale, ms,
                         {0.72f, 1.0f, 0.86f, 1.0f}, eqTag);
            }

            // Compact Warzone Stat Bars on right half of each card (DMG / RPM / RNG / CTL)
            const f32 barsX = r.x + r.w * 0.56f;
            const f32 barW = r.w * 0.40f - 8.0f * uiScale;
            const u32 statsVals[4] = {def.statDamage, def.statFireRate, def.statRange, def.statControl};
            const glm::vec4 barCols[4] = {
                {0.98f, 0.42f, 0.28f, 0.92f * dim},
                {0.98f, 0.78f, 0.24f, 0.92f * dim},
                {0.26f, 0.84f, 0.98f, 0.92f * dim},
                {0.34f, 0.94f, 0.64f, 0.92f * dim}
            };
            const f32 bRowH = std::max(3.5f, (r.h - 24.0f * uiScale) / 4.0f);
            for (u32 b = 0; b < 4u; ++b) {
                const f32 by = r.y + 19.0f * uiScale + static_cast<f32>(b) * bRowH;
                const f32 bh = std::max(2.2f, bRowH - 2.2f * uiScale);
                pushSolidRect(barsX, by, barW, bh, {0.10f, 0.14f, 0.20f, 0.86f * dim});
                pushSolidRect(barsX, by, barW * (static_cast<f32>(statsVals[b]) * 0.01f), bh, barCols[b]);
            }
        }

        const f32 footS = textScale * 0.66f;
        const char* footTxt = "CLICK ANY WEAPON TO EQUIP IMMEDIATELY  |  [B] OR ESC TO CLOSE";
        pushText(m.x + (m.w - measureTextWidth(footTxt, footS)) * 0.5f,
                 m.y + m.h - 17.0f * uiScale, footS, {0.70f, 0.78f, 0.86f, 0.92f}, footTxt);
    }
}

} // namespace g68
