// Usability overlay pen. Ashita does not export ImDrawList methods, so the pack records
// onto this pen and the frame flushes through IGuiManager (same path as the Craft Guide).
#pragma once

#include "ember_style.h"
#include "ember.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace farplaneui::ember::usab {

class Pen {
public:
    IGuiManager* gui = nullptr;
    Context* ctx = nullptr;

    void AddRectFilled(ImVec2 a, ImVec2 b, ImU32 col, float rounding = 0.f) {
        if (gui == nullptr)
            return;
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (size.x < 1.f || size.y < 1.f)
            return;
        ember::RoundRect(gui, a, size, Col(col), Rgba{0, 0, 0, 0}, rounding, 0.f);
    }
    void AddRect(ImVec2 a, ImVec2 b, ImU32 col, float rounding = 0.f, int flags = 0, float thickness = 1.f) {
        (void)flags;
        if (gui == nullptr)
            return;
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (size.x < 1.f || size.y < 1.f)
            return;
        ember::RoundRect(gui, a, size, Rgba{0, 0, 0, 0}, Col(col), rounding, thickness < 1.f ? 1.f : thickness);
    }
    void AddLine(ImVec2 a, ImVec2 b, ImU32 col, float thickness = 1.f) {
        const float t = thickness < 1.f ? 1.f : thickness;
        if (std::fabs(a.x - b.x) <= 0.75f) {
            const float y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
            AddRectFilled(ImVec2(a.x - t * 0.5f, y0), ImVec2(a.x + t * 0.5f, std::max(y1, y0 + 1.f)), col);
        } else if (std::fabs(a.y - b.y) <= 0.75f) {
            const float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x);
            AddRectFilled(ImVec2(x0, a.y - t * 0.5f), ImVec2(std::max(x1, x0 + 1.f), a.y + t * 0.5f), col);
        } else {
            AddRectFilled(a, ImVec2(a.x + t, a.y + t), col);
        }
    }
    void AddCircleFilled(ImVec2 c, float rad, ImU32 col, int segments = 0) {
        (void)segments;
        if (rad < 0.5f)
            return;
        AddRectFilled(ImVec2(c.x - rad, c.y - rad), ImVec2(c.x + rad, c.y + rad), col, rad);
    }
    void AddImage(ImTextureID tex, ImVec2 a, ImVec2 b, ImVec2 uv0 = ImVec2(0, 0), ImVec2 uv1 = ImVec2(1, 1), ImU32 tint = IM_COL32_WHITE) {
        if (gui == nullptr || tex == 0)
            return;
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (size.x < 1.f || size.y < 1.f)
            return;
        auto* d3d = reinterpret_cast<IDirect3DTexture8*>(static_cast<uintptr_t>(tex));
        ::farplaneui::ui::ImageAt(gui, d3d, a, size, uv0, uv1, Col(tint), 1.f);
    }

    static auto Col(ImU32 c) -> Rgba {
        return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.f,
            static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.f};
    }
};

} // namespace farplaneui::ember::usab

namespace farplaneui::ember::style {

inline void DrawText(usab::Pen* pen, ImVec2 pos, const char* text, ImFont* font, float px, ImU32 col, const char* anchor = "la", bool shadow = false,
    float tracking = 0.f) {
    (void)tracking;
    if (pen == nullptr || pen->gui == nullptr || text == nullptr || text[0] == '\0')
        return;
    const float spx = px * TextScaleNow();
    const ImVec2 sz = MeasureText(font, px, text);
    float x = pos.x, y = pos.y;
    const char h = (anchor != nullptr && anchor[0] != '\0') ? anchor[0] : 'l';
    const char v = (anchor != nullptr && anchor[1] != '\0') ? anchor[1] : 'a';
    if (h == 'm')
        x -= sz.x * 0.5f;
    else if (h == 'r')
        x -= sz.x;
    if (v == 'm')
        y -= sz.y * 0.5f;
    else if (v == 's' || v == 'b')
        y -= sz.y;
    if (font != nullptr)
        pen->gui->PushFont(font, spx);
    if (shadow)
        ember::Text(pen->gui, ImVec2(x, y + 0.8f), Rgba{0, 0, 0, 210.f / 255.f}, text);
    ember::Text(pen->gui, ImVec2(x, y), usab::Pen::Col(col), text);
    if (font != nullptr)
        pen->gui->PopFont();
}

inline void DrawGlass(usab::Pen* pen, ImVec2 a, ImVec2 b, float r = 0.f, bool shadow = true, bool sheen = true, float alpha = 1.f, bool deep = false) {
    (void)r;
    (void)shadow;
    (void)sheen;
    (void)deep;
    if (pen == nullptr || pen->gui == nullptr || pen->ctx == nullptr)
        return;
    const ImVec2 size(b.x - a.x, b.y - a.y);
    if (size.x >= 1.f && size.y >= 1.f)
        ember::Glass(*pen->ctx, pen->gui, a, size, alpha);
}

inline void DrawGlow(usab::Pen* pen, ImVec2 a, ImVec2 b, float r, ImU32 color = kEmberHot, float strength = 0.25f) {
    if (pen == nullptr)
        return;
    Rgba c = usab::Pen::Col(color);
    c.a *= strength;
    pen->AddRectFilled(ImVec2(a.x - 3.f, a.y - 3.f), ImVec2(b.x + 3.f, b.y + 3.f),
        IM_COL32(static_cast<int>(c.r * 255.f), static_cast<int>(c.g * 255.f), static_cast<int>(c.b * 255.f), static_cast<int>(c.a * 255.f)), r);
}

inline void DrawBar(usab::Pen* pen, ImVec2 a, ImVec2 b, float frac, ImU32 col, bool track = true, bool gloss = true, bool brass = false) {
    (void)gloss;
    (void)brass;
    if (pen == nullptr || pen->gui == nullptr || pen->ctx == nullptr)
        return;
    const ImVec2 size(b.x - a.x, b.y - a.y);
    if (size.x < 1.f || size.y < 1.f)
        return;
    const float f = frac < 0.f ? 0.f : (frac > 1.f ? 1.f : frac);
    ember::Bar(*pen->ctx, pen->gui, a, size, f, usab::Pen::Col(col), track ? ember::TrackKind::Dark : ember::TrackKind::None, 1.f);
}

inline void DrawNineSlice(usab::Pen* pen, ImTextureID tex, ImVec2 a, ImVec2 b, int texW, int texH, int slice, ImU32 tint = IM_COL32_WHITE) {
    if (pen == nullptr || pen->gui == nullptr || tex == 0 || texW <= 0 || texH <= 0)
        return;
    const ImVec2 size(b.x - a.x, b.y - a.y);
    if (size.x < 1.f || size.y < 1.f)
        return;
    auto* d3d = reinterpret_cast<IDirect3DTexture8*>(static_cast<uintptr_t>(tex));
    const float m = static_cast<float>(slice);
    ::farplaneui::ui::NineSlice(pen->gui, d3d, static_cast<UINT>(texW), static_cast<UINT>(texH), a, size, m, m, usab::Pen::Col(tint), 1.f);
}

inline void DrawThreeSliceV(usab::Pen* pen, ImTextureID tex, ImVec2 a, ImVec2 b, int texW, int texH, int cap, ImU32 tint = IM_COL32_WHITE) {
    (void)texW;
    if (pen == nullptr || pen->gui == nullptr || tex == 0 || texH <= 0)
        return;
    const float w = b.x - a.x, h = b.y - a.y;
    if (w < 1.f || h < 1.f)
        return;
    float capPx = static_cast<float>(cap);
    if (capPx * 2.f > h)
        capPx = h * 0.5f;
    const float vCap = static_cast<float>(cap) / static_cast<float>(texH);
    const Rgba c = usab::Pen::Col(tint);
    auto* d3d = reinterpret_cast<IDirect3DTexture8*>(static_cast<uintptr_t>(tex));
    ::farplaneui::ui::ImageAt(pen->gui, d3d, a, ImVec2(w, capPx), ImVec2(0, 0), ImVec2(1, vCap), c, 1.f);
    ::farplaneui::ui::ImageAt(pen->gui, d3d, ImVec2(a.x, a.y + capPx), ImVec2(w, h - 2.f * capPx), ImVec2(0, vCap), ImVec2(1, 1.f - vCap), c, 1.f);
    ::farplaneui::ui::ImageAt(pen->gui, d3d, ImVec2(a.x, b.y - capPx), ImVec2(w, capPx), ImVec2(0, 1.f - vCap), ImVec2(1, 1), c, 1.f);
}

} // namespace farplaneui::ember::style
