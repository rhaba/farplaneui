// Draw commands for the Craft Guide panel. Ashita does not export ImDrawList methods, so the
// panel records draws on this pen and flushes them through IGuiManager. A card sets defer, queues
// its contents, then draws the glass and flushes so the glass stays behind the contents.
#pragma once

#include "ember.hpp"
#include "ember_style.h"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace farplaneui::ember::craft::ui {

class Pen {
public:
    IGuiManager* gui = nullptr;
    Context* ctx = nullptr;
    bool defer = false;

    void Run(std::function<void()> fn) {
        if (defer)
            ops.push_back(std::move(fn));
        else if (fn)
            fn();
    }
    void Later(std::function<void()> fn) { ops.push_back(std::move(fn)); }
    void Flush() {
        std::vector<std::function<void()>> batch;
        batch.swap(ops);
        for (auto& fn : batch)
            if (fn)
                fn();
    }

    void AddRectFilled(ImVec2 a, ImVec2 b, ImU32 col, float rounding = 0.f, int flags = 0) {
        (void)flags;
        Run([=, this] {
            const ImVec2 size(b.x - a.x, b.y - a.y);
            if (gui == nullptr || size.x < 1.f || size.y < 1.f)
                return;
            if (rounding >= 1.f)
                ember::RoundRect(gui, a, size, Col(col), Rgba{0, 0, 0, 0}, rounding, 0.f);
            else if (ctx != nullptr && ctx->white != nullptr)
                ::farplaneui::ui::ImageAt(gui, ctx->white, a, size, ImVec2(0, 0), ImVec2(1, 1), Col(col));
            else
                ember::RoundRect(gui, a, size, Col(col), Rgba{0, 0, 0, 0}, 0.f, 0.f);
        });
    }
    void AddRect(ImVec2 a, ImVec2 b, ImU32 col, float rounding = 0.f, int flags = 0, float thickness = 1.f) {
        (void)flags;
        Run([=, this] {
            const ImVec2 size(b.x - a.x, b.y - a.y);
            if (gui == nullptr || size.x < 1.f || size.y < 1.f)
                return;
            ember::RoundRect(gui, a, size, Rgba{0, 0, 0, 0}, Col(col), rounding, thickness < 1.f ? 1.f : thickness);
        });
    }
    void AddCircleFilled(ImVec2 c, float rad, ImU32 col, int segments = 0) {
        (void)segments;
        Run([=, this] {
            if (gui == nullptr || rad < 0.5f)
                return;
            ember::RoundRect(gui, ImVec2(c.x - rad, c.y - rad), ImVec2(rad * 2.f, rad * 2.f), Col(col), Rgba{0, 0, 0, 0}, rad, 0.f);
        });
    }
    void AddImage(IDirect3DTexture8* tex, ImVec2 a, ImVec2 b, ImVec2 uv0 = ImVec2(0, 0), ImVec2 uv1 = ImVec2(1, 1), ImU32 tint = IM_COL32_WHITE) {
        Run([=, this] {
            const ImVec2 size(b.x - a.x, b.y - a.y);
            if (gui == nullptr || tex == nullptr || size.x < 1.f || size.y < 1.f)
                return;
            ::farplaneui::ui::ImageAt(gui, tex, a, size, uv0, uv1, Col(tint));
        });
    }
    void PushClipRect(ImVec2 a, ImVec2 b, bool intersect) {
        Run([=, this] {
            if (gui != nullptr)
                gui->PushClipRect(a, b, intersect);
        });
    }
    void PopClipRect() {
        Run([=, this] {
            if (gui != nullptr)
                gui->PopClipRect();
        });
    }

    static auto Col(ImU32 c) -> Rgba {
        return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.f,
            static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.f};
    }

private:
    std::vector<std::function<void()>> ops;
};

} // namespace farplaneui::ember::craft::ui

namespace farplaneui::ember::style {

inline void DrawText(craft::ui::Pen* pen, ImVec2 pos, const char* text, ImFont* font, float px, ImU32 col, const char* anchor = "la", bool shadow = false,
    float tracking = 0.f) {
    (void)tracking;
    if (pen == nullptr || text == nullptr || text[0] == '\0')
        return;
    // Cards queue draws and flush later. Copy the text now; callers often pass a temporary .c_str().
    pen->Run([=, label = std::string(text)] {
        if (pen->gui == nullptr || label.empty())
            return;
        const ImVec2 sz = MeasureText(font, px, label.c_str());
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
            pen->gui->PushFont(font, px);
        if (shadow)
            ember::Text(pen->gui, ImVec2(x, y + 0.8f), Rgba{0, 0, 0, 210.f / 255.f}, label.c_str());
        ember::Text(pen->gui, ImVec2(x, y), craft::ui::Pen::Col(col), label.c_str());
        if (font != nullptr)
            pen->gui->PopFont();
    });
}

inline void DrawNumber(craft::ui::Pen* pen, ImVec2 pos, const char* text, float px, ImU32 col, const char* anchor = "la", bool bold = false, bool shadow = true) {
    DrawText(pen, pos, text, FontPtr(bold ? EmberFont::NumberBold : EmberFont::Number), px, col, anchor, shadow, 0.f);
}

inline void DrawGlass(craft::ui::Pen* pen, ImVec2 a, ImVec2 b, float r = 0.f, bool shadow = true, bool sheen = true, float alpha = 1.f, bool deep = false) {
    (void)r;
    (void)shadow;
    (void)sheen;
    (void)deep;
    if (pen == nullptr || pen->ctx == nullptr)
        return;
    pen->Run([=] {
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (pen->gui != nullptr && size.x >= 1.f && size.y >= 1.f)
            ember::Glass(*pen->ctx, pen->gui, a, size, alpha);
    });
}

inline void DrawBrassRim(craft::ui::Pen* pen, ImVec2 a, ImVec2 b, float r, float thickness = 1.f, float alpha = 1.f) {
    if (pen == nullptr)
        return;
    pen->Run([=] {
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (pen->gui == nullptr || size.x < 1.f || size.y < 1.f)
            return;
        ember::RoundRect(pen->gui, a, size, Rgba{0, 0, 0, 0}, craft::ui::Pen::Col(Alloy(0.78f, alpha)), r, thickness < 1.f ? 1.f : thickness);
    });
}

inline void DrawBar(craft::ui::Pen* pen, ImVec2 a, ImVec2 b, float frac, ImU32 col, bool track = true, bool gloss = true, bool brass = false) {
    (void)gloss;
    (void)brass;
    if (pen == nullptr || pen->ctx == nullptr)
        return;
    pen->Run([=] {
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (pen->gui == nullptr || size.x < 1.f || size.y < 1.f)
            return;
        const float f = frac < 0.f ? 0.f : (frac > 1.f ? 1.f : frac);
        ember::Bar(*pen->ctx, pen->gui, a, size, f, craft::ui::Pen::Col(col), track ? ember::TrackKind::Dark : ember::TrackKind::None, 1.f);
    });
}

inline void DrawGlow(craft::ui::Pen* pen, ImVec2 a, ImVec2 b, float r, ImU32 color = kEmberHot, float strength = 0.25f) {
    if (pen == nullptr)
        return;
    pen->Run([=] {
        if (pen->gui == nullptr)
            return;
        Rgba c = craft::ui::Pen::Col(color);
        c.a *= strength;
        ember::RoundRect(pen->gui, ImVec2(a.x - 3.f, a.y - 3.f), ImVec2((b.x - a.x) + 6.f, (b.y - a.y) + 6.f), c, Rgba{0, 0, 0, 0}, r, 0.f);
    });
}

inline void DrawSlot(craft::ui::Pen* pen, ImVec2 a, ImVec2 b, bool filled = true, bool hover = false, float r = 4.f) {
    if (pen == nullptr || pen->ctx == nullptr)
        return;
    pen->Run([=] {
        const float side = std::min(b.x - a.x, b.y - a.y);
        if (pen->gui == nullptr || side < 1.f)
            return;
        ember::Slot(*pen->ctx, pen->gui, a, side, filled);
        if (hover)
            ember::RoundRect(pen->gui, a, ImVec2(side, side), Rgba{0, 0, 0, 0}, craft::ui::Pen::Col(kEmberHot), std::min(r, side * 0.5f), 1.f);
    });
}

inline void DrawNineSlice(craft::ui::Pen* pen, IDirect3DTexture8* tex, ImVec2 a, ImVec2 b, int texW, int texH, int slice, ImU32 tint = IM_COL32_WHITE) {
    if (pen == nullptr || tex == nullptr || texW <= 0 || texH <= 0)
        return;
    pen->Run([=] {
        const ImVec2 size(b.x - a.x, b.y - a.y);
        if (pen->gui == nullptr || size.x < 1.f || size.y < 1.f)
            return;
        float dst = static_cast<float>(slice) * size.y / static_cast<float>(texH);
        const float cap = std::min(size.x, size.y) * 0.5f;
        if (dst > cap)
            dst = cap;
        ui::NineSlice(pen->gui, tex, static_cast<UINT>(texW), static_cast<UINT>(texH), a, size, static_cast<float>(slice), dst, craft::ui::Pen::Col(tint));
    });
}

} // namespace farplaneui::ember::style
