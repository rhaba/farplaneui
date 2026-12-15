/**
 * Farplane UI - Ember Dock theme (incoming/ember_dock: WIRING.md, theme_ember_dock.ini).
 *
 * One glass dock along the bottom holds chat | minimap | DPS (+ bag gauges) | party | equipment,
 * with faded dividers between them; the strip panels above it are glass too. The dock itself is
 * drawn by the mask's under-UI sprite pass (so it sits under every window); module contents draw
 * with the texture helpers here. Ashita's ImGui wrapper exposes no ImDrawList, so rounded shapes
 * are textures: glass 9-slice, pill track / white pill fill (tinted), equipment slots.
 * Textures: <Ashita>\resources\farplaneui\ember_dock\. Every helper falls back to flat quads.
 */
#pragma once

#include "module.hpp"
#include "mask.hpp"

namespace farplaneui::ember
{
    constexpr auto Hex(uint32_t rgba) -> Rgba
    {
        return Rgba{static_cast<float>((rgba >> 24) & 0xFF) / 255.0f, static_cast<float>((rgba >> 16) & 0xFF) / 255.0f,
            static_cast<float>((rgba >> 8) & 0xFF) / 255.0f, static_cast<float>(rgba & 0xFF) / 255.0f};
    }

    // theme_ember_dock.ini values, px at 1080p (scaled by screenH / 1080).
    struct Theme
    {
        // Unified Ember Glass. Amber is Ember Brass (Alloy ~0.78). MP bars stay aether; MP text uses a lighter face.
        Rgba glass{Hex(0x141729e0)}, glassDeep{Hex(0x0e1020eb)}, track{Hex(0x090b16eb)}, edge{Hex(0xe8c27ad9)}, edgeDim{Hex(0xc08a3e80)};
        Rgba ember{Hex(0xd9773aff)}, emberLow{Hex(0xa9471bff)}, amber{Hex(0xe8c27aff)}, ivory{Hex(0xffffffff)}, muted{Hex(0xb5a994ff)};
        Rgba dim{Hex(0x8c8270ff)}, mp{Hex(0x62c3c9ff)}, ok{Hex(0x7cc9a0ff)}, bad{Hex(0xe5533aff)}, timestamp{Hex(0xce966bff)};
        Rgba tabIdle{Hex(0x272e40b4)}, faintTrack{Hex(0xffffff19)}, rowSep{Hex(0xe6b47912)};
        float margin{10}, padding{12}, gap{16}, dividerInset{4}, dividerAlpha{90.0f / 255.0f}, radius{10};
        float chatW{700}, tabH{18}, tabPadX{9}, tabGap{6}, inputH{24};
        // v2 (buff lane): DPS narrowed, bag gauges stacked under it, six-row party.
        float dpsW{200}, dpsHeaderH{18}, dpsRowH{20};
        float invH{19}, invGap{10}, invStackGap{3}, warnAt{0.85f}, fullAt{1.0f};
        float partyW{410}, nameW{130}, hpH{14}, hpY{3}, mpTpY{20}, mpTpH{2.5f}, mpSplit{0.62f}, lowHp{0.30f}, buffSize{16}, buffGap{2};
        // Buff lane ([ember_dock.buffs])
        float laneGapLeft{16}, laneGapRight{10}, iconSize{18}, iconCompact{14}, iconGap{2}, overflowExtra{8};
        float timerH{2}, timerGap{2}, timerLowAt{0.15f}, expireAt{0.12f}, expireSec{10};
        int popupMaxCols{8};
        Rgba debuffFill{Hex(0x3a1218e6)}, debuffEdge{Hex(0xe5482fc8)}, buffFill{Hex(0x101324e6)}, buffEdge{Hex(0xe6b4793c)};
        Rgba expireGlow{Hex(0xffb34796)}, overflowFill{Hex(0xcf733ee6)}, overflowEdge{Hex(0xe6b479ff)}, overflowText{Hex(0x1a1020ff)};
        float cell{32}, cellGap{4}, gilH{20};
        float stripGap{8};  // unused by the top pills; PlaceTopPills rises 61 logical px above the dock
        float dockH{235};   // dock height incl. the bottom margin ([layout] dockSize; mockup 196)
        float scale{1.0f};
        auto S(float v) const -> float { return v * scale; }
    };
    auto T(void) -> Theme&;
    auto On(void) -> bool&; // [layout] emberDock

    // The dock's look ([layout] dockTheme): Ember, or Modern (#44). Same layout and sizes; colours, metal and
    // textures differ. A theme's art lives in its own folder; the texture cache redirects ember_dock\ there, so
    // Ember's art stands in for any piece a theme lacks.
    enum class DockTheme : uint8_t { Ember, Modern };
    auto CurrentDockTheme(void) -> DockTheme;
    void UseDockTheme(DockTheme theme); // the colours of T() and style:: follow; T()'s sizes are kept
    auto DockThemeName(DockTheme theme) -> const char*;              // "ember", "modern"
    auto DockThemeFolder(DockTheme theme) -> const char*;            // "modern_dock\\"; "" for Ember (no redirect)
    auto ParseDockTheme(const std::string& name, DockTheme& out) -> bool; // case-insensitive
    constexpr int kDockThemes = 2;

    // A colour the player can set, or leave to its default.
    struct ColourSetting
    {
        bool custom{false};
        Rgba colour{};
    };
    // HUD text colours ([layout] text_<theme>_<role>), kept per theme. Text defaults to the FFXI client's white;
    // secondary text and hints to the theme's own. UseDockTheme applies the current theme's.
    enum class TextRole : uint8_t { Text, Secondary, Hint };
    constexpr int kTextRoles = 3;
    auto TextSetting(DockTheme theme, TextRole role) -> ColourSetting&;
    auto TextDefault(DockTheme theme, TextRole role) -> Rgba;
    auto TextRoleName(TextRole role) -> const char*; // "text", "secondary", "hint"

    auto FromU32(ImU32 c) -> Rgba; // a style:: palette colour as Rgba

    auto Tex(Context& ctx, const char* name, UINT* w = nullptr, UINT* h = nullptr) -> IDirect3DTexture8*;

    // Inside an ImGui window (absolute screen positions).
    void Glass(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float alpha = 1.0f);
    void Pill(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& tint, float alpha = 1.0f); // solid, tinted
    void Track(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float alpha = 1.0f);                 // dark + dim edge
    // Pill bar: track (dark, or `faint` = thin white track, or none) and a fill never narrower than its height.
    enum class TrackKind : uint8_t { Dark, Faint, None };
    void Bar(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float frac, const Rgba& fill, TrackKind track = TrackKind::Dark,
        float alpha = 1.0f);
    void Slot(Context& ctx, host::Gui* gui, const ImVec2& pos, float size, bool filled);
    // Rounded rectangle with an optional border (ImGui frame, so any radius / colour).
    void RoundRect(host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& fill, const Rgba& edge, float radius, float border);
    // Rounded frame over a square (minimap): glass-coloured outside corners + edge line.
    void RoundFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size);
    // Modern's frames, cut from the supplied mockup. Each draws past the current window's clip and returns false
    // (drawing nothing) in Ember or when the art is missing, so the caller draws its own.
    // The status bar frame (Target, Resting, XP): `pos`/`size` is the bar's body; its gems stand out above and below.
    auto BarFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> bool;
    // The location ribbon under the compass.
    auto RibbonFrame(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> bool;
    // The modern UI mockup's party frame, in 1080p px (T().S): 323 wide and only as tall as its rows (38 px each, a
    // member per row, growing upward); the rows start under the "PARTY (n/6)" tab, which rises above the frame.
    namespace modern
    {
        constexpr float partyW = 323, rowH = 38, rowTop = 14, rowBottom = 10, tabH = 27, tabRise = 10;
        // The Target / Resting / XP row starts this far into the dock, clear of the compass and its ribbon; to fit
        // beside the party frame its bars narrow to no less than this share of their width.
        constexpr float statusRowStart = 380, statusRowMinFit = 0.5f;
        // The mockup's party bars: each a darker body under a lighter top.
        struct BarFill
        {
            Rgba lo, hi;
        };
        constexpr BarFill hpFill{Hex(0xE05A32ff), Hex(0xF37346ff)}, mpFill{Hex(0x2573C6ff), Hex(0x3E92FFff)}, tpFill{Hex(0x209590ff), Hex(0x35C4BDff)};
    }
    // Modern: the supplied "PARTY (n/6)" tab, centred on cx with its top at top, the text drawn on it. False in Ember.
    auto PartyTab(Context& ctx, host::Gui* gui, float cx, float top, const char* text) -> bool;
    // Modern: the supplied gil pill (its coin at the left end) over pos/size. Returns the right end's width, the
    // amount's right padding; 0 (nothing drawn) in Ember or without the art.
    auto GilPill(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size) -> float;
    // Modern's compass rose (its drawn letters cleared), or nullptr.
    auto CompassRose(Context& ctx, UINT* w, UINT* h) -> IDirect3DTexture8*;
    // Dock peek tab (edge_tab_l / edge_tab_r). Pop-out panels use style::DrawEdgeTab.
    void EdgeTab(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, bool left);
    void Text(host::Gui* gui, const ImVec2& pos, const Rgba& c, const char* s);
    void TextRight(host::Gui* gui, float right, float y, const Rgba& c, const char* s);
    void TextCenter(host::Gui* gui, float cx, float y, const Rgba& c, const char* s);

    // The dock, as sprite quads for the mask's under-UI pass.
    using Quad = SpriteQuad;
    void BuildDock(Context& ctx, std::vector<Quad>& out);
} // namespace farplaneui::ember
