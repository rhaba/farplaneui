/**
 * Farplane UI - Ember Dock theme helpers (see ember.hpp).
 */
#include "ember.hpp"
#include "ember_style.h"
#include "cfgui.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace farplaneui::ember
{
    auto T(void) -> Theme&
    {
        static Theme theme;
        return theme;
    }
    auto On(void) -> bool&
    {
        static bool on = true;
        return on;
    }

    namespace
    {
        DockTheme g_dockTheme = DockTheme::Ember;

        // Theme's own colours, which the palette has no slot for. Ember's are Theme's defaults.
        void OwnColours(DockTheme theme, Theme& t)
        {
            const Theme ember;
            t.amber = ember.amber, t.timestamp = ember.timestamp, t.tabIdle = ember.tabIdle, t.faintTrack = ember.faintTrack;
            t.rowSep = ember.rowSep, t.debuffFill = ember.debuffFill, t.debuffEdge = ember.debuffEdge, t.buffFill = ember.buffFill;
            t.buffEdge = ember.buffEdge, t.expireGlow = ember.expireGlow, t.overflowFill = ember.overflowFill;
            t.overflowEdge = ember.overflowEdge, t.overflowText = ember.overflowText;
            if (theme != DockTheme::Modern)
                return;
            t.amber = Hex(0xd6cfb6ff), t.timestamp = Hex(0x8fb6d6ff), t.tabIdle = Hex(0x1c2840b4), t.rowSep = Hex(0xa9b8d012);
            t.buffFill = Hex(0x0a1426e6), t.buffEdge = Hex(0x9fb4d03c), t.expireGlow = Hex(0x7fc4ff96);
            t.overflowFill = Hex(0x3d7fb0e6), t.overflowEdge = Hex(0xaea690ff), t.overflowText = Hex(0x08101cff);
        }

        auto WithA(Rgba c, uint8_t a) -> Rgba
        {
            c.a = static_cast<float>(a) / 255.0f;
            return c;
        }
    } // namespace

    auto CurrentDockTheme(void) -> DockTheme
    {
        return g_dockTheme;
    }
    auto FromU32(ImU32 c) -> Rgba
    {
        return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
            static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f};
    }

    namespace
    {
        auto Preset(DockTheme theme) -> const style::Palette&
        {
            return theme == DockTheme::Modern ? style::kModernPalette : style::kEmberPalette;
        }
        auto ToU32(const Rgba& c) -> ImU32
        {
            const auto ch = [](float v) { return static_cast<unsigned>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            return IM_COL32(ch(c.r), ch(c.g), ch(c.b), ch(c.a));
        }
    } // namespace

    auto TextSetting(DockTheme theme, TextRole role) -> ColourSetting&
    {
        static ColourSetting settings[kDockThemes][kTextRoles]{};
        return settings[static_cast<int>(theme) % kDockThemes][static_cast<int>(role) % kTextRoles];
    }
    auto TextDefault(DockTheme theme, TextRole role) -> Rgba
    {
        const style::Palette& p = Preset(theme);
        return FromU32(role == TextRole::Text ? p.ivory : role == TextRole::Secondary ? p.muted : p.dim);
    }
    auto TextRoleName(TextRole role) -> const char*
    {
        return role == TextRole::Text ? "text" : role == TextRole::Secondary ? "secondary" : "hint";
    }

    void UseDockTheme(DockTheme theme)
    {
        style::gPalette = Preset(theme);
        // The player's text colours for this theme, over the preset's.
        ImU32* const text[kTextRoles] = {&style::gPalette.ivory, &style::gPalette.muted, &style::gPalette.dim};
        for (int r = 0; r < kTextRoles; ++r)
            if (const ColourSetting& s = TextSetting(theme, static_cast<TextRole>(r)); s.custom)
                *text[r] = ToU32(Rgba{s.colour.r, s.colour.g, s.colour.b, 1.0f});
        g_dockTheme     = theme;
        // The colours T() shares with the palette come from it (one place for each value); the rest are T()'s own.
        const style::Palette& p = style::gPalette;
        Theme& t = T();
        t.glass = FromU32(p.glass), t.glassDeep = FromU32(p.glassDeep), t.track = FromU32(p.track);
        t.edge = WithA(FromU32(p.alloy[3]), 0xd9), t.edgeDim = WithA(FromU32(p.alloy[2]), 0x80);
        t.ember = FromU32(p.ember), t.emberLow = FromU32(p.emberLow);
        t.ivory = FromU32(p.ivory), t.muted = FromU32(p.muted), t.dim = FromU32(p.dim);
        t.mp = FromU32(p.aether), t.ok = FromU32(p.vigor), t.bad = FromU32(p.danger);
        OwnColours(theme, t);
    }
    auto DockThemeFolder(DockTheme theme) -> const char*
    {
        return theme == DockTheme::Modern ? "modern_dock\\" : "";
    }
    auto DockThemeName(DockTheme theme) -> const char*
    {
        return theme == DockTheme::Modern ? "modern" : "ember";
    }
    auto ParseDockTheme(const std::string& name, DockTheme& out) -> bool
    {
        std::string n = name;
        for (char& c : n)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (n == "ember")
            out = DockTheme::Ember;
        else if (n == "modern")
            out = DockTheme::Modern;
        else
            return false;
        return true;
    }

    auto Tex(Context& ctx, const char* name, UINT* w, UINT* h) -> IDirect3DTexture8*
    {
        if (ctx.textures == nullptr)
            return nullptr;
        return ctx.textures->Under(ctx.resourceDir, "ember_dock\\", name, w, h); // every frame: no path built on a hit
    }

    namespace
    {
        // Horizontal 3-slice: caps keep the texture's round ends (texture cap = half its height).
        void Slice3(host::Gui* gui, IDirect3DTexture8* tex, UINT tw, UINT th, const ImVec2& pos, const ImVec2& size, const Rgba& tint, float alpha)
        {
            const float cap  = std::min(size.y * 0.5f, size.x * 0.5f);
            const float ucap = static_cast<float>(th) * 0.5f / static_cast<float>(std::max<UINT>(1, tw));
            ui::ImageAt(gui, tex, pos, ImVec2(cap, size.y), ImVec2(0, 0), ImVec2(ucap, 1), tint, alpha);
            if (size.x > cap * 2)
                ui::ImageAt(gui, tex, ImVec2(pos.x + cap, pos.y), ImVec2(size.x - cap * 2, size.y), ImVec2(ucap, 0), ImVec2(1 - ucap, 1), tint, alpha);
            ui::ImageAt(gui, tex, ImVec2(pos.x + size.x - cap, pos.y), ImVec2(cap, size.y), ImVec2(1 - ucap, 0), ImVec2(1, 1), tint, alpha);
        }
        void Flat(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& c, float alpha)
        {
            if (ctx.white != nullptr)
                ui::ImageAt(gui, ctx.white, pos, size, ImVec2(0, 0), ImVec2(1, 1), c, alpha);
        }
    } // namespace

    void Glass(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float alpha)
    {
        UINT tw = 0, th = 0;
        if (IDirect3DTexture8* t = Tex(ctx, "glass_panel_9slice", &tw, &th); t != nullptr)
            ui::NineSlice(gui, t, tw, th, pos, size, 11.0f, std::min(T().S(11), std::min(size.x, size.y) * 0.5f), Rgba{1, 1, 1, 1}, alpha);
        else
            Flat(ctx, gui, pos, size, T().glass, alpha);
    }
    void Pill(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& tint, float alpha)
    {
        UINT tw = 0, th = 0;
        IDirect3DTexture8* t = Tex(ctx, size.y <= 8 ? "pill_fill_white_8" : "pill_fill_white_16", &tw, &th);
        if (t != nullptr)
            Slice3(gui, t, tw, th, pos, size, tint, alpha);
        else
            Flat(ctx, gui, pos, size, tint, alpha);
    }
    void Track(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float alpha)
    {
        UINT tw = 0, th = 0;
        if (IDirect3DTexture8* t = Tex(ctx, "pill_track_16", &tw, &th); t != nullptr)
            Slice3(gui, t, tw, th, pos, size, Rgba{1, 1, 1, 1}, alpha);
        else
            Flat(ctx, gui, pos, size, T().track, alpha);
    }
    void Bar(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float frac, const Rgba& fill, TrackKind track, float alpha)
    {
        // ImGui's own progress bar with full rounding: a clean vector pill at any size (the stretched
        // pill textures looked uneven on short, wide bars). Overlay "##" = no text.
        (void)ctx;
        frac = std::clamp(frac, 0.0f, 1.0f);
        if (size.x < 1 || size.y < 1)
            return;
        const Theme& t = T();
        auto a = [&](Rgba c) { c.a *= alpha; return ToVec4(c); };
        const Rgba trackCol = track == TrackKind::Dark ? t.track : track == TrackKind::Faint ? t.faintTrack : Rgba{0, 0, 0, 0};
        const ImVec2 keep   = gui->GetCursorScreenPos();
        gui->PushStyleVar(ImGuiStyleVar_FrameRounding, size.y * 0.5f);
        gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, track == TrackKind::Dark ? 1.0f : 0.0f);
        gui->PushStyleColor(ImGuiCol_FrameBg, a(trackCol));
        gui->PushStyleColor(ImGuiCol_Border, a(t.edgeDim));
        gui->PushStyleColor(ImGuiCol_PlotHistogram, a(fill));
        gui->SetCursorScreenPos(pos);
        gui->ProgressBar(frac, size, "##");
        gui->PopStyleColor(3);
        gui->PopStyleVar(2);
        gui->SetCursorScreenPos(keep);
    }
    void RoundRect(host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& fill, const Rgba& edge, float radius, float border)
    {
        if (size.x < 1 || size.y < 1)
            return;
        const ImVec2 keep = gui->GetCursorScreenPos();
        gui->PushStyleVar(ImGuiStyleVar_FrameRounding, radius);
        gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, border);
        gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(fill));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(edge));
        gui->SetCursorScreenPos(pos);
        gui->ProgressBar(0.0f, size, "##"); // frame only: fill + border, nothing inside
        gui->PopStyleColor(2);
        gui->PopStyleVar(2);
        gui->SetCursorScreenPos(keep);
    }
    void Slot(Context& ctx, host::Gui* gui, const ImVec2& pos, float size, bool filled)
    {
        UINT tw = 0, th = 0;
        // Modern: the supplied cell (gold rim), filled or not; its 9-slice is 2m+1 wide, drawn at the mockup's scale.
        if (CurrentDockTheme() == DockTheme::Modern)
            if (IDirect3DTexture8* t = Tex(ctx, "slot_frame_9slice", &tw, &th); t != nullptr && tw > 2)
            {
                const float m = static_cast<float>((tw - 1) / 2);
                ui::NineSlice(gui, t, tw, th, pos, ImVec2(size, size), m, std::min(T().S(m * 1080.0f / 756.0f), size * 0.5f), Rgba{1, 1, 1, 1});
                return;
            }
        if (IDirect3DTexture8* t = Tex(ctx, filled ? "slot_filled" : "slot_empty", &tw, &th); t != nullptr)
            ui::NineSlice(gui, t, tw, th, pos, ImVec2(size, size), 9.0f, std::min(T().S(8), size * 0.5f), Rgba{1, 1, 1, 1});
        else
            Flat(ctx, gui, pos, ImVec2(size, size), T().glassDeep, 1.0f);
    }
    namespace
    {
        // Modern's frames are cut from the supplied mockup (tools/gen_modern_dock.py); a mockup pixel is this many
        // pixels at 1080p. Its 9-slices are 2m+1 wide, so the slice is read from the texture.
        constexpr float kMockup = 1080.0f / 756.0f;
        auto Modern(void) -> bool { return CurrentDockTheme() == DockTheme::Modern; }
        // The status bar texture (bar_frame.png): left cap | glass | gem | glass | right cap, in mockup pixels, and
        // its body (the bar without the gems' tips) rows.
        constexpr float kBarCap = 11, kBarFill = 2, kBarGem = 43, kBarW = 69, kBarTop = 4, kBarBody = 34, kBarH = 42;
        // The location ribbon (ribbon_frame.png): end scroll | glass | end scroll.
        constexpr float kRibbonCap = 16;
        // The gil pill (gil_pill.png): coin end | glass (2) | right end.
        constexpr float kGilCapL = 16, kGilCapR = 9;
        // The party tab (party_tab.png): end | glass (2) | end.
        constexpr float kTabCap = 16;
    } // namespace

    void RoundFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size)
    {
        UINT tw = 0, th = 0;
        if (IDirect3DTexture8* t = Tex(ctx, "minimap_frame_9slice", &tw, &th); t != nullptr)
        {
            const float src = Modern() ? static_cast<float>((tw - 1) / 2) : 11.0f;
            const float dst = Modern() ? T().S(src * kMockup) : T().S(11);
            ui::NineSlice(gui, t, tw, th, pos, size, src, std::min(dst, std::min(size.x, size.y) * 0.5f), Rgba{1, 1, 1, 1});
        }
    }
    auto BarFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> bool
    {
        if (!Modern() || size.x < 1 || size.y < 1)
            return false;
        IDirect3DTexture8* t = Tex(ctx, "bar_frame");
        if (t == nullptr)
            return false;
        // The texture's body fills the bar; the gems' tips stand out above and below it.
        const float k = size.y / kBarBody, y = std::floor(pos.y - kBarTop * k), h = kBarH * k;
        const float cap = kBarCap * k, gem = size.x >= (kBarCap * 2 + kBarGem) * k ? kBarGem * k : 0.0f;
        const float u = 1.0f / kBarW;
        const float gx = std::floor(pos.x + (size.x - gem) * 0.5f), right = pos.x + size.x;
        const Rgba white{1, 1, 1, 1};
        gui->PushClipRect(ImVec2(0, 0), gui->GetIO().DisplaySize, false);
        auto piece = [&](float x0, float x1, float u0, float u1) {
            if (x1 > x0)
                ui::ImageAt(gui, t, ImVec2(x0, y), ImVec2(x1 - x0, h), ImVec2(u0, 0), ImVec2(u1, 1), white, 1.0f);
        };
        piece(pos.x, pos.x + cap, 0, kBarCap * u);
        const float fillU0 = (kBarCap + 0.5f) * u, fillU1 = (kBarCap + kBarFill - 0.5f) * u;
        if (gem > 0)
        {
            piece(pos.x + cap, gx, fillU0, fillU1);
            piece(gx, gx + gem, (kBarCap + kBarFill) * u, (kBarCap + kBarFill + kBarGem) * u);
            piece(gx + gem, right - cap, fillU0, fillU1);
        }
        else
            piece(pos.x + cap, right - cap, fillU0, fillU1);
        piece(right - cap, right, 1.0f - kBarCap * u, 1.0f);
        gui->PopClipRect();
        return true;
    }
    namespace
    {
        // A supplied three-piece strip (left end | glass | right end) over pos/size: the ends keep their shape at the
        // strip's height (srcL / srcR texels wide, no wider than maxL / maxR), the glass between them stretches.
        // Returns the right end's drawn width.
        auto ThreeSlice(host::Gui* gui, IDirect3DTexture8* t, UINT tw, UINT th, const ImVec2& pos, const ImVec2& size, float srcL, float srcR, float maxL,
            float maxR) -> float
        {
            const float k = size.y / static_cast<float>(th), u = 1.0f / static_cast<float>(tw);
            const float capL = std::min(srcL * k, maxL), capR = std::min(srcR * k, maxR);
            const Rgba white{1, 1, 1, 1};
            ui::ImageAt(gui, t, pos, ImVec2(capL, size.y), ImVec2(0, 0), ImVec2(srcL * u, 1), white, 1.0f);
            ui::ImageAt(gui, t, ImVec2(pos.x + capL, pos.y), ImVec2(size.x - capL - capR, size.y), ImVec2((srcL + 0.5f) * u, 0),
                ImVec2((static_cast<float>(tw) - srcR - 0.5f) * u, 1), white, 1.0f);
            ui::ImageAt(gui, t, ImVec2(pos.x + size.x - capR, pos.y), ImVec2(capR, size.y), ImVec2(1.0f - srcR * u, 0), ImVec2(1, 1), white, 1.0f);
            return capR;
        }
    } // namespace

    auto RibbonFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> bool
    {
        if (!Modern() || size.x < 1 || size.y < 1)
            return false;
        UINT tw = 0, th = 0;
        IDirect3DTexture8* t = Tex(ctx, "ribbon_frame", &tw, &th);
        if (t == nullptr || th == 0)
            return false;
        gui->PushClipRect(ImVec2(0, 0), gui->GetIO().DisplaySize, false);
        ThreeSlice(gui, t, tw, th, pos, size, kRibbonCap, kRibbonCap, size.x * 0.5f, size.x * 0.5f);
        gui->PopClipRect();
        return true;
    }
    auto GilPill(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> float
    {
        if (!Modern() || size.x < 1 || size.y < 1)
            return 0.0f;
        UINT tw = 0, th = 0;
        IDirect3DTexture8* t = Tex(ctx, "gil_pill", &tw, &th);
        if (t == nullptr || th == 0 || tw <= kGilCapL + kGilCapR)
            return 0.0f;
        return ThreeSlice(gui, t, tw, th, pos, size, kGilCapL, kGilCapR, size.x * 0.5f, size.x * 0.25f);
    }
    auto PartyTab(Context& ctx, host::Gui* gui, float cx, float top, const char* text) -> bool
    {
        if (!Modern())
            return false;
        UINT tw = 0, th = 0;
        IDirect3DTexture8* t = Tex(ctx, "party_tab", &tw, &th);
        if (t == nullptr || th == 0 || tw <= 2 * kTabCap)
            return false;
        const float h = T().S(modern::tabH), cap = kTabCap * h / static_cast<float>(th);
        cfg::PushFont(gui, cfg::Font::SemiBold, std::floor(T().S(12)));
        const ImVec2 ts = gui->CalcTextSize(text);
        const float w = std::floor(ts.x + 2 * cap + T().S(4)), x = std::floor(cx - w * 0.5f);
        gui->PushClipRect(ImVec2(0, 0), gui->GetIO().DisplaySize, false);
        ThreeSlice(gui, t, tw, th, ImVec2(x, top), ImVec2(w, h), kTabCap, kTabCap, cap, cap);
        // The lettering sits in the tab's upper part (its lower rows are the frame's edge under it).
        TextCenter(gui, cx, std::floor(top + h * 0.40f - ts.y * 0.5f), T().ivory, text);
        gui->PopClipRect();
        cfg::PopFont(gui);
        return true;
    }
    auto CompassRose(Context& ctx, UINT* w, UINT* h) -> IDirect3DTexture8*
    {
        return Modern() ? Tex(ctx, "compass_rose", w, h) : nullptr;
    }
    void EdgeTab(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, bool left)
    {
        // Dock peek only. The baked tab is 20 px wide and the live tab is narrower, so stretch
        // the whole texture instead of nine-slicing (the centre column would collapse).
        const bool hi = ctx.layout.screenH / 1080.0f >= 1.5f;
        const char* name = left ? (hi ? "edge_tab_l@2x" : "edge_tab_l") : (hi ? "edge_tab_r@2x" : "edge_tab_r");
        IDirect3DTexture8* tex = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", name) : nullptr;
        if (tex == nullptr && hi && ctx.textures != nullptr)
            tex = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", left ? "edge_tab_l" : "edge_tab_r");
        if (tex != nullptr)
        {
            ui::ImageAt(gui, tex, pos, size, ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            return;
        }
        const Theme& t = T();
        RoundRect(gui, pos, size, t.glass, t.amber, size.x * 0.5f, 1.0f);
        if (ctx.white != nullptr)
        {
            const float pipX = left ? pos.x + size.x - 4.0f : pos.x + 2.0f;
            ui::ImageAt(gui, ctx.white, ImVec2(pipX, pos.y + size.y * 0.25f), ImVec2(2.0f, size.y * 0.5f), ImVec2(0, 0), ImVec2(1, 1), t.ember, 0.8f);
        }
    }
    void Text(host::Gui* gui, const ImVec2& pos, const Rgba& c, const char* s)
    {
        gui->SetCursorScreenPos(pos);
        gui->TextColored(ToVec4(c), "%s", s);
    }
    void TextRight(host::Gui* gui, float right, float y, const Rgba& c, const char* s)
    {
        Text(gui, ImVec2(right - gui->CalcTextSize(s).x, y), c, s);
    }
    void TextCenter(host::Gui* gui, float cx, float y, const Rgba& c, const char* s)
    {
        Text(gui, ImVec2(cx - gui->CalcTextSize(s).x * 0.5f, y), c, s);
    }

    void BuildDock(Context& ctx, std::vector<Quad>& out)
    {
        out.clear();
        const Layout& L = ctx.layout;
        const Theme& t  = T();
        if (L.dock.w <= 0 || L.dock.h <= 0)
            return;
        // Glass 9-slice over the dock rect.
        // Modern: the supplied dock frame (its slice read from the texture). Ember: the glass panel.
        UINT tw = 0, th = 0;
        IDirect3DTexture8* g = Modern() ? Tex(ctx, "dock_frame_9slice", &tw, &th) : nullptr;
        const bool supplied = g != nullptr && tw > 0;
        if (!supplied)
            g = Tex(ctx, "glass_panel_9slice", &tw, &th);
        // The dock, and in Modern the party's own frame (Layout::partyFrame), in the same frame art.
        auto frame = [&](const Rect& r) {
            if (r.w <= 0 || r.h <= 0)
                return;
            if (g == nullptr || tw == 0 || th == 0)
            {
                if (ctx.white != nullptr)
                    out.push_back({ctx.white, r.x, r.y, r.w, r.h, 0, 0, 1, 1, t.glass});
                return;
            }
            const float sm = supplied ? static_cast<float>((tw - 1) / 2) : 11.0f;
            const float dm = std::min(supplied ? t.S(sm * kMockup) : t.S(11), std::min(r.w, r.h) * 0.5f);
            const float us = sm / static_cast<float>(tw), vs = sm / static_cast<float>(th);
            const float xs[4] = {r.x, r.x + dm, r.x + r.w - dm, r.x + r.w};
            const float ys[4] = {r.y, r.y + dm, r.y + r.h - dm, r.y + r.h};
            const float us4[4] = {0, us, 1 - us, 1}, vs4[4] = {0, vs, 1 - vs, 1};
            for (int row = 0; row < 3; ++row)
                for (int c = 0; c < 3; ++c)
                    out.push_back({g, xs[c], ys[row], xs[c + 1] - xs[c], ys[row + 1] - ys[row], us4[c], vs4[row], us4[c + 1], vs4[row + 1], Rgba{1, 1, 1, 1}});
        };
        frame(L.dock);
        // Modern's party frame has its own art (party_frame_9slice.png, ornate corners); the dock's if it is missing.
        UINT pw = 0, ph = 0;
        if (IDirect3DTexture8* pf = L.partyFrame.w > 0 ? Tex(ctx, "party_frame_9slice", &pw, &ph) : nullptr; pf != nullptr && pw > 2)
            g = pf, tw = pw, th = ph;
        frame(L.partyFrame);
        // Dividers between the dock modules. The baked brass rule when it is installed.
        const float G = t.S(t.gap), y0 = L.chat.y + t.S(t.dividerInset), y1 = L.chat.y + L.chat.h - t.S(t.dividerInset);
        // With the party out of the dock (Modern), the DPS meter meets the equipment: no rule for the buff lane.
        std::vector<float> xs = {L.minimap.x - G * 0.5f, L.dps.x - G * 0.5f};
        if (L.partyFrame.w <= 0)
            xs.push_back(L.dps.x + L.dps.w + t.S(t.laneGapLeft) * 0.5f);
        xs.push_back(L.equip.x - G * 0.5f);
        IDirect3DTexture8* rule = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", "divider_v") : nullptr;
        if (rule != nullptr)
        {
            for (const float x : xs)
                out.push_back({rule, std::floor(x) - 0.5f, y0, 2.0f, std::max(0.0f, y1 - y0), 0, 0, 1, 1, Rgba{1, 1, 1, 0.85f}});
        }
        else if (ctx.white != nullptr)
        {
            constexpr int kSeg = 12;
            for (const float x : xs)
                for (int i = 0; i < kSeg; ++i)
                {
                    const float a = static_cast<float>(i) / kSeg, b = static_cast<float>(i + 1) / kSeg;
                    const float mid = (a + b) * 0.5f;
                    const float k   = 1.0f - std::abs(mid - 0.5f) * 2.0f; // 0 at the ends, 1 in the middle
                    Rgba c          = t.amber;
                    c.a             = t.dividerAlpha * k;
                    out.push_back({ctx.white, std::floor(x), y0 + (y1 - y0) * a, 1.0f, (y1 - y0) * (b - a), 0, 0, 1, 1, c});
                }
        }
    }
} // namespace farplaneui::ember

namespace farplaneui::ember::style {
namespace {

auto ToRgba(ImU32 c) -> Rgba
{
    return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
        static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f};
}

auto Chrome(Context& ctx, const char* name) -> IDirect3DTexture8*
{
    if (ctx.textures == nullptr || name == nullptr)
        return nullptr;
    return ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", name);
}

auto ChromeHi(Context& ctx, bool hi, const char* stem, const char* stemHi) -> IDirect3DTexture8*
{
    if (hi)
    {
        if (IDirect3DTexture8* tex = Chrome(ctx, stemHi); tex != nullptr)
            return tex;
    }
    return Chrome(ctx, stem);
}

void SliceV(host::Gui* gui, IDirect3DTexture8* tex, ImVec2 a, ImVec2 b, int texW, int texH, int cap)
{
    if (gui == nullptr || tex == nullptr || texW <= 0 || texH <= 0)
        return;
    a.x = std::floor(a.x);
    a.y = std::floor(a.y);
    b.x = std::floor(b.x);
    b.y = std::floor(b.y);
    const float w = b.x - a.x;
    const float h = b.y - a.y;
    if (w <= 0.0f || h <= 0.0f)
        return;
    float capD = std::floor(static_cast<float>(cap) * (w / static_cast<float>(texW)));
    if (capD < 1.0f)
        capD = 1.0f;
    if (capD * 2.0f > h)
        capD = std::floor(h * 0.5f);
    const float uCap = static_cast<float>(cap) / static_cast<float>(texH);
    const Rgba white{1.0f, 1.0f, 1.0f, 1.0f};
    ui::ImageAt(gui, tex, a, ImVec2(w, capD), ImVec2(0.0f, 0.0f), ImVec2(1.0f, uCap), white);
    if (h - 2.0f * capD > 0.0f)
        ui::ImageAt(gui, tex, ImVec2(a.x, a.y + capD), ImVec2(w, h - 2.0f * capD), ImVec2(0.0f, uCap), ImVec2(1.0f, 1.0f - uCap), white);
    ui::ImageAt(gui, tex, ImVec2(a.x, b.y - capD), ImVec2(w, capD), ImVec2(0.0f, 1.0f - uCap), ImVec2(1.0f, 1.0f), white);
}

} // namespace

void DrawEdgeTab(Context& ctx, host::Gui* gui, ImVec2 a, ImVec2 b, EdgeTabSide side, EdgeTabState state, bool collapsed)
{
    if (gui == nullptr)
        return;
    a.x = std::floor(a.x);
    a.y = std::floor(a.y);
    b.x = std::floor(b.x);
    b.y = std::floor(b.y);
    const bool left = side == EdgeTabSide::Left;
    const bool hi   = ctx.layout.screenH / 1080.0f >= 1.5f;
    const char* stem   = "pop_tab_r_idle";
    const char* stemHi = "pop_tab_r_idle@2x";
    if (left && state == EdgeTabState::Hover)
    {
        stem   = "pop_tab_l_hover";
        stemHi = "pop_tab_l_hover@2x";
    }
    else if (left && state == EdgeTabState::Pressed)
    {
        stem   = "pop_tab_l_pressed";
        stemHi = "pop_tab_l_pressed@2x";
    }
    else if (left)
    {
        stem   = "pop_tab_l_idle";
        stemHi = "pop_tab_l_idle@2x";
    }
    else if (state == EdgeTabState::Hover)
    {
        stem   = "pop_tab_r_hover";
        stemHi = "pop_tab_r_hover@2x";
    }
    else if (state == EdgeTabState::Pressed)
    {
        stem   = "pop_tab_r_pressed";
        stemHi = "pop_tab_r_pressed@2x";
    }
    if (IDirect3DTexture8* body = ChromeHi(ctx, hi, stem, stemHi); body != nullptr)
        SliceV(gui, body, a, b, 16, 56, EdgeTab::kSliceY);
    else
    {
        const Rgba fill = state == EdgeTabState::Pressed ? Hex(0x101322f5)
                          : state == EdgeTabState::Hover ? Hex(0x1e233cf2)
                                                         : T().glass;
        const ImU32 rimC = state == EdgeTabState::Pressed ? kEmber
                           : state == EdgeTabState::Hover ? Alloy(0.90f, 0.95f)
                                                          : Alloy(kRim.edgeTopT, kRim.edgeTopA);
        const float rad = std::floor((b.x - a.x) * 0.5f);
        RoundRect(gui, a, ImVec2(b.x - a.x, b.y - a.y), fill, ToRgba(rimC), rad, 1.0f);
    }

    const bool chevLeft = side == EdgeTabSide::Right ? !collapsed : collapsed;
    IDirect3DTexture8* chev = ChromeHi(ctx, hi, chevLeft ? "pop_tab_chev_l" : "pop_tab_chev_r", chevLeft ? "pop_tab_chev_l@2x" : "pop_tab_chev_r@2x");
    ImU32 tint = Alloy(0.78f);
    if (state == EdgeTabState::Hover)
        tint = Alloy(0.94f);
    if (state == EdgeTabState::Pressed)
        tint = kEmber;
    const float iw = std::floor((b.x - a.x) * (EdgeTab::kIcon / EdgeTab::kW));
    const float cx = std::floor((a.x + b.x - iw) * 0.5f);
    const float cy = std::floor((a.y + b.y - iw) * 0.5f);
    if (chev != nullptr && iw > 0.0f)
        ui::ImageAt(gui, chev, ImVec2(cx, cy), ImVec2(iw, iw), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ToRgba(tint));
}

} // namespace farplaneui::ember::style
