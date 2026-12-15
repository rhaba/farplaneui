// Edge rail manager. Layout matches RAIL_FIX.md. Tabs are drawn with IGuiManager
// (ui::ImageAt / NineSlice / ember::RoundRect). ImDrawList methods are not exported by Ashita.
#include "ember_rail.h"
#include "ember.hpp"
#include "panelkeys.hpp"
#include "iniwriter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <sstream>

namespace farplaneui::ember::rail {

using namespace farplaneui::ember::style;

namespace {

inline float Fl(float v) { return std::floor(v); }
inline int SideIdx(Side s) { return static_cast<int>(s); }
inline const char* SideName(Side s) { return s == Side::Left ? "left" : "right"; }

const char* DensityName(Density d)
{
    switch (d)
    {
    case Density::Full: return "full";
    case Density::Compact: return "compact";
    case Density::Mini: return "mini";
    default: return "auto";
    }
}
bool ParseDensity(const std::string& s, Density& out)
{
    if (s == "auto") { out = Density::Auto; return true; }
    if (s == "full") { out = Density::Full; return true; }
    if (s == "compact") { out = Density::Compact; return true; }
    if (s == "mini") { out = Density::Mini; return true; }
    return false;
}
bool ParseBool(const std::string& s, bool& out)
{
    if (s == "1" || s == "on" || s == "true" || s == "yes") { out = true; return true; }
    if (s == "0" || s == "off" || s == "false" || s == "no") { out = false; return true; }
    return false;
}
bool ParseSide(const std::string& s, Side& out)
{
    if (s == "left") { out = Side::Left; return true; }
    if (s == "right") { out = Side::Right; return true; }
    return false;
}
std::vector<std::string> Split(const std::string& s)
{
    std::vector<std::string> out;
    std::istringstream is(s);
    std::string w;
    while (is >> w)
        out.push_back(w);
    return out;
}
struct Pitch { float h, gap; };
Pitch PitchOf(Density d, bool large)
{
    switch (d)
    {
    case Density::Compact: return { large ? metric::kCompactHLarge : metric::kCompactH, metric::kCompactGap };
    case Density::Mini: return { large ? metric::kMiniHLarge : metric::kMiniH, metric::kMiniGap };
    default: return { large ? metric::kFullHLarge : metric::kFullH, metric::kFullGap };
    }
}

auto ToRgba(ImU32 c) -> Rgba
{
    return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
        static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f};
}

auto RailTex(const Context& ctx, const char* stem) -> IDirect3DTexture8*
{
    if (ctx.textures == nullptr || stem == nullptr)
        return nullptr;
    const bool hi = ctx.layout.screenH / 1080.0f >= 1.5f;
    if (hi)
    {
        std::string at2 = std::string(stem) + "@2x";
        if (IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\rail\\", at2.c_str()))
            return tex;
    }
    return ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\rail\\", stem);
}
auto ChromeTex(const Context& ctx, const char* stem) -> IDirect3DTexture8*
{
    if (ctx.textures == nullptr || stem == nullptr)
        return nullptr;
    const bool hi = ctx.layout.screenH / 1080.0f >= 1.5f;
    if (hi)
    {
        std::string at2 = std::string(stem) + "@2x";
        if (IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", at2.c_str()))
            return tex;
    }
    return ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\chrome\\", stem);
}

void SliceV(IGuiManager* gui, IDirect3DTexture8* tex, ImVec2 a, ImVec2 b, int texW, int texH, int cap)
{
    if (gui == nullptr || tex == nullptr || texW <= 0 || texH <= 0)
        return;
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
    const Rgba white{1, 1, 1, 1};
    ui::ImageAt(gui, tex, a, ImVec2(w, capD), ImVec2(0, 0), ImVec2(1, uCap), white);
    if (h - 2.0f * capD > 0.0f)
        ui::ImageAt(gui, tex, ImVec2(a.x, a.y + capD), ImVec2(w, h - 2.0f * capD), ImVec2(0, uCap), ImVec2(1, 1.0f - uCap), white);
    ui::ImageAt(gui, tex, ImVec2(a.x, b.y - capD), ImVec2(w, capD), ImVec2(0, 1.0f - uCap), ImVec2(1, 1), white);
}

const char* IconStem(Icon icon)
{
    switch (icon)
    {
    case Icon::Loot: return "rail_icon_loot";
    case Icon::Tracker: return "rail_icon_tracker";
    case Icon::Quests: return "rail_icon_quests";
    case Icon::Dps: return "rail_icon_dps";
    case Icon::Craft: return "rail_icon_craft";
    case Icon::More: return "rail_icon_more";
    default: return "rail_icon_generic";
    }
}

ImGuiWindowFlags TabFlags(bool capture)
{
    ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (!capture)
        f |= ImGuiWindowFlags_NoInputs;
    return f;
}

bool BeginBox(IGuiManager* gui, const char* id, float x, float y, float w, float h, bool capture)
{
    if (gui == nullptr || w <= 0.0f || h <= 0.0f)
        return false;
    gui->SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    gui->SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool open = gui->Begin(id, nullptr, TabFlags(capture));
    if (!open)
    {
        gui->End();
        gui->PopStyleVar();
    }
    return open;
}
void EndBox(IGuiManager* gui)
{
    gui->Dummy(ImVec2(0, 0));
    gui->End();
    gui->PopStyleVar();
}

} // namespace

Manager& Get()
{
    static Manager g;
    return g;
}

void Install()
{
    Manager& m = Get();
    if (m.IsOpen("__installed__"))
        return;
    // The sentinel is not a panel. Register is idempotent via the installed flag below.
    static bool once = false;
    if (once)
        return;
    once = true;
    m.Register({"loot", "TREASURE POOL", Side::Left, 0, Icon::Loot, 360.f});
    m.Register({"dps", "DPS METER", Side::Left, 1, Icon::Dps, 456.f});
    m.Register({"tracker", "TRACKER", Side::Right, 0, Icon::Tracker, 368.f});
    m.Register({"quests", "QUESTS", Side::Right, 1, Icon::Quests, 300.f});
    m.Register({"craft", "CRAFT GUIDE", Side::Right, 2, Icon::Craft, 440.f});
}

void LoadIni(IConfigurationManager* cfg, const char* alias)
{
    if (cfg == nullptr || alias == nullptr)
        return;
    Install();
    Get().LoadConfig([&](const char* key) -> const char* {
        if (key == nullptr)
            return nullptr;
        const char* v = cfg->GetString(alias, "ember_dock.rail", key);
        return (v != nullptr && v[0] != '\0') ? v : nullptr;
    });
}

void SaveIni(IConfigurationManager* cfg, const char* alias)
{
    if (cfg == nullptr || alias == nullptr)
        return;
    Install();
    Get().SaveConfig([&](const char* key, const std::string& value) {
        if (key != nullptr)
            cfg->SetValue(alias, "ember_dock.rail", key, value.c_str());
    });
}

void WriteKey(IAshitaCore* core, const char* alias, const char* section, const char* key, const char* value, bool flush)
{
    if (core == nullptr || section == nullptr || section[0] == '\0' || key == nullptr || key[0] == '\0' || value == nullptr)
        return;
    if (auto* cfg = core->GetConfigurationManager(); cfg != nullptr && alias != nullptr && alias[0] != '\0')
        cfg->SetValue(alias, section, key, value);
    // To the file off the render thread, with everything else (iniwriter.hpp). WritePrivateProfileString here
    // rewrote the file on the render thread for each key.
    (void)flush;
    SharedIniWriter().Queue({{section, key, value}});
}

void FlushIni(IAshitaCore* core)
{
    (void)core; // IniWriter writes queued keys as soon as it can; nothing to flush
}

void PersistOpen(IAshitaCore* core, const char* alias)
{
    if (core == nullptr || alias == nullptr)
        return;
    Install();
    Get().PersistOpen(core, alias);
}

void Manager::PersistOpen(IAshitaCore* core, const char* alias)
{
    std::vector<std::pair<std::string, bool>> now;
    now.reserve(v_.size());
    for (const auto& e : v_)
        now.emplace_back(e.def.id, e.open);
    if (!openSnapPrimed_)
    {
        openSnap_       = std::move(now);
        openSnapPrimed_ = true;
        return;
    }
    for (const auto& [id, open] : now)
    {
        bool prev  = false;
        bool found = false;
        for (const auto& snap : openSnap_)
        {
            if (snap.first != id)
                continue;
            prev  = snap.second;
            found = true;
            break;
        }
        if (found && prev == open)
            continue;
        const std::string key = id + ".open";
        WriteKey(core, alias, "ember_dock.rail", key.c_str(), open ? "1" : "0");
    }
    openSnap_ = std::move(now);
}

void Begin(const Context& ctx, IGuiManager* gui)
{
    Install();
    if (gui == nullptr)
        return;
    const ImGuiIO& io = gui->GetIO();
    Frame f;
    f.screenW = ctx.layout.screenW > 1.0f ? ctx.layout.screenW : 1920.0f;
    f.screenH = ctx.layout.screenH > 1.0f ? ctx.layout.screenH : 1080.0f;
    f.scale = f.screenH / 1080.0f;
    f.dt = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
    f.dockTopY = ctx.layout.dock.w > 0.0f ? ctx.layout.dock.y : 0.0f;
    f.mouse = io.MousePos;
    f.mouseDown = io.MouseDown[0];
    f.mouseClicked = io.MouseClicked[0];
    f.inputBlocked = ctx.settingsOpen || io.WantTextInput;
    Get().Update(f);
}

void Paint(Context& ctx, IGuiManager* gui)
{
    if (gui == nullptr)
        return;
    Get().Draw(ctx, gui);
    if (Get().WantsMouse())
        gui->SetNextFrameWantCaptureMouse(true);
}

void Tip(IGuiManager* gui, const char* fmt, ...)
{
    if (gui == nullptr || fmt == nullptr)
        return;
    char buf[768]{};
    va_list ap;
    va_start(ap, fmt);
    ::vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    ImVec2 pivot(0, 0);
    const ImVec2 pos = Get().TooltipAnchor(gui->GetIO().MousePos, &pivot);
    gui->SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    if (!gui->BeginTooltip())
        return;
    gui->TextUnformatted(buf);
    gui->EndTooltip();
}

auto SlideOf(const std::string& id, float contentH) -> PanelSlide
{
    PanelSlide s;
    const Placement p = Get().GetPlacement(id, contentH);
    if (!p.known || !p.visible)
        return s;
    const float x1 = std::min(p.b.x, p.clipB.x);
    const float y1 = std::min(p.b.y, p.clipB.y);
    s.x = p.a.x;
    s.y = p.a.y;
    s.w = p.b.x - p.a.x;
    s.h = p.b.y - p.a.y;
    s.winX = std::max(p.a.x, p.clipA.x);
    s.winY = std::max(p.a.y, p.clipA.y);
    s.winW = x1 - s.winX;
    s.winH = y1 - s.winY;
    s.e = p.e;
    s.visible = s.w > 0.0f && s.h > 0.0f && s.winW > 0.0f && s.winH > 0.0f;
    return s;
}

void Manager::Register(const PanelDef& def)
{
    if (Find(def.id) != nullptr)
        return;
    Entry e;
    e.def = def;
    e.defaults = def;
    e.reg = static_cast<int>(v_.size());
    v_.push_back(e);
}
Manager::Entry* Manager::Find(const std::string& id)
{
    for (auto& e : v_)
        if (e.def.id == id)
            return &e;
    return nullptr;
}
const Manager::Entry* Manager::Find(const std::string& id) const
{
    for (const auto& e : v_)
        if (e.def.id == id)
            return &e;
    return nullptr;
}
std::vector<int> Manager::OnSide(Side s) const
{
    std::vector<int> idx;
    for (int i = 0; i < static_cast<int>(v_.size()); ++i)
        if (v_[static_cast<size_t>(i)].def.side == s)
            idx.push_back(i);
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
        if (v_[static_cast<size_t>(a)].def.order != v_[static_cast<size_t>(b)].def.order)
            return v_[static_cast<size_t>(a)].def.order < v_[static_cast<size_t>(b)].def.order;
        return v_[static_cast<size_t>(a)].reg < v_[static_cast<size_t>(b)].reg;
    });
    return idx;
}
void Manager::SetBadge(const std::string& id, Badge b) { if (Entry* e = Find(id)) e->badge = b; }
void Manager::SetSubtitle(const std::string& id, const std::string& s) { if (Entry* e = Find(id)) e->sub = s; }
void Manager::SetWidth(const std::string& id, float logical)
{
    if (Entry* e = Find(id))
        e->def.width = logical < 220.0f ? 220.0f : (logical > 900.0f ? 900.0f : logical);
}
float Manager::Width(const std::string& id) const
{
    const Entry* e = Find(id);
    return e != nullptr ? e->def.width : 0.0f;
}
void Manager::SetShown(const std::string& id, bool shown) { if (Entry* e = Find(id)) e->enabled = shown; }

void Manager::EvictOthers(Side s, const Entry* keep)
{
    for (auto& e : v_)
    {
        if (&e == keep || e.def.side != s || !e.open)
            continue;
        e.open = false;
        e.closeDur = metric::kEvictDur;
    }
}
void Manager::Open(const std::string& id)
{
    Entry* e = Find(id);
    if (e == nullptr)
        return;
    EvictOthers(e->def.side, e);
    if (!e->open)
        e->openSeq = ++seq_;
    e->open = true;
    e->closeDur = metric::kOpenDur;
}
void Manager::Close(const std::string& id)
{
    Entry* e = Find(id);
    if (e == nullptr)
        return;
    e->open = false;
    e->closeDur = metric::kOpenDur;
}
void Manager::Toggle(const std::string& id)
{
    Entry* e = Find(id);
    if (e == nullptr)
        return;
    if (e->open)
        Close(id);
    else
        Open(id);
}
void Manager::CloseAll()
{
    for (auto& e : v_)
    {
        e.open = false;
        e.closeDur = metric::kOpenDur;
    }
}
bool Manager::IsOpen(const std::string& id) const
{
    const Entry* e = Find(id);
    return e != nullptr && e->open;
}
float Manager::Openness(const std::string& id) const
{
    const Entry* e = Find(id);
    return e != nullptr ? e->e : 0.0f;
}
void Manager::Attention(const std::string& id)
{
    if (Entry* e = Find(id))
        e->attention = metric::kAttention;
}
bool Manager::AutoOpen(const std::string& id)
{
    Entry* e = Find(id);
    if (e == nullptr)
        return false;
    if (e->open)
        return true;
    bool busy = false;
    for (const auto& o : v_)
        if (&o != e && o.def.side == e->def.side && o.open)
            busy = true;
    if (!autoOpen_ || busy)
    {
        Attention(id);
        return false;
    }
    Open(id);
    return true;
}

float Manager::RailTopPx(Side s) const { return Fl(top_[SideIdx(s)] * f_.scale); }
float Manager::RailBottomPx() const
{
    const float base = f_.dockTopY > 0.0f ? f_.dockTopY : f_.screenH;
    return Fl(base - metric::kBottomGap * f_.scale);
}

void Manager::LayoutSide(Side s)
{
    const int si = SideIdx(s);
    const float sc = f_.scale;
    const float railW = Fl(TabW() * sc);
    std::vector<int> idx;
    for (int i : OnSide(s))
        if (v_[static_cast<size_t>(i)].enabled)
            idx.push_back(i);
    const int n = static_cast<int>(idx.size());
    hidden_[si].clear();
    moreCount_[si] = 0;
    more_[si] = RectPx{};
    strip_[si] = RectPx{};
    for (int i : idx)
        v_[static_cast<size_t>(i)].shown = false;
    if (n == 0)
        return;

    const float top = RailTopPx(s);
    const float bottom = RailBottomPx();
    const float H = bottom - top;

    Density order3[3] = { Density::Full, Density::Compact, Density::Mini };
    int start = 0;
    if (setting_ == Density::Compact)
        start = 1;
    else if (setting_ == Density::Mini)
        start = 2;
    Density d = Density::Mini;
    bool fits = false;
    for (int k = start; k < 3; ++k)
    {
        const Pitch pitch = PitchOf(order3[k], largeTabs_);
        const float hp = Fl(pitch.h * sc);
        const float gp = Fl(pitch.gap * sc);
        if (n * hp + (n - 1) * gp <= H)
        {
            d = order3[k];
            fits = true;
            break;
        }
    }
    dens_[si] = d;
    const Pitch pitch = PitchOf(d, largeTabs_);
    const float hp = Fl(pitch.h * sc);
    const float gp = Fl(pitch.gap * sc);

    std::vector<int> order = idx;
    int vis = n;
    if (!fits)
    {
        int cap = static_cast<int>(std::floor((H + gp) / (hp + gp)));
        vis = std::max(0, cap - 1);
        if (vis < n && vis > 0)
        {
            for (int pos = vis; pos < n; ++pos)
            {
                if (v_[static_cast<size_t>(order[static_cast<size_t>(pos)])].open)
                {
                    const int moved = order[static_cast<size_t>(pos)];
                    order.erase(order.begin() + pos);
                    order.insert(order.begin() + (vis - 1), moved);
                    break;
                }
            }
        }
    }
    const float x0 = (s == Side::Left) ? 0.0f : f_.screenW - railW;
    for (int pos = 0; pos < n; ++pos)
    {
        Entry& e = v_[static_cast<size_t>(order[static_cast<size_t>(pos)])];
        if (pos < vis)
        {
            const float y = top + pos * (hp + gp);
            e.shown = true;
            e.tab = RectPx{ x0, y, x0 + railW, y + hp };
        }
        else
            hidden_[si].push_back(order[static_cast<size_t>(pos)]);
    }
    if (!hidden_[si].empty())
    {
        const float y = top + vis * (hp + gp);
        more_[si] = RectPx{ x0, y, x0 + railW, y + hp };
        moreCount_[si] = static_cast<int>(hidden_[si].size());
    }
    const int slots = vis + (hidden_[si].empty() ? 0 : 1);
    strip_[si] = RectPx{ x0, top, x0 + railW, top + slots * hp + std::max(0, slots - 1) * gp };
}

RectPx Manager::MenuRect(int si) const
{
    const float sc = f_.scale;
    const float w = Fl(metric::kMenuW * sc);
    const float rowH = Fl(metric::kMenuRowH * sc);
    const float h = rowH * static_cast<float>(hidden_[si].size()) + Fl(8.0f * sc);
    const float gap = Fl(metric::kFlyoutGap * sc);
    const RectPx& m = more_[si];
    const float x1 = (si == static_cast<int>(Side::Right)) ? m.x0 - gap : m.x1 + gap + w;
    const float x0 = x1 - w;
    float y0 = m.y0;
    const float lim = RailBottomPx();
    if (y0 + h > lim)
        y0 = std::max(Fl(8.0f * sc), m.y1 - h);
    if (y0 + h > f_.screenH)
        y0 = f_.screenH - h;
    return RectPx{ x0, y0, x0 + w, y0 + h };
}

void Manager::Update(const Frame& f)
{
    f_ = f;
    if (f_.scale <= 0.0f)
        f_.scale = 1.0f;
    const float dt = std::min(std::max(f_.dt, 0.0f), 0.1f);
    LayoutSide(Side::Left);
    LayoutSide(Side::Right);

    // Tab edit still receives the mouse when chat or the settings window would otherwise block the rail.
    const bool blocked = f_.inputBlocked && !tabEdit_;
    hoverIdx_ = -1;
    moreHover_[0] = moreHover_[1] = false;
    if (!blocked)
    {
        for (int i = 0; i < static_cast<int>(v_.size()); ++i)
            if (v_[static_cast<size_t>(i)].shown && v_[static_cast<size_t>(i)].tab.Contains(f_.mouse))
                hoverIdx_ = i;
        for (int si = 0; si < 2; ++si)
            if (moreCount_[si] > 0 && more_[si].Contains(f_.mouse))
                moreHover_[si] = true;
    }
    if (tabEdit_)
    {
        if (tabDragIdx_ < 0 && f_.mouseClicked && hoverIdx_ >= 0)
        {
            tabDragIdx_ = hoverIdx_;
            tabDragging_ = false;
            tabDragOrigin_ = f_.mouse;
            tabDragStarted_ = true;
            moreOpen_[0] = moreOpen_[1] = false;
        }
        if (tabDragIdx_ >= 0)
        {
            const float dx = f_.mouse.x - tabDragOrigin_.x;
            const float dy = f_.mouse.y - tabDragOrigin_.y;
            if (!tabDragging_ && (dx * dx + dy * dy) >= 36.0f)
                tabDragging_ = true;
            if (tabDragging_)
                ComputeTabDrop(f_.mouse);
            if (!f_.mouseDown)
            {
                if (tabDragging_)
                {
                    const int i = tabDragIdx_;
                    if (i >= 0 && i < static_cast<int>(v_.size()))
                        MoveTo(v_[static_cast<size_t>(i)].def.id, tabDropSide_, tabDropAt_);
                }
                else if (tabDragIdx_ >= 0 && tabDragIdx_ < static_cast<int>(v_.size()))
                    Toggle(v_[static_cast<size_t>(tabDragIdx_)].def.id);
                tabDragIdx_ = -1;
                tabDragging_ = false;
            }
        }
    }
    else if (!blocked && f_.mouseClicked)
    {
        bool handled = false;
        if (hoverIdx_ >= 0)
        {
            Toggle(v_[static_cast<size_t>(hoverIdx_)].def.id);
            handled = true;
            moreOpen_[0] = moreOpen_[1] = false;
        }
        else
        {
            for (int si = 0; si < 2; ++si)
            {
                if (moreHover_[si])
                {
                    moreOpen_[si] = !moreOpen_[si];
                    handled = true;
                    continue;
                }
                if (!moreOpen_[si])
                    continue;
                const RectPx menu = MenuRect(si);
                if (menu.Contains(f_.mouse))
                {
                    const float rowH = Fl(metric::kMenuRowH * f_.scale);
                    const int row = static_cast<int>(std::floor((f_.mouse.y - menu.y0 - Fl(4.0f * f_.scale)) / rowH));
                    if (row >= 0 && row < static_cast<int>(hidden_[si].size()))
                        Open(v_[static_cast<size_t>(hidden_[si][static_cast<size_t>(row)])].def.id);
                    moreOpen_[si] = false;
                    handled = true;
                }
            }
        }
        if (!handled)
            moreOpen_[0] = moreOpen_[1] = false;
    }

    for (auto& e : v_)
    {
        const float dir = e.open ? 1.0f : -1.0f;
        const float dur = e.open ? metric::kOpenDur : e.closeDur;
        e.t = std::min(1.0f, std::max(0.0f, e.t + dir * dt / std::max(0.01f, dur)));
        e.e = e.open ? EaseOutCubic(e.t) : e.t * e.t * e.t;
        const bool hot = hoverIdx_ >= 0 && &v_[static_cast<size_t>(hoverIdx_)] == &e;
        e.hover = Approach(e.hover, hot ? 1.0f : 0.0f, dt / metric::kHoverDur);
        e.dwell = hot ? e.dwell + dt : 0.0f;
        if (e.attention > 0.0f)
            e.attention = std::max(0.0f, e.attention - dt);
    }
}

Placement Manager::GetPlacement(const std::string& id, float contentH) const
{
    Placement p;
    const Entry* e = Find(id);
    if (e == nullptr)
        return p;
    const float s = f_.scale > 0.0f ? f_.scale : 1.0f;
    const float W = Fl(e->def.width * s);
    const float railW = Fl(TabW() * s);
    const float ov = Fl(metric::kOverlap * s);
    p.known = true;
    p.side = e->def.side;
    p.e = e->e;
    p.visible = e->e > 0.0f;
    p.topY = RailTopPx(e->def.side);
    p.maxH = RailBottomPx() - p.topY;
    const float slotBottom = e->shown ? e->tab.y1 : p.topY;
    p.minH = std::min(p.maxH, (slotBottom - p.topY) + Fl(metric::kPanelPad * s));
    const float h = std::min(p.maxH, std::max(p.minH, contentH));
    const float off = (1.0f - e->e) * (W + railW);
    if (e->def.side == Side::Right)
    {
        const float bx = f_.screenW - railW + ov + off;
        p.a = ImVec2(Fl(bx - W), p.topY);
        p.b = ImVec2(Fl(bx), p.topY + h);
        p.clipA = ImVec2(0.0f, 0.0f);
        p.clipB = ImVec2(f_.screenW - railW + ov, f_.screenH);
    }
    else
    {
        const float ax = railW - ov - off;
        p.a = ImVec2(Fl(ax), p.topY);
        p.b = ImVec2(Fl(ax + W), p.topY + h);
        p.clipA = ImVec2(railW - ov, 0.0f);
        p.clipB = ImVec2(f_.screenW, f_.screenH);
    }
    return p;
}

bool Manager::WantsMouse() const
{
    if (tabDragging_ || tabDragIdx_ >= 0)
        return true;
    if (f_.inputBlocked && !tabEdit_)
        return false;
    if (hoverIdx_ >= 0 || moreHover_[0] || moreHover_[1])
        return true;
    for (int si = 0; si < 2; ++si)
        if (moreOpen_[si] && MenuRect(si).Contains(f_.mouse))
            return true;
    return false;
}

RectPx Manager::TooltipSafeRect() const
{
    const float pad = Fl(4.0f * f_.scale);
    RectPx r{ 0.0f, 0.0f, f_.screenW, f_.screenH };
    if (strip_[0].x1 > strip_[0].x0)
        r.x0 = strip_[0].x1 + pad;
    if (strip_[1].x1 > strip_[1].x0)
        r.x1 = strip_[1].x0 - pad;
    return r;
}
ImVec2 Manager::TooltipAnchor(ImVec2 mouse, ImVec2* outPivot, ImVec2 off) const
{
    const RectPx safe = TooltipSafeRect();
    const float s = f_.scale > 0.0f ? f_.scale : 1.0f;
    if (mouse.x > f_.screenW * 0.5f)
    {
        if (outPivot != nullptr)
            *outPivot = ImVec2(1.0f, 0.0f);
        return ImVec2(std::min(mouse.x - off.x * s, safe.x1), mouse.y + off.y * s);
    }
    if (outPivot != nullptr)
        *outPivot = ImVec2(0.0f, 0.0f);
    return ImVec2(std::max(mouse.x + off.x * s, safe.x0), mouse.y + off.y * s);
}
ImVec2 Manager::ClampTooltip(ImVec2 pos, ImVec2 size) const
{
    const RectPx safe = TooltipSafeRect();
    if (pos.x + size.x > safe.x1)
        pos.x = safe.x1 - size.x;
    if (pos.x < safe.x0)
        pos.x = safe.x0;
    if (pos.y + size.y > f_.screenH)
        pos.y = f_.screenH - size.y;
    if (pos.y < 0.0f)
        pos.y = 0.0f;
    return pos;
}

void Manager::DrawTab(Context& ctx, IGuiManager* gui, const Entry& v, Side s, Density d) const
{
    const float sc = f_.scale;
    auto S = [&](float x) { return Fl(x * sc); };
    const RectPx& r = v.tab;
    const float wpx = r.x1 - r.x0;
    const float hpx = r.y1 - r.y0;
    const bool leftRail = s == Side::Left;
    const bool hov = hoverIdx_ >= 0 && &v_[static_cast<size_t>(hoverIdx_)] == &v;
    const bool pressed = hov && f_.mouseDown;
    char id[48]{};
    ::sprintf_s(id, "##fpui_rail_%s", v.def.id.c_str());
    if (!BeginBox(gui, id, r.x0, r.y0, wpx, hpx, true))
        return;
    gui->SetCursorScreenPos(ImVec2(r.x0, r.y0));
    gui->InvisibleButton("##hit", ImVec2(wpx, hpx));

    const ImVec2 a(r.x0, r.y0);
    const ImVec2 b(r.x1, r.y1);
    if (v.attention > 0.0f)
    {
        const float ph = std::fmod(metric::kAttention - v.attention, motion::pulse) / motion::pulse;
        const float wave = ph < 0.5f ? ph * 2.0f : 2.0f - ph * 2.0f;
        Rgba glow = ember::T().ember;
        glow.a = 0.25f + 0.6f * EaseInOutSine(wave);
        ember::RoundRect(gui, a, ImVec2(wpx, hpx), Rgba{0, 0, 0, 0}, glow, S(8.0f), 2.0f);
    }
    if (largeTabs_)
        DrawLargeBody(gui, a, b, leftRail, v.open, hov, pressed);
    else if (v.open)
    {
        const char* stem = leftRail ? (hov ? "rail_open_left_hover" : "rail_open_left_idle")
                                    : (hov ? "rail_open_right_hover" : "rail_open_right_idle");
        if (IDirect3DTexture8* body = RailTex(ctx, stem))
            SliceV(gui, body, a, b, 16, 56, 10);
        else
            ember::RoundRect(gui, a, ImVec2(wpx, hpx), ember::T().glass, ember::T().ember, S(8.0f), 1.0f);
    }
    else
    {
        const bool bodyLeft = !leftRail;
        const char* stem = "pop_tab_r_idle";
        if (bodyLeft && pressed)
            stem = "pop_tab_l_pressed";
        else if (bodyLeft && hov)
            stem = "pop_tab_l_hover";
        else if (bodyLeft)
            stem = "pop_tab_l_idle";
        else if (pressed)
            stem = "pop_tab_r_pressed";
        else if (hov)
            stem = "pop_tab_r_hover";
        if (IDirect3DTexture8* body = ChromeTex(ctx, stem))
            SliceV(gui, body, a, b, 16, 56, 10);
        else
            ember::RoundRect(gui, a, ImVec2(wpx, hpx), ember::T().glass, ember::T().edge, S(8.0f), 1.0f);
    }

    const bool L = largeTabs_;
    const float iconPx = S(L ? metric::kIconLarge : metric::kIcon);
    const float chevPx = S(L ? metric::kChevLarge : metric::kChev);
    const float badgeW = S(L ? metric::kBadgeWLarge : metric::kBadgeW);
    const float badgeH = S(L ? metric::kBadgeHLarge : metric::kBadgeH);
    const float dotPx = S(L ? metric::kDotLarge : metric::kDot);
    const bool countKind = v.badge.kind == BadgeKind::Count || v.badge.kind == BadgeKind::CountUrgent;
    const bool urgent = v.badge.kind == BadgeKind::CountUrgent || v.badge.kind == BadgeKind::DotUrgent;
    const bool hasCount = countKind && v.badge.count > 0 && d == Density::Full;
    const bool hasDot = v.badge.kind == BadgeKind::Dot || v.badge.kind == BadgeKind::DotUrgent || (countKind && v.badge.count > 0 && d != Density::Full);
    const bool showChev = d != Density::Mini;
    const float gap = hasCount ? S(3.0f) : S(d == Density::Full ? 4.0f : 3.0f);
    float block = iconPx;
    if (hasCount)
        block += gap + badgeH;
    if (showChev)
        block += gap + chevPx;
    float y = r.y0 + Fl((hpx - block) * 0.5f);
    const float ix = r.x0 + Fl((wpx - iconPx) * 0.5f);
    const Rgba tint = (L && v.open) ? ember::Hex(0x1a1020ff) : ToRgba(v.open ? kEmberHot : hov ? Alloy(0.94f) : Alloy(0.84f));
    if (IDirect3DTexture8* icon = RailTex(ctx, IconStem(v.def.icon)))
        ui::ImageAt(gui, icon, ImVec2(ix, y), ImVec2(iconPx, iconPx), ImVec2(0, 0), ImVec2(1, 1), tint);
    const float iconY = y;
    y += iconPx;
    if (hasCount)
    {
        y += gap;
        const ImVec2 ba(r.x0 + Fl((wpx - badgeW) * 0.5f), y);
        if (IDirect3DTexture8* badge = RailTex(ctx, urgent ? "rail_badge_coral" : "rail_badge_ember"))
            ui::NineSlice(gui, badge, 14, 12, ba, ImVec2(badgeW, badgeH), 6.0f, S(6.0f), Rgba{1, 1, 1, 1});
        else
            ember::RoundRect(gui, ba, ImVec2(badgeW, badgeH), urgent ? ember::Hex(0xe5533aff) : ember::T().ember, Rgba{0, 0, 0, 0}, badgeH * 0.5f, 0.0f);
        char buf[8]{};
        ::sprintf_s(buf, "%d", std::min(99, v.badge.count));
        {
            ScopedFont font(gui, EmberFont::NumberBold, std::max(8.0f, (L ? 11.0f : 8.5f) * sc));
            const ImVec2 ts = gui->CalcTextSize(buf);
            ember::Text(gui, ImVec2(ba.x + (badgeW - ts.x) * 0.5f, ba.y + (badgeH - ts.y) * 0.5f), ember::Hex(0x1b0f08ff), buf);
        }
        y += badgeH;
    }
    if (hasDot)
    {
        const float dx = ix + iconPx - dotPx + S(1.0f);
        const float dy = iconY - S(2.0f);
        if (IDirect3DTexture8* dot = RailTex(ctx, urgent ? "rail_dot_coral" : "rail_dot_ember"))
            ui::ImageAt(gui, dot, ImVec2(dx, dy), ImVec2(dotPx, dotPx), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
    }
    if (showChev)
    {
        y += gap;
        const bool pointLeft = (s == Side::Right) ? !v.open : v.open;
        IDirect3DTexture8* chev = ChromeTex(ctx, pointLeft ? "pop_tab_chev_l" : "pop_tab_chev_r");
        const Rgba ct = (L && v.open) ? ember::Hex(0x1a1020ff) : ToRgba(v.open || hov ? Alloy(0.94f) : Alloy(0.78f));
        const float cx = r.x0 + Fl((wpx - chevPx) * 0.5f);
        if (chev != nullptr)
            ui::ImageAt(gui, chev, ImVec2(cx, y), ImVec2(chevPx, chevPx), ImVec2(0, 0), ImVec2(1, 1), ct);
    }
    EndBox(gui);
}

// The design board's tab: dark glass with a brass edge, ember when its panel is open. Rounded on the side that faces
// the screen; the screen-edge side runs past the tab's clip box, so its corners are cut off flat against the edge.
void Manager::DrawLargeBody(IGuiManager* gui, ImVec2 a, ImVec2 b, bool leftRail, bool open, bool hov, bool pressed) const
{
    const float sc  = f_.scale;
    const float rad = Fl(metric::kTabRadiusLarge * sc);
    const float bw  = std::max(1.0f, Fl(1.0f * sc));
    // The body sits on the screen edge: right rail -> flat right side, left rail -> flat left side.
    const ImVec2 pa(leftRail ? a.x - rad : a.x, a.y);
    const ImVec2 size(b.x - a.x + rad, b.y - a.y);
    Rgba fill = open ? ember::Hex(0xd9773aff) : ember::Hex(0x141729f2);
    Rgba edge = open ? ember::Hex(0xffb067ff) : ember::Hex(0xe8c27a80);
    if (!open && hov)
    {
        fill = ember::Hex(0x1e2238f5);
        edge = ember::Hex(0xe8c27ad9);
    }
    if (pressed)
        fill = open ? ember::Hex(0xa9471bff) : ember::Hex(0x0e1020f5);
    ember::RoundRect(gui, pa, size, fill, edge, rad, bw);
    // A lighter band across the top reads as the glass / ember sheen.
    Rgba sheen = open ? ember::Hex(0xffb06766) : ember::Hex(0xffffff12);
    ember::RoundRect(gui, ImVec2(pa.x + bw, pa.y + bw), ImVec2(size.x - 2 * bw, (size.y - 2 * bw) * 0.42f), sheen, Rgba{0, 0, 0, 0}, std::max(0.0f, rad - bw), 0.0f);
}

void Manager::DrawMoreTab(Context& ctx, IGuiManager* gui, int si) const
{
    if (moreCount_[si] == 0)
        return;
    const float sc = f_.scale;
    auto S = [&](float x) { return Fl(x * sc); };
    const Side s = static_cast<Side>(si);
    const bool leftRail = s == Side::Left;
    const RectPx& r = more_[si];
    const float wpx = r.x1 - r.x0;
    const float hpx = r.y1 - r.y0;
    const bool hov = moreHover_[si] || moreOpen_[si];
    char id[32]{};
    ::sprintf_s(id, "##fpui_rail_more_%d", si);
    if (!BeginBox(gui, id, r.x0, r.y0, wpx, hpx, true))
        return;
    gui->SetCursorScreenPos(ImVec2(r.x0, r.y0));
    gui->InvisibleButton("##hit", ImVec2(wpx, hpx));
    const char* stem = leftRail ? (hov ? "pop_tab_r_hover" : "pop_tab_r_idle") : (hov ? "pop_tab_l_hover" : "pop_tab_l_idle");
    if (largeTabs_)
        DrawLargeBody(gui, ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), leftRail, false, hov, false);
    else if (IDirect3DTexture8* body = ChromeTex(ctx, stem))
        SliceV(gui, body, ImVec2(r.x0, r.y0), ImVec2(r.x1, r.y1), 16, 56, 10);
    const float iconPx = S(largeTabs_ ? metric::kIconLarge : metric::kIcon);
    const Rgba tint = ToRgba(hov ? Alloy(0.94f) : Alloy(0.74f));
    char buf[8]{};
    ::sprintf_s(buf, "+%d", moreCount_[si]);
    const float iy = r.y0 + Fl((hpx - iconPx - S(10.0f)) * 0.5f);
    if (IDirect3DTexture8* icon = RailTex(ctx, "rail_icon_more"))
        ui::ImageAt(gui, icon, ImVec2(r.x0 + Fl((wpx - iconPx) * 0.5f), iy), ImVec2(iconPx, iconPx), ImVec2(0, 0), ImVec2(1, 1), tint);
    {
        ScopedFont font(gui, EmberFont::NumberBold, std::max(8.0f, (largeTabs_ ? 11.0f : 8.5f) * sc));
        const ImVec2 ts = gui->CalcTextSize(buf);
        ember::Text(gui, ImVec2((r.x0 + r.x1 - ts.x) * 0.5f, iy + iconPx + S(1.0f)), tint, buf);
    }
    EndBox(gui);
}

void Manager::DrawFlyout(Context& ctx, IGuiManager* gui, const Entry& v, float alpha) const
{
    (void)ctx;
    const float sc = f_.scale;
    auto S = [&](float x) { return Fl(x * sc); };
    const bool right = v.def.side == Side::Right;
    const std::string sub = !v.sub.empty() ? v.sub : (v.open ? "Click to close" : "Click to open");
    float w1 = 0, w2 = 0, titleH = 0, bodyH = 0;
    {
        ScopedFont font(gui, EmberFont::Header, std::max(10.0f, 11.0f * sc));
        w1 = gui->CalcTextSize(v.def.label.c_str()).x;
        titleH = gui->GetTextLineHeight();
    }
    {
        ScopedFont font(gui, EmberFont::Body, std::max(9.0f, 10.0f * sc));
        w2 = gui->CalcTextSize(sub.c_str()).x;
        bodyH = gui->GetTextLineHeight();
    }
    const float W = Fl(std::max(w1, w2) + 2.0f * S(metric::kFlyoutPad));
    const float H = S(metric::kFlyoutH);
    const float slide = (1.0f - alpha) * S(6.0f);
    const float cy = (v.tab.y0 + v.tab.y1) * 0.5f;
    float y0 = Fl(cy - H * 0.5f);
    y0 = std::min(std::max(0.0f, y0), f_.screenH - H);
    float x0;
    if (right)
        x0 = v.tab.x0 - S(metric::kFlyoutGap) + slide - W;
    else
        x0 = v.tab.x1 + S(metric::kFlyoutGap) - slide;
    if (!BeginBox(gui, "##fpui_rail_flyout", x0, y0, W, H, false))
        return;
    Rgba glass = ember::T().glass;
    glass.a *= alpha;
    Rgba edge = ember::T().edge;
    edge.a *= alpha;
    ember::RoundRect(gui, ImVec2(x0, y0), ImVec2(W, H), glass, edge, S(8.0f), 1.0f);
    const float tx = x0 + S(metric::kFlyoutPad);
    Rgba title = ember::T().amber;
    title.a *= alpha;
    Rgba muted = ember::T().muted;
    muted.a *= alpha;
    {
        ScopedFont font(gui, EmberFont::Header, std::max(10.0f, 11.0f * sc));
        ember::Text(gui, ImVec2(tx, y0 + S(8.0f)), title, v.def.label.c_str());
    }
    {
        ScopedFont font(gui, EmberFont::Body, std::max(9.0f, 10.0f * sc));
        ember::Text(gui, ImVec2(tx, y0 + S(8.0f) + titleH + S(2.0f)), muted, sub.c_str());
        (void)bodyH;
    }
    EndBox(gui);
}

void Manager::DrawMenu(Context& ctx, IGuiManager* gui, int si) const
{
    if (!moreOpen_[si] || hidden_[si].empty())
        return;
    const float sc = f_.scale;
    auto S = [&](float x) { return Fl(x * sc); };
    const RectPx m = MenuRect(si);
    char id[32]{};
    ::sprintf_s(id, "##fpui_rail_menu_%d", si);
    if (!BeginBox(gui, id, m.x0, m.y0, m.x1 - m.x0, m.y1 - m.y0, true))
        return;
    ember::RoundRect(gui, ImVec2(m.x0, m.y0), ImVec2(m.x1 - m.x0, m.y1 - m.y0), ember::T().glass, ember::T().edge, S(8.0f), 1.0f);
    const float rowH = S(metric::kMenuRowH);
    for (int i = 0; i < static_cast<int>(hidden_[si].size()); ++i)
    {
        const Entry& e = v_[static_cast<size_t>(hidden_[si][static_cast<size_t>(i)])];
        const float y0 = m.y0 + S(4.0f) + i * rowH;
        const bool hov = f_.mouse.x >= m.x0 && f_.mouse.x < m.x1 && f_.mouse.y >= y0 && f_.mouse.y < y0 + rowH;
        if (hov)
        {
            Rgba wash = ember::T().ember;
            wash.a = 0.18f;
            ember::RoundRect(gui, ImVec2(m.x0 + S(4.0f), y0), ImVec2(m.x1 - m.x0 - S(8.0f), rowH), wash, Rgba{0, 0, 0, 0}, S(6.0f), 0.0f);
        }
        const Rgba tint = ToRgba(hov ? Alloy(0.94f) : Alloy(0.74f));
        if (IDirect3DTexture8* icon = RailTex(ctx, IconStem(e.def.icon)))
            ui::ImageAt(gui, icon, ImVec2(m.x0 + S(10.0f), y0 + Fl((rowH - S(14.0f)) * 0.5f)), ImVec2(S(14.0f), S(14.0f)), ImVec2(0, 0), ImVec2(1, 1), tint);
        {
            ScopedFont font(gui, EmberFont::Header, std::max(9.0f, 10.0f * sc));
            const float th = gui->GetTextLineHeight();
            ember::Text(gui, ImVec2(m.x0 + S(32.0f), y0 + (rowH - th) * 0.5f), hov ? ember::T().ivory : ember::T().muted, e.def.label.c_str());
        }
    }
    gui->SetCursorScreenPos(ImVec2(m.x0, m.y0));
    gui->InvisibleButton("##menu", ImVec2(m.x1 - m.x0, m.y1 - m.y0));
    EndBox(gui);
}

void Manager::Draw(Context& ctx, IGuiManager* gui)
{
    if (gui == nullptr)
        return;
    for (int i = 0; i < static_cast<int>(v_.size()); ++i)
    {
        const Entry& e = v_[static_cast<size_t>(i)];
        if (!e.shown)
            continue;
        if (tabDragging_ && i == tabDragIdx_)
        {
            const RectPx& t = e.tab;
            const float rad = Fl(6.0f * f_.scale);
            Rgba fill = ember::T().ivory;
            fill.a = 0.06f;
            Rgba edge = ember::T().ember;
            edge.a = 0.35f;
            ember::RoundRect(gui, ImVec2(t.x0, t.y0), ImVec2(t.x1 - t.x0, t.y1 - t.y0), fill, edge, rad, 1.0f);
            continue;
        }
        DrawTab(ctx, gui, e, e.def.side, dens_[SideIdx(e.def.side)]);
    }
    for (int si = 0; si < 2; ++si)
        DrawMoreTab(ctx, gui, si);
    if (labels_ && !tabEdit_ && hoverIdx_ >= 0)
    {
        const Entry& e = v_[static_cast<size_t>(hoverIdx_)];
        if (e.dwell > metric::kDwell)
            DrawFlyout(ctx, gui, e, std::min(1.0f, (e.dwell - metric::kDwell) / metric::kHoverDur));
    }
    for (int si = 0; si < 2; ++si)
        DrawMenu(ctx, gui, si);
    if (tabDragging_)
        DrawTabDrag(ctx, gui);
}

void Manager::LoadConfig(const std::function<const char*(const char*)>& get)
{
    auto str = [&](const std::string& k, std::string& out) {
        const char* v = get(k.c_str());
        if (v == nullptr || v[0] == '\0')
            return false;
        out = v;
        return true;
    };
    std::string s;
    if (str("rail.density", s))
        ParseDensity(s, setting_);
    if (str("rail.labels", s))
        ParseBool(s, labels_);
    if (str("rail.auto", s))
        ParseBool(s, autoOpen_);
    if (str("rail.tabs", s))
        largeTabs_ = s != "classic";
    if (str("rail.top.left", s))
        top_[0] = static_cast<float>(std::atof(s.c_str()));
    if (str("rail.top.right", s))
        top_[1] = static_cast<float>(std::atof(s.c_str()));
    for (auto& e : v_)
    {
        if (str(e.def.id + ".side", s))
            ParseSide(s, e.def.side);
        if (str(e.def.id + ".order", s))
            e.def.order = std::atoi(s.c_str());
        if (str(e.def.id + ".width", s))
        {
            const float w = static_cast<float>(std::atof(s.c_str()));
            if (w >= 220.0f && w <= 900.0f)
                e.def.width = w;
        }
        if (str(e.def.id + ".open", s))
        {
            bool o = false;
            ParseBool(s, o);
            e.open = o;
            e.t = o ? 1.0f : 0.0f;
            e.e = e.t;
            if (o)
                e.openSeq = ++seq_;
        }
    }
    for (int si = 0; si < 2; ++si)
    {
        bool seen = false;
        for (int i : OnSide(static_cast<Side>(si)))
        {
            if (!v_[static_cast<size_t>(i)].open)
                continue;
            if (seen)
            {
                v_[static_cast<size_t>(i)].open = false;
                v_[static_cast<size_t>(i)].t = 0.0f;
                v_[static_cast<size_t>(i)].e = 0.0f;
            }
            seen = true;
        }
    }
}
void Manager::SaveConfig(const std::function<void(const char*, const std::string&)>& set) const
{
    set("rail.density", DensityName(setting_));
    set("rail.labels", labels_ ? "1" : "0");
    set("rail.auto", autoOpen_ ? "1" : "0");
    set("rail.tabs", largeTabs_ ? "large" : "classic");
    set("rail.top.left", std::to_string(static_cast<int>(top_[0])));
    set("rail.top.right", std::to_string(static_cast<int>(top_[1])));
    for (const auto& e : v_)
    {
        set((e.def.id + ".side").c_str(), SideName(e.def.side));
        set((e.def.id + ".order").c_str(), std::to_string(e.def.order));
        set((e.def.id + ".width").c_str(), std::to_string(static_cast<int>(e.def.width)));
        set((e.def.id + ".open").c_str(), e.open ? "1" : "0");
    }
}

std::string Manager::NewestOpen() const
{
    const Entry* best = nullptr;
    for (const auto& e : v_)
        if (e.open && (best == nullptr || e.openSeq > best->openSeq))
            best = &e;
    return best != nullptr ? best->def.id : std::string();
}
std::string Manager::Cycle(bool forward)
{
    std::vector<std::string> order;
    std::vector<bool> usable;
    for (int si = 0; si < 2; ++si)
        for (int i : OnSide(static_cast<Side>(si)))
        {
            order.push_back(v_[static_cast<size_t>(i)].def.id);
            usable.push_back(v_[static_cast<size_t>(i)].enabled);
        }
    const std::string now  = NewestOpen();
    const std::string next = panelkeys::Cycle(order, usable, now, forward);
    if (!now.empty())
        Close(now);
    if (!next.empty())
        Open(next);
    return next;
}
void Manager::SetTabEdit(bool on)
{
    tabEdit_ = on;
    if (!on)
        CancelTabDrag();
}
void Manager::CancelTabDrag()
{
    tabDragIdx_ = -1;
    tabDragging_ = false;
}
bool Manager::ConsumeTabDragStarted()
{
    const bool v = tabDragStarted_;
    tabDragStarted_ = false;
    return v;
}
bool Manager::ConsumeTabMoved()
{
    const bool v = tabMoved_;
    tabMoved_ = false;
    return v;
}
void Manager::Renumber(Side s)
{
    int n = 0;
    for (int i : OnSide(s))
        v_[static_cast<size_t>(i)].def.order = n++;
}
bool Manager::MoveTo(const std::string& id, Side side, int insertAt)
{
    Entry* e = Find(id);
    if (e == nullptr)
        return false;
    const Side from = e->def.side;
    std::vector<int> dest;
    for (int i : OnSide(side))
        if (&v_[static_cast<size_t>(i)] != e)
            dest.push_back(i);
    if (insertAt < 0)
        insertAt = 0;
    if (insertAt > static_cast<int>(dest.size()))
        insertAt = static_cast<int>(dest.size());
    int cur = 0;
    for (int i : OnSide(from))
    {
        if (&v_[static_cast<size_t>(i)] == e)
            break;
        ++cur;
    }
    if (from == side && cur == insertAt)
        return false;
    e->def.side = side;
    dest.insert(dest.begin() + insertAt, static_cast<int>(e - v_.data()));
    for (int n = 0; n < static_cast<int>(dest.size()); ++n)
        v_[static_cast<size_t>(dest[static_cast<size_t>(n)])].def.order = n;
    if (from != side)
        Renumber(from);
    if (e->open)
        EvictOthers(side, e);
    tabMoved_ = true;
    return true;
}
void Manager::ComputeTabDrop(ImVec2 m)
{
    tabDropSide_ = (tabDragIdx_ >= 0 && tabDragIdx_ < static_cast<int>(v_.size())) ? v_[static_cast<size_t>(tabDragIdx_)].def.side : Side::Left;
    auto dist = [&](int si) {
        const RectPx& r = strip_[si];
        if (m.x >= r.x0 && m.x <= r.x1)
            return 0.0f;
        return m.x < r.x0 ? r.x0 - m.x : m.x - r.x1;
    };
    const float threshold = 64.0f * f_.scale;
    const float dL = dist(0);
    const float dR = dist(1);
    if (dL <= threshold && dL <= dR)
        tabDropSide_ = Side::Left;
    else if (dR <= threshold && dR < dL)
        tabDropSide_ = Side::Right;
    std::vector<int> ids;
    for (int i : OnSide(tabDropSide_))
        if (i != tabDragIdx_)
            ids.push_back(i);
    tabDropAt_ = static_cast<int>(ids.size());
    const RectPx& st = strip_[SideIdx(tabDropSide_)];
    tabDropY_ = ids.empty() ? st.y0 : v_[static_cast<size_t>(ids.back())].tab.y1;
    for (int n = 0; n < static_cast<int>(ids.size()); ++n)
    {
        const RectPx& t = v_[static_cast<size_t>(ids[static_cast<size_t>(n)])].tab;
        if (m.y < (t.y0 + t.y1) * 0.5f)
        {
            tabDropAt_ = n;
            tabDropY_ = t.y0;
            break;
        }
    }
}
void Manager::DrawTabDrag(Context& ctx, IGuiManager* gui) const
{
    if (gui == nullptr || tabDragIdx_ < 0 || tabDragIdx_ >= static_cast<int>(v_.size()))
        return;
    const float sc = f_.scale;
    const int si = SideIdx(tabDropSide_);
    const RectPx& st = strip_[si];
    const Side from = v_[static_cast<size_t>(tabDragIdx_)].def.side;
    if (from != tabDropSide_)
    {
        const float pad = Fl(4.0f * sc);
        Rgba fill = ember::T().ember;
        fill.a = 0.10f;
        Rgba edge = ToRgba(kEmberHot);
        edge.a = 0.70f;
        ember::RoundRect(gui, ImVec2(st.x0 - pad, st.y0 - pad), ImVec2(st.x1 - st.x0 + pad * 2.0f, st.y1 - st.y0 + pad * 2.0f), fill, edge, Fl(8.0f * sc), 1.0f);
    }
    const float inward = Fl(28.0f * sc);
    const float x0 = (tabDropSide_ == Side::Left) ? st.x0 : st.x1 - inward;
    const float x1 = (tabDropSide_ == Side::Left) ? st.x1 + inward : st.x1;
    const float y = Fl(tabDropY_);
    const float thick = std::max(2.0f, Fl(3.0f * sc));
    Rgba line = ToRgba(kEmberHot);
    line.a = 0.95f;
    ember::RoundRect(gui, ImVec2(x0, y - thick * 0.5f), ImVec2(std::max(1.0f, x1 - x0), thick), line, Rgba{0, 0, 0, 0}, 0.0f, 0.0f);
    Entry g = v_[static_cast<size_t>(tabDragIdx_)];
    const float w = g.tab.x1 - g.tab.x0;
    const float h = g.tab.y1 - g.tab.y0;
    const float mid = (st.x0 + st.x1) * 0.5f;
    if (std::fabs(f_.mouse.x - mid) <= 80.0f * sc)
    {
        g.tab.x0 = st.x0;
        g.tab.x1 = st.x1;
    }
    else
    {
        g.tab.x0 = Fl(f_.mouse.x - w * 0.5f);
        g.tab.x1 = g.tab.x0 + w;
    }
    g.tab.y0 = Fl(f_.mouse.y - h * 0.5f);
    g.tab.y1 = g.tab.y0 + h;
    // A copy, so this frame does not open a second ##fpui_rail_<id> window for the live tab.
    DrawTab(ctx, gui, g, tabDropSide_, dens_[si]);
}

std::string Manager::Command(const std::string& args)
{
    const std::vector<std::string> a = Split(args);
    std::ostringstream o;
    const std::string cmd = a.empty() ? "list" : a[0];
    auto need = [&](size_t n) { return a.size() >= n; };
    if (cmd == "list")
    {
        o << "rail: density=" << DensityName(setting_) << " tabs=" << (largeTabs_ ? "large" : "classic") << " labels=" << (labels_ ? "on" : "off")
          << " auto=" << (autoOpen_ ? "on" : "off");
        for (int si = 0; si < 2; ++si)
            for (int i : OnSide(static_cast<Side>(si)))
                o << "\n  " << SideName(static_cast<Side>(si)) << " #" << v_[static_cast<size_t>(i)].def.order << "  " << v_[static_cast<size_t>(i)].def.id
                  << (v_[static_cast<size_t>(i)].open ? "  [open]" : "");
    }
    else if ((cmd == "open" || cmd == "close" || cmd == "toggle") && need(2))
    {
        if (Find(a[1]) == nullptr)
            return "rail: unknown panel '" + a[1] + "'";
        if (cmd == "open")
            Open(a[1]);
        else if (cmd == "close")
            Close(a[1]);
        else
            Toggle(a[1]);
        o << "rail: " << cmd << " " << a[1];
    }
    else if (cmd == "next" || cmd == "prev")
    {
        const std::string id = Cycle(cmd == "next");
        o << "rail: " << (id.empty() ? std::string("all closed") : "open " + id);
    }
    else if (cmd == "closeall")
    {
        CloseAll();
        o << "rail: all closed";
    }
    else if (cmd == "side" && need(3))
    {
        Entry* e = Find(a[1]);
        Side side;
        if (e == nullptr || !ParseSide(a[2], side))
            return "usage: /fpui rail side <id> left|right";
        e->def.side = side;
        if (e->open)
            EvictOthers(side, e);
        o << "rail: " << a[1] << " -> " << a[2];
    }
    else if (cmd == "order" && need(3))
    {
        Entry* e = Find(a[1]);
        if (e == nullptr)
            return "rail: unknown panel '" + a[1] + "'";
        e->def.order = std::atoi(a[2].c_str());
        o << "rail: " << a[1] << " order " << e->def.order;
    }
    else if (cmd == "density" && need(2))
    {
        if (!ParseDensity(a[1], setting_))
            return "usage: /fpui rail density auto|full|compact|mini";
        o << "rail: density " << a[1];
    }
    else if (cmd == "tabs" && need(2))
    {
        if (a[1] != "large" && a[1] != "classic")
            return "usage: /fpui rail tabs large|classic";
        largeTabs_ = a[1] == "large";
        o << "rail: tabs " << a[1];
    }
    else if (cmd == "labels" && need(2))
    {
        if (!ParseBool(a[1], labels_))
            return "usage: /fpui rail labels on|off";
        o << "rail: labels " << a[1];
    }
    else if (cmd == "auto" && need(2))
    {
        if (!ParseBool(a[1], autoOpen_))
            return "usage: /fpui rail auto on|off";
        o << "rail: auto-open " << a[1];
    }
    else if (cmd == "top" && need(3))
    {
        Side side;
        if (!ParseSide(a[1], side))
            return "usage: /fpui rail top left|right <logical px>";
        top_[SideIdx(side)] = static_cast<float>(std::atof(a[2].c_str()));
        o << "rail: " << a[1] << " top " << a[2];
    }
    else if (cmd == "reset")
    {
        for (auto& e : v_)
        {
            e.def = e.defaults;
            e.open = false;
            e.t = 0.0f;
            e.e = 0.0f;
        }
        setting_ = Density::Auto;
        largeTabs_ = true;
        labels_ = true;
        autoOpen_ = true;
        top_[0] = metric::kTopLeft;
        top_[1] = metric::kTopRight;
        o << "rail: reset";
    }
    else
    {
        o << "usage: /fpui rail [list|open|close|toggle <id>|next|prev|closeall|side <id> left|right|order <id> <n>|"
             "density auto|full|compact|mini|tabs large|classic|labels on|off|auto on|off|top left|right <px>|reset]";
    }
    return o.str();
}

} // namespace farplaneui::ember::rail
