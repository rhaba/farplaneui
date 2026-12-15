// usability/src/ember_usability.cpp — see ember_usability.h
#include "ember_usability.h"

#include <cctype>

namespace farplaneui::ember::usab {

Usability::Usability()
    : profiles([this](Kv& k) { CaptureLayout(k); }, [this](const Kv& k) { ApplyLayout(k); }) {}

void Usability::RegisterDefaultPanels() {
    using namespace edit;
    // Defaults = today's hard-coded 1080p positions (measured from the 1440p capture / (4/3)). VERIFY against the
    // dock code: replace each with the value the module currently computes, so "Reset" means "as it is now".
    layout.Register({ "chat",     "CHAT",       UIcon::Tell,     { 20, 889, 683, 170 }, 300, 100, 1200, 600, kMove | kResize | kDockSlot, 0 });
    layout.Register({ "minimap",  "MINIMAP",    UIcon::Zone,     { 718, 890, 168, 167 }, 120, 120, 400, 400, kMove | kResize | kDockSlot, 1 });
    layout.Register({ "dock_dmg", "DMG (DOCK)", UIcon::Sword,    { 890, 889, 220, 169 }, 160, 100, 600, 400, kMove | kResizeW | kDockSlot, 2 });
    layout.Register({ "party",    "PARTY",      UIcon::User,     { 1114, 889, 623, 169 }, 360, 169, 1200, 400, kMove | kResizeW | kDockSlot, 3 });   // minH keeps 6 rows (PARTY_FIX)
    layout.Register({ "gear",     "EQUIPMENT",  UIcon::Layers,   { 1747, 889, 164, 170 }, 140, 140, 300, 300, kMove | kDockSlot, 4 });
    // Stock 1080p rect. PlaceTopPills keeps the centered row while the saved rect still matches this.
    layout.Register({ "target",   "TARGET",     UIcon::Pin,      { 243, 784, 575, 46 }, 320, 36, 900, 80, kMove | kResizeW });
    // Player cast bar under the character. 800,653 is the top-left of a 320x40 bar centred on 1920x1080.
    // Stock 1080p rect. The live default is derived from the pill row; this value means "not moved".
    layout.Register({ "castbar",  "CAST BAR",   UIcon::Sword,    { 800, 653, 320, 40 }, 160, 40, 640, 40, kMove | kResizeW });
    layout.Register({ "alerts",   "ALERT BANNER", UIcon::Bell,   { 700, 96, 520, 48 }, 360, 40, 560, 56, kMove | kNoScale });
    // rail pop-outs: width only (rail::Manager places them)
    layout.Register({ "loot",    "TREASURE POOL", UIcon::Loot,   { 0, 0, 360, 0 }, 220, 0, 900, 4000, kRailPanel });
    layout.Register({ "dps",     "DPS METER",     UIcon::Sword,  { 0, 0, 420, 0 }, 220, 0, 900, 4000, kRailPanel });
    layout.Register({ "tracker", "TRACKER",       UIcon::Pin,    { 0, 0, 450, 0 }, 220, 0, 900, 4000, kRailPanel });
    layout.Register({ "quests",  "QUESTS",        UIcon::Flag,   { 0, 0, 300, 0 }, 220, 0, 900, 4000, kRailPanel });
    layout.Register({ "craft",   "CRAFT GUIDE",   UIcon::Bookmark, { 0, 0, 440, 0 }, 220, 0, 900, 4000, kRailPanel });
    for (auto& s : layout.Specs()) layout.Get(s.id);
}

void Usability::Init(rail::Manager* rail, std::function<bool(const std::string&, ImVec2&, ImVec2&)> railRect) {
    rail_ = rail; railRect_ = std::move(railRect);
    editor.SetRail(rail_);
    editor.railRect = railRect_;
    editor.onOpenDisplay = [this] { display.Toggle(); };
    editor.onOpenLayouts = [this] { profiles.popover = !profiles.popover; };
    editor.onDone        = [this] { memory.MarkDirty(now_); };
    profiles.onLoaded    = [this](const std::string& n, size_t panels) {
        std::string up = n; for (auto& c : up) c = (char)std::toupper((unsigned char)c);
        alerts.Push(alerts::Cat::Craft, "LAYOUT  .  " + up, std::to_string(panels) + " panels placed  .  /fpui layout undo", "layout");   // Normal priority toast
        memory.MarkDirty(now_);
        SaveProfiles();       // auto-switch / popover loads change "active"
    };
    memory.capture = [this](Kv& k) { CaptureSession(k); };
    memory.apply   = [this](const Kv& k) { ApplySession(k); };

    // Esc order (lower = first). Rail panels last, newest first.
    esc.Add("popover:layouts", 10, [this] { return profiles.popover; },  [this] { return profiles.OnEsc(); });
    esc.Add("card:display",    10, [this] { return display.Open(); },    [this] { return display.OnEsc(); });
    esc.Add("help",            20, [this] { return helpOverlay.Active(); }, [this] { return helpOverlay.OnEsc(); });
    esc.Add("tour",            20, [this] { return tour.Active(); },     [this] { return tour.OnEsc(); });
    esc.Add("edit",            30, [this] { return editor.Active(); },   [this] { return editor.OnEsc(); });
    esc.Add("alert",           40, [this] { return alerts.settings.escDismiss && alerts.Showing(); }, [this] { return alerts.Dismiss(); });
    esc.Add("rail",            50, [this] { return rail_ && !rail_->NewestOpen().empty(); },
                                   [this] { if (!rail_) return false; const std::string id = rail_->NewestOpen(); if (id.empty()) return false; rail_->Close(id); return true; });

    // Tour steps (tour_help.png). Targets are live rects; a hidden target skips its step.
    using A = help::Step::Anchor;
    tour.steps = {
        { "WELCOME TO FARPLANEUI", "Five quick tips, about 30 seconds. Skip any time; /fpui tour shows it again.", A::None, nullptr },
        { "THE EDGE RAIL", "Your pop-outs live on the screen edges. Click a tab to slide its panel out. One panel per side; a second one swaps in.", A::Right,
          [this](ImVec2& a, ImVec2& b) { if (!rail_) return false; auto r = rail_->StripRect(rail::Side::Left); if (r.y1 <= r.y0) return false; a = ImVec2(r.x0, r.y0); b = ImVec2(r.x1, r.y1); return true; } },
        { "MOVE ANYTHING", "/fpui edit unlocks every panel: drag, resize, snap to the grid. Done saves it for this character.", A::Above,
          [this](ImVec2& a, ImVec2& b) { a = layout.PxMin("party", lastScale_); b = layout.PxMax("party", lastScale_, access::UiScale()); return b.x > a.x; } },
        { "ALERTS AND LAYOUTS", "Important events show here. Save layouts like party or crafting and switch with /fpui layout <name>.", A::Below,
          [this](ImVec2& a, ImVec2& b) { a = layout.PxMin("alerts", lastScale_); b = layout.PxMax("alerts", lastScale_); return true; } },
        { "ALL COMMANDS", "/fpui help opens the cheat sheet. Esc closes the top panel first, then the game menu.", A::None, nullptr },
    };
}

void Usability::CaptureLayout(Kv& out) const {
    layout.Save(KvSetter(out));
    if (rail_) rail_->SaveConfig([&out](const char* k, const std::string& v) { const std::string s = k; if (s.rfind("rail.", 0) != 0) out[s] = v; });   // per-panel keys only
}
namespace {
// The target was still 575 screen px wide at 1440p when edit mode saved it.
// Dividing that screen rect by 4/3 stored 390, 826, 432x46. That is the old bar, not a chosen spot.
// Put it back on the row. A drag after this still saves.
void DropBakedTarget(edit::Layout& layout) {
    const edit::Placement* p = layout.Find("target");
    if (p == nullptr)
        return;
    auto closeTo = [](float a, float b) { const float d = a - b; return (d < 0.f ? -d : d) < 1.f; };
    if (closeTo(p->r.x, 390.f) && closeTo(p->r.y, 826.f) && closeTo(p->r.w, 432.f) && closeTo(p->r.h, 46.f))
        layout.Reset("target");
}
} // namespace

void Usability::ApplyLayout(const Kv& in) {
    layout.Load(KvGetter(in));
    if (rail_) rail_->LoadConfig(KvGetter(in));
    DropBakedTarget(layout);
    layout.dirty_ = true;
}
void Usability::CaptureSession(Kv& out) const {
    CaptureLayout(out);
    out["layout.active"] = profiles.Active();
    out["tour_done"] = tour.done ? "1" : "0";
    access::Save(KvSetter(out));                   // palette, shapes, uiScale, textScale (per character)
}
void Usability::ApplySession(const Kv& in) {
    ApplyLayout(in);
    access::Load(KvGetter(displayDefaults_));      // start from the global display defaults
    access::Load(KvGetter(in));                    // overlay this character's display.* if present
    access::ClearDirty();
    auto t = in.find("tour_done"); tour.done = (t != in.end() && t->second == "1");  // missing = first load for this character
}

std::string Usability::ProfilesPath() const {
    const auto& c = memory.Char();
    return c.Valid() ? memory.baseDir + c.Folder() + "\\layouts.ini" : std::string();
}
bool Usability::LoadProfiles() {
    const std::string p = ProfilesPath(); if (p.empty()) return false;
    Kv kv; if (!session::ReadKv(p, kv)) return false;
    std::vector<std::string> keys; keys.reserve(kv.size());
    for (auto& e : kv) keys.push_back(e.first);
    profiles.LoadFile(KvGetter(kv), keys);
    return true;
}
bool Usability::SaveProfiles() const {
    const std::string p = ProfilesPath(); if (p.empty()) return false;
    Kv kv; profiles.SaveFile(KvSetter(kv));
    session::EnsureDir(memory.baseDir + memory.Char().Folder());
    return session::WriteKv(p, kv, "# FarplaneUI layouts for this character (/fpui layout). Safe to edit while logged out.");
}

void Usability::OnLogin(const session::CharKey& c, double now) {
    memory.OnLogin(c, now);
    LoadProfiles();
    if (autoTour && !tour.done) tour.Start();
}

void Usability::Update(const Input& in) {
    now_ = in.now; lastScale_ = in.scale;
    esc.Update(in.now);
    if (editor.Active()) editor.Update(in);
    tour.Update(in);
    alerts.Update(in);
    if (layout.dirty_) { layout.dirty_ = false; memory.MarkDirty(in.now); }
    if (access::Dirty()) { access::ClearDirty(); memory.MarkDirty(in.now); }
    memory.Update(in.now);
}
void Usability::Draw(Pen* dl, const Input& in) {
    editor.Draw(dl, in);                       // above panels and the rail
    alerts.Draw(dl, in);                       // banners above edit mode, so the anchor can be seen while moving it
    display.Draw(dl, in, layout);
    profiles.DrawPopover(dl, in);
    tour.Draw(dl, in);
    helpOverlay.Draw(dl, in);                  // topmost
}
bool Usability::WantsMouse(const Input& in) const {
    return editor.WantsMouse() || helpOverlay.WantsMouse(in) || tour.WantsMouse(in) || display.WantsMouse(in) || profiles.WantsMouse(in) || alerts.WantsMouse(in);
}

bool Usability::Handles(const std::string& s) {
    static const char* subs[] = { "edit", "layout", "layouts", "palette", "scale", "font", "display", "alerts", "alert", "help", "tour", "esc", "session" };
    for (auto* x : subs) if (s == x) return true;
    return false;
}
std::vector<std::string> Usability::Command(const std::string& sub0, const std::string& args, const profiles::Context& ctx, bool* globalChanged) {
    const std::string sub = Lower(sub0); std::vector<std::string> out;
    auto one = [&](const std::string& s) { if (!s.empty()) out.push_back(s); };
    auto touch = [&] { if (globalChanged != nullptr) *globalChanged = true; };
    if (sub == "edit")                          { bool ch = false; one(editor.Command(args, &ch)); if (ch) touch(); }
    else if (sub == "layout" || sub == "layouts") { one(profiles.Command(args, ctx)); SaveProfiles(); }
    else if (sub == "palette")                  { one(access::CommandPalette(args)); memory.MarkDirty(now_); }
    else if (sub == "scale")                    { one(access::CommandScale(args, layout)); memory.MarkDirty(now_); }
    else if (sub == "font")                     { one(access::CommandFont(args)); memory.MarkDirty(now_); }
    else if (sub == "display")                  { display.Toggle(); one(display.Open() ? "display: open" : "display: closed"); }
    else if (sub == "alerts" || sub == "alert") { bool ch = false; one(alerts.Command(args, now_, &ch)); if (ch) touch(); }
    else if (sub == "help")                     out = help::CommandHelp(helpOverlay, args);
    else if (sub == "tour")                     one(help::CommandTour(tour, args));
    else if (sub == "esc") {
        const auto a = Split(Lower(args)); bool b;
        if (a.empty()) { if (!esc.Handle()) one("esc: nothing of ours is open"); }
        else if (a[0] == "list") one(esc.Describe());
        else if (ParseOnOff(a[0], b)) { esc.enabled = b; touch(); one(std::string("esc: ") + (b ? "on" : "off (Esc goes straight to the game)")); }
        else one("usage: /fpui esc [list|on|off]");
    }
    else if (sub == "session")                  { bool ch = false; one(memory.Command(args, &ch)); if (ch) touch(); }
    // Layout / display changes are saved by the session debounce; alert / edit / esc settings stay global.
    return out;
}

void Usability::SaveGlobal(const Setter& set) const {
    editor.SaveSettings(set); alerts.Save(set);
    // Write the stored global display defaults, not the live per-character values.
    for (const auto& kv : displayDefaults_) set(kv.first.c_str(), kv.second);
    if (displayDefaults_.empty()) access::Save(set);   // first run, before LoadGlobal
    set("esc.enabled", esc.enabled ? "1" : "0");
    set("session.enabled", memory.enabled ? "1" : "0");
    set("help.autoTour", autoTour ? "1" : "0");
}
void Usability::LoadGlobal(const Getter& get) {
    editor.LoadSettings(get); access::Load(get); alerts.Load(get); bool b;
    displayDefaults_.clear(); access::Save(KvSetter(displayDefaults_)); access::ClearDirty();
    if (const char* v = get("esc.enabled"))     if (ParseOnOff(v, b)) esc.enabled = b;
    if (const char* v = get("session.enabled")) if (ParseOnOff(v, b)) memory.enabled = b;
    if (const char* v = get("help.autoTour"))   if (ParseOnOff(v, b)) autoTour = b;
}

} // namespace farplaneui::ember::usab
