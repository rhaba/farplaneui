// usability/src/ember_edit.h
// Item 3: /fpui edit — unlock, drag and resize every panel, 8 px grid + snap, outlines with names, Done / Reset / Undo.
// Mockups: usability/mockups/edit_mode.png, edit_mode_ingame.png.  Generator: usability/tools/gen_edit.py
//
//   Layout  = the persistent part (position, size, per-panel scale, collapsed) of every registered panel.
//             Owned by the plugin, saved by ember_session (per character) and snapshotted by ember_profiles.
//   Editor  = the edit-mode overlay. Only exists while edit mode is on; everything else reads Layout.
//
// Rail panels (loot, dps, tracker, quests, craft) stay owned by rail::Manager: in edit mode their WIDTH can be
// dragged (inner edge), and their tabs can be dragged to reorder (or dropped on the other edge to change side).
// Dock modules (DockSlot) swap places
// when dropped on each other and resize through the divider between them.
#pragma once

#include "ember_usab_common.h"
#include "ember_rail.h"

#include <deque>

namespace farplaneui::ember::usab::edit {

enum Flags : uint32_t {
    kMove      = 1u << 0,
    kResizeW   = 1u << 1,
    kResizeH   = 1u << 2,
    kResize    = kResizeW | kResizeH,
    kDockSlot  = 1u << 3,   // lives inside the dock band: drop on another slot = swap, width via dividers
    kRailPanel = 1u << 4,   // rail::Manager places it; edit mode only changes width
    kNoScale   = 1u << 5,   // per-panel scale not offered (e.g. the dock band itself)
};

struct PanelSpec {
    std::string id;           // "chat", "party", "target", "xp", "zone", "clock", "alerts", or a rail id
    std::string label;        // "PARTY" (chip text, caps)
    UIcon       icon  = UIcon::Layers;
    RectL       def;          // default rect, logical px at 1080p (from the current hard-coded layout)
    float       minW = 40.f, minH = 16.f, maxW = 4000.f, maxH = 4000.f;
    uint32_t    flags = kMove | kResize;
    int         dockIndex = -1;   // kDockSlot: left-to-right order in the dock band
};

struct Placement {
    RectL r;                  // logical px at 1080p (before the panel scale)
    float scale = 1.f;        // per-panel scale (0.75 .. 1.5), multiplies Input::scale and access::UiScale()
    bool  collapsed = false;  // panels that can collapse to their header store it here (item 8 restores it)
    int   dockIndex = -1;
};

class Layout {
public:
    void Register(const PanelSpec& s);                 // call once per panel, before Load
    const PanelSpec* Spec(const std::string& id) const;
    const std::vector<PanelSpec>& Specs() const { return specs_; }

    Placement&       Get(const std::string& id);       // creates from the default if missing
    const Placement* Find(const std::string& id) const;
    // Pixel rect a panel draws into this frame: logical rect * (screen scale * global ui scale), floored.
    // Panels that keep their own size (rail panels) only use the position.
    // Position scales with the screen only; size also scales with the panel scale and the global UI scale
    // (sizeMul = access::UiScale()), so a bigger UI grows panels in place instead of pushing them off screen.
    ImVec2 PxMin(const std::string& id, float pxPerLogical) const;
    ImVec2 PxMax(const std::string& id, float pxPerLogical, float sizeMul = 1.f) const;
    float  PanelScale(const std::string& id) const;

    void SetCollapsed(const std::string& id, bool c) { Get(id).collapsed = c; dirty_ = true; }
    bool Collapsed(const std::string& id) const { auto p = Find(id); return p && p->collapsed; }

    void Reset(const std::string& id);                 // back to PanelSpec::def
    void ResetAll();

    // Keys: layout.<id>.x / .y / .w / .h / .scale / .collapsed / .dock
    void Save(const Setter& set) const;
    void Load(const Getter& get);

    bool dirty_ = false;                               // set on any change; ember_session saves 1 s later
private:
    std::vector<PanelSpec> specs_;
    std::map<std::string, Placement> p_;
};

struct Settings {
    float grid      = 8.f;     // logical px
    int   major     = 8;       // major grid line every N cells (64 px)
    float snapDist  = 6.f;     // logical px
    bool  showGrid  = true;
    bool  snap      = true;
    float dim       = 0.30f;   // veil over the game while editing
    float resetArm  = 3.f;     // seconds the "Reset all?" confirm stays armed
    int   undoDepth = 20;
};

class Editor {
public:
    Editor(Layout& layout, rail::Manager* rail) : L_(layout), rail_(rail) {}

    void SetRail(rail::Manager* r) { rail_ = r; }
    bool Active() const { return on_; }
    void Begin();                                      // snapshot for Undo / Cancel
    void Done();                                       // keep changes, mark Layout dirty, leave edit mode
    void Cancel();                                     // restore the snapshot taken by Begin
    bool OnEsc();                                      // true = consumed (cancels a drag first, else Done)

    // Per frame while Active(): input first, draw last (above every panel, below alert banners / help).
    void Update(const Input& in);
    void Draw(Pen* dl, const Input& in);
    bool WantsMouse() const { return on_; }            // edit mode owns the mouse (the game keeps the keyboard)

    // /fpui edit [on|off|toggle|done|cancel|reset [id|all]|undo|grid <px>|grid on|off|snap on|off|scale <id> <x>]
    std::string Command(const std::string& args, bool* changed = nullptr);

    void SaveSettings(const Setter& set) const;        // [ember_dock.edit] grid, major, snap, snapDist, showGrid, dim
    void LoadSettings(const Getter& get);

    Settings settings;
    std::function<void()> onOpenDisplay;               // toolbar "Display"  -> access::Panel
    std::function<void()> onOpenLayouts;               // toolbar "Layouts"  -> profiles popover
    std::function<void()> onDone;                      // after Done (session saves)
    std::function<bool(const std::string& id, ImVec2& a, ImVec2& b)> railRect;   // current pixel rect of an open rail panel

private:
    enum class Hit { None, Body, N, S, E, W, NE, NW, SE, SW, Divider };
    struct Guide { bool vertical = true; float pos = 0.f; std::string label; };
    struct Btn { ImVec2 a, b; int id = 0; };

    Layout&        L_;
    rail::Manager* rail_ = nullptr;
    bool           on_ = false;
    Kv             begin_;                             // snapshot at Begin()
    std::deque<Kv> undo_;
    std::string    hover_, sel_;
    Hit            hit_ = Hit::None, dragHit_ = Hit::None;
    bool           dragging_ = false;
    ImVec2         dragStart_{0, 0};
    RectL          startRect_;
    std::vector<Guide> guides_;
    std::vector<Btn>   btns_;
    double         resetArmedUntil_ = 0.0;
    float          pxPerL_ = 1.f, screenWL_ = 1920.f, screenHL_ = 1080.f;
    std::string    railDrag_;                          // rail panel whose inner edge is being dragged (width)
    bool           railLeft_ = false;
    float          railStartW_ = 0.f;
    void           SnapAll(Kv& out) const;             // layout + rail side/order/width/open (undo / cancel)
    void           RestoreAll(const Kv& in);

    void   PushUndo();
    void   Undo();
    Hit    HitTest(const RectL& r, ImVec2 mouseL, float tolL) const;
    RectL  ApplySnap(const std::string& id, RectL r, bool moving, bool freeHand);
    void   Nudge(const Input& in);
    void   DrawToolbar(Pen* dl, const Input& in);
    void   DrawPanelFrame(Pen* dl, const PanelSpec& s, const Placement& p, int state, const Input& in);
    void   ToolbarClick(int id, const Input& in);
};

} // namespace farplaneui::ember::usab::edit
