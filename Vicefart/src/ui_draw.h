#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "game_helpers.h"
#include "main.h"

namespace vf::draw {

// Builds a circular-corner rounded rectangle polygon (aspect-corrected, max 32 pts <= drawPoly's 64 limit).
inline int buildRoundRectPts(float x, float y, float w, float h, float rNormY, float* xy, int segsPerCorner = 5) {
    if (w <= 0.0f || h <= 0.0f) return 0;
    const float aspect = std::max(0.8f, game::windowAspect());
    const float maxRy = h * 0.5f;
    const float maxRx = w * 0.5f;
    float ry = std::clamp(rNormY, 0.0f, maxRy);
    float rx = std::min(ry / aspect, maxRx);
    ry = std::min(ry, rx * aspect);
    if (ry < 0.0005f || rx < 0.0003f) {
        xy[0] = x; xy[1] = y;
        xy[2] = x + w; xy[3] = y;
        xy[4] = x + w; xy[5] = y + h;
        xy[6] = x; xy[7] = y + h;
        return 4;
    }
    constexpr float kHalfPi = 1.57079632679f;
    const float cx[4] = {x + w - rx, x + w - rx, x + rx, x + rx};
    const float cy[4] = {y + ry,     y + h - ry, y + h - ry, y + ry};
    const float a0[4] = {-kHalfPi,   0.0f,       kHalfPi,    kHalfPi * 2.0f};
    int n = 0;
    segsPerCorner = std::clamp(segsPerCorner, 2, 5);
    for (int c = 0; c < 4; ++c) {
        for (int s = 0; s <= segsPerCorner; ++s) {
            float a = a0[c] + (kHalfPi * float(s) / float(segsPerCorner));
            xy[n * 2]     = cx[c] + std::cos(a) * rx;
            xy[n * 2 + 1] = cy[c] + std::sin(a) * ry;
            ++n;
        }
    }
    return n;
}

inline void fillRoundRect(float x, float y, float w, float h, float rNormY, uint32_t rgba, int segs = 5) {
    if ((rgba & 0xFFu) == 0 || w <= 0.0f || h <= 0.0f) return;
    if (rNormY <= 0.0005f) { drawRect(x, y, w, h, rgba); return; }
    float xy[64];
    int n = buildRoundRectPts(x, y, w, h, rNormY, xy, segs);
    if (n >= 3) drawPoly(xy, n, rgba);
}

inline void strokeRoundRect(float x, float y, float w, float h, float rNormY, float thick, uint32_t rgba, int segs = 3) {
    if ((rgba & 0xFFu) == 0 || w <= 0.0f || h <= 0.0f) return;
    float xy[64];
    int n = buildRoundRectPts(x, y, w, h, rNormY, xy, segs);
    if (n < 3) return;
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        drawLine(xy[i * 2], xy[i * 2 + 1], xy[j * 2], xy[j * 2 + 1], thick, rgba);
    }
}

// Smooth aspect-corrected filled circle (toggle knobs, slider thumbs, status dots!).
inline void fillCircle(float cx, float cy, float rNormY, uint32_t rgba, int segs = 16) {
    if ((rgba & 0xFFu) == 0 || rNormY <= 0.0001f) return;
    segs = std::clamp(segs, 8, 28);
    const float aspect = std::max(0.8f, game::windowAspect());
    const float rx = rNormY / aspect;
    float xy[64];
    constexpr float kTau = 6.28318530718f;
    for (int i = 0; i < segs; ++i) {
        float a = kTau * float(i) / float(segs);
        xy[i * 2]     = cx + std::cos(a) * rx;
        xy[i * 2 + 1] = cy + std::sin(a) * rNormY;
    }
    drawPoly(xy, segs, rgba);
}

// Sleek modern glass arrow pointer drawn on top of the menu when game hides the OS cursor.
inline void drawCursor(float mx, float my, uint32_t accentRgba) {
    const float aspect = std::max(0.8f, game::windowAspect());
    const float s = 0.0175f;
    auto px = [&](float dx) { return mx + dx * s / aspect; };
    auto py = [&](float dy) { return my + dy * s; };
    // Subtle shadow offset
    float sh[14] = {
        px(0.08f), py(0.08f),
        px(0.08f), py(1.06f),
        px(0.32f), py(0.84f),
        px(0.49f), py(1.22f),
        px(0.62f), py(1.15f),
        px(0.45f), py(0.78f),
        px(0.78f), py(0.76f)
    };
    drawPoly(sh, 7, 0x00000077u);
    // Crisp dark border silhouette
    float out[14] = {
        px(-0.04f), py(-0.06f),
        px(-0.04f), py(1.06f),
        px(0.24f),  py(0.81f),
        px(0.42f),  py(1.20f),
        px(0.62f),  py(1.11f),
        px(0.43f),  py(0.74f),
        px(0.80f),  py(0.72f)
    };
    drawPoly(out, 7, 0x081020EEu);
    // White arrow fill
    float inn[14] = {
        px(0.03f), py(0.06f),
        px(0.03f), py(0.91f),
        px(0.25f), py(0.71f),
        px(0.44f), py(1.10f),
        px(0.54f), py(1.05f),
        px(0.36f), py(0.67f),
        px(0.66f), py(0.65f)
    };
    drawPoly(inn, 7, 0xF8FAFCFFu);
    // Subtle electric blue accent tip
    float tip[6] = { px(0.03f), py(0.06f), px(0.22f), py(0.33f), px(0.03f), py(0.36f) };
    drawPoly(tip, 3, (accentRgba & 0xFFFFFF00u) | 0xD0u);
}

// Converts a logical px-ish radius (e.g. 14) to normalized window-height fraction.
inline float pxToNormY(float px, float scale = 1.0f) {
    return (px / 1080.0f) * scale;
}

}  // namespace vf::draw
