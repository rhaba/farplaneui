// Edge rail: one shared strip per screen side. Panels register a slot. They do not place their own tabs.
// Layout and input follow ember_dock/RAIL_FIX.md. Drawing goes through IGuiManager. Ashita does not
// export ImDrawList methods, so this file does not call them.
#pragma once

#include "ember_style.h"
#include "module.hpp"

#include <functional>
#include <string>
#include <vector>

namespace farplaneui::ember::rail {

enum class Side    { Left, Right };
enum class Density { Auto, Full, Compact, Mini };
enum class Icon    { Loot = 0, Tracker, Quests, Dps, Craft, Generic, More, Count_ };
enum class BadgeKind { None, Count, CountUrgent, Dot, DotUrgent };

namespace metric {
constexpr float kTabW       = 16.f;
constexpr float kFullH      = 56.f, kFullGap    = 6.f;
constexpr float kCompactH   = 40.f, kCompactGap = 4.f;
constexpr float kMiniH      = 28.f, kMiniGap    = 3.f;
constexpr float kTopLeft    = 64.f;
constexpr float kTopRight   = 150.f;
constexpr float kBottomGap  = 24.f;
constexpr float kOverlap    = 1.f;
constexpr float kPanelPad   = 8.f;
constexpr float kIcon       = 14.f, kChev = 10.f;
constexpr float kBadgeW     = 14.f, kBadgeH = 12.f, kDot = 6.f;
constexpr float kFlyoutGap  = 6.f,  kFlyoutPad = 12.f;
constexpr float kFlyoutH    = 40.f;
constexpr float kMenuRowH   = 24.f, kMenuW = 168.f;
constexpr float kDwell      = 0.12f;
constexpr float kOpenDur    = 0.25f;
constexpr float kEvictDur   = 0.15f;
constexpr float kHoverDur   = 0.15f;
constexpr float kAttention  = 4.8f;
// Large tabs (rail.tabs=large, the default since 2026-12-05): the design board's bigger tab, drawn in code
// (glass + brass edge, ember when open) instead of stretching the 16 px textures.
constexpr float kTabWLarge     = 24.f;
constexpr float kFullHLarge    = 64.f, kCompactHLarge = 46.f, kMiniHLarge = 32.f;
constexpr float kIconLarge     = 18.f, kChevLarge = 12.f;
constexpr float kBadgeWLarge   = 18.f, kBadgeHLarge = 15.f, kDotLarge = 8.f;
constexpr float kTabRadiusLarge = 9.f;
}

struct PanelDef {
    std::string id;
    std::string label;
    Side        side  = Side::Right;
    int         order = 0;
    Icon        icon  = Icon::Generic;
    float       width = 360.f;
};

struct Badge {
    BadgeKind kind  = BadgeKind::None;
    int       count = 0;
};

struct Frame {
    float  screenW = 1920.f, screenH = 1080.f, scale = 1.f, dt = 0.016f;
    float  dockTopY = 0.f;
    ImVec2 mouse{-1.f, -1.f};
    bool   mouseDown = false;
    bool   mouseClicked = false;
    bool   inputBlocked = false;
};

struct RectPx {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Contains(ImVec2 p) const { return p.x >= x0 && p.x < x1 && p.y >= y0 && p.y < y1; }
};

struct Placement {
    bool   known   = false;
    bool   visible = false;
    float  e       = 0.f;
    ImVec2 a{0, 0}, b{0, 0};
    ImVec2 clipA{0, 0}, clipB{0, 0};
    float  topY = 0.f, maxH = 0.f, minH = 0.f;
    Side   side = Side::Right;
};

// The part of a sliding panel that is on screen and does not cover the rail.
struct PanelSlide {
    bool  visible = false;
    float e = 0.f;
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    float winX = 0.f, winY = 0.f, winW = 0.f, winH = 0.f;
};

class Manager {
public:
    void Register(const PanelDef& def);
    void LoadConfig(const std::function<const char*(const char* key)>& get);
    void SaveConfig(const std::function<void(const char* key, const std::string& value)>& set) const;

    void SetBadge(const std::string& id, Badge b);
    void SetSubtitle(const std::string& id, const std::string& s);
    void SetWidth(const std::string& id, float logical);   // clamped 220 .. 900 logical px
    auto Width(const std::string& id) const -> float;      // 0 if unknown
    void SetShown(const std::string& id, bool shown);
    void Update(const Frame& f);
    auto GetPlacement(const std::string& id, float contentHeightPx) const -> Placement;
    void Draw(::farplaneui::Context& ctx, IGuiManager* gui);
    auto WantsMouse() const -> bool;

    auto IsOpen(const std::string& id) const -> bool;
    auto Openness(const std::string& id) const -> float;
    void Open(const std::string& id);
    void Close(const std::string& id);
    void Toggle(const std::string& id);
    void CloseAll();
    auto AutoOpen(const std::string& id) -> bool;
    void Attention(const std::string& id);
    // Most recently opened panel that is still open, or "" if none. Esc closes this one.
    auto NewestOpen() const -> std::string;
    // Keyboard: open the next (or previous) panel whose feature is on, in rail order; past the end closes them.
    // Returns the panel now open, or "" if none.
    auto Cycle(bool forward) -> std::string;

    // Edit mode: drag a tab to reorder it, or drop it within 64 logical px of the other edge to move it across.
    void SetTabEdit(bool on);
    auto TabEdit() const -> bool { return tabEdit_; }
    auto TabDragging() const -> bool { return tabDragging_; }
    void CancelTabDrag();
    auto ConsumeTabDragStarted() -> bool;
    auto ConsumeTabMoved() -> bool;
    auto MoveTo(const std::string& id, Side side, int insertAt) -> bool;
    auto StripRect(Side s) const -> RectPx { return strip_[static_cast<int>(s)]; }

    auto TooltipAnchor(ImVec2 mouse, ImVec2* outPivot, ImVec2 offset = ImVec2(14.f, 18.f)) const -> ImVec2;
    auto ClampTooltip(ImVec2 pos, ImVec2 size) const -> ImVec2;
    auto TooltipSafeRect() const -> RectPx;

    auto Command(const std::string& args) -> std::string;
    // First call remembers which panels are open. Later calls write only the open keys that changed.
    void PersistOpen(IAshitaCore* core, const char* alias);

private:
    struct Entry {
        PanelDef def, defaults;
        Badge  badge;
        std::string sub;
        bool   open = false;
        bool   enabled = true;
        float  t = 0.f, e = 0.f, closeDur = metric::kOpenDur;
        float  hover = 0.f, dwell = 0.f, attention = 0.f;
        bool   shown = false;
        RectPx tab;
        int    reg = 0;
        unsigned openSeq = 0;
    };
    std::vector<Entry> v_;
    Frame     f_;
    Density   setting_ = Density::Auto;
    bool      labels_ = true, autoOpen_ = true;
    bool      largeTabs_ = true; // rail.tabs large|classic
    auto TabW() const -> float { return largeTabs_ ? metric::kTabWLarge : metric::kTabW; }
    void DrawLargeBody(IGuiManager* gui, ImVec2 a, ImVec2 b, bool leftRail, bool open, bool hov, bool pressed) const;
    bool      installed_ = false;
    float     top_[2] = { metric::kTopLeft, metric::kTopRight };
    Density   dens_[2] = { Density::Full, Density::Full };
    RectPx    strip_[2];
    RectPx    more_[2];
    int       moreCount_[2] = { 0, 0 };
    bool      moreOpen_[2] = { false, false };
    bool      moreHover_[2] = { false, false };
    std::vector<int> hidden_[2];
    int       hoverIdx_ = -1;
    unsigned  seq_ = 0;
    bool      tabEdit_ = false;
    int       tabDragIdx_ = -1;
    bool      tabDragging_ = false, tabDragStarted_ = false, tabMoved_ = false;
    ImVec2    tabDragOrigin_{0, 0};
    Side      tabDropSide_ = Side::Left;
    int       tabDropAt_ = 0;
    float     tabDropY_ = 0.f;
    void      ComputeTabDrop(ImVec2 m);
    void      DrawTabDrag(::farplaneui::Context& ctx, IGuiManager* gui) const;
    void      Renumber(Side s);
    bool      openSnapPrimed_ = false;
    std::vector<std::pair<std::string, bool>> openSnap_;

    auto Find(const std::string& id) -> Entry*;
    auto Find(const std::string& id) const -> const Entry*;
    auto OnSide(Side s) const -> std::vector<int>;
    void LayoutSide(Side s);
    auto MenuRect(int si) const -> RectPx;
    auto RailTopPx(Side s) const -> float;
    auto RailBottomPx() const -> float;
    void EvictOthers(Side s, const Entry* keep);
    void DrawTab(::farplaneui::Context& ctx, IGuiManager* gui, const Entry& v, Side s, Density d) const;
    void DrawMoreTab(::farplaneui::Context& ctx, IGuiManager* gui, int si) const;
    void DrawFlyout(::farplaneui::Context& ctx, IGuiManager* gui, const Entry& v, float alpha) const;
    void DrawMenu(::farplaneui::Context& ctx, IGuiManager* gui, int si) const;
};

auto Get() -> Manager&;
void Install();
void LoadIni(IConfigurationManager* cfg, const char* alias);
void SaveIni(IConfigurationManager* cfg, const char* alias);
// One ini key: Ashita's in-memory value, plus one profile write. Does not call cfg->Save.
// flush false leaves the profile cache dirty so several keys can share one FlushIni.
void WriteKey(IAshitaCore* core, const char* alias, const char* section, const char* key, const char* value, bool flush = true);
void FlushIni(IAshitaCore* core);
// Diff rail open flags after this frame's clicks and write the keys that changed.
void PersistOpen(IAshitaCore* core, const char* alias);
void Begin(const ::farplaneui::Context& ctx, IGuiManager* gui);
void Paint(::farplaneui::Context& ctx, IGuiManager* gui);
void Tip(IGuiManager* gui, const char* fmt, ...);
auto SlideOf(const std::string& id, float contentH) -> PanelSlide;

} // namespace farplaneui::ember::rail
