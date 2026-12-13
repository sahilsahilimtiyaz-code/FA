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

void TelemetryHud::pushDisc(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept {
    if (radius <= 0.5f || m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
        return;
    }
    const u16 base = static_cast<u16>(m_vertices.size());
    // UV x centered at -3.0 encodes SDF filled frosted disc in hud.frag
    m_vertices.push_back({{cx - radius, cy - radius}, {-4.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy - radius}, {-2.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy + radius}, {-2.0f,  1.0f}, color});
    m_vertices.push_back({{cx - radius, cy + radius}, {-4.0f,  1.0f}, color});
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 1);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 3);
}

void TelemetryHud::pushRing(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept {
    if (radius <= 0.5f || m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
        return;
    }
    const u16 base = static_cast<u16>(m_vertices.size());
    // UV x centered at -7.0 encodes SDF crisp circular glass ring in hud.frag
    m_vertices.push_back({{cx - radius, cy - radius}, {-8.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy - radius}, {-6.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy + radius}, {-6.0f,  1.0f}, color});
    m_vertices.push_back({{cx - radius, cy + radius}, {-8.0f,  1.0f}, color});
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 1);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 3);
}

void TelemetryHud::pushRadialGlow(f32 cx, f32 cy, f32 radius, glm::vec4 color) noexcept {
    if (radius <= 0.5f || m_vertices.size() + 4 > m_vertices.capacity() || m_indices.size() + 6 > m_indices.capacity()) {
        return;
    }
    const u16 base = static_cast<u16>(m_vertices.size());
    // UV x centered at -11.0 encodes SDF soft radial joystick glow in hud.frag
    m_vertices.push_back({{cx - radius, cy - radius}, {-12.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy - radius}, {-10.0f, -1.0f}, color});
    m_vertices.push_back({{cx + radius, cy + radius}, {-10.0f,  1.0f}, color});
    m_vertices.push_back({{cx - radius, cy + radius}, {-12.0f,  1.0f}, color});
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 1);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 0);
    m_indices.push_back(base + 2);
    m_indices.push_back(base + 3);
}

void TelemetryHud::pushFrostedCircleButton(f32 cx, f32 cy, f32 radius, f32 opacity,
                                           bool active, f32 flash, glm::vec3 accent) noexcept {
    const f32 hl = active ? 1.0f : std::clamp(flash, 0.0f, 1.0f);
    const f32 op = std::clamp(opacity, 0.15f, 1.0f);
    // Subtle outer dark halo + Warzone dark smoky frosted disc + crisp white/silver rim
    pushDisc(cx, cy, radius * 1.03f, {0.02f, 0.03f, 0.04f, 0.24f * op});
    const glm::vec3 bodyRgb = glm::mix(glm::vec3(0.08f, 0.10f, 0.12f), accent * 0.72f, hl * 0.65f);
    pushDisc(cx, cy, radius, {bodyRgb.r, bodyRgb.g, bodyRgb.b, glm::mix(0.56f, 0.80f, hl) * op});
    const glm::vec3 rimRgb = glm::mix(glm::vec3(0.84f, 0.88f, 0.92f), glm::vec3(1.0f, 0.94f, 0.72f), hl);
    pushRing(cx, cy, radius, {rimRgb.r, rimRgb.g, rimRgb.b, glm::mix(0.46f, 0.94f, hl) * op});
}

void TelemetryHud::drawBulletIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Classic Warzone Mobile diagonal rifle cartridge tilted at -142 deg (pointing upper-left)
    constexpr f32 kAng = 0.68f; // points upper-left to lower-right diagonal
    const f32 ux = std::cos(kAng);
    const f32 uy = std::sin(kAng);
    // Brass casing body
    pushRotatedRect(cx + ux * r * 0.12f, cy + uy * r * 0.12f, r * 0.72f, r * 0.22f, kAng, col);
    // Tapered shoulder & ogive bullet tip pointing up-left
    pushRotatedRect(cx - ux * r * 0.28f, cy - uy * r * 0.28f, r * 0.34f, r * 0.15f, kAng, col);
    pushRotatedRect(cx - ux * r * 0.45f, cy - uy * r * 0.45f, r * 0.22f, r * 0.08f, kAng, col);
    // Extractor groove + base rim at bottom-right
    pushRotatedRect(cx + ux * r * 0.52f, cy + uy * r * 0.52f, r * 0.08f, r * 0.24f, kAng, col);
}

void TelemetryHud::drawScopeReticleIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Classic Warzone Mobile segmented sniper crosshair ring + 4 cardinal ticks + center dot
    pushRing(cx, cy, r * 0.58f, col);
    const f32 tickL = r * 0.32f;
    const f32 tickT = std::max(1.8f, r * 0.085f);
    const f32 off = r * 0.52f;
    pushSolidRect(cx - tickT * 0.5f, cy - off - tickL * 0.5f, tickT, tickL, col);
    pushSolidRect(cx - tickT * 0.5f, cy + off - tickL * 0.5f, tickT, tickL, col);
    pushSolidRect(cx - off - tickL * 0.5f, cy - tickT * 0.5f, tickL, tickT, col);
    pushSolidRect(cx + off - tickL * 0.5f, cy - tickT * 0.5f, tickL, tickT, col);
    // Inner precision crosshair notches + center pip
    const f32 inL = r * 0.18f;
    const f32 inT = std::max(1.4f, r * 0.06f);
    pushSolidRect(cx - inT * 0.5f, cy - r * 0.28f, inT, inL, col);
    pushSolidRect(cx - inT * 0.5f, cy + r * 0.10f, inT, inL, col);
    pushSolidRect(cx - r * 0.28f, cy - inT * 0.5f, inL, inT, col);
    pushSolidRect(cx + r * 0.10f, cy - inT * 0.5f, inL, inT, col);
    pushDisc(cx, cy, std::max(1.8f, r * 0.065f), col);
}

void TelemetryHud::drawUavPlaneIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Sleek angled UAV / airstrike jet silhouette matching upper-far-right WZM button
    constexpr f32 kAng = 0.52f;
    pushRotatedRect(cx, cy, r * 0.92f, r * 0.13f, kAng, col);                       // Fuselage
    pushRotatedRect(cx - r * 0.04f, cy - r * 0.02f, r * 0.20f, r * 0.74f, kAng + 0.28f, col); // Swept wings
    pushRotatedRect(cx + r * 0.34f, cy + r * 0.18f, r * 0.12f, r * 0.32f, kAng + 0.15f, col); // Tail stabilizers
}

void TelemetryHud::drawJumpOperatorIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Dynamic jumping operator silhouette with rifle (mid-far-right WZM button)
    pushDisc(cx + r * 0.06f, cy - r * 0.38f, r * 0.12f, col);                                 // Head
    pushRotatedRect(cx, cy - r * 0.08f, r * 0.34f, r * 0.16f, 1.32f, col);                    // Torso
    pushRotatedRect(cx - r * 0.22f, cy - r * 0.14f, r * 0.42f, r * 0.08f, -0.18f, col);       // Rifle
    pushRotatedRect(cx - r * 0.16f, cy + r * 0.22f, r * 0.36f, r * 0.10f, 0.72f, col);        // Front knee/leg
    pushRotatedRect(cx + r * 0.20f, cy + r * 0.26f, r * 0.34f, r * 0.10f, 2.28f, col);        // Trailing leg
}

void TelemetryHud::drawCrouchOperatorIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Kneeling / crouching operator silhouette holding rifle (bottom-far-right WZM button)
    pushDisc(cx + r * 0.05f, cy - r * 0.34f, r * 0.12f, col);                                 // Head
    pushRotatedRect(cx + r * 0.06f, cy - r * 0.06f, r * 0.32f, r * 0.16f, 1.46f, col);        // Upright torso
    pushRotatedRect(cx - r * 0.22f, cy - r * 0.12f, r * 0.44f, r * 0.08f, -0.06f, col);       // Aimed rifle
    pushRotatedRect(cx - r * 0.10f, cy + r * 0.18f, r * 0.30f, r * 0.11f, 0.25f, col);        // Forward thigh
    pushRotatedRect(cx - r * 0.16f, cy + r * 0.32f, r * 0.24f, r * 0.10f, 1.50f, col);        // Bent shin
    pushRotatedRect(cx + r * 0.18f, cy + r * 0.28f, r * 0.28f, r * 0.10f, 0.12f, col);        // Kneeling rear leg
}

void TelemetryHud::drawReloadBulletsIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Dual angled rounds inside subtle circular reload ring (right of ammo counter)
    constexpr f32 kAng = -0.62f;
    pushRotatedRect(cx - r * 0.14f, cy - r * 0.04f, r * 0.56f, r * 0.13f, kAng, col);
    pushRotatedRect(cx + r * 0.14f, cy + r * 0.06f, r * 0.56f, r * 0.13f, kAng, col);
    pushRing(cx, cy, r * 0.72f, {col.r, col.g, col.b, col.a * 0.55f});
}

void TelemetryHud::drawArmorPlateIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Tactical ballistic armor plate carrier silhouette (bottom-center-right plate button)
    const f32 w = r * 0.72f;
    const f32 h = r * 0.78f;
    pushRectOutline(cx - w * 0.5f, cy - h * 0.36f, w, h * 0.80f, std::max(1.8f, r * 0.09f), col);
    pushSolidRect(cx - w * 0.32f, cy - h * 0.48f, w * 0.20f, h * 0.16f, col); // Left shoulder strap
    pushSolidRect(cx + w * 0.12f, cy - h * 0.48f, w * 0.20f, h * 0.16f, col); // Right shoulder strap
    // Interior ceramic SAPI plate lines
    pushSolidRect(cx - w * 0.28f, cy - h * 0.10f, w * 0.56f, std::max(1.6f, r * 0.08f), col);
    pushSolidRect(cx - w * 0.28f, cy + h * 0.12f, w * 0.56f, std::max(1.6f, r * 0.08f), col);
}

void TelemetryHud::drawInspectIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Mini pistol/rifle silhouette above crisp tactical eye (lower-left inspect button)
    pushSolidRect(cx - r * 0.34f, cy - r * 0.36f, r * 0.68f, r * 0.16f, col);
    pushRotatedRect(cx + r * 0.16f, cy - r * 0.18f, r * 0.22f, r * 0.11f, 1.25f, col);
    // Stylized eye below gun
    pushRotatedRect(cx - r * 0.18f, cy + r * 0.18f, r * 0.38f, r * 0.08f, -0.36f, col);
    pushRotatedRect(cx + r * 0.18f, cy + r * 0.18f, r * 0.38f, r * 0.08f,  0.36f, col);
    pushRotatedRect(cx - r * 0.18f, cy + r * 0.30f, r * 0.38f, r * 0.08f,  0.36f, col);
    pushRotatedRect(cx + r * 0.18f, cy + r * 0.30f, r * 0.38f, r * 0.08f, -0.36f, col);
    pushDisc(cx, cy + r * 0.24f, r * 0.11f, col);
}

void TelemetryHud::drawBackpackIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Tactical military backpack (bottom-left corner Armory / Loadout button)
    const f32 w = r * 0.72f;
    const f32 h = r * 0.80f;
    pushRectOutline(cx - w * 0.5f, cy - h * 0.36f, w, h * 0.82f, std::max(1.8f, r * 0.09f), col);
    pushRectOutline(cx - w * 0.24f, cy - h * 0.54f, w * 0.48f, h * 0.22f, std::max(1.5f, r * 0.075f), col); // Top handle
    pushSolidRect(cx - w * 0.36f, cy - h * 0.04f, w * 0.72f, std::max(1.8f, r * 0.09f), col);                // Flap seam
    pushRectOutline(cx - w * 0.30f, cy + h * 0.10f, w * 0.60f, h * 0.26f, std::max(1.5f, r * 0.075f), col);  // Front pouch
}

void TelemetryHud::drawMapPinIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    // Warzone teardrop map pin icon (bottom-center-left ping button)
    pushDisc(cx, cy - r * 0.16f, r * 0.34f, col);
    pushRotatedRect(cx - r * 0.12f, cy + r * 0.18f, r * 0.44f, r * 0.16f, 1.05f, col);
    pushRotatedRect(cx + r * 0.12f, cy + r * 0.18f, r * 0.44f, r * 0.16f, 2.09f, col);
    pushDisc(cx, cy - r * 0.16f, r * 0.13f, {0.06f, 0.08f, 0.10f, col.a});
}

void TelemetryHud::drawHamburgerIcon(f32 cx, f32 cy, f32 r, glm::vec4 col) noexcept {
    const f32 bw = r * 0.96f;
    const f32 bh = std::max(2.0f, r * 0.14f);
    const f32 gap = r * 0.32f;
    pushSolidRect(cx - bw * 0.5f, cy - gap - bh * 0.5f, bw, bh, col);
    pushSolidRect(cx - bw * 0.5f, cy - bh * 0.5f,       bw, bh, col);
    pushSolidRect(cx - bw * 0.5f, cy + gap - bh * 0.5f, bw, bh, col);
}

void TelemetryHud::drawTacticalCanisterIcon(f32 cx, f32 cy, f32 s, glm::vec4 col) noexcept {
    // Flashbang / Smoke cylindrical tactical grenade
    pushSolidRect(cx - s * 0.24f, cy - s * 0.34f, s * 0.48f, s * 0.72f, col);
    pushSolidRect(cx - s * 0.16f, cy - s * 0.46f, s * 0.32f, s * 0.14f, col);
    pushSolidRect(cx + s * 0.12f, cy - s * 0.42f, s * 0.18f, s * 0.26f, col); // Spoon lever
    pushSolidRect(cx - s * 0.24f, cy - s * 0.08f, s * 0.48f, s * 0.09f, {0.10f, 0.12f, 0.15f, col.a});
}

void TelemetryHud::drawLethalGrenadeIcon(f32 cx, f32 cy, f32 s, glm::vec4 col) noexcept {
    // Frag / Semtex grenade silhouette
    pushDisc(cx, cy + s * 0.06f, s * 0.34f, col);
    pushSolidRect(cx - s * 0.14f, cy - s * 0.44f, s * 0.28f, s * 0.20f, col);
    pushSolidRect(cx + s * 0.10f, cy - s * 0.38f, s * 0.18f, s * 0.28f, col);
    pushRing(cx - s * 0.22f, cy - s * 0.36f, s * 0.11f, col);
}

void TelemetryHud::drawWeaponSilhouette(f32 x, f32 y, f32 w, f32 h, WeaponClass cls, glm::vec4 col) noexcept {
    const f32 cy = y + h * 0.50f;
    if (cls == WeaponClass::Sniper) {
        // Long barrel sniper + elevated telescopic scope + bipod + stock
        pushSolidRect(x + w * 0.05f, cy - h * 0.08f, w * 0.88f, h * 0.14f, col);
        pushSolidRect(x + w * 0.05f, cy - h * 0.04f, w * 0.24f, h * 0.24f, col); // Stock
        pushSolidRect(x + w * 0.30f, cy - h * 0.28f, w * 0.30f, h * 0.14f, col); // Scope tube
        pushSolidRect(x + w * 0.42f, cy + h * 0.06f, w * 0.10f, h * 0.22f, col); // Box mag
        pushRotatedRect(x + w * 0.32f, cy + h * 0.18f, h * 0.26f, w * 0.06f, 1.32f, col); // Grip
    } else if (cls == WeaponClass::Smg) {
        // Compact SMG with forward grip, collapsible stock & curved stick mag
        pushSolidRect(x + w * 0.14f, cy - h * 0.12f, w * 0.64f, h * 0.20f, col);
        pushSolidRect(x + w * 0.74f, cy - h * 0.06f, w * 0.16f, h * 0.10f, col); // Suppressor/barrel
        pushSolidRect(x + w * 0.10f, cy - h * 0.06f, w * 0.16f, h * 0.18f, col); // Stock
        pushRotatedRect(x + w * 0.54f, cy + h * 0.20f, h * 0.34f, w * 0.07f, 1.36f, col); // Mag
        pushRotatedRect(x + w * 0.34f, cy + h * 0.18f, h * 0.28f, w * 0.07f, 1.25f, col); // Grip
        pushSolidRect(x + w * 0.36f, cy - h * 0.24f, w * 0.14f, h * 0.12f, col); // Reflex optic
    } else if (cls == WeaponClass::Lmg) {
        // Heavy LMG with chunky ammo box, thick barrel shroud & carry rail
        pushSolidRect(x + w * 0.08f, cy - h * 0.12f, w * 0.82f, h * 0.22f, col);
        pushSolidRect(x + w * 0.42f, cy + h * 0.08f, w * 0.22f, h * 0.28f, col); // Box magazine
        pushSolidRect(x + w * 0.06f, cy - h * 0.06f, w * 0.20f, h * 0.24f, col); // Heavy stock
        pushSolidRect(x + w * 0.34f, cy - h * 0.26f, w * 0.24f, h * 0.12f, col); // Optic/rail
    } else if (cls == WeaponClass::Shotgun) {
        // Pump-action shotgun: slim receiver, long twin barrel+tube & forend pump
        pushSolidRect(x + w * 0.06f, cy - h * 0.10f, w * 0.86f, h * 0.14f, col);
        pushSolidRect(x + w * 0.46f, cy + h * 0.02f, w * 0.30f, h * 0.14f, col); // Pump forend
        pushRotatedRect(x + w * 0.18f, cy + h * 0.06f, w * 0.28f, h * 0.16f, -0.22f, col); // Stock
    } else if (cls == WeaponClass::Pistol) {
        // Tactical sidearm silhouette
        pushSolidRect(x + w * 0.24f, cy - h * 0.18f, w * 0.52f, h * 0.20f, col);
        pushRotatedRect(x + w * 0.34f, cy + h * 0.14f, h * 0.38f, w * 0.13f, 1.32f, col);
    } else {
        // Modern Assault Rifle (MCW / M4A1 / Kastov / RAM-7): stock, receiver, optic, curved mag, handguard
        pushSolidRect(x + w * 0.08f, cy - h * 0.11f, w * 0.72f, h * 0.18f, col);
        pushSolidRect(x + w * 0.78f, cy - h * 0.06f, w * 0.16f, h * 0.09f, col); // Barrel + brake
        pushSolidRect(x + w * 0.06f, cy - h * 0.08f, w * 0.20f, h * 0.24f, col); // Buttstock
        pushSolidRect(x + w * 0.34f, cy - h * 0.25f, w * 0.18f, h * 0.14f, col); // Holo optic
        pushRotatedRect(x + w * 0.52f, cy + h * 0.18f, h * 0.32f, w * 0.08f, 1.32f, col); // Curved mag
        pushRotatedRect(x + w * 0.34f, cy + h * 0.16f, h * 0.26f, w * 0.07f, 1.24f, col); // Pistol grip
    }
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

HudLayout TelemetryHud::computeLayout(f32 width, f32 height,
                                      const HudCustomizationConfig* customCfg) noexcept {
    HudLayout L;
    L.screenWidth = std::max(width, 1.0f);
    L.screenHeight = std::max(height, 1.0f);
    L.uiScale = std::clamp(L.screenHeight / 720.0f, 0.82f, 2.0f);
    L.textScale = 1.55f * L.uiScale;
    L.margin = 16.0f * L.uiScale;

    const HudCustomizationConfig defaultCfg = HudCustomizationConfig::makePreset(HudPresetId::WarzoneMobileDefault);
    const HudCustomizationConfig& cfg = customCfg ? *customCfg : defaultCfg;

    auto placeWidget = [&](HudWidgetId id, f32 baseW, f32 baseH) -> HudRect {
        const HudWidgetConfig& wc = cfg.widgets[static_cast<size_t>(id)];
        const f32 w = baseW * L.uiScale * wc.scale;
        const f32 h = baseH * L.uiScale * wc.scale;
        const f32 cx = wc.posX * L.screenWidth;
        const f32 cy = wc.posY * L.screenHeight;
        const f32 x = std::clamp(cx - w * 0.5f, 4.0f, std::max(4.0f, L.screenWidth - w - 4.0f));
        const f32 y = std::clamp(cy - h * 0.5f, 4.0f, std::max(4.0f, L.screenHeight - h - 4.0f));
        const HudRect r{x, y, w, h};
        L.widgetRects[static_cast<size_t>(id)] = r;
        return r;
    };

    // -------------------------------------------------------------------------
    // Compute all 17 customizable Warzone Mobile HUD widgets (1:1 shared with input & render)
    // -------------------------------------------------------------------------
    L.squadPanelRect = placeWidget(HudWidgetId::SquadPanel,   210.0f, 152.0f);
    L.compassRect    = placeWidget(HudWidgetId::Compass,      360.0f,  34.0f);
    L.qualityBtn     = placeWidget(HudWidgetId::MenuButton,    44.0f,  44.0f);
    L.minimapRect    = placeWidget(HudWidgetId::Minimap,      164.0f, 194.0f);

    L.leftFireBtn    = placeWidget(HudWidgetId::LeftFire,      78.0f,  78.0f);
    L.moveStickRect  = placeWidget(HudWidgetId::MoveJoystick, 146.0f, 146.0f);
    L.inspectBtn     = placeWidget(HudWidgetId::Inspect,       56.0f,  56.0f);
    L.hudArmoryBtn   = placeWidget(HudWidgetId::Backpack,      56.0f,  56.0f);

    L.pingBtn        = placeWidget(HudWidgetId::Ping,          46.0f,  46.0f);
    L.weaponDockRect = placeWidget(HudWidgetId::WeaponDock,   466.0f,  92.0f);
    L.reloadBtn      = placeWidget(HudWidgetId::Reload,        58.0f,  58.0f);
    L.plateBtn       = placeWidget(HudWidgetId::ArmorPlate,    52.0f,  52.0f);

    L.adsBtn         = placeWidget(HudWidgetId::AdsScope,      86.0f,  86.0f);
    L.fireBtn        = placeWidget(HudWidgetId::RightFire,     88.0f,  88.0f);
    L.scorestreakBtn = placeWidget(HudWidgetId::Scorestreak,   64.0f,  64.0f);
    L.jumpBtn        = placeWidget(HudWidgetId::Jump,          66.0f,  66.0f);
    L.slideBtn       = placeWidget(HudWidgetId::Crouch,        66.0f,  66.0f);

    // Sync sub-hitboxes inside WeaponDock (Tactical tile, Lethal tile, Primary & Secondary weapon cards)
    {
        const HudRect& wd = L.weaponDockRect;
        const f32 dw = wd.w;
        const f32 dh = wd.h;
        const f32 tileY = wd.y + dh * 0.14f;
        const f32 tileH = dh * 0.64f;
        // Left-to-right layout inside WeaponDock:
        // [0.00..0.15] Cash + Armor + Self-Revive status stack
        // [0.16..0.28] Tactical tile (smoke/flash)
        // [0.29..0.41] Lethal tile (frag)
        // [0.42..0.63] Primary Weapon Slot 1 card
        // [0.64..0.85] Secondary Weapon Slot 2 card
        // [0.86..1.00] Stacked Mag / Reserve ammo counter
        L.smokeBtn    = {wd.x + dw * 0.160f, tileY, dw * 0.118f, tileH};
        L.fragBtn     = {wd.x + dw * 0.286f, tileY, dw * 0.118f, tileH};
        L.hudSlot0Btn = {wd.x + dw * 0.414f, tileY, dw * 0.212f, tileH};
        L.hudSlot1Btn = {wd.x + dw * 0.634f, tileY, dw * 0.212f, tileH};
        L.swapBtn     = L.hudSlot1Btn;
        L.flashBtn    = {0.0f, 0.0f, 0.0f, 0.0f}; // Merged cleanly into Tactical slot
        L.proneBtn    = {0.0f, 0.0f, 0.0f, 0.0f}; // Long-press / double-tap Crouch handles prone/slide
    }

    // Tappable FPS micro-pill sits cleanly at the top-right edge of the SquadPanel status bar
    L.telemetryPill = {
        L.squadPanelRect.x,
        L.squadPanelRect.y,
        std::min(L.squadPanelRect.w, 168.0f * L.uiScale),
        28.0f * L.uiScale
    };

    // Expanded telemetry diagnostic card directly beneath SquadPanel status bar
    const f32 maxPanelRight = std::min(L.screenWidth * 0.60f, L.qualityBtn.x - L.margin);
    const f32 boxW = std::clamp(420.0f * L.uiScale, 240.0f * L.uiScale,
                                std::max(240.0f * L.uiScale, maxPanelRight - L.margin));
    const f32 boxH = 142.0f * L.uiScale;
    L.telemetryPanel = {L.margin, L.telemetryPill.y + L.telemetryPill.h + 8.0f * L.uiScale, boxW, boxH};

    // -------------------------------------------------------------------------
    // Interactive Warzone Mobile HUD Customizer Floating Inspector Toolbar
    // -------------------------------------------------------------------------
    {
        const f32 edW = std::min(L.screenWidth - 40.0f * L.uiScale, 520.0f * L.uiScale);
        const f32 edH = 192.0f * L.uiScale;
        const f32 edX = (L.screenWidth - edW) * 0.5f;
        const f32 edY = std::clamp(L.screenHeight * 0.20f, 54.0f * L.uiScale, L.screenHeight * 0.34f);
        L.hudEditorPanel = {edX, edY, edW, edH};

        const f32 pad = 12.0f * L.uiScale;
        const f32 row1Y = edY + 34.0f * L.uiScale;
        const f32 rowH  = 26.0f * L.uiScale;
        const f32 btnSq = 28.0f * L.uiScale;
        const f32 lblW  = 84.0f * L.uiScale;
        const f32 trackX = edX + pad + lblW + btnSq + 6.0f * L.uiScale;
        const f32 trackW = edW - pad * 2.0f - lblW - btnSq * 2.0f - 58.0f * L.uiScale;

        // Scale slider row
        L.hudEditorScaleMinus = {edX + pad + lblW, row1Y, btnSq, rowH};
        L.hudEditorScaleTrack = {trackX, row1Y, std::max(80.0f, trackW), rowH};
        L.hudEditorScalePlus  = {trackX + std::max(80.0f, trackW) + 6.0f * L.uiScale, row1Y, btnSq, rowH};

        // Opacity slider row
        const f32 row2Y = row1Y + rowH + 8.0f * L.uiScale;
        L.hudEditorAlphaMinus = {edX + pad + lblW, row2Y, btnSq, rowH};
        L.hudEditorAlphaTrack = {trackX, row2Y, std::max(80.0f, trackW), rowH};
        L.hudEditorAlphaPlus  = {trackX + std::max(80.0f, trackW) + 6.0f * L.uiScale, row2Y, btnSq, rowH};

        // Row 3: Presets (3) + Vis toggle + Grid snap toggle
        const f32 row3Y = row2Y + rowH + 10.0f * L.uiScale;
        const f32 row3H = 26.0f * L.uiScale;
        const f32 g5 = 6.0f * L.uiScale;
        const f32 avail3 = edW - pad * 2.0f - g5 * 4.0f;
        const f32 pW = avail3 * 0.21f;
        const f32 tW = avail3 * 0.185f;
        f32 cx3 = edX + pad;
        for (u32 p = 0; p < static_cast<u32>(HudPresetId::Count); ++p) {
            L.hudEditorPresetBtns[p] = {cx3, row3Y, pW, row3H};
            cx3 += pW + g5;
        }
        L.hudEditorVisBtn  = {cx3, row3Y, tW, row3H};
        cx3 += tW + g5;
        L.hudEditorGridBtn = {cx3, row3Y, tW, row3H};

        // Row 4: RESET / CANCEL / SAVE & EXIT
        const f32 row4Y = row3Y + row3H + 10.0f * L.uiScale;
        const f32 row4H = 32.0f * L.uiScale;
        const f32 g3 = 8.0f * L.uiScale;
        const f32 avail4 = edW - pad * 2.0f - g3 * 2.0f;
        L.hudEditorResetBtn  = {edX + pad, row4Y, avail4 * 0.26f, row4H};
        L.hudEditorCancelBtn = {L.hudEditorResetBtn.x + L.hudEditorResetBtn.w + g3, row4Y, avail4 * 0.28f, row4H};
        L.hudEditorSaveBtn   = {L.hudEditorCancelBtn.x + L.hudEditorCancelBtn.w + g3, row4Y, avail4 * 0.46f, row4H};
    }

    // Centered interactive Graphics, Combat & HUD Settings modal (fits phones & desktop cleanly)
    const f32 modalW = std::min(L.screenWidth - 40.0f * L.uiScale, 520.0f * L.uiScale);
    const f32 modalH = std::min(L.screenHeight - 28.0f * L.uiScale, 560.0f * L.uiScale);
    L.settingsModal = {(L.screenWidth - modalW) * 0.5f, (L.screenHeight - modalH) * 0.5f, modalW, modalH};

    const f32 headerH = std::clamp(modalH * 0.095f, 32.0f * L.uiScale, 44.0f * L.uiScale);
    const f32 footerH = std::clamp(modalH * 0.060f, 18.0f * L.uiScale, 26.0f * L.uiScale);
    const f32 lobbyBtnH = std::clamp(modalH * 0.068f, 24.0f * L.uiScale, 32.0f * L.uiScale);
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
    const f32 rowsAvailH = std::max(80.0f, L.settingsModal.h - headerH - footerH - lobbyBtnH - 16.0f * L.uiScale);
    const f32 rowGap = 4.0f * L.uiScale;
    const f32 rowH = std::max(15.0f, (rowsAvailH - rowGap * static_cast<f32>(HudLayout::kSettingsRowCount - 1u)) /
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
        const f32 totalW = std::min(L.screenWidth * 0.44f, 520.0f * L.uiScale);
        const f32 gap = 8.0f * L.uiScale;
        const f32 btnW = (totalW - gap * 3.0f) * 0.25f;
        const f32 btnH = 28.0f * L.uiScale;
        const f32 startX = (L.screenWidth - totalW) * 0.5f;
        const f32 y = L.compassRect.y + L.compassRect.h + 14.0f * L.uiScale;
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

    const HudCustomizationConfig defaultHudCfg = HudCustomizationConfig::makePreset(HudPresetId::WarzoneMobileDefault);
    const HudCustomizationConfig& hcfg = stats.hudConfig ? *stats.hudConfig : defaultHudCfg;
    const HudLayout L = computeLayout(input.screenWidth, input.screenHeight, &hcfg);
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
            const f32 scanPhase = std::fmod(stats.timeSec * 0.85f, 1.0f);
            const f32 pulseW = std::min(44.0f * uiScale, fillW * 0.35f);
            const f32 pulseX = barX + 2.0f * uiScale + std::max(0.0f, fillW - pulseW) * scanPhase;
            pushSolidRect(pulseX, barY + 2.0f * uiScale, pulseW, barH - 4.0f * uiScale,
                          {0.84f, 0.98f, 1.00f, 0.35f});
        }
        pushRectOutline(barX, barY, barW, barH, 1.4f * uiScale, {0.36f, 0.84f, 0.98f, 0.88f});

        const f32 stScale = textScale * 0.78f;
        pushText(barX, barY + barH + 10.0f * uiScale, stScale,
                 {0.88f, 0.94f, 0.98f, 0.95f},
                 stats.loadStageText ? stats.loadStageText : "LOADING ASSETS...");

        char pctBuf[16];
        std::snprintf(pctBuf, sizeof(pctBuf), "%3d%%", static_cast<int>(prog * 100.0f + 0.5f));
        pushText(barX + barW - measureTextWidth(pctBuf, stScale), barY + barH + 10.0f * uiScale,
                 stScale, {0.42f, 0.96f, 0.78f, 1.0f}, pctBuf);

        const char* tipTxt = "TIP: OPEN SETTINGS > CUSTOMIZE HUD TO DRAG, RESIZE & RE-STYLE EVERY CONTROL";
        const f32 tipScale = textScale * 0.68f;
        pushText(cx - measureTextWidth(tipTxt, tipScale) * 0.5f, H - L.margin - 22.0f * uiScale,
                 tipScale, {0.58f, 0.68f, 0.78f, 0.88f}, tipTxt);
        return;
    }

    // -------------------------------------------------------------------------
    // 1. Frontend Top Bar (Lobby & MapSelect only; Playing uses authentic WZM HUD)
    // -------------------------------------------------------------------------
    if (stats.screen != AppScreen::Playing) {
        const HudRect& p = L.telemetryPill;
        const bool active = stats.telemetryExpanded || input.telemetryPillHeld;
        pushSolidRect(p.x, p.y, p.w, p.h, active ? glm::vec4(0.06f, 0.11f, 0.16f, 0.84f) : glm::vec4(0.04f, 0.06f, 0.09f, 0.68f));
        pushRectOutline(p.x, p.y, p.w, p.h, 1.4f * uiScale, active ? glm::vec4(0.32f, 0.86f, 0.98f, 0.90f) : glm::vec4(0.42f, 0.50f, 0.58f, 0.55f));
        const glm::vec4 fpsCol = (stats.fps >= 54.0f) ? glm::vec4(0.32f, 0.96f, 0.56f, 1.0f) : glm::vec4(0.98f, 0.78f, 0.24f, 1.0f);
        char pillBuf[32];
        std::snprintf(pillBuf, sizeof(pillBuf), "FPS %3.0f %c", stats.fps, stats.telemetryExpanded ? '-' : '+');
        const f32 ps = textScale * 0.88f;
        pushText(p.x + (p.w - measureTextWidth(pillBuf, ps)) * 0.5f, p.y + (p.h - 7.0f * ps) * 0.5f, ps, fpsCol, pillBuf);

        // Frosted Hamburger Settings Circle in top-right on Lobby/MapSelect too
        const HudRect& sb = L.qualityBtn;
        const bool sAct = stats.settingsOpen || input.settingsBtnHeld || input.qualityHeld;
        pushFrostedCircleButton(sb.centerX(), sb.centerY(), sb.w * 0.5f, 0.92f, sAct, stats.qualityFlash, {0.35f, 0.82f, 0.96f});
        drawHamburgerIcon(sb.centerX(), sb.centerY(), sb.w * 0.48f, {0.96f, 0.98f, 1.0f, 0.98f});
    }

    // Expanded telemetry diagnostic card (toggled via F3 or tapping top-left stats bar)
    if (stats.telemetryExpanded) {
        const HudRect& box = L.telemetryPanel;
        pushSolidRect(box.x, box.y, box.w, box.h, {0.03f, 0.05f, 0.08f, 0.82f});
        pushRectOutline(box.x, box.y, box.w, box.h, 1.5f * uiScale, {0.26f, 0.78f, 0.94f, 0.76f});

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
                 stats.isAndroid ? "MENU > CUSTOMIZE HUD TO EDIT LAYOUT" : "H=CUSTOMIZE HUD | B=ARMORY | I=INSPECT | F2=SETTINGS");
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
        } else if (id == GameMapId::Drydock7) {
            // DRYDOCK-7: Coastal ocean edge, 3 tactical lanes, sunken trench, & north/south gantry catwalks
            pushSolidRect(box.x, box.y, box.w, box.h, {0.06f, 0.24f, 0.38f, 0.98f});
            const f32 pad = box.w * 0.08f;
            const f32 dw = box.w - pad * 2.0f;
            const f32 dh = box.h - pad * 2.0f;
            pushSolidRect(box.x + pad, box.y + pad, dw, dh, {0.54f, 0.52f, 0.48f, 0.95f});
            // West brick pier promenade & sunken center trench
            pushSolidRect(box.x + pad, box.y + pad, dw * 0.18f, dh, {0.58f, 0.35f, 0.28f, 0.96f});
            pushSolidRect(box.x + pad + dw * 0.06f, box.y + pad + dh * 0.44f, dw * 0.86f, dh * 0.12f, {0.26f, 0.28f, 0.30f, 0.96f});
            // Teal & rust containers + forklifts
            pushSolidRect(box.x + pad + dw * 0.34f, box.y + pad + dh * 0.28f, dw * 0.14f, dh * 0.12f, {0.16f, 0.48f, 0.54f, 0.96f});
            pushSolidRect(box.x + pad + dw * 0.56f, box.y + pad + dh * 0.60f, dw * 0.14f, dh * 0.12f, {0.58f, 0.26f, 0.18f, 0.96f});
            // North & South Gantry catwalks (orange-accented steel)
            pushSolidRect(box.x + pad + dw * 0.16f, box.y + pad + dh * 0.14f, dw * 0.68f, 4.0f * uiScale, {0.86f, 0.64f, 0.18f, 0.96f});
            pushSolidRect(box.x + pad + dw * 0.16f, box.y + pad + dh * 0.82f, dw * 0.68f, 4.0f * uiScale, {0.86f, 0.64f, 0.18f, 0.96f});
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

    auto wCfg = [&](HudWidgetId id) -> const HudWidgetConfig& {
        return hcfg.widgets[static_cast<size_t>(id)];
    };
    auto wAlpha = [&](HudWidgetId id) -> f32 {
        const HudWidgetConfig& wc = wCfg(id);
        if (!wc.visible) {
            return stats.hudEditorOpen ? 0.28f : 0.0f;
        }
        return std::clamp(wc.opacity, 0.20f, 1.0f);
    };
    const bool showTouchControls = stats.isAndroid || hcfg.showTouchOnDesktop || stats.hudEditorOpen;

    // -------------------------------------------------------------------------
    // 1C. Top-Left Warzone Mobile Match Stats Strip & 3-Player Squad Roster
    // -------------------------------------------------------------------------
    if (!stats.telemetryExpanded) {
        const f32 sqA = wAlpha(HudWidgetId::SquadPanel);
        if (sqA > 0.01f) {
            const HudRect& sq = L.squadPanelRect;
            const f32 s = wCfg(HudWidgetId::SquadPanel).scale * uiScale;
            const u32 totalAlive = stats.aliveBots + (stats.playerHealth > 0.0f ? 1u : 0u);

            // Top Match Counters Row: Parachute/Alive | Squads | Kills | Spectators
            const f32 row0Y = sq.y + 3.0f * s;
            const f32 pillH = 22.0f * s;
            const f32 statTxtS = textScale * 0.62f * wCfg(HudWidgetId::SquadPanel).scale;

            // Red-accent parachute/alive emblem circle
            const f32 embR = 11.0f * s;
            const f32 embCx = sq.x + embR + 2.0f * s;
            const f32 embCy = row0Y + pillH * 0.5f;
            pushDisc(embCx, embCy, embR, {0.10f, 0.12f, 0.15f, 0.80f * sqA});
            pushRing(embCx, embCy, embR, {0.86f, 0.88f, 0.92f, 0.42f * sqA});
            // Small red tactical chevron inside circle
            pushSolidRect(embCx - 3.0f * s, embCy - 5.0f * s, 6.0f * s, 4.0f * s, {0.92f, 0.22f, 0.18f, 0.96f * sqA});
            pushSolidRect(embCx - 1.4f * s, embCy - 1.0f * s, 2.8f * s, 6.0f * s, {0.96f, 0.98f, 1.0f, 0.94f * sqA});

            // 4 sleek translucent counter badges (Alive / Teams / Kills / Watchers)
            char cBuf[4][12];
            std::snprintf(cBuf[0], sizeof(cBuf[0]), "%u", totalAlive);
            std::snprintf(cBuf[1], sizeof(cBuf[1]), "%u", std::max(1u, (totalAlive + 2u) / 3u));
            std::snprintf(cBuf[2], sizeof(cBuf[2]), "%u", stats.playerKills);
            std::snprintf(cBuf[3], sizeof(cBuf[3]), "1");
            const char* cTag[4] = {"A", "T", "K", "O"};
            f32 cxStat = embCx + embR + 8.0f * s;
            for (u32 ci = 0; ci < 4u; ++ci) {
                const f32 bw = 38.0f * s;
                pushSolidRect(cxStat, row0Y + 2.0f * s, bw, pillH - 4.0f * s, {0.06f, 0.08f, 0.11f, 0.42f * sqA});
                pushText(cxStat + 4.0f * s, row0Y + 6.0f * s, statTxtS * 0.82f,
                         {0.76f, 0.82f, 0.88f, 0.86f * sqA}, cTag[ci]);
                pushText(cxStat + 15.0f * s, row0Y + 5.5f * s, statTxtS,
                         {0.96f, 0.98f, 1.00f, 0.98f * sqA}, cBuf[ci]);
                cxStat += bw + 6.0f * s;
            }

            // 3-Row Squad Roster matching reference screenshot (Yellow 2, Green 1, Cyan 3)
            struct SquadMemberRow {
                const char* num;
                const char* name;
                glm::vec4 badgeCol;
                f32 hpFrac;
                u32 cash;
            };
            const f32 playerHpFrac = std::clamp(stats.playerHealth / std::max(stats.playerMaxHealth, 1.0f), 0.0f, 1.0f);
            const SquadMemberRow squad[3] = {
                {"2", "ANTECHX",    {0.94f, 0.86f, 0.24f, 1.0f}, playerHpFrac, stats.playerCash},
                {"1", "JASSREET05", {0.42f, 0.88f, 0.34f, 1.0f}, 0.96f,        14040u},
                {"3", "ANURAG",     {0.34f, 0.78f, 0.94f, 1.0f}, 0.88f,        7700u}
            };

            const f32 rowStartY = row0Y + pillH + 7.0f * s;
            const f32 rowStepY  = 29.0f * s;
            const f32 nameScale = textScale * 0.62f * wCfg(HudWidgetId::SquadPanel).scale;
            const f32 cashScale = textScale * 0.56f * wCfg(HudWidgetId::SquadPanel).scale;

            for (u32 m = 0; m < 3u; ++m) {
                const f32 ry = rowStartY + static_cast<f32>(m) * rowStepY;
                const f32 badgeR = 7.5f * s;
                const f32 bx = sq.x + badgeR + 4.0f * s;
                const f32 by = ry + badgeR;

                // Subtle soft pill shadow behind squad row for bright snow/sky legibility
                pushSolidRect(sq.x, ry - 2.0f * s, sq.w * 0.84f, 25.0f * s, {0.03f, 0.05f, 0.08f, 0.28f * sqA});

                // Numbered colored circular squad badge (Yellow 2 / Green 1 / Cyan 3)
                pushDisc(bx, by, badgeR, {squad[m].badgeCol.r, squad[m].badgeCol.g, squad[m].badgeCol.b, 0.95f * sqA});
                pushRing(bx, by, badgeR, {0.05f, 0.06f, 0.08f, 0.72f * sqA});
                const f32 numS = nameScale * 0.85f;
                pushText(bx - measureTextWidth(squad[m].num, numS) * 0.5f, by - 3.5f * numS, numS,
                         {0.05f, 0.06f, 0.08f, 0.98f * sqA}, squad[m].num);

                // Operator name (tinted with squad color + crisp dark drop shadow)
                const f32 nameX = bx + badgeR + 6.0f * s;
                pushText(nameX + 1.0f * s, ry + 2.0f * s, nameScale, {0.02f, 0.03f, 0.04f, 0.76f * sqA}, squad[m].name);
                pushText(nameX, ry + 1.0f * s, nameScale,
                         {squad[m].badgeCol.r * 0.85f + 0.15f,
                          squad[m].badgeCol.g * 0.85f + 0.15f,
                          squad[m].badgeCol.b * 0.85f + 0.15f, 0.98f * sqA}, squad[m].name);

                // Small '+' Self-Revive emblem under number badge
                const f32 plusCx = bx;
                const f32 plusCy = ry + 18.0f * s;
                pushDisc(plusCx, plusCy, 4.5f * s, {0.08f, 0.10f, 0.12f, 0.80f * sqA});
                pushSolidRect(plusCx - 2.6f * s, plusCy - 0.8f * s, 5.2f * s, 1.6f * s, {0.95f, 0.98f, 1.0f, 0.94f * sqA});
                pushSolidRect(plusCx - 0.8f * s, plusCy - 2.6f * s, 1.6f * s, 5.2f * s, {0.95f, 0.98f, 1.0f, 0.94f * sqA});

                // Sleek white squadmate health bar
                const f32 barX = nameX;
                const f32 barY = ry + 16.0f * s;
                const f32 barW = sq.w * 0.44f;
                const f32 barH = 4.2f * s;
                pushSolidRect(barX, barY, barW, barH, {0.06f, 0.08f, 0.10f, 0.68f * sqA});
                pushSolidRect(barX, barY, barW * squad[m].hpFrac, barH, {0.96f, 0.98f, 1.00f, 0.96f * sqA});

                // Cash readout ($16550 / $14040 / $7700) to the right of bar
                char cashBuf[16];
                std::snprintf(cashBuf, sizeof(cashBuf), "$%u", squad[m].cash);
                const f32 cashX = barX + barW + 7.0f * s;
                pushText(cashX + 1.0f * s, ry + 12.5f * s, cashScale, {0.02f, 0.03f, 0.04f, 0.78f * sqA}, cashBuf);
                pushText(cashX, ry + 11.5f * s, cashScale, {0.94f, 0.97f, 0.94f, 0.96f * sqA}, cashBuf);
            }
        }
    }

    // -------------------------------------------------------------------------
    // 1D. Top-Right Warzone Mobile Hamburger Menu (≡) + Square Minimap + Red Gas Timer
    // -------------------------------------------------------------------------
    {
        // Hamburger Menu circular frosted button immediately left of Minimap
        const f32 menuA = wAlpha(HudWidgetId::MenuButton);
        if (menuA > 0.01f) {
            const HudRect& mb = L.qualityBtn;
            const bool mAct = stats.settingsOpen || input.settingsBtnHeld || input.qualityHeld;
            pushFrostedCircleButton(mb.centerX(), mb.centerY(), mb.w * 0.5f, menuA, mAct, stats.qualityFlash,
                                    {0.34f, 0.84f, 0.98f});
            drawHamburgerIcon(mb.centerX(), mb.centerY(), mb.w * 0.48f, {0.96f, 0.98f, 1.0f, 0.98f * menuA});
        }

        // Top-Right Square Tactical Minimap + Red Phase Circle + Countdown
        const f32 mapA = wAlpha(HudWidgetId::Minimap);
        if (mapA > 0.01f) {
            const HudRect& mr = L.minimapRect;
            const f32 mapSize = mr.w;
            const f32 mx = mr.x;
            const f32 my = mr.y;
            const f32 ms = wCfg(HudWidgetId::Minimap).scale * uiScale;
            const f32 halfW = std::max(stats.br.worldHalfExtent, 10.0f);

            auto worldToMap = [&](f32 wx, f32 wz) -> glm::vec2 {
                const f32 u = std::clamp((wx + halfW) / (halfW * 2.0f), 0.04f, 0.96f);
                const f32 v = std::clamp((wz + halfW) / (halfW * 2.0f), 0.04f, 0.96f);
                return {mx + u * mapSize, my + v * mapSize};
            };

            // Tactical satellite terrain backdrop (neutral urban concrete & alpine ridges matching screenshot)
            pushSolidRect(mx, my, mapSize, mapSize, {0.42f, 0.43f, 0.40f, 0.84f * mapA});
            // Urban blocks, roads, and compound structures
            pushSolidRect(mx + mapSize * 0.06f, my + mapSize * 0.06f, mapSize * 0.34f, mapSize * 0.24f, {0.30f, 0.31f, 0.29f, 0.78f * mapA});
            pushSolidRect(mx + mapSize * 0.14f, my + mapSize * 0.42f, mapSize * 0.28f, mapSize * 0.32f, {0.32f, 0.33f, 0.31f, 0.80f * mapA});
            pushSolidRect(mx + mapSize * 0.48f, my + mapSize * 0.18f, mapSize * 0.26f, mapSize * 0.26f, {0.34f, 0.35f, 0.32f, 0.78f * mapA});
            pushSolidRect(mx + mapSize * 0.44f, my + mapSize * 0.56f, mapSize * 0.32f, mapSize * 0.24f, {0.28f, 0.29f, 0.27f, 0.80f * mapA});
            // Diagonal tactical roadways
            pushRotatedRect(mx + mapSize * 0.46f, my + mapSize * 0.52f, mapSize * 1.05f, 5.0f * ms, -0.78f,
                            {0.58f, 0.57f, 0.53f, 0.72f * mapA});
            pushRotatedRect(mx + mapSize * 0.36f, my + mapSize * 0.40f, mapSize * 0.88f, 4.0f * ms, 0.72f,
                            {0.54f, 0.53f, 0.50f, 0.64f * mapA});

            // Red-orange Warzone Gas Zone overlay along the right/bottom outer edge (matching screenshot!)
            if (stats.br.hasStormZone) {
                pushSolidRect(mx + mapSize * 0.78f, my, mapSize * 0.22f, mapSize, {0.82f, 0.24f, 0.14f, 0.46f * mapA});
                pushRotatedRect(mx + mapSize * 0.76f, my + mapSize * 0.62f, mapSize * 0.78f, mapSize * 0.20f, -1.18f,
                                {0.84f, 0.26f, 0.14f, 0.44f * mapA});

                // Crisp white Safe Zone arc curving inside the minimap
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
                            pushRotatedRect(mid.x, mid.y, len + 0.8f * ms, thick, std::atan2(d.y, d.x), col);
                        }
                    }
                };
                drawMapRing(stats.br.currentZoneCenter, stats.br.currentZoneRadius, 28u, 1.8f * ms,
                            {0.96f, 0.98f, 1.00f, 0.86f * mapA});
            }

            // Active Supply Caches / UAV red threat pings
            if (stats.br.lootItems && stats.br.lootCount > 0) {
                for (u32 i = 0; i < stats.br.lootCount; ++i) {
                    const LootRuntimeItem& item = stats.br.lootItems[i];
                    if (!item.active) continue;
                    const glm::vec2 lp = worldToMap(item.pos.x, item.pos.z);
                    pushDisc(lp.x, lp.y, 2.2f * ms, {0.98f, 0.72f, 0.24f, 0.86f * mapA});
                }
            }
            // Subtle UAV sweep pulse ring & red enemy ping dot
            if (stats.uavSweepActive) {
                const f32 sweepR = std::fmod(stats.timeSec * 0.75f, 1.0f) * (mapSize * 0.48f);
                pushRing(mx + mapSize * 0.5f, my + mapSize * 0.5f, std::max(4.0f, sweepR),
                         {0.96f, 0.26f, 0.20f, 0.65f * mapA});
            }
            pushDisc(mx + mapSize * 0.26f, my + mapSize * 0.40f, 2.8f * ms, {0.96f, 0.20f, 0.16f, 0.94f * mapA});

            // Teammate green '1' dot + Player yellow '2' directional icon
            const glm::vec2 pl = worldToMap(stats.br.playerPosXZ.x, stats.br.playerPosXZ.y);
            const f32 fx = -std::sin(stats.br.playerYawRad);
            const f32 fz = -std::cos(stats.br.playerYawRad);
            const f32 dirAng = std::atan2(fz, fx);
            const glm::vec2 matePos(
                std::clamp(pl.x - mapSize * 0.16f, mx + 10.0f * ms, mx + mapSize - 10.0f * ms),
                std::clamp(pl.y + mapSize * 0.08f, my + 10.0f * ms, my + mapSize - 10.0f * ms));
            pushDisc(matePos.x, matePos.y, 5.2f * ms, {0.38f, 0.86f, 0.30f, 0.96f * mapA});
            pushText(matePos.x - 2.2f * ms, matePos.y - 3.0f * ms, textScale * 0.44f * wCfg(HudWidgetId::Minimap).scale,
                     {0.04f, 0.06f, 0.04f, 0.98f * mapA}, "1");

            pushRotatedRect(pl.x + fx * 6.0f * ms, pl.y + fz * 6.0f * ms,
                            9.0f * ms, 3.0f * ms, dirAng, {0.98f, 0.90f, 0.24f, 0.96f * mapA});
            pushDisc(pl.x, pl.y, 6.2f * ms, {0.98f, 0.90f, 0.24f, 0.98f * mapA});
            pushRing(pl.x, pl.y, 6.2f * ms, {0.06f, 0.06f, 0.06f, 0.78f * mapA});
            pushText(pl.x - 2.2f * ms, pl.y - 3.2f * ms, textScale * 0.46f * wCfg(HudWidgetId::Minimap).scale,
                     {0.05f, 0.06f, 0.05f, 0.98f * mapA}, "2");

            // Crisp translucent glass minimap border
            pushRectOutline(mx, my, mapSize, mapSize, 1.5f * ms,
                            stats.br.playerInStorm ? glm::vec4(0.98f, 0.36f, 0.18f, 0.94f * mapA)
                                                   : glm::vec4(0.86f, 0.90f, 0.94f, 0.56f * mapA));

            // Directly beneath Minimap: Red Circular Gas Phase Badge ('2') + Crisp Countdown ('0:33')
            const f32 timerY = my + mapSize + 15.0f * ms;
            const f32 phaseR = 10.5f * ms;
            const f32 phaseCx = mx + mapSize * 0.34f;
            pushDisc(phaseCx, timerY, phaseR, {0.62f, 0.16f, 0.16f, 0.92f * mapA});
            pushRing(phaseCx, timerY, phaseR, {0.96f, 0.64f, 0.60f, 0.58f * mapA});
            char phBuf[16];
            std::snprintf(phBuf, sizeof(phBuf), "%u", std::max(1u, stats.br.zonePhase));
            const f32 phS = textScale * 0.72f * wCfg(HudWidgetId::Minimap).scale;
            pushText(phaseCx - measureTextWidth(phBuf, phS) * 0.5f, timerY - 3.5f * phS, phS,
                     {0.98f, 0.98f, 1.0f, 0.98f * mapA}, phBuf);

            const u32 timerTotal = static_cast<u32>(std::max(0.0f, std::ceil(stats.br.zoneTimerSec)));
            const u32 mins = timerTotal / 60u;
            const u32 secs = timerTotal % 60u;
            char tmBuf[16];
            std::snprintf(tmBuf, sizeof(tmBuf), "%u:%02u", mins, secs);
            const f32 tmX = phaseCx + phaseR + 7.0f * ms;
            pushText(tmX + 1.0f * ms, timerY - 3.5f * phS + 1.0f * ms, phS, {0.02f, 0.03f, 0.04f, 0.78f * mapA}, tmBuf);
            pushText(tmX, timerY - 3.5f * phS, phS,
                     stats.br.playerInStorm ? glm::vec4(1.0f, 0.62f, 0.24f, mapA)
                                            : glm::vec4(0.98f, 0.99f, 1.00f, 0.98f * mapA), tmBuf);
        }
    }

    // -------------------------------------------------------------------------
    // 1E. Top-Center Borderless Translucent Warzone Mobile Compass + Dynamic Alerts
    // -------------------------------------------------------------------------
    {
        const f32 cmpA = wAlpha(HudWidgetId::Compass);
        const HudRect& cr = L.compassRect;
        if (cmpA > 0.01f) {
            const f32 cs = wCfg(HudWidgetId::Compass).scale * uiScale;
            const f32 compCx = cr.centerX();
            const f32 compY  = cr.y;
            const f32 compW  = cr.w;
            const f32 compH  = cr.h;

            // Clockwise heading from North (yaw = 0 -> North -Z)
            f32 bearingDeg = std::fmod(-glm::degrees(stats.br.playerYawRad), 360.0f);
            if (bearingDeg < 0.0f) bearingDeg += 360.0f;

            // Subtle feathered top-horizon tint (no heavy box, matching reference screenshot)
            pushSolidRect(cr.x + compW * 0.08f, compY, compW * 0.84f, compH, {0.04f, 0.06f, 0.09f, 0.22f * cmpA});

            constexpr f32 kHalfSpanDeg = 68.0f;
            const f32 pxPerDeg = (compW - 14.0f * cs) / (kHalfSpanDeg * 2.0f);
            const i32 startStep = static_cast<i32>(std::floor((bearingDeg - kHalfSpanDeg) / 5.0f));
            const i32 endStep   = static_cast<i32>(std::ceil((bearingDeg + kHalfSpanDeg) / 5.0f));
            const f32 cardS = textScale * 0.92f * wCfg(HudWidgetId::Compass).scale;
            const f32 goldS = textScale * 1.15f * wCfg(HudWidgetId::Compass).scale;
            const f32 degS  = textScale * 0.60f * wCfg(HudWidgetId::Compass).scale;

            for (i32 step = startStep; step <= endStep; ++step) {
                const f32 degRaw = static_cast<f32>(step) * 5.0f;
                const f32 diff = degRaw - bearingDeg;
                if (std::abs(diff) > kHalfSpanDeg - 2.0f) continue;

                const f32 tx = compCx + diff * pxPerDeg;
                const f32 edgeFade = std::clamp(1.0f - (std::abs(diff) / kHalfSpanDeg) * 0.88f, 0.14f, 1.0f);
                i32 normDeg = (step * 5) % 360;
                if (normDeg < 0) normDeg += 360;

                const bool isCardinal = (normDeg % 45 == 0);
                const bool isCenterFocus = (std::abs(diff) < 16.0f);

                if (isCardinal) {
                    static constexpr const char* kCardNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                    const char* cStr = kCardNames[(normDeg / 45) % 8];
                    const f32 ls = isCenterFocus ? goldS : cardS;
                    const glm::vec4 cCol = isCenterFocus
                        ? glm::vec4(0.96f, 0.78f, 0.18f, 0.98f * edgeFade * cmpA) // Golden active heading like NW in reference
                        : glm::vec4(0.95f, 0.98f, 1.00f, 0.90f * edgeFade * cmpA);
                    const f32 lw = measureTextWidth(cStr, ls);
                    const f32 ty = compY + (compH - 7.0f * ls) * 0.5f;
                    pushText(tx - lw * 0.5f + 1.0f * cs, ty + 1.0f * cs, ls, {0.02f, 0.03f, 0.05f, 0.62f * edgeFade * cmpA}, cStr);
                    pushText(tx - lw * 0.5f, ty, ls, cCol, cStr);
                } else if (normDeg % 15 == 0) {
                    char dBuf[8];
                    std::snprintf(dBuf, sizeof(dBuf), "%d", normDeg);
                    const f32 dw = measureTextWidth(dBuf, degS);
                    const f32 ty = compY + (compH - 7.0f * degS) * 0.5f;
                    pushText(tx - dw * 0.5f + 1.0f * cs, ty + 1.0f * cs, degS, {0.02f, 0.03f, 0.05f, 0.50f * edgeFade * cmpA}, dBuf);
                    pushText(tx - dw * 0.5f, ty, degS, {0.82f, 0.88f, 0.94f, 0.80f * edgeFade * cmpA}, dBuf);
                }
            }

            // Crisp small downward gold/white center caret at top edge of compass
            pushSolidRect(compCx - 1.5f * cs, compY + 1.0f * cs, 3.0f * cs, 5.0f * cs, {0.98f, 0.84f, 0.24f, 0.94f * cmpA});
        }

        // Dynamic alerts (POI arrival / Victory / Gas Warning / Toast) cleanly below compass
        f32 bannerY = (stats.firingRangeActive ? (L.rangeArmorBtn.y + L.rangeArmorBtn.h) : (cr.y + cr.h)) + 6.0f * uiScale;

        if (stats.br.poiBannerAlpha > 0.02f && stats.br.currentPoiName && stats.br.currentPoiName[0] != '\0') {
            const f32 a = std::clamp(stats.br.poiBannerAlpha, 0.0f, 1.0f);
            const f32 ps = textScale * 0.84f;
            const f32 pw = measureTextWidth(stats.br.currentPoiName, ps) + 28.0f * uiScale;
            const f32 ph = 24.0f * uiScale;
            pushSolidRect(cx - pw * 0.5f, bannerY, pw, ph, {0.03f, 0.05f, 0.08f, 0.66f * a});
            pushSolidRect(cx - pw * 0.5f, bannerY + ph - 2.0f * uiScale, pw, 2.0f * uiScale, {0.94f, 0.80f, 0.38f, 0.90f * a});
            pushText(cx - measureTextWidth(stats.br.currentPoiName, ps) * 0.5f,
                     bannerY + (ph - 7.0f * ps) * 0.5f, ps, {0.98f, 0.94f, 0.78f, a}, stats.br.currentPoiName);
            bannerY += ph + 5.0f * uiScale;
        }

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
    // 3. Crisp X-Shaped Hitmarkers (White = Flesh, Blue + Shattered Shield = Armor Break, Red = Elimination)
    //    + Floating Yellow XP Text Popups (+50 ARMOR BREAK, +100 ELIMINATION, +25 HEADSHOT)
    // -------------------------------------------------------------------------
    if (stats.hitMarkerAlpha > 0.01f || stats.hitMarkerArmorBreak) {
        const f32 hmA = std::clamp(std::max(stats.hitMarkerAlpha, stats.hitMarkerArmorBreak ? 0.92f : 0.0f), 0.0f, 1.0f);
        const f32 punch = (1.0f - hmA) * 5.0f * uiScale;
        const f32 dist = (11.0f + punch) * uiScale;
        const bool isElim = stats.hitMarkerLethal || stats.hitMarkerCritical;
        const f32 len = (isElim ? 11.8f : (stats.hitMarkerArmorBreak ? 10.4f : 9.0f)) * uiScale;
        const f32 thick = (isElim ? 2.6f : 2.2f) * uiScale;
        const glm::vec4 hmCol = isElim
            ? glm::vec4(1.00f, 0.16f, 0.14f, hmA)
            : (stats.hitMarkerArmorBreak
                ? glm::vec4(0.20f, 0.78f, 1.00f, hmA)
                : glm::vec4(0.98f, 0.99f, 1.00f, hmA));

        constexpr f32 kDiag = 0.70710678f;
        constexpr f32 kAng1 = 0.78539816f;  // +45 deg
        constexpr f32 kAng2 = -0.78539816f; // -45 deg

        pushRotatedRect(cx - dist * kDiag, cy - dist * kDiag, len, thick, kAng1, hmCol);
        pushRotatedRect(cx + dist * kDiag, cy + dist * kDiag, len, thick, kAng1, hmCol);
        pushRotatedRect(cx + dist * kDiag, cy - dist * kDiag, len, thick, kAng2, hmCol);
        pushRotatedRect(cx - dist * kDiag, cy + dist * kDiag, len, thick, kAng2, hmCol);

        // Outer double-tick echo for headshots and lethal eliminations
        if (isElim) {
            const f32 outerDist = dist + 7.5f * uiScale;
            const f32 outerLen = 6.8f * uiScale;
            const glm::vec4 outerCol(1.00f, 0.28f, 0.18f, hmA * 0.92f);
            pushRotatedRect(cx - outerDist * kDiag, cy - outerDist * kDiag, outerLen, thick * 0.85f, kAng1, outerCol);
            pushRotatedRect(cx + outerDist * kDiag, cy + outerDist * kDiag, outerLen, thick * 0.85f, kAng1, outerCol);
            pushRotatedRect(cx + outerDist * kDiag, cy - outerDist * kDiag, outerLen, thick * 0.85f, kAng2, outerCol);
            pushRotatedRect(cx - outerDist * kDiag, cy + outerDist * kDiag, outerLen, thick * 0.85f, kAng2, outerCol);
        }

        // Crisp Blue Shattered Shield icon beside crosshair on armor break
        if (stats.hitMarkerArmorBreak) {
            const f32 sx = cx + 25.0f * uiScale;
            const f32 sy = cy - 11.0f * uiScale;
            const glm::vec4 shieldCol(0.18f, 0.80f, 1.00f, hmA);
            const glm::vec4 shieldRim(0.86f, 0.97f, 1.00f, hmA);
            // Left shattered shield half
            pushSolidRect(sx, sy, 7.5f * uiScale, 12.0f * uiScale, shieldCol);
            pushSolidRect(sx + 1.8f * uiScale, sy + 12.0f * uiScale, 5.7f * uiScale, 4.5f * uiScale, shieldCol);
            // Right shattered shield half (offset slightly outward as it cracks)
            pushSolidRect(sx + 10.0f * uiScale, sy + 1.5f * uiScale, 7.5f * uiScale, 12.0f * uiScale, shieldCol);
            pushSolidRect(sx + 10.0f * uiScale, sy + 13.5f * uiScale, 5.7f * uiScale, 4.5f * uiScale, shieldCol);
            // Jagged white-cyan crack lightning bolt down center
            pushRotatedRect(sx + 8.8f * uiScale, sy + 9.0f * uiScale, 18.0f * uiScale, 2.0f * uiScale, 0.58f, shieldRim);
        }
    }

    // Floating Yellow XP Text Popups (+100 ELIMINATION, +50 ARMOR BREAK, +25 HEADSHOT)
    if (stats.xpPopups != nullptr && stats.xpPopupCount > 0u) {
        u32 slotIdx = 0u;
        for (u32 i = 0u; i < stats.xpPopupCount; ++i) {
            const FloatingXpPopup& xp = stats.xpPopups[i];
            if (!xp.active || xp.timer <= 0.0f || xp.text[0] == '\0') {
                continue;
            }
            const f32 lifeFrac = std::clamp(xp.timer / std::max(xp.duration, 0.1f), 0.0f, 1.0f);
            const f32 risePx = (1.0f - lifeFrac) * 34.0f * uiScale;
            const f32 fadeA = std::clamp(lifeFrac * 2.2f, 0.0f, 1.0f);
            const f32 xPos = cx + 38.0f * uiScale;
            const f32 yPos = cy + (18.0f + static_cast<f32>(slotIdx) * 18.0f) * uiScale - risePx;
            const f32 xpScale = textScale * 0.88f;
            pushText(xPos + 1.5f * uiScale, yPos + 1.5f * uiScale, xpScale, {0.06f, 0.05f, 0.02f, 0.75f * fadeA}, xp.text);
            pushText(xPos, yPos, xpScale, {1.00f, 0.88f, 0.24f, fadeA}, xp.text);
            ++slotIdx;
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
    // 5. Bottom-Center Unified Warzone Mobile Dock (100% Reference Screenshot Match)
    //    Cash & Self-Revive Stack | Tactical Tile (1) | Lethal Tile (2) |
    //    Dual Weapon Cards (with AUTO badge) | Stacked Mag/Reserve |
    //    Unified White Health Bar + 3-Blue (or 2-Orange Tempered) Armor Strip
    // -------------------------------------------------------------------------
    {
        const f32 dockA = wAlpha(HudWidgetId::WeaponDock);
        if (dockA > 0.01f) {
            const HudRect& wd = L.weaponDockRect;
            const f32 ds = wCfg(HudWidgetId::WeaponDock).scale * uiScale;
            const f32 dw = wd.w;
            const f32 dh = wd.h;

            // Left micro-stack above Ping: Self-Revive + Armor icon + Cash Pill ($16550)
            {
                const f32 stackX = wd.x;
                const f32 stackW = dw * 0.145f;
                const f32 iconY = wd.y + 4.0f * ds;
                // Micro self-revive '+' & armor shield glyphs
                pushSolidRect(stackX + stackW * 0.24f, iconY, 9.0f * ds, 12.0f * ds, {0.92f, 0.95f, 0.98f, 0.86f * dockA});
                pushDisc(stackX + stackW * 0.68f, iconY + 6.0f * ds, 6.5f * ds, {0.10f, 0.12f, 0.15f, 0.78f * dockA});
                pushRing(stackX + stackW * 0.68f, iconY + 6.0f * ds, 6.5f * ds, {0.92f, 0.96f, 1.0f, 0.84f * dockA});
                pushSolidRect(stackX + stackW * 0.68f - 3.0f * ds, iconY + 5.2f * ds, 6.0f * ds, 1.6f * ds, {0.96f, 0.98f, 1.0f, 0.96f * dockA});
                pushSolidRect(stackX + stackW * 0.68f - 0.8f * ds, iconY + 3.0f * ds, 1.6f * ds, 6.0f * ds, {0.96f, 0.98f, 1.0f, 0.96f * dockA});

                // Cash pill ($16550)
                char cashPill[16];
                std::snprintf(cashPill, sizeof(cashPill), "$%u", stats.playerCash);
                const f32 cPillY = wd.y + dh * 0.27f;
                const f32 cPillH = 18.0f * ds;
                pushSolidRect(stackX, cPillY, stackW, cPillH, {0.06f, 0.08f, 0.11f, 0.66f * dockA});
                const f32 cS = textScale * 0.58f * wCfg(HudWidgetId::WeaponDock).scale;
                pushText(stackX + (stackW - measureTextWidth(cashPill, cS)) * 0.5f,
                         cPillY + (cPillH - 7.0f * cS) * 0.5f, cS, {0.98f, 0.99f, 1.0f, 0.98f * dockA}, cashPill);
            }

            // Tactical Equipment Tile (Smoke/Flash '1')
            {
                const HudRect& tr = L.smokeBtn;
                pushSolidRect(tr.x, tr.y, tr.w, tr.h, {0.07f, 0.09f, 0.11f, 0.62f * dockA});
                pushRectOutline(tr.x, tr.y, tr.w, tr.h, 1.1f * ds, {0.72f, 0.78f, 0.84f, 0.34f * dockA});
                drawTacticalCanisterIcon(tr.centerX(), tr.centerY() - 1.5f * ds, std::min(tr.w, tr.h) * 0.70f,
                                         {0.92f, 0.95f, 0.98f, 0.92f * dockA});
                char tCnt[8];
                std::snprintf(tCnt, sizeof(tCnt), "%u", stats.smokeCount + stats.flashCount);
                const f32 cntS = textScale * 0.60f * wCfg(HudWidgetId::WeaponDock).scale;
                pushText(tr.x + tr.w - measureTextWidth(tCnt, cntS) - 4.0f * ds,
                         tr.y + tr.h - 9.0f * ds, cntS, {0.96f, 0.98f, 1.0f, 0.96f * dockA}, tCnt);
            }

            // Lethal Equipment Tile (Frag Grenade '2')
            {
                const HudRect& lr = L.fragBtn;
                const glm::vec4 lBg = (stats.fragFlash > 0.05f)
                    ? glm::vec4(0.45f, 0.22f, 0.10f, 0.76f * dockA)
                    : glm::vec4(0.07f, 0.09f, 0.11f, 0.62f * dockA);
                pushSolidRect(lr.x, lr.y, lr.w, lr.h, lBg);
                pushRectOutline(lr.x, lr.y, lr.w, lr.h, 1.1f * ds, {0.72f, 0.78f, 0.84f, 0.34f * dockA});
                drawLethalGrenadeIcon(lr.centerX(), lr.centerY() - 1.5f * ds, std::min(lr.w, lr.h) * 0.70f,
                                      {0.92f, 0.95f, 0.98f, 0.92f * dockA});
                char lCnt[8];
                std::snprintf(lCnt, sizeof(lCnt), "%u", stats.fragCount);
                const f32 cntS = textScale * 0.60f * wCfg(HudWidgetId::WeaponDock).scale;
                pushText(lr.x + lr.w - measureTextWidth(lCnt, cntS) - 4.0f * ds,
                         lr.y + lr.h - 9.0f * ds, cntS, {0.96f, 0.98f, 1.0f, 0.96f * dockA}, lCnt);
            }

            // Dual Weapon Slot Cards (Slot 0 & Slot 1) with Silhouette + Active Olive/Emerald Highlight + AUTO badge
            const HudRect slotRects[2] = {L.hudSlot0Btn, L.hudSlot1Btn};
            const WarzoneWeaponId slotIds[2] = {stats.primaryWeaponId, stats.secondaryWeaponId};
            for (u32 sIdx = 0; sIdx < 2u; ++sIdx) {
                const bool active = (stats.weaponSlot == sIdx);
                const HudRect& sr = slotRects[sIdx];
                const WarzoneWeaponDef& wDef = WarzoneArsenal::get(slotIds[sIdx]);

                if (active) {
                    // Authentic Warzone Mobile olive-emerald highlighted active weapon card
                    pushSolidRect(sr.x, sr.y, sr.w, sr.h, {0.22f, 0.32f, 0.22f, 0.76f * dockA});
                    pushSolidRect(sr.x, sr.y, 3.0f * ds, sr.h, {0.78f, 0.94f, 0.72f, 0.96f * dockA});
                    pushRectOutline(sr.x, sr.y, sr.w, sr.h, 1.5f * ds, {0.82f, 0.94f, 0.78f, 0.92f * dockA});

                    // 'AUTO' / Fire-mode pill directly above the active weapon slot (matching reference)
                    const char* fmTxt = WarzoneArsenal::fireModeLabel(wDef.fireMode);
                    const f32 fmS = textScale * 0.56f * wCfg(HudWidgetId::WeaponDock).scale;
                    const f32 fmW = measureTextWidth(fmTxt, fmS) + 18.0f * ds;
                    const f32 fmH = 14.0f * ds;
                    const f32 fmX = sr.centerX() - fmW * 0.5f;
                    const f32 fmY = sr.y - fmH - 3.0f * ds;
                    pushSolidRect(fmX, fmY, fmW, fmH, {0.06f, 0.08f, 0.10f, 0.74f * dockA});
                    pushText(fmX + 6.0f * ds, fmY + (fmH - 7.0f * fmS) * 0.5f, fmS,
                             {0.96f, 0.98f, 0.94f, 0.96f * dockA}, fmTxt);
                    // Micro fire-select dot beside AUTO
                    pushDisc(fmX + fmW - 6.0f * ds, fmY + fmH * 0.5f, 2.4f * ds, {0.86f, 0.92f, 0.88f, 0.90f * dockA});
                } else {
                    // Inactive weapon slot: dark slate card with subtle orange rarity edge ticks
                    pushSolidRect(sr.x, sr.y, sr.w, sr.h, {0.08f, 0.09f, 0.11f, 0.62f * dockA});
                    pushSolidRect(sr.x + 2.5f * ds, sr.y + 4.0f * ds, 3.0f * ds, 8.0f * ds, {0.94f, 0.62f, 0.16f, 0.90f * dockA});
                    pushSolidRect(sr.x + 2.5f * ds, sr.y + 15.0f * ds, 3.0f * ds, 8.0f * ds, {0.94f, 0.62f, 0.16f, 0.64f * dockA});
                    pushRectOutline(sr.x, sr.y, sr.w, sr.h, 1.0f * ds, {0.58f, 0.64f, 0.70f, 0.34f * dockA});
                }

                // Weapon silhouette centered inside slot card
                const glm::vec4 silCol = active
                    ? glm::vec4(0.96f, 0.99f, 0.97f, 0.96f * dockA)
                    : glm::vec4(0.76f, 0.80f, 0.84f, 0.68f * dockA);
                drawWeaponSilhouette(sr.x + sr.w * 0.12f, sr.y + sr.h * 0.14f,
                                     sr.w * 0.76f, sr.h * 0.64f, wDef.weaponClass, silCol);

                // Subtle bottom-left short weapon name micro-tag
                const f32 wnS = textScale * 0.44f * wCfg(HudWidgetId::WeaponDock).scale;
                pushText(sr.x + 6.0f * ds, sr.y + sr.h - 8.5f * ds, wnS,
                         active ? glm::vec4(0.90f, 0.98f, 0.88f, 0.92f * dockA)
                                : glm::vec4(0.68f, 0.72f, 0.78f, 0.70f * dockA),
                         wDef.displayName);
            }

            // Stacked Ammo Counter right of active weapon card: Big bold '30' over '/150'
            {
                const u32 cap = std::max(stats.magCapacity, 1u);
                const f32 magRatio = static_cast<f32>(stats.magAmmo) / static_cast<f32>(cap);
                const bool lowAmmo = (magRatio <= 0.25f);
                const bool emptyAmmo = (stats.magAmmo == 0u);
                const f32 pulse = lowAmmo ? (0.55f + 0.45f * std::sin(stats.timeSec * 10.0f)) : 1.0f;

                const f32 ammoX = wd.x + dw * 0.860f;
                const f32 ammoW = dw * 0.140f;
                const f32 ammoY = L.hudSlot1Btn.y;
                const f32 ammoH = L.hudSlot1Btn.h;
                pushSolidRect(ammoX, ammoY, ammoW, ammoH, {0.06f, 0.08f, 0.10f, 0.54f * dockA});

                char magBuf[12];
                char resBuf[12];
                std::snprintf(magBuf, sizeof(magBuf), "%u", stats.magAmmo);
                std::snprintf(resBuf, sizeof(resBuf), "/%u", stats.reserveAmmo);
                const f32 magS = textScale * 1.18f * wCfg(HudWidgetId::WeaponDock).scale;
                const f32 resS = textScale * 0.64f * wCfg(HudWidgetId::WeaponDock).scale;
                const glm::vec4 magCol = emptyAmmo
                    ? glm::vec4(1.0f, 0.24f, 0.18f, 0.98f * pulse * dockA)
                    : (lowAmmo ? glm::vec4(1.0f, 0.72f, 0.22f, 0.98f * pulse * dockA)
                               : glm::vec4(0.98f, 0.99f, 1.00f, 0.98f * dockA));

                pushText(ammoX + (ammoW - measureTextWidth(magBuf, magS)) * 0.5f,
                         ammoY + 4.0f * ds, magS, magCol, magBuf);
                pushText(ammoX + (ammoW - measureTextWidth(resBuf, resS)) * 0.5f,
                         ammoY + ammoH - 11.5f * ds, resS, {0.78f, 0.84f, 0.90f, 0.90f * dockA}, resBuf);
            }

            // Unified Bottom Health + Armor Strip spanning directly below tiles & weapon cards
            // Left: Crisp White Health Bar  |  Right: 3 Cyan-Blue Armor Plates (or 2 Orange Tempered)
            {
                const f32 hpRatio = std::clamp(stats.playerHealth / std::max(stats.playerMaxHealth, 1.0f), 0.0f, 1.0f);
                const f32 armorRatio = std::clamp(stats.br.playerArmor / std::max(stats.br.playerMaxArmor, 1.0f), 0.0f, 1.0f);
                const bool lowHp = (hpRatio <= 0.25f);
                const f32 hpPulse = lowHp ? (0.55f + 0.45f * std::sin(stats.timeSec * 12.0f)) : 1.0f;

                const f32 stripX = wd.x + dw * 0.160f;
                const f32 stripW = dw * 0.840f;
                const f32 stripY = wd.y + dh - 7.5f * ds;
                const f32 stripH = 5.5f * ds;

                const f32 hpBarW = stripW * 0.58f;
                const f32 armStartX = stripX + hpBarW + 6.0f * ds;
                const f32 armTotalW = stripW - hpBarW - 6.0f * ds;

                // White Health Bar
                pushSolidRect(stripX, stripY, hpBarW, stripH, {0.06f, 0.08f, 0.11f, 0.74f * dockA});
                const glm::vec4 hpCol = lowHp
                    ? glm::vec4(0.98f, 0.22f, 0.18f, 0.98f * hpPulse * dockA)
                    : glm::vec4(0.97f, 0.99f, 1.00f, 0.98f * dockA);
                pushSolidRect(stripX, stripY, hpBarW * hpRatio, stripH, hpCol);

                // Segmented Armor Plate Strip (3 Blue Plates OR 2 Orange Tempered Plates)
                const u32 plateCount = stats.temperedPerkEnabled ? 2u : 3u;
                const f32 pGap = 3.5f * ds;
                const f32 pW = (armTotalW - pGap * static_cast<f32>(plateCount - 1u)) / static_cast<f32>(plateCount);
                const glm::vec4 plateCol = stats.temperedPerkEnabled
                    ? glm::vec4(1.00f, 0.58f, 0.14f, 0.98f * dockA)
                    : glm::vec4(0.18f, 0.72f, 0.98f, 0.98f * dockA);

                for (u32 p = 0; p < plateCount; ++p) {
                    const f32 px = armStartX + static_cast<f32>(p) * (pW + pGap);
                    const f32 segFill = std::clamp(armorRatio * static_cast<f32>(plateCount) - static_cast<f32>(p), 0.0f, 1.0f);
                    pushSolidRect(px, stripY, pW, stripH, {0.06f, 0.09f, 0.14f, 0.74f * dockA});
                    if (segFill > 0.01f) {
                        pushSolidRect(px, stripY, pW * segFill, stripH, plateCol);
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 6. Compact Kill Feed (positioned cleanly below Minimap gas timer)
    // -------------------------------------------------------------------------
    if (stats.killFeed && stats.killFeedCount > 0) {
        const f32 kfScale = textScale * 0.68f;
        const f32 rowH = 18.0f * uiScale;
        const f32 rowGap = 4.0f * uiScale;
        f32 yCursor = L.minimapRect.y + L.minimapRect.h + 34.0f * uiScale;
        u32 shown = 0;

        for (u32 i = 0; i < stats.killFeedCount && shown < 3u; ++i) {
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
            const f32 bgW = tw + 14.0f * uiScale;
            const f32 bgX = W - L.margin - bgW;

            const glm::vec4 accent = e.headshot
                ? glm::vec4(0.98f, 0.24f, 0.18f, 0.92f * fade)
                : glm::vec4(0.32f, 0.82f, 0.96f, 0.85f * fade);

            pushSolidRect(bgX, yCursor, bgW, rowH, {0.03f, 0.05f, 0.08f, 0.66f * fade});
            pushSolidRect(bgX + bgW - 2.5f * uiScale, yCursor, 2.5f * uiScale, rowH, accent);

            const glm::vec4 txtCol = e.headshot
                ? glm::vec4(1.0f, 0.86f, 0.82f, fade)
                : glm::vec4(0.92f, 0.95f, 0.98f, fade);
            pushText(bgX + 6.0f * uiScale, yCursor + (rowH - 7.0f * kfScale) * 0.5f, kfScale, txtCol, kfBuf);

            yCursor += rowH + rowGap;
            ++shown;
        }
    }

    // -------------------------------------------------------------------------
    // 7 & 8. 100% Authentic Warzone Mobile Frosted Circular Touch Controls
    //        (All 12 control widgets independently positioned, scaled & alpha'd)
    // -------------------------------------------------------------------------
    if (showTouchControls) {
        // 1. Mid-Left Fire Button (angled white rifle bullet)
        if (const f32 a = wAlpha(HudWidgetId::LeftFire); a > 0.01f) {
            const HudRect& r = L.leftFireBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.leftFireHeld || input.fireHeld, stats.fireFlash,
                                    {0.96f, 0.42f, 0.20f});
            drawBulletIcon(r.centerX(), r.centerY(), rad, {0.97f, 0.98f, 1.0f, 0.96f * a});
        }

        // 2. Lower-Left Soft Glowing Frosted Virtual Movement Joystick
        if (const f32 a = wAlpha(HudWidgetId::MoveJoystick); a > 0.01f) {
            const HudRect& r = L.moveStickRect;
            const f32 baseR = r.w * 0.5f;
            const f32 bx = input.leftStickActive ? input.leftStickOriginX : r.centerX();
            const f32 by = input.leftStickActive ? input.leftStickOriginY : r.centerY();
            // Soft luminous frosted orb matching screenshot
            pushRadialGlow(bx, by, baseR * 1.18f, {0.92f, 0.95f, 0.98f, 0.44f * a});
            pushDisc(bx, by, baseR * 0.86f, {0.82f, 0.86f, 0.90f, 0.16f * a});
            pushRing(bx, by, baseR * 0.86f, {0.94f, 0.97f, 1.00f, 0.24f * a});

            const f32 kx = input.leftStickActive ? input.leftStickCurrX : bx;
            const f32 ky = input.leftStickActive ? input.leftStickCurrY : by;
            pushRadialGlow(kx, ky, baseR * 0.46f, {1.00f, 1.00f, 1.00f, 0.62f * a});
            pushDisc(kx, ky, baseR * 0.24f, {0.98f, 0.99f, 1.00f, 0.54f * a});
        }

        // 3. Lower-Left Weapon Inspect Button (gun + eye)
        if (const f32 a = wAlpha(HudWidgetId::Inspect); a > 0.01f) {
            const HudRect& r = L.inspectBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.inspectHeld || stats.inspecting, stats.inspectFlash,
                                    {0.34f, 0.88f, 0.98f});
            drawInspectIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 4. Bottom-Left Backpack / Armory Button
        if (const f32 a = wAlpha(HudWidgetId::Backpack); a > 0.01f) {
            const HudRect& r = L.hudArmoryBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, stats.armoryOpen, 0.0f,
                                    {0.96f, 0.78f, 0.24f});
            drawBackpackIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 5. Bottom-Center-Left Map Pin / Ping Button
        if (const f32 a = wAlpha(HudWidgetId::Ping); a > 0.01f) {
            const HudRect& r = L.pingBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, stats.pingFlash > 0.05f, stats.pingFlash,
                                    {0.98f, 0.82f, 0.24f});
            drawMapPinIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 6. Bottom-Center-Right Circular Reload Button
        if (const f32 a = wAlpha(HudWidgetId::Reload); a > 0.01f) {
            const HudRect& r = L.reloadBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.reloadHeld || stats.reloading, stats.reloadFlash,
                                    {0.34f, 0.92f, 0.56f});
            drawReloadBulletsIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 7. Bottom-Center-Right Circular Armor Plate Button
        if (const f32 a = wAlpha(HudWidgetId::ArmorPlate); a > 0.01f) {
            const HudRect& r = L.plateBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, stats.isPlating, stats.plateFlash,
                                    stats.temperedPerkEnabled ? glm::vec3(1.0f, 0.58f, 0.14f) : glm::vec3(0.20f, 0.76f, 1.0f));
            drawArmorPlateIcon(r.centerX(), r.centerY() - rad * 0.06f, rad * 0.95f,
                               stats.armorPlatesReserve > 0u ? glm::vec4(0.95f, 0.98f, 1.0f, 0.96f * a)
                                                             : glm::vec4(0.68f, 0.74f, 0.80f, 0.56f * a));
            char pltCnt[8];
            std::snprintf(pltCnt, sizeof(pltCnt), "%u", stats.armorPlatesReserve);
            const f32 pS = textScale * 0.52f * wCfg(HudWidgetId::ArmorPlate).scale;
            pushText(r.centerX() - measureTextWidth(pltCnt, pS) * 0.5f,
                     r.centerY() + rad * 0.36f, pS, {0.72f, 0.92f, 1.0f, 0.96f * a}, pltCnt);
        }

        // 8. Upper-Inner Right Large ADS / Scope Reticle Button
        if (const f32 a = wAlpha(HudWidgetId::AdsScope); a > 0.01f) {
            const HudRect& r = L.adsBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.adsHeld || stats.adsBlend > 0.2f, 0.0f,
                                    {0.28f, 0.78f, 1.00f});
            drawScopeReticleIcon(r.centerX(), r.centerY(), rad, {0.97f, 0.99f, 1.0f, 0.96f * a});
        }

        // 9. Lower-Inner Right Large Primary Fire Button
        if (const f32 a = wAlpha(HudWidgetId::RightFire); a > 0.01f) {
            const HudRect& r = L.fireBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.rightFireHeld || input.fireHeld, stats.fireFlash,
                                    {0.96f, 0.36f, 0.18f});
            drawBulletIcon(r.centerX(), r.centerY(), rad, {0.97f, 0.98f, 1.0f, 0.96f * a});
        }

        // 10. Upper-Far-Right UAV / Scorestreak Button (angled plane icon)
        if (const f32 a = wAlpha(HudWidgetId::Scorestreak); a > 0.01f) {
            const HudRect& r = L.scorestreakBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, stats.uavSweepActive, stats.uavFlash,
                                    {0.98f, 0.76f, 0.22f});
            drawUavPlaneIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 11. Mid-Far-Right Jump / Mantle Button (jumping operator silhouette)
        if (const f32 a = wAlpha(HudWidgetId::Jump); a > 0.01f) {
            const HudRect& r = L.jumpBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a, input.jumpHeld || stats.isMantling, 0.0f,
                                    {0.46f, 0.88f, 0.98f});
            drawJumpOperatorIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }

        // 12. Bottom-Far-Right Crouch / Slide / Prone Button (kneeling operator silhouette)
        if (const f32 a = wAlpha(HudWidgetId::Crouch); a > 0.01f) {
            const HudRect& r = L.slideBtn;
            const f32 rad = r.w * 0.5f;
            pushFrostedCircleButton(r.centerX(), r.centerY(), rad, a,
                                    input.crouchOrSlide || stats.isCrouchingOrSliding || stats.isProne || stats.isDiving,
                                    0.0f, {0.96f, 0.75f, 0.22f});
            drawCrouchOperatorIcon(r.centerX(), r.centerY(), rad, {0.96f, 0.98f, 1.0f, 0.96f * a});
        }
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
            "DMG INDICATOR",
            "TOUCH CONTROLS",
            "CUSTOMIZE HUD"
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
            stats.damageIndicatorMode == DamageIndicatorMode::WarzoneColor ? "WARZONE" : "CLASSIC",
            hcfg.showTouchOnDesktop ? "ALWAYS ON" : "ANDROID ONLY",
            "EDIT LAYOUT >"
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
            stats.damageIndicatorMode == DamageIndicatorMode::WarzoneColor,
            hcfg.showTouchOnDesktop,
            true
        };

        for (u32 i = 0; i < HudLayout::kSettingsRowCount; ++i) {
            const HudRect& r = L.settingsRows[i];
            const bool flashed = (stats.settingsFlashRow == static_cast<i32>(i)) && (stats.settingsFlashTimer > 0.0f);
            const f32 flashAmt = flashed ? std::clamp(stats.settingsFlashTimer * 4.0f, 0.0f, 1.0f) : 0.0f;

            const glm::vec4 rowBg = glm::mix(
                (i == 11u)
                    ? glm::vec4(0.18f, 0.14f, 0.05f, 0.94f)
                    : ((i % 2u == 0u) ? glm::vec4(0.07f, 0.10f, 0.14f, 0.86f) : glm::vec4(0.05f, 0.08f, 0.11f, 0.86f)),
                glm::vec4(0.18f, 0.44f, 0.56f, 0.94f),
                flashAmt);
            const glm::vec4 rowBorder = glm::mix(
                (i == 11u) ? glm::vec4(0.98f, 0.78f, 0.24f, 0.92f) : glm::vec4(0.24f, 0.34f, 0.44f, 0.52f),
                glm::vec4(0.50f, 0.95f, 1.00f, 0.98f),
                flashAmt);

            pushSolidRect(r.x, r.y, r.w, r.h, rowBg);
            pushRectOutline(r.x, r.y, r.w, r.h, 1.2f * uiScale, rowBorder);

            const f32 rowTxtScale = std::min(textScale * 0.82f, (r.h - 6.0f * uiScale) / 7.5f);
            const f32 textY = r.y + (r.h - 7.0f * rowTxtScale) * 0.5f;
            pushText(r.x + 12.0f * uiScale, textY, rowTxtScale,
                     (i == 11u) ? glm::vec4(1.0f, 0.92f, 0.58f, 1.0f) : glm::vec4(0.86f, 0.92f, 0.96f, 0.98f),
                     rowLabels[i]);

            // Value pill badge on the right side of the row
            const f32 badgeW = std::min(156.0f * uiScale, r.w * 0.38f);
            const f32 badgeH = std::max(14.0f, r.h - 5.0f * uiScale);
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

            if ((i == 0u && gp.isCustom) || i == 11u) {
                badgeFill = {0.38f, 0.26f, 0.08f, 0.94f};
                badgeBorder = {0.98f, 0.76f, 0.26f, 0.96f};
                valCol = {1.0f, 0.94f, 0.68f, 1.0f};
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

    // -------------------------------------------------------------------------
    // 11. Interactive Warzone Mobile HUD Customizer Overlay (Drag, Scale, Opacity, Presets, Save)
    // -------------------------------------------------------------------------
    if (stats.hudEditorOpen) {
        // Subtle tactical alignment grid when Snap-to-Grid is enabled
        if (hcfg.snapToGrid) {
            constexpr u32 kGridCols = 10u;
            constexpr u32 kGridRows = 6u;
            for (u32 gx = 1; gx < kGridCols; ++gx) {
                const f32 xPos = (static_cast<f32>(gx) / static_cast<f32>(kGridCols)) * W;
                const bool centerLine = (gx == kGridCols / 2u);
                pushSolidRect(xPos, 0.0f, centerLine ? 1.5f : 1.0f, H,
                              centerLine ? glm::vec4(0.98f, 0.80f, 0.26f, 0.24f)
                                         : glm::vec4(0.75f, 0.85f, 0.95f, 0.12f));
            }
            for (u32 gy = 1; gy < kGridRows; ++gy) {
                const f32 yPos = (static_cast<f32>(gy) / static_cast<f32>(kGridRows)) * H;
                const bool centerLine = (gy == kGridRows / 2u);
                pushSolidRect(0.0f, yPos, W, centerLine ? 1.5f : 1.0f,
                              centerLine ? glm::vec4(0.98f, 0.80f, 0.26f, 0.24f)
                                         : glm::vec4(0.75f, 0.85f, 0.95f, 0.12f));
            }
        }

        // Draw crisp interactive selection bounding boxes around all 17 customizable HUD widgets
        const u32 selIdx = static_cast<u32>(stats.hudEditorSelected);
        for (u32 i = 0; i < kHudWidgetCount; ++i) {
            const HudRect& wr = L.widgetRects[i];
            const bool isSel = (i == selIdx);
            const bool isVis = hcfg.widgets[i].visible;
            const glm::vec4 boxCol = isSel
                ? (stats.hudEditorDragging ? glm::vec4(0.28f, 0.96f, 0.72f, 0.98f)
                                           : glm::vec4(1.00f, 0.82f, 0.24f, 0.98f))
                : (isVis ? glm::vec4(0.68f, 0.84f, 0.96f, 0.48f)
                         : glm::vec4(0.92f, 0.34f, 0.28f, 0.56f));
            pushRectOutline(wr.x - 2.0f * uiScale, wr.y - 2.0f * uiScale,
                            wr.w + 4.0f * uiScale, wr.h + 4.0f * uiScale,
                            (isSel ? 2.4f : 1.1f) * uiScale, boxCol);
            if (isSel) {
                // 4 corner resize-handle dots + floating name tag
                const f32 hs = 6.0f * uiScale;
                pushSolidRect(wr.x - hs * 0.5f, wr.y - hs * 0.5f, hs, hs, boxCol);
                pushSolidRect(wr.x + wr.w - hs * 0.5f, wr.y - hs * 0.5f, hs, hs, boxCol);
                pushSolidRect(wr.x - hs * 0.5f, wr.y + wr.h - hs * 0.5f, hs, hs, boxCol);
                pushSolidRect(wr.x + wr.w - hs * 0.5f, wr.y + wr.h - hs * 0.5f, hs, hs, boxCol);
            }
        }

        // Floating Warzone Mobile HUD Customizer Inspector Toolbar
        const HudRect& ep = L.hudEditorPanel;
        const HudWidgetConfig& selW = hcfg.widgets[std::min(selIdx, kHudWidgetCount - 1u)];
        pushSolidRect(ep.x, ep.y, ep.w, ep.h, {0.03f, 0.05f, 0.08f, 0.92f});
        pushSolidRect(ep.x, ep.y, ep.w, 3.0f * uiScale, {0.98f, 0.80f, 0.24f, 0.98f});
        pushRectOutline(ep.x, ep.y, ep.w, ep.h, 1.5f * uiScale, {0.96f, 0.78f, 0.28f, 0.82f});

        // Header: Selected Widget Name + Normalized Coordinates
        char hdrBuf[72];
        std::snprintf(hdrBuf, sizeof(hdrBuf), "HUD CUSTOMIZER // %s (%d%%, %d%%)",
                      HudCustomizationConfig::widgetLabel(stats.hudEditorSelected),
                      static_cast<int>(selW.posX * 100.0f + 0.5f),
                      static_cast<int>(selW.posY * 100.0f + 0.5f));
        const f32 hdrS = textScale * 0.72f;
        pushText(ep.x + 12.0f * uiScale, ep.y + 10.0f * uiScale, hdrS, {1.0f, 0.94f, 0.68f, 1.0f}, hdrBuf);

        // Helper for Inspector slider rows
        auto drawSliderRow = [&](const char* label, const HudRect& minusBtn, const HudRect& track,
                                 const HudRect& plusBtn, f32 normVal, const char* valTxt, glm::vec4 accent) {
            const f32 ls = textScale * 0.66f;
            pushText(ep.x + 12.0f * uiScale, track.y + (track.h - 7.0f * ls) * 0.5f, ls,
                     {0.84f, 0.90f, 0.96f, 0.96f}, label);

            auto drawStep = [&](const HudRect& b, const char* sym) {
                pushSolidRect(b.x, b.y, b.w, b.h, {0.10f, 0.14f, 0.20f, 0.94f});
                pushRectOutline(b.x, b.y, b.w, b.h, 1.1f * uiScale, {0.42f, 0.52f, 0.64f, 0.78f});
                pushText(b.centerX() - measureTextWidth(sym, ls) * 0.5f,
                         b.y + (b.h - 7.0f * ls) * 0.5f, ls, {0.98f, 0.99f, 1.0f, 1.0f}, sym);
            };
            drawStep(minusBtn, "-");
            drawStep(plusBtn, "+");

            const f32 barY = track.centerY() - 3.5f * uiScale;
            const f32 barH = 7.0f * uiScale;
            const f32 t = std::clamp(normVal, 0.0f, 1.0f);
            pushSolidRect(track.x, barY, track.w, barH, {0.10f, 0.14f, 0.20f, 0.94f});
            pushSolidRect(track.x, barY, track.w * t, barH, accent);
            const f32 knobX = track.x + track.w * t;
            pushDisc(knobX, track.centerY(), 7.5f * uiScale, {0.98f, 0.99f, 1.0f, 1.0f});
            pushRing(knobX, track.centerY(), 7.5f * uiScale, accent);

            pushText(plusBtn.x + plusBtn.w + 8.0f * uiScale, track.y + (track.h - 7.0f * ls) * 0.5f, ls,
                     {0.96f, 0.98f, 1.0f, 0.98f}, valTxt);
        };

        char scBuf[12], opBuf[12];
        std::snprintf(scBuf, sizeof(scBuf), "%d%%", static_cast<int>(selW.scale * 100.0f + 0.5f));
        std::snprintf(opBuf, sizeof(opBuf), "%d%%", static_cast<int>(selW.opacity * 100.0f + 0.5f));
        drawSliderRow("SCALE", L.hudEditorScaleMinus, L.hudEditorScaleTrack, L.hudEditorScalePlus,
                      (selW.scale - 0.55f) / (1.65f - 0.55f), scBuf, {0.98f, 0.80f, 0.26f, 0.96f});
        drawSliderRow("OPACITY", L.hudEditorAlphaMinus, L.hudEditorAlphaTrack, L.hudEditorAlphaPlus,
                      (selW.opacity - 0.20f) / (1.00f - 0.20f), opBuf, {0.26f, 0.84f, 0.98f, 0.96f});

        // Row 3: 3 Preset chips + Visible Toggle + Grid Snap Toggle
        auto drawChip = [&](const HudRect& r, const char* txt, bool active, glm::vec4 accent) {
            pushSolidRect(r.x, r.y, r.w, r.h,
                          active ? glm::vec4(accent.r * 0.34f, accent.g * 0.34f, accent.b * 0.34f, 0.96f)
                                 : glm::vec4(0.08f, 0.11f, 0.16f, 0.92f));
            pushRectOutline(r.x, r.y, r.w, r.h, (active ? 1.5f : 1.0f) * uiScale,
                            active ? accent : glm::vec4(0.34f, 0.42f, 0.52f, 0.68f));
            const f32 baseS = textScale * 0.54f;
            const f32 fit = std::min(1.0f, (r.w - 6.0f * uiScale) / std::max(1.0f, measureTextWidth(txt, baseS)));
            const f32 s = baseS * fit;
            pushText(r.centerX() - measureTextWidth(txt, s) * 0.5f,
                     r.y + (r.h - 7.0f * s) * 0.5f, s,
                     active ? glm::vec4(1.0f, 0.98f, 0.86f, 1.0f) : glm::vec4(0.80f, 0.86f, 0.92f, 0.92f), txt);
        };

        for (u32 p = 0; p < static_cast<u32>(HudPresetId::Count); ++p) {
            const auto pid = static_cast<HudPresetId>(p);
            drawChip(L.hudEditorPresetBtns[p], HudCustomizationConfig::presetLabel(pid),
                     hcfg.activePreset == pid, {0.98f, 0.80f, 0.26f, 0.98f});
        }
        const bool canHide = HudCustomizationConfig::widgetCanHide(stats.hudEditorSelected);
        drawChip(L.hudEditorVisBtn, canHide ? (selW.visible ? "VISIBLE" : "HIDDEN") : "LOCKED",
                 selW.visible, selW.visible ? glm::vec4(0.28f, 0.92f, 0.64f, 0.96f) : glm::vec4(0.96f, 0.34f, 0.28f, 0.96f));
        drawChip(L.hudEditorGridBtn, hcfg.snapToGrid ? "GRID: ON" : "GRID: OFF",
                 hcfg.snapToGrid, {0.26f, 0.84f, 0.98f, 0.96f});

        // Row 4: RESET / CANCEL / SAVE & EXIT
        drawChip(L.hudEditorResetBtn,  "RESET",       false, {0.96f, 0.56f, 0.22f, 0.96f});
        drawChip(L.hudEditorCancelBtn, "CANCEL",      false, {0.94f, 0.34f, 0.30f, 0.96f});
        drawChip(L.hudEditorSaveBtn,   "SAVE & EXIT", true,  {0.22f, 0.92f, 0.58f, 0.98f});

        // Hint strip at bottom of panel
        const char* edHint = "DRAG ANY CONTROL DIRECTLY TO MOVE  |  TAP TO SELECT";
        const f32 ehS = textScale * 0.52f;
        pushText(ep.centerX() - measureTextWidth(edHint, ehS) * 0.5f,
                 ep.y + ep.h - 11.0f * uiScale, ehS, {0.66f, 0.76f, 0.86f, 0.88f}, edHint);
    }
}

} // namespace g68
