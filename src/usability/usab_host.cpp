// Wires the usability pack into the plugin frame. Drawing goes through IGuiManager (usab::Pen).
#include "usab_host.hpp"

#include "../cfgui.hpp"
#include "ember.hpp"
#include "ember_craft.h"
#include "ember_usability.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace farplaneui::ember::usab::usab_ashita {
void Install(IAshitaCore* core, Usability* u);
void Uninstall(IAshitaCore* core);
void Frame(IAshitaCore* core, Input& in, profiles::Context& ctx);
void OnIncomingPacket(uint16_t id, const uint8_t* data, uint32_t size, double now, profiles::Context& ctx);
}

namespace farplaneui::ember::usab::host {
namespace {

Usability& U()
{
    static Usability u;
    return u;
}

IAshitaCore* gCore = nullptr;
bool gReady = false;
bool gBuilt = false;
bool gSeeded = false;
// The dock theme the dock panels were seeded under. Modern lays them out differently (the party in its own frame).
farplaneui::ember::DockTheme gSeedTheme = farplaneui::ember::DockTheme::Ember;
int gTexTries = 0;
Input gIn;
profiles::Context gCtx;

void SplitKey(const char* dotted, std::string& section, std::string& key)
{
    section = "ember_dock";
    key = dotted != nullptr ? dotted : "";
    if (dotted == nullptr)
        return;
    const char* dot = std::strchr(dotted, '.');
    if (dot == nullptr)
        return;
    section = std::string("ember_dock.") + std::string(dotted, dot);
    key = dot + 1;
}

auto ReadKey(IConfigurationManager* cfg, const char* alias, const char* dotted) -> const char*
{
    static std::string hold;
    if (cfg == nullptr || dotted == nullptr)
        return nullptr;
    std::string section, key;
    SplitKey(dotted, section, key);
    const char* v = cfg->GetString(alias, section.c_str(), key.c_str());
    if (v == nullptr || v[0] == '\0')
        return nullptr;
    hold = v;
    return hold.c_str();
}

void WriteKey(IConfigurationManager* cfg, const char* alias, const char* dotted, const std::string& value)
{
    if (cfg == nullptr || dotted == nullptr)
        return;
    std::string section, key;
    SplitKey(dotted, section, key);
    cfg->SetValue(alias, section.c_str(), key.c_str(), value.c_str());
}

auto LoadStem(Context& ctx, const char* stem, bool x2) -> ImTextureID
{
    if (ctx.textures == nullptr || stem == nullptr)
        return 0;
    auto take = [&](const std::string& name) -> ImTextureID {
        IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\usability\\", name);
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(tex));
    };
    if (x2)
    {
        const ImTextureID hi = take(std::string(stem) + "@2x");
        if (hi != 0)
            return hi;
    }
    return take(stem);
}

void LoadTextures(Context& ctx)
{
    if (gTexTries < 0 || ctx.layout.screenH < 100.0f)
        return;
    const bool x2 = (ctx.layout.screenH / 1080.0f) >= 1.5f;
    Textures& t = GetTextures();
    t.icons = LoadStem(ctx, "usab_icons", x2);
    t.iconsW = 128;
    t.iconsH = 80;
    const char* icons[5] = {"alert_icon_loot", "alert_icon_debuff", "alert_icon_ko", "alert_icon_tell", "alert_icon_bell"};
    for (int i = 0; i < 5; ++i)
        t.alertIcon[i] = LoadStem(ctx, icons[i], x2);
    t.editFrame = LoadStem(ctx, "edit_frame_9slice", x2);
    t.editChip = LoadStem(ctx, "edit_chip_9slice", x2);
    t.editChipIdle = LoadStem(ctx, "edit_chip_idle_9slice", x2);
    t.keycap = LoadStem(ctx, "keycap_9slice", x2);
    t.resizeGrip = LoadStem(ctx, "resize_grip", x2);
    const char* arrows[4] = {"tour_arrow_up", "tour_arrow_down", "tour_arrow_left", "tour_arrow_right"};
    for (int i = 0; i < 4; ++i)
        t.tourArrow[i] = LoadStem(ctx, arrows[i], x2);
    t.tourRing = LoadStem(ctx, "tour_ring", x2);
    t.tourDotOn = LoadStem(ctx, "tour_dot_on", x2);
    t.tourDotOff = LoadStem(ctx, "tour_dot_off", x2);
    t.queuePip = LoadStem(ctx, "queue_pip", x2);
    const char* prio[3] = {"normal", "high", "critical"};
    for (int i = 0; i < 3; ++i)
    {
        t.bannerAccent[i] = LoadStem(ctx, (std::string("banner_accent_") + prio[i]).c_str(), x2);
        t.bannerRim[i] = LoadStem(ctx, (std::string("banner_rim_") + prio[i] + "_9slice").c_str(), x2);
    }
    if (t.icons != 0 || ++gTexTries > 600)
        gTexTries = -1;
}

void SeedRect(edit::Layout& layout, const char* id, const Rect& r, float scale)
{
    const edit::PanelSpec* spec = layout.Spec(id);
    if (spec == nullptr || scale <= 0.0f || r.w < 1.0f || r.h < 1.0f)
        return;
    edit::PanelSpec next = *spec;
    next.def.x = r.x / scale;
    next.def.y = r.y / scale;
    next.def.w = r.w / scale;
    next.def.h = r.h / scale;
    layout.Register(next);
    edit::Placement& place = layout.Get(id);
    place.r = next.def;
    place.scale = 1.0f;
    place.dockIndex = next.dockIndex;
}

void Seed(Context& ctx)
{
    const float scale = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 0.0f;
    if (scale <= 0.0f || ctx.layout.screenW < 100.0f)
        return;
    edit::Layout& layout = U().layout;
    SeedRect(layout, "chat", ctx.layout.chat, scale);
    SeedRect(layout, "minimap", ctx.layout.minimap, scale);
    SeedRect(layout, "dock_dmg", ctx.layout.dps, scale);
    SeedRect(layout, "party", ctx.layout.party, scale);
    SeedRect(layout, "gear", ctx.layout.equip, scale);
    // Target and cast bar are not seeded. Their stock rects are 1080p tokens (575×46, 320×40).
    // Dividing an already-floored screen rect back by scale would store 574.5 instead of 575.
    if (const edit::PanelSpec* spec = layout.Spec("alerts"))
    {
        edit::PanelSpec next = *spec;
        next.def.y = U().alerts.settings.topY;
        next.def.x = (ctx.layout.screenW / scale - next.def.w) * 0.5f;
        layout.Register(next);
        edit::Placement& place = layout.Get("alerts");
        place.r = next.def;
        place.scale = 1.0f;
    }
    layout.dirty_ = false;
    gSeeded = true;
    gSeedTheme = farplaneui::ember::CurrentDockTheme();
}

auto Moved(const edit::Layout& layout, const char* id) -> bool
{
    const edit::PanelSpec* spec = layout.Spec(id);
    const edit::Placement* place = layout.Find(id);
    if (spec == nullptr || place == nullptr)
        return false;
    if (std::fabs(place->r.x - spec->def.x) > 0.5f || std::fabs(place->r.y - spec->def.y) > 0.5f)
        return true;
    if (std::fabs(place->r.w - spec->def.w) > 0.5f || std::fabs(place->r.h - spec->def.h) > 0.5f)
        return true;
    if (std::fabs(place->scale - 1.0f) > 0.001f)
        return true;
    return place->dockIndex != spec->dockIndex;
}

// The dock theme changed: the dock panels the player has not moved take the new theme's rects as their stock ones,
// so a drag starts where they are drawn. Moved panels keep the player's place.
void Reseed(Context& ctx)
{
    const float scale = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 0.0f;
    edit::Layout& layout = U().layout;
    const bool dirty = layout.dirty_;
    const std::pair<const char*, const Rect*> panels[] = {{"chat", &ctx.layout.chat}, {"minimap", &ctx.layout.minimap},
        {"dock_dmg", &ctx.layout.dps}, {"party", &ctx.layout.party}, {"gear", &ctx.layout.equip}};
    for (const auto& [id, r] : panels)
        if (!Moved(layout, id))
            SeedRect(layout, id, *r, scale);
    layout.dirty_ = dirty;
    gSeedTheme = farplaneui::ember::CurrentDockTheme();
}

void WritePx(const edit::Layout& layout, const char* id, Rect& dst, float k, float sizeMul)
{
    const ImVec2 a = layout.PxMin(id, k);
    const ImVec2 b = layout.PxMax(id, k, sizeMul);
    dst.x = a.x;
    dst.y = a.y;
    dst.w = std::max(1.0f, b.x - a.x);
    dst.h = std::max(1.0f, b.y - a.y);
}

void Push(Context& ctx)
{
    const edit::Layout& layout = U().layout;
    const float k = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
    const float sizeMul = access::UiScale();
    const bool editing = U().editor.Active();
    const bool scaleOff = std::fabs(sizeMul - 1.0f) > 0.001f;
    // The Modern layout (the party in its own frame) places the dock panels itself each frame, sized to the party:
    // the edit layout's places and the UI scale do not apply to them yet (#53).
    const bool modern = ctx.layout.partyFrame.w > 0.0f;
    auto apply = [&](const char* id, Rect& dst) -> bool {
        if (layout.Spec(id) == nullptr || modern)
            return false;
        if (!editing && !scaleOff && !Moved(layout, id))
            return false;
        WritePx(layout, id, dst, k, sizeMul);
        return true;
    };
    apply("chat", ctx.layout.chat);
    apply("minimap", ctx.layout.minimap);
    const bool dps = apply("dock_dmg", ctx.layout.dps);
    const bool party = apply("party", ctx.layout.party);
    apply("gear", ctx.layout.equip);
    // Target and cast bar stay on PlaceTopPills. A saved edit is 1080p logical and that function scales it.
    if (dps)
    {
        ctx.layout.inventory.x = ctx.layout.dps.x;
        ctx.layout.inventory.w = ctx.layout.dps.w;
        ctx.layout.inventory.y = ctx.layout.dps.y + ctx.layout.dps.h - ctx.layout.inventory.h;
    }
    if (dps || party)
    {
        auto& theme = ember::T();
        ctx.layout.buffLane.x = ctx.layout.dps.x + ctx.layout.dps.w + theme.S(theme.laneGapLeft);
        ctx.layout.buffLane.y = ctx.layout.dps.y;
        ctx.layout.buffLane.h = ctx.layout.dps.h;
        ctx.layout.buffLane.w = std::max(0.0f, ctx.layout.party.x - theme.S(theme.laneGapRight) - ctx.layout.buffLane.x);
    }
    if (const edit::Placement* place = layout.Find("alerts"))
        U().alerts.anchorY = place->r.y;
}

auto MakeInput(const Context& ctx, IGuiManager* gui, double now) -> Input
{
    Input in;
    in.screenW = ctx.layout.screenW > 1.0f ? ctx.layout.screenW : 1920.0f;
    in.screenH = ctx.layout.screenH > 1.0f ? ctx.layout.screenH : 1080.0f;
    in.scale = in.screenH / 1080.0f;
    in.now = now;
    if (gui != nullptr)
    {
        const ImGuiIO& io = gui->GetIO();
        in.dt = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
        in.mouse = io.MousePos;
        in.mouseDown = io.MouseDown[0];
        in.mouseClicked = io.MouseClicked[0];
        in.mouseReleased = io.MouseReleased[0];
        in.wheel = io.MouseWheel;
        in.shift = io.KeyShift;
        in.ctrl = io.KeyCtrl;
        in.alt = io.KeyAlt;
    }
    return in;
}

} // namespace

auto PanelLogical(const char* id, float& x, float& y, float& w, float& h) -> bool
{
    if (!gBuilt || id == nullptr)
        return false;
    const edit::PanelSpec* spec = U().layout.Spec(id);
    const edit::Placement* place = U().layout.Find(id);
    if (spec == nullptr && place == nullptr)
        return false;
    const RectL r = place != nullptr ? place->r : spec->def;
    x = r.x;
    y = r.y;
    w = r.w;
    h = r.h;
    return true;
}

auto PanelPx(const char* id, float screenScale, float& x, float& y, float& w, float& h) -> bool
{
    if (id == nullptr || !gBuilt)
        return false;
    const std::string key = id;
    if (U().layout.Spec(key) == nullptr)
        return false;
    const float k = screenScale > 0.0f ? screenScale : 1.0f;
    const ImVec2 a = U().layout.PxMin(key, k);
    const ImVec2 b = U().layout.PxMax(key, k, access::UiScale());
    x = a.x;
    y = a.y;
    w = std::max(1.0f, b.x - a.x);
    h = std::max(1.0f, b.y - a.y);
    return true;
}

auto PanelAtDefault(const char* id) -> bool
{
    if (!gBuilt || id == nullptr)
        return true;
    const edit::PanelSpec* spec = U().layout.Spec(id);
    const edit::Placement* place = U().layout.Find(id);
    if (spec == nullptr || place == nullptr)
        return true;
    const RectL& a = place->r;
    const RectL& b = spec->def;
    return std::fabs(a.x - b.x) < 0.5f && std::fabs(a.y - b.y) < 0.5f && std::fabs(a.w - b.w) < 0.5f && std::fabs(a.h - b.h) < 0.5f &&
           std::fabs(place->scale - 1.0f) < 0.001f;
}

auto SetPanelLogical(const char* id, float x, float y, float w, float h, bool asDefault) -> bool
{
    if (!gBuilt || id == nullptr)
        return false;
    const edit::PanelSpec* spec = U().layout.Spec(id);
    if (spec == nullptr)
        return false;
    x = std::floor(x);
    y = std::floor(y);
    w = std::clamp(w, spec->minW, spec->maxW);
    h = std::clamp(h, spec->minH, spec->maxH);
    if (asDefault)
    {
        edit::PanelSpec next = *spec;
        next.def = RectL{x, y, w, h};
        U().layout.Register(next);
        spec = U().layout.Spec(id);
    }
    edit::Placement& place = U().layout.Get(id);
    place.r = RectL{x, y, w, h};
    if (spec != nullptr)
        place.r.w = std::clamp(place.r.w, spec->minW, spec->maxW), place.r.h = std::clamp(place.r.h, spec->minH, spec->maxH);
    U().layout.dirty_ = true;
    return true;
}

auto DrawScale(const char* id, float screenScale) -> float
{
    const float screen = screenScale > 0.0f ? screenScale : 1.0f;
    if (!gBuilt)
        return screen;
    const float panel = id != nullptr ? U().layout.PanelScale(id) : 1.0f;
    return screen * access::UiScale() * panel;
}

// Ini x/y/width are the defaults for a new character. A saved session placement still wins after login.
void ApplyCastbarDefault(IConfigurationManager* cfg, const char* alias)
{
    if (cfg == nullptr || U().layout.Spec("castbar") == nullptr)
        return;
    edit::PanelSpec next = *U().layout.Spec("castbar");
    const char* xs = cfg->GetString(alias, "castbar", "x");
    const char* ys = cfg->GetString(alias, "castbar", "y");
    const char* ws = cfg->GetString(alias, "castbar", "width");
    float x = 800.0f, y = 653.0f, w = 320.0f;
    if (xs != nullptr && xs[0] != '\0')
        x = static_cast<float>(std::atof(xs));
    if (ys != nullptr && ys[0] != '\0')
        y = static_cast<float>(std::atof(ys));
    if (ws != nullptr && ws[0] != '\0')
    {
        const float v = static_cast<float>(std::atof(ws));
        // 260 was the old bar's default width. A new character gets 320 unless they picked another width.
        if (v >= 160.0f && v <= 640.0f && std::fabs(v - 260.0f) > 0.5f)
            w = v;
    }
    next.def = RectL{std::floor(x), std::floor(y), w, 40.0f};
    const bool stillDefault = PanelAtDefault("castbar");
    U().layout.Register(next);
    if (stillDefault)
    {
        edit::Placement& place = U().layout.Get("castbar");
        place.r = next.def;
        place.scale = 1.0f;
    }
}

void Install(IAshitaCore* core, IConfigurationManager* cfg, const char* alias)
{
    if (core == nullptr)
        return;
    gCore = core;
    if (!gBuilt)
    {
        U().RegisterDefaultPanels();
        ApplyCastbarDefault(cfg, alias);
        U().Init(&rail::Get(), [](const std::string& id, ImVec2& a, ImVec2& b) {
            const rail::Placement place = rail::Get().GetPlacement(id, 1600.0f);
            if (!place.known || !place.visible)
                return false;
            a = place.a;
            b = place.b;
            return true;
        });
        gBuilt = true;
    }
    U().LoadGlobal([&](const char* key) { return ReadKey(cfg, alias, key); });
    style::SetTextScaleFn(&access::TextScale);
    craft::SetCraftDoneFn([](int made) { U().alerts.OnCraftDone(made, "done"); });
    if (!gReady)
        usab_ashita::Install(core, &U());
    gReady = true;
}

void Uninstall(IAshitaCore* core)
{
    if (!gReady)
        return;
    usab_ashita::Uninstall(core);
    craft::SetCraftDoneFn(nullptr);
    style::SetTextScaleFn(nullptr);
    gReady = false;
    gCore = nullptr;
}

void Save(IConfigurationManager* cfg, const char* alias)
{
    if (!gReady)
        return;
    U().SaveGlobal([&](const char* key, const std::string& value) { WriteKey(cfg, alias, key, value); });
}

void BeforeFrame(Context& ctx, IGuiManager* gui, bool hudVisible, double now)
{
    if (!gReady)
        return;
    if (gui != nullptr)
        style::SetGui(gui);
    LoadTextures(ctx);
    if (!gSeeded)
        Seed(ctx);
    else if (farplaneui::ember::CurrentDockTheme() != gSeedTheme)
        Reseed(ctx);
    gIn = MakeInput(ctx, gui, now);
    usab_ashita::Frame(gCore, gIn, gCtx);
    if (hudVisible && gui != nullptr)
        rail::Begin(ctx, gui);
    U().Update(gIn);
    Push(ctx);
}

void Draw(Context& ctx, IGuiManager* gui)
{
    if (!gReady || gui == nullptr)
        return;
    const float w = gIn.screenW > 1.0f ? gIn.screenW : 1920.0f;
    const float h = gIn.screenH > 1.0f ? gIn.screenH : 1080.0f;
    gui->SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    gui->SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    if (!gui->Begin("##fpui_usab", nullptr, flags))
    {
        gui->End();
        return;
    }
    Pen pen;
    pen.gui = gui;
    pen.ctx = &ctx;
    U().Draw(&pen, gIn);
    gui->End();
    if (U().WantsMouse(gIn))
        gui->SetNextFrameWantCaptureMouse(true);
}

void OnPacket(uint16_t id, uint32_t size, const uint8_t* data, double now)
{
    if (!gReady)
        return;
    usab_ashita::OnIncomingPacket(id, data, size, now, gCtx);
}

auto Handles(const std::string& sub) -> bool
{
    return Usability::Handles(sub);
}

auto Command(const std::string& sub, const std::string& args, bool* globalChanged) -> std::vector<std::string>
{
    if (!gReady)
        return {};
    return U().Command(sub, args, gCtx, globalChanged);
}

auto AlertUpdate(const std::string& latest, const std::string& have) -> bool
{
    if (!gReady)
        return false;
    U().alerts.OnUpdate(latest, have); // Push drops it when banners or this category are off
    return true;
}

void RenderAlertsSettings(::farplaneui::Context& ctx, IGuiManager* gui)
{
    if (gui == nullptr)
        return;
    if (!gReady)
    {
        gui->TextDisabled("Alerts are not loaded yet.");
        return;
    }
    alerts::Settings& s = U().alerts.settings;
    cfg::Grid g(gui, ctx);
    bool ch = false;
    g.Section("Banners");
    ch |= g.Toggle("Banners", "Party deaths, debuffs on you, rare loot, tells, Craft All, and new FarplaneUI versions.", s.enabled);
    int place = s.pos == alerts::Pos::Centre ? 1 : 0;
    static const char* kPlace[] = {"Top", "Centre"};
    if (g.Choice("Position", "Top sits near the top of the screen. Centre is about 30% down. Drag the banner in /fpui edit to move that spot.", place, kPlace, 2))
    {
        s.pos = place == 1 ? alerts::Pos::Centre : alerts::Pos::Top;
        ch = true;
    }
    ch |= g.Slider("Minimum time", "No banner leaves before this, even when the next one replaces it.", s.minShow, 1.0f, 6.0f, "%.1f s");
    ch |= g.Toggle("Esc closes it", "While a banner is up, Esc dismisses it. Otherwise Esc goes to the game.", s.escDismiss);
    ch |= g.Toggle("Show the queue", "Up to two waiting banners sit under the one on screen.", s.queuePills);

    struct Row
    {
        alerts::Cat cat;
        const char* section;
        const char* show;
        const char* showDesc;
        const char* sound;
        const char* soundDesc;
        const char* time;
        const char* sample;
    };
    static const Row kRows[] = {
        {alerts::Cat::Ko, "Party death", "Party death", "A party member in your zone drops to 0 HP. The banner names them. It does not fire for you.",
            "Death sound", "Play sounds\\usability\\alert_critical.wav.", "Death time", "Sample death banner"},
        {alerts::Cat::Debuff, "Debuffs on you", "Debuffs on you", "Sleep, poison, paralysis, blind, silence, petrify, charm, curse, plague, and the other watched statuses.",
            "Debuff sound", "Play sounds\\usability\\alert_high.wav.", "Debuff time", "Sample debuff banner"},
        {alerts::Cat::Loot, "Rare loot", "Rare or EX loot", "A Rare or EX item enters the treasure pool.",
            "Loot sound", "Play sounds\\usability\\alert_loot.wav.", "Loot time", "Sample loot banner"},
        {alerts::Cat::Tell, "Tells", "Tells", "Someone sends you a tell.",
            "Tell sound", "Play sounds\\usability\\alert_tell.wav.", "Tell time", "Sample tell banner"},
        {alerts::Cat::Craft, "Craft", "Craft finished", "Craft All finishes or stops.",
            "Craft sound", "Play sounds\\usability\\alert_craft.wav.", "Craft time", "Sample craft banner"},
        {alerts::Cat::Update, "FarplaneUI update", "New version", "A newer FarplaneUI is out. Once per version; the chat line still says it each session.",
            "Update sound", "Play sounds\\usability\\alert_normal.wav.", "Update time", "Sample update banner"},
    };
    for (const Row& row : kRows)
    {
        g.Section(row.section);
        alerts::CatCfg& k = s.cat[static_cast<int>(row.cat)];
        ch |= g.Toggle(row.show, row.showDesc, k.on);
        ch |= g.Toggle(row.sound, row.soundDesc, k.sound);
        int sec = static_cast<int>(std::lround(k.duration));
        if (g.Slider(row.time, "Seconds this banner stays. It still waits out the minimum time above.", sec, 1, 15, "%d s"))
        {
            k.duration = static_cast<float>(sec);
            ch = true;
        }
        if (g.Button(row.sample, "Show this banner once, even when it is turned off.", "Preview"))
            U().alerts.Preview(row.cat);
    }
    if (ch)
        ctx.MarkDirty();
}

} // namespace farplaneui::ember::usab::host
