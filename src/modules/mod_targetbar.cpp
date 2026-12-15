/**
 * Farplane UI - target bar (top centre).
 *
 * Row 1: name (claim colour), level range, distance.   Row 2: HP bar.
 * Row 3: mobdb data - aggro/link and detection icons, then damage-taken modifiers (weaknesses in
 * green, resistances in red) and status immunities. Data and icons are built in (resources\farplaneui\mobdb,
 * see mobdb.hpp). A book on the right end of the bar opens the mob info window (drops with rates,
 * steal, respawn). The book stays grey when this target has no built-in monster data.
 */
#include "common.hpp"
#include "targetbar_magic.hpp"
#include "../ember.hpp"
#include "../usability/usab_host.hpp"
#include "targetbar_npc.hpp"

#include <cmath>

namespace farplaneui
{
    namespace
    {
        constexpr float kIcon = 16.0f;

        struct Immunity
        {
            uint32_t flag;
            const char* icon;
            const char* label;
        };
        // mobdb details.lua bit order.
        constexpr Immunity kImmunities[] = {{0x01, "ImmuneSleep", "Sleep"}, {0x02, "ImmuneGravity", "Gravity"}, {0x04, "ImmuneBind", "Bind"},
            {0x08, "ImmuneStun", "Stun"}, {0x10, "ImmuneSilence", "Silence"}, {0x20, "ImmuneParalyze", "Paralyze"}, {0x40, "ImmuneBlind", "Blind"},
            {0x80, "ImmuneSlow", "Slow"}, {0x100, "ImmunePoison", "Poison"}, {0x200, "ImmuneElegy", "Elegy"}, {0x400, "ImmuneRequiem", "Requiem"},
            {0x800, "ImmuneLightSleep", "Light sleep"}, {0x1000, "ImmuneDarkSleep", "Dark sleep"}, {0x2000, "ImmunePetrify", "Petrify"}};

        constexpr Rgba kWeak{0.52f, 0.86f, 0.56f, 1.0f};
        constexpr Rgba kResist{0.92f, 0.45f, 0.40f, 1.0f};
        constexpr Rgba kClaimedParty{0.95f, 0.42f, 0.36f, 1.0f};
        constexpr Rgba kClaimedOther{0.78f, 0.55f, 0.95f, 1.0f};

        auto InstallDir(host::Core* core) -> std::string
        {
            std::string dir = core->GetInstallPath();
            while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
                dir.pop_back();
            return dir + "\\";
        }

        constexpr float kLineGap = 2.0f; // between wrapped lines

        // Icons and labels collected first, then flowed left to right, wrapping onto new lines.
        // A unit (an icon with its label) never splits across lines.
        struct Flow
        {
            struct Item
            {
                std::string file, text; // icon file, or text
                std::string tip;
                Rgba color{};
                float gap{0};      // space before
                bool join{false};  // stays on the same line as the previous item
                int face{0};       // 0 body 11, 1 name 13, 2 numbers 12, 3 resist chips 11
            };
            host::Gui* gui;
            Context& ctx;
            std::vector<Item> items;
            float pendingGap{0};

            void Icon(const std::string& file, const char* tip) { items.push_back({file, {}, tip != nullptr ? tip : "", {}, Take(), false, 0}); }
            void Text(const char* text, const Rgba& color, bool join = false, int face = 0, const char* tip = nullptr)
            {
                items.push_back({{}, text, tip != nullptr ? tip : "", color, Take(), join, face});
            }
            void Gap(float w) { pendingGap += w; }
            auto Take(void) -> float
            {
                const float g = pendingGap;
                pendingGap    = 0;
                return g;
            }
            auto Width(const Item& it) const -> float
            {
                if (it.text.empty())
                    return kIcon + 2.0f;
                ember::style::ScopedFont font(gui, FaceOf(it.face), PxOf(it.face));
                return gui->CalcTextSize(it.text.c_str()).x + 6.0f;
            }
            auto Exists(const Item& it) const -> bool { return !it.text.empty() || ctx.textures->File(it.file) != nullptr; }

            // Lays out from `origin`; line 1 ends at `firstLimit`, later lines at `limit`. Draws when `draw`.
            // Returns the number of lines used.
            auto Layout(const ImVec2& origin, float firstLimit, float limit, float lineH, bool draw) -> int
            {
                const float rowH = std::max(lineH, kIcon) + kLineGap;
                float x = origin.x, y = origin.y;
                int lines = 1;
                for (size_t i = 0; i < items.size();)
                {
                    // Unit = this item plus any joined followers.
                    size_t end = i + 1;
                    while (end < items.size() && items[end].join)
                        ++end;
                    float w = 0;
                    bool any = false;
                    for (size_t k = i; k < end; ++k)
                        if (Exists(items[k]))
                            w += Width(items[k]), any = true;
                    if (!any)
                    {
                        i = end;
                        continue;
                    }
                    float gap = x > origin.x ? items[i].gap : 0.0f;
                    if (x > origin.x && x + gap + w > (lines == 1 ? firstLimit : limit))
                    {
                        // Extra lines grow up. The name line stays in the band above the track.
                        ++lines;
                        x = origin.x, y -= rowH, gap = 0;
                    }
                    x += gap;
                    for (size_t k = i; k < end; ++k)
                    {
                        const Item& it = items[k];
                        if (!Exists(it))
                            continue;
                        if (draw)
                            Draw(it, ImVec2(x, y), lineH);
                        x += Width(it);
                    }
                    i = end;
                }
                return lines;
            }
            void Draw(const Item& it, const ImVec2& p, float lineH)
            {
                if (it.text.empty())
                {
                    const ImVec2 at(p.x, p.y + (lineH - kIcon) * 0.5f);
                    ui::ImageAt(gui, ctx.textures->File(it.file), at, ImVec2(kIcon, kIcon), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                    const ImVec2 m = gui->GetIO().MousePos;
                    if (!it.tip.empty() && m.x >= at.x && m.y >= at.y && m.x < at.x + kIcon && m.y < at.y + kIcon)
                        gui->SetTooltip("%s", it.tip.c_str());
                    return;
                }
                ember::style::ScopedFont font(gui, FaceOf(it.face), PxOf(it.face));
                gui->SetCursorScreenPos(p);
                gui->TextColored(ToVec4(it.color), "%s", it.text.c_str());
                const ImVec2 m = gui->GetIO().MousePos, sz = gui->CalcTextSize(it.text.c_str());
                if (!it.tip.empty() && m.x >= p.x && m.y >= p.y && m.x < p.x + sz.x && m.y < p.y + sz.y)
                    gui->SetTooltip("%s", it.tip.c_str());
            }
            auto FaceOf(int face) const -> ember::style::EmberFont
            {
                if (face == 1)
                    return ember::style::EmberFont::BodyBold;
                if (face == 2)
                    return ember::style::EmberFont::Number;
                if (face == 3)
                    return ember::style::EmberFont::NumberMedium;
                return ember::style::EmberFont::Body;
            }
            auto PxOf(int face) const -> float
            {
                const float px = face == 1 ? ctx.layout.nameFontPx : face == 2 ? ctx.layout.numFontPx : ctx.layout.bodyFontPx;
                return px > 1.0f ? px : 1.0f;
            }
        };

        auto ScreenScale(const Context& ctx) -> float
        {
            return ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
        }
        auto Fl(float logical, float scale) -> float { return std::floor(logical * scale); }

        // Cut a label so it fits. Drops a trailing UTF-8 continuation so a multibyte name is not split.
        auto Ellipsize(host::Gui* gui, const char* s, float maxW) -> std::string
        {
            if (s == nullptr || s[0] == '\0')
                return {};
            std::string t = s;
            if (maxW < 8.0f)
                return "...";
            if (gui->CalcTextSize(t.c_str()).x <= maxW)
                return t;
            while (!t.empty() && gui->CalcTextSize((t + "...").c_str()).x > maxW)
            {
                t.pop_back();
                while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0u) == 0x80u)
                    t.pop_back();
            }
            t += "...";
            return t;
        }

        auto BookTex(Context& ctx, const char* stem, bool x2) -> IDirect3DTexture8*
        {
            if (x2)
            {
                const std::string hi = std::string(stem) + "@2x";
                if (IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, "mobdb\\btn\\", hi))
                    return tex;
            }
            return ctx.textures->Under(ctx.resourceDir, "mobdb\\btn\\", stem);
        }

        // The track rect comes from PlaceTopPills. Do not measure 8 / 13 here.
        void DrawHpTrack(Context& ctx, host::Gui* gui, const PillInner& in, float frac, const Rgba& fill)
        {
            if (in.track.w >= 1.0f && in.track.h >= 1.0f)
                mod::DrawBar(ctx, gui, ImVec2(in.track.x, in.track.y), ImVec2(in.track.w, in.track.h), frac, fill, 1.0f, true);
        }
    } // namespace

    void TargetBarModule::Load(host::Config* cfg, const char* alias)
    {
        mod::LoadDock(cfg, alias, "targetbar", show_, docked_, locked_, user_);
        docked_         = cfg->GetBool(alias, "targetbar", "strip", true); // baked into the strip above the band
        showResists_    = cfg->GetBool(alias, "targetbar", "resists", showResists_);
        showImmunities_ = cfg->GetBool(alias, "targetbar", "immunities", showImmunities_);
        th_             = std::clamp(cfg->GetInt32(alias, "targetbar", "th", th_), 0, 14);
        slim_           = cfg->GetBool(alias, "targetbar", "slim", slim_);
    }
    void TargetBarModule::Save(host::Config* cfg, const char* alias) const
    {
        mod::SaveDock(cfg, alias, "targetbar", show_, docked_, locked_, user_);
        ui::SetB(cfg, alias, "targetbar", "strip", docked_);
        ui::SetB(cfg, alias, "targetbar", "resists", showResists_);
        ui::SetB(cfg, alias, "targetbar", "immunities", showImmunities_);
        ui::SetI(cfg, alias, "targetbar", "th", th_);
        ui::SetB(cfg, alias, "targetbar", "slim", slim_);
    }
    auto TargetBarModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "reset")
        {
            user_.x = -1;
            ctx.MarkDirty();
            ctx.Print("Target bar: position reset to top centre.");
            return true;
        }
        if (sub == "info" || sub == "infoopen" || sub == "infoclose")
        {
            // Same flag the book toggles. Opening it is not a settings change.
            if (sub == "infoopen")
                infoOpen_ = true;
            else if (sub == "infoclose")
                infoOpen_ = false;
            else
                infoOpen_ = !infoOpen_;
            return true;
        }
        if (sub == "th" && args.size() > 1)
        {
            th_ = std::clamp(std::atoi(args[1].c_str()), 0, 14);
            ctx.MarkDirty();
            return true;
        }
        if (sub == "slim")
        {
            const std::string v = args.size() > 1 ? ui::Lower(args[1]) : std::string();
            slim_ = ui::OnOff(v, slim_);
            ctx.MarkDirty();
            return true;
        }
        if (sub == "debug")
        {
            ctx.Print("Target bar mobdb: zone " + std::to_string(db_.Zone()) + ", " + (db_.Status().empty() ? std::string("not loaded") : db_.Status()));
            return true;
        }
        if (mod::DockCommand(ctx, "targetbar", args, show_, docked_, locked_))
            return true;
        ctx.Print("/fpui targetbar [show|hide|dock|undock|lock|unlock] | reset | debug");
        return true;
    }
    void TargetBarModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        mod::DockSettings(g, ctx, show_, docked_, locked_);
        bool ch = g.Toggle("Show resistances", "Damage types the target resists (weaknesses always show).", showResists_);
        ch |= g.Toggle("Show immunities", "Status effects the target is immune to.", showImmunities_);
        ch |= g.Toggle("Slim bar", "Only name, HP and distance here; level, detection and resists show on the target ring instead.", slim_);
        if (ch)
            ctx.MarkDirty();
        g.Info("Monster data", db_.Status().empty() ? "mobdb not loaded yet" : db_.Status().c_str());
        ch = g.Slider("Treasure Hunter", "Your TH level, for the drop rates in the monster info window.", th_, 0, 14);
        if (ch)
            ctx.MarkDirty();
        g.Info("Source", "Built in: resources\\farplaneui\\mobdb (from mobdb 2.x and PhoenixXI's server data; no addon needed)");
        g.Info("Monster data", "The book on the right of the bar opens monster info. /fpui mobdb");
    }

    void TargetBarModule::Render(Context& ctx, host::Gui* gui)
    {
        ctx.targetBarRect = Rect{};
        if (!show_)
            return;
        auto* mm    = ctx.core->GetMemoryManager();
        auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
        auto* tgt   = mm != nullptr ? mm->GetTarget() : nullptr;
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        if (ent == nullptr || tgt == nullptr || party == nullptr)
            return;
        uint32_t idx = tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u);
        if (idx >= 2304 || (idx != 0 && ent->GetRawEntity(idx) == nullptr))
            idx = 0;
        if (mod::Zoning(ctx))
            idx = 0;
        // Doors, counters, home points, guide stones...: just the name here (Target > Show on objects shows the full
        // bar); the game's own target cursor marks them and there is no ring.
        const bool object = idx != 0 && !mod::ShowObjects() && mod::IsObject(ent, idx);
        // Baked into the strip, the panel stays up with no target so the strip doesn't jump.
        if (idx == 0 && !docked_)
            return;

        if (user_.x < 0)
            user_ = Rect{(ctx.layout.screenW - user_.w) * 0.5f, user_.y, user_.w, 46.0f};
        // More icons than fit on one line wrap onto extra lines; the panel grows upward by those lines
        // (bottom edge and HP bar stay put). Line count from the last frame (it only changes with the target).
        if (idx == 0)
            lines_ = 1;
        Rect dock = ctx.layout.targetbar;
        // Extra resist lines sit above the name. The name stays in the band, so the window grows up.
        const float rowH = std::max(kIcon, std::ceil(std::max(1.0f, ctx.layout.nameFontPx) * ember::style::TextScaleNow())) + kLineGap;
        const float extra = static_cast<float>(std::max(lines_, 1) - 1) * rowH;
        dock.y -= extra, dock.h += extra;
        auto p = mod::BeginPanel(ctx, gui, "##fpui_targetbar", nullptr, docked_, dock, user_, locked_, 0.82f, false, 0, true, true);
        if (p.open)
        {
            const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
            ctx.targetBarRect = Rect{wp.x, wp.y, ws.x, ws.y}; // the target debuff row sits on top of it
            const PillInner in = DockPill(ctx.layout, ctx.layout.targetIn, docked_, Rect{wp.x, wp.y, ws.x, ws.y}, true);
            if (idx == 0)
            {
                InfoCaret(ctx, gui, InfoGate::Empty);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(1.0f, ctx.layout.nameFontPx));
                    const float top = TextTopInBand(in.band, gui->GetTextLineHeight());
                    const Rgba dim{art::amber.r, art::amber.g, art::amber.b, 0.55f};
                    ember::Text(gui, ImVec2(in.text.x, top), dim, Ellipsize(gui, "No target", std::max(8.0f, in.text.w)).c_str());
                }
                DrawHpTrack(ctx, gui, in, 0.0f, art::amber);
            }
            else if (object)
            {
                InfoCaret(ctx, gui, InfoGate::Blocked);
                const char* nm = ent->GetName(idx);
                const float npcW = NpcDetails::Shared().ButtonWidth(ctx, gui, idx); // 0: no NPC details for it
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(1.0f, ctx.layout.nameFontPx));
                    const float top = TextTopInBand(in.band, gui->GetTextLineHeight());
                    ember::Text(gui, ImVec2(in.text.x, top), art::gold_hi, Ellipsize(gui, nm != nullptr && nm[0] != '\0' ? nm : "Object", std::max(8.0f, in.text.w - npcW)).c_str());
                    NpcDetails::Shared().Button(ctx, gui, idx, in.text.x + in.text.w, top, gui->GetTextLineHeight());
                }
                DrawHpTrack(ctx, gui, in, 0.0f, art::amber);
            }
            else
                RenderTarget(ctx, gui, idx);
        }
        mod::EndPanel(p, &user_, docked_, ctx, "targetbar");
        if (infoOpen_ && idx != 0 && !object)
            RenderInfo(ctx, gui);
        NpcDetails::Shared().Window(ctx, gui, idx);
    }

    auto TargetBarModule::InfoCaret(Context& ctx, host::Gui* gui, InfoGate gate) -> float
    {
        const ImVec2 wp = gui->GetWindowPos();
        const ImVec2 ws = gui->GetWindowSize();
        const float scale = ScreenScale(ctx);
        // The book is the cap PlaceTopPills put inside the pill, not the grown window.
        const PillInner in = DockPill(ctx.layout, ctx.layout.targetIn, docked_, Rect{wp.x, wp.y, ws.x, ws.y}, true);
        const float x0 = in.cap.x;
        const float capW = std::max(1.0f, in.cap.w);
        const float capH = std::max(1.0f, in.cap.h);
        const float capY = in.cap.y;
        const bool known = gate == InfoGate::Known;
        const bool x2 = ember::usab::host::DrawScale("target", scale) >= 1.5f;

        gui->PushClipRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), false);
        gui->SetCursorScreenPos(ImVec2(x0, capY));
        const bool hit = gui->InvisibleButton("##mobinfo", ImVec2(capW, capH));
        const bool hover = gui->IsItemHovered();
        const bool down = hover && gui->IsItemActive();
        if (hover)
        {
            if (gate == InfoGate::Empty)
                gui->SetTooltip("No target");
            else if (!known)
                gui->SetTooltip("No monster data for this target");
            else
                gui->SetTooltip("MobDB\nOpen bestiary  ·  /fpui mobdb");
        }
        if (hit && known)
            infoOpen_ = !infoOpen_;

        const auto& t = ember::T();
        if (known && (hover || infoOpen_ || down))
        {
            const float washA = down ? 0.22f : infoOpen_ ? 0.16f : 0.08f;
            const Rgba wash = down || infoOpen_ ? Rgba{t.amber.r, t.amber.g, t.amber.b, washA} : Rgba{t.ivory.r, t.ivory.g, t.ivory.b, washA};
            ember::RoundRect(gui, ImVec2(x0, capY), ImVec2(capW, capH), wash, Rgba{0, 0, 0, 0}, Fl(10.0f, scale), 0.0f);
        }
        ui::ImageAt(gui, ctx.white, ImVec2(in.divider.x, in.divider.y), ImVec2(std::max(1.0f, in.divider.w), std::max(1.0f, in.divider.h)),
            ImVec2(0, 0), ImVec2(1, 1), t.amber, known ? 0.9f : 0.35f);

        const char* stem = "mobdb_disabled";
        if (known)
        {
            if (down)
                stem = "mobdb_pressed";
            else if (infoOpen_)
                stem = "mobdb_open";
            else if (hover)
                stem = "mobdb_hover";
            else
                stem = "mobdb_idle";
        }
        IDirect3DTexture8* tex = BookTex(ctx, stem, x2);
        if (tex == nullptr && known)
            tex = BookTex(ctx, "mobdb_idle", x2);
        if (tex == nullptr)
            tex = BookTex(ctx, "mobdb_disabled", x2);
        if (tex != nullptr)
            ui::ImageAt(gui, tex, ImVec2(in.icon.x, in.icon.y), ImVec2(in.icon.w, in.icon.h), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, known ? 1.0f : 0.85f);
        gui->PopClipRect();
        return in.rightNums.x + in.rightNums.w;
    }

    // Mob info window (the up caret on the target bar): everything the built-in monster data has on
    // the current target - index and server id, whether it is a placeholder, levels, aggro /
    // detection, respawn, weaknesses, immunities, drops at your treasure hunter level and the steal
    // list. Follows the target while it's open.
    void TargetBarModule::RenderInfo(Context& ctx, host::Gui* gui)
    {
        auto* mm  = ctx.core->GetMemoryManager();
        auto* ent = mm->GetEntity();
        auto* tgt = mm->GetTarget();
        uint32_t idx = tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u);
        if (idx == 0 || idx >= 2304 || ent->GetRawEntity(idx) == nullptr || (ent->GetSpawnFlags(idx) & 0x10u) == 0)
            return; // only monsters; stays open, shows again on the next one
        const char* name      = ent->GetName(idx);
        const MobInfo* info   = db_.Find(idx, name);
        const MobServer* srv  = db_.Server(ent->GetServerId(idx), name);
        const uint32_t sid    = ent->GetServerId(idx);
        const NmRecord* asPh  = db_.Placeholder(sid);
        const NmRecord* asNm  = db_.Notorious(sid);
        if (info == nullptr && srv == nullptr && asPh == nullptr && asNm == nullptr)
            return;
        const auto& t = ember::T();
        const std::string icons = ctx.resourceDir + "mobdb\\icons\\";
        auto* res = ctx.core->GetResourceManager();
        auto itemName = [&](int id) -> std::string {
            host::Item* it = res->GetItemById(static_cast<uint32_t>(id));
            return it != nullptr && it->Name[0] != nullptr && it->Name[0][0] != '\0' ? it->Name[0] : "Item #" + std::to_string(id);
        };
        auto clock = [](int s) -> std::string {
            char b[32]{};
            if (s >= 3600)
                ::sprintf_s(b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
            else
                ::sprintf_s(b, "%d:%02d", s / 60, s % 60);
            return b;
        };

        if (infoPos_.x < 0)
            infoPos_ = ImVec2(ctx.layout.targetbar.x, std::max(40.0f, ctx.layout.targetbar.y - 420.0f));
        gui->SetNextWindowPos(infoPos_, ImGuiCond_Appearing);
        gui->SetNextWindowSizeConstraints(ImVec2(320, 60), ImVec2(380, ctx.layout.screenH * 0.8f));
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(t.glass));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(t.edge));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(t.ivory));
        gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
        if (gui->Begin("##fpui_mobinfo", &infoOpen_, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing))
        {
            infoPos_ = gui->GetWindowPos();
            const Rgba section = t.amber, label = t.muted, faint = t.dim;
            auto head = [&](const char* text) {
                gui->Dummy(ImVec2(0, 4));
                gui->TextColored(ToVec4(section), "%s", text);
                const ImVec2 p = gui->GetCursorScreenPos();
                ui::ImageAt(gui, ctx.white, p, ImVec2(gui->GetContentRegionAvail().x, 1), ImVec2(0, 0), ImVec2(1, 1), section, 0.18f);
                gui->Dummy(ImVec2(0, 3));
            };
            // Title: name, level, NM, close. The name the game shows comes first: the data's can be a server template's
            // ("Enchanted Bones blm") or a retail name the server re-used ("Locus Tomb Worm" for a Tomb Worm).
            const std::string title = name != nullptr && name[0] != '\0' ? std::string(name)
                                    : srv != nullptr                    ? srv->name
                                    : info != nullptr                   ? info->name
                                                                        : std::string();
            gui->TextColored(ToVec4(t.ivory), "%s", title.c_str());
            if (info != nullptr && info->maxLevel > 0)
            {
                gui->SameLine(0.0f, 10.0f);
                if (info->minLevel == info->maxLevel)
                    gui->TextColored(ToVec4(t.amber), "Lv.%d", info->maxLevel);
                else
                    gui->TextColored(ToVec4(t.amber), "Lv.%d-%d", info->minLevel, info->maxLevel);
            }
            if ((info != nullptr && info->notorious) || (srv != nullptr && srv->notorious))
            {
                gui->SameLine(0.0f, 8.0f);
                gui->TextColored(ToVec4(t.ember), "NM");
            }
            gui->SameLine(std::max(gui->GetCursorPosX() + 8.0f, gui->GetWindowWidth() - 14.0f - 22.0f));
            if (gui->SmallButton("x##mobinfo"))
                infoOpen_ = false;

            // Identity, same sources as mobdb's details:DrawInfo and placeholders:Lookup.
            // Index is the target index. Id is the server id. A mob is a placeholder when that id is
            // on the PH list and its strongest link is Placeholder or Lottery (a lottery lock or an
            // inactive entry never pops, so those stay No).
            gui->TextColored(ToVec4(label), "Index");
            gui->SameLine(0.0f, 8.0f);
            gui->TextColored(ToVec4(t.ivory), "%u[0x%X]", idx, idx);
            gui->TextColored(ToVec4(label), "Id");
            gui->SameLine(0.0f, 8.0f);
            gui->TextColored(ToVec4(t.ivory), "%u[0x%08X]", sid, sid);
            std::string phKind = "Inactive";
            if (asPh != nullptr)
            {
                const auto rank = [](const std::string& ty) {
                    return ty == "Placeholder" ? 4 : ty == "Lottery" ? 3 : ty == "Lottery lock" ? 2 : ty == "Inactive" ? 1 : 0;
                };
                for (const auto& l : asPh->links)
                    if (rank(l.type) > rank(phKind))
                        phKind = l.type;
            }
            const bool isPlaceholder = phKind == "Placeholder" || phKind == "Lottery";
            gui->TextColored(ToVec4(label), "Placeholder");
            gui->SameLine(0.0f, 8.0f);
            if (!isPlaceholder)
                gui->TextColored(ToVec4(faint), "No");
            else if (phKind == "Lottery")
                gui->TextColored(ToVec4(ember::Hex(0xf2c45aff)), "Yes, lottery");
            else
                gui->TextColored(ToVec4(t.ok), "Yes");

            // Behaviour.
            if (info != nullptr)
            {
                std::string how = info->aggro ? "Aggressive" : "Passive";
                if (info->link)
                    how += ", links";
                std::string detect;
                auto add = [&](bool on, const char* what) {
                    if (on)
                        detect += (detect.empty() ? "" : ", ") + std::string(what);
                };
                add(info->trueSight, "true sight");
                add(info->sight && !info->trueSight, "sight");
                add(info->sound, "sound");
                add(info->magic, "magic");
                add(info->scent, "scent");
                add(info->blood, "low HP");
                add(info->ja, "job abilities");
                gui->TextColored(ToVec4(info->aggro ? t.bad : t.ok), "%s", how.c_str());
                if (!detect.empty())
                {
                    gui->SameLine(0.0f, 6.0f);
                    gui->TextColored(ToVec4(label), "- detects %s", detect.c_str());
                }
            }
            // Respawn / spawn conditions.
            {
                int mn = srv != nullptr ? srv->respawnMin : (info != nullptr ? info->respawn : 0);
                int mx = srv != nullptr ? srv->respawnMax : mn;
                std::string rs = mn <= 0 ? "Scripted spawn" : mx > mn ? clock(mn) + " to " + clock(mx) : clock(mn);
                if (asNm != nullptr)
                    for (const auto& l : asNm->links)
                        if (l.type == "Placeholder" || l.type == "Lottery")
                            rs = "Via placeholder (see PH)";
                gui->TextColored(ToVec4(label), "Respawn");
                gui->SameLine(0.0f, 8.0f);
                gui->TextColored(ToVec4(t.ivory), "%s", rs.c_str());
                if (srv != nullptr && !srv->spawnTypes.empty())
                {
                    std::string st;
                    for (const auto& s : srv->spawnTypes)
                        st += (st.empty() ? "" : ", ") + s;
                    gui->SameLine(0.0f, 8.0f);
                    gui->TextColored(ToVec4(faint), "(%s)", st.c_str());
                }
            }
            // NM placeholder / lottery data.
            if (asPh != nullptr || asNm != nullptr)
            {
                const Rgba kPh = t.ok, kLottery = ember::Hex(0xf2c45aff), kLock = t.dim, kNm = t.ember;
                auto typeCol = [&](const std::string& ty) {
                    return ty == "Placeholder" ? kPh : ty == "Lottery" ? kLottery : ty == "Notorious" ? kNm : kLock;
                };
                // Strongest relationship as the type (a PH can feed several NMs).
                std::string kind = asNm != nullptr ? "Notorious Monster" : "Inactive";
                if (asNm == nullptr)
                {
                    const auto rank = [](const std::string& ty) { return ty == "Placeholder" ? 4 : ty == "Lottery" ? 3 : ty == "Lottery lock" ? 2 : 1; };
                    for (const auto& l : asPh->links)
                        if (rank(l.type) > rank(kind))
                            kind = l.type;
                }
                head("Notorious monster data");
                gui->TextColored(ToVec4(label), "NM type");
                gui->SameLine(0.0f, 8.0f);
                gui->TextColored(ToVec4(asNm != nullptr ? kNm : typeCol(kind)), "%s", kind.c_str());
                const NmRecord* rec = asNm != nullptr ? asNm : asPh;
                if (!MobDb::SameName(name, rec->name.c_str()))
                {
                    gui->SameLine(0.0f, 6.0f);
                    gui->TextColored(ToVec4(t.bad), "(unverified: the server data has %s here)", rec->name.c_str());
                }
                auto cooldown = [&](const NmLink& l) -> std::string {
                    auto fmt = [](int s) {
                        char b[16]{};
                        if (s >= 3600 && s % 3600 == 0)
                            ::sprintf_s(b, "%dh", s / 3600);
                        else if (s >= 3600)
                            ::sprintf_s(b, "%dh%02dm", s / 3600, s / 60 % 60);
                        else
                            ::sprintf_s(b, "%dm", s / 60);
                        return std::string(b);
                    };
                    if (l.cooldownMin <= 0)
                        return {};
                    return l.cooldownMax > l.cooldownMin ? fmt(l.cooldownMin) + "-" + fmt(l.cooldownMax) : fmt(l.cooldownMin);
                };
                gui->PushTextWrapPos(gui->GetCursorPosX() + 340.0f);
                if (asPh != nullptr)
                    for (const auto& l : asPh->links)
                    {
                        if (l.type == "Lottery lock" || l.type == "Inactive")
                        {
                            gui->TextColored(ToVec4(label), "Never pops");
                            gui->SameLine(0.0f, 8.0f);
                            gui->TextColored(ToVec4(kLock), "%s [%u] (%s)", l.name.c_str(), l.id & 0xFFF,
                                l.type == "Inactive" ? "listed, but never rolls" : "lottery lock only");
                            continue;
                        }
                        std::string d = l.name + " [" + std::to_string(l.id & 0xFFF) + "]";
                        if (l.chance > 0)
                        {
                            char c[16]{};
                            ::sprintf_s(c, ", %g%%", l.chance);
                            d += c;
                        }
                        if (const std::string cd = cooldown(l); !cd.empty() && l.type == "Placeholder")
                            d += ", " + cd + " window";
                        if (l.nightOnly)
                            d += ", night only";
                        else if (l.dayOnly)
                            d += ", day only";
                        if (l.status == "conditional")
                            d += ", conditional";
                        gui->TextColored(ToVec4(label), "Pops");
                        gui->SameLine(0.0f, 8.0f);
                        gui->TextColored(ToVec4(typeCol(l.type)), "%s", d.c_str());
                    }
                if (asNm != nullptr)
                    for (const auto& l : asNm->links)
                    {
                        // Up nearby? Only entities in the client's range are in memory.
                        const uint32_t pi = l.id & 0xFFF;
                        const bool up     = ent->GetServerId(pi) == l.id && ent->GetRawEntity(pi) != nullptr && (ent->GetRenderFlags0(pi) & 0x200u) != 0 &&
                                        ent->GetHPPercent(pi) > 0;
                        gui->TextColored(ToVec4(label), l.type == "Lottery lock" ? "Lock" : "PH");
                        gui->SameLine(0.0f, 8.0f);
                        if (up)
                            gui->TextColored(ToVec4(kPh), "%s [%u] %s - up %u%%", l.name.c_str(), pi, l.type.c_str(), static_cast<unsigned>(ent->GetHPPercent(pi)));
                        else
                            gui->TextColored(ToVec4(t.ivory), "%s [%u] %s", l.name.c_str(), pi, l.type.c_str());
                    }
                gui->PopTextWrapPos();
            }

            // Weak / resists.
            if (info != nullptr)
            {
                bool any = false;
                for (int i = 0; i < MobInfo::kModCount; ++i)
                    any |= std::abs(info->mods[i] - 1.0f) >= 0.01f;
                if (any)
                {
                    head("Damage taken");
                    int col = 0;
                    for (int i = 0; i < MobInfo::kModCount; ++i)
                    {
                        const float m = info->mods[i];
                        if (std::abs(m - 1.0f) < 0.01f)
                            continue;
                        if (col++ % 3 != 0)
                            gui->SameLine(0.0f, 14.0f);
                        if (IDirect3DTexture8* ic = ctx.textures->File(icons + MobInfo::kModNames[i] + ".png"); ic != nullptr)
                        {
                            const ImVec2 p = gui->GetCursorScreenPos();
                            ui::ImageAt(gui, ic, p, ImVec2(16, 16), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                            gui->Dummy(ImVec2(16, 16));
                            gui->SameLine(0.0f, 4.0f);
                        }
                        gui->TextColored(ToVec4(m > 1.0f ? kWeak : kResist), "%s %+d%%", MobInfo::kModNames[i], static_cast<int>(std::lround((m - 1.0f) * 100.0f)));
                    }
                }
                if (info->immunities != 0)
                {
                    head("Immune to");
                    std::string im;
                    for (const auto& x : kImmunities)
                        if ((info->immunities & x.flag) != 0)
                            im += (im.empty() ? "" : ", ") + std::string(x.label);
                    gui->PushTextWrapPos(gui->GetCursorPosX() + 340.0f);
                    gui->TextColored(ToVec4(t.ivory), "%s", im.c_str());
                    gui->PopTextWrapPos();
                }
            }
            // Drops (treasure hunter level selector) and steal.
            if (srv != nullptr)
            {
                head("Drops");
                gui->SameLine(std::max(gui->GetCursorPosX() + 8.0f, gui->GetWindowWidth() - 14.0f - 96.0f));
                if (gui->SmallButton("<##th"))
                    th_ = std::max(0, th_ - 1), ctx.MarkDirty();
                gui->SameLine(0.0f, 4.0f);
                gui->TextColored(ToVec4(t.amber), "TH %d", th_);
                gui->SameLine(0.0f, 4.0f);
                if (gui->SmallButton(">##th"))
                    th_ = std::min(14, th_ + 1), ctx.MarkDirty();
                const auto lines = db_.Drops(*srv, th_);
                if (lines.empty())
                    gui->TextColored(ToVec4(faint), "Nothing.");
                for (const auto& l : lines)
                {
                    gui->TextColored(ToVec4(t.ivory), "%s", itemName(l.item).c_str());
                    gui->SameLine(260.0f);
                    gui->TextColored(ToVec4(l.rate >= 100.0 ? t.ok : t.amber), "%s", l.text.c_str());
                }
                head(srv->stealAudit ? "Steal (unconfirmed)" : "Steal");
                if (srv->steal.empty())
                    gui->TextColored(ToVec4(faint), "Nothing to steal.");
                for (const int id : srv->steal)
                {
                    gui->TextColored(ToVec4(t.ivory), "%s", itemName(id).c_str());
                    if (srv->steal.size() > 1)
                    {
                        gui->SameLine(260.0f);
                        gui->TextColored(ToVec4(faint), "1 of %zu", srv->steal.size());
                    }
                }
            }
            else if (info != nullptr && !info->drops.empty())
            {
                head("Drops");
                for (const int id : info->drops)
                    gui->TextColored(ToVec4(t.ivory), "%s", itemName(id).c_str());
                gui->TextColored(ToVec4(faint), "(no server data here: rates and steal unknown)");
            }
        }
        gui->End();
        gui->PopStyleVar(3);
        gui->PopStyleColor(3);
    }

    // Row 1: name, level, NM | aggro/detection icons | weaknesses, resistances, immunities ... HP%  distance.
    // Row 2: HP bar.
    void TargetBarModule::RenderTarget(Context& ctx, host::Gui* gui, uint32_t idx)
    {
        auto* mm    = ctx.core->GetMemoryManager();
        auto* ent   = mm->GetEntity();
        auto* party = mm->GetParty();
        const std::string install = InstallDir(ctx.core);
        db_.Load(ctx.resourceDir + "mobdb\\", party->GetMemberZone(0));
        const char* name    = ent->GetName(idx);
        const bool monster  = (ent->GetSpawnFlags(idx) & 0x10u) != 0;
        const MobInfo* info = monster && !slim_ ? db_.Find(idx, name) : nullptr; // slim: level / detection / resists are on the ring
        const std::string icons = ctx.resourceDir + "mobdb\\icons\\";
        (void)install;

        Rgba nameColor = art::gold_hi;
        if (monster)
        {
            const uint32_t claim = ent->GetClaimStatus(idx);
            if (claim != 0)
            {
                nameColor = kClaimedOther;
                for (uint32_t i = 0; i < 18; ++i)
                    if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == claim)
                        nameColor = kClaimedParty;
            }
        }
        const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
        const PillInner in = DockPill(ctx.layout, ctx.layout.targetIn, docked_, Rect{wp.x, wp.y, ws.x, ws.y}, true);
        const float scale = ScreenScale(ctx);
        const bool known = monster && (db_.Find(idx, name) != nullptr || db_.Server(ent->GetServerId(idx), name) != nullptr ||
                                          db_.Placeholder(ent->GetServerId(idx)) != nullptr || db_.Notorious(ent->GetServerId(idx)) != nullptr);
        const float textStop = InfoCaret(ctx, gui, known ? InfoGate::Known : InfoGate::Blocked);
        float lineH = std::max(1.0f, ctx.layout.nameFontPx);
        float textTop = in.band.y;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, lineH);
            lineH = gui->GetTextLineHeight();
            textTop = TextTopInBand(in.band, lineH);
        }
        const int pct = static_cast<int>(ent->GetHPPercent(idx));
        char right[48]{};
        ::sprintf_s(right, "%d%%   %.1f'", pct, static_cast<double>(std::sqrt(std::max(0.0f, ent->GetDistance(idx)))));
        float rightW = 0.0f;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(1.0f, ctx.layout.numFontPx));
            rightW = gui->CalcTextSize(right).x;
            // Same top as the name. Right edge is the cap minus the number pad.
            ember::Text(gui, ImVec2(textStop - rightW, textTop), art::gold_hi, right);
        }
        const float firstEdge = textStop - rightW - Fl(8.0f, scale);

        char lv[24]{};
        if (info != nullptr && info->maxLevel > 0)
        {
            if (info->minLevel == info->maxLevel)
                ::sprintf_s(lv, "Lv.%d", info->maxLevel);
            else
                ::sprintf_s(lv, "Lv.%d-%d", info->minLevel, info->maxLevel);
        }
        float reserved = 0.0f;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(1.0f, ctx.layout.bodyFontPx));
            if (lv[0] != '\0')
                reserved += gui->CalcTextSize(lv).x + 6.0f;
            if (info != nullptr && info->notorious)
                reserved += gui->CalcTextSize("NM").x + 6.0f;
        }
        const float npcW = monster ? 0.0f : NpcDetails::Shared().ButtonWidth(ctx, gui, idx); // 0: no NPC details for it
        reserved += npcW > 0.0f ? npcW + 6.0f : 0.0f;
        std::string shownName;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(1.0f, ctx.layout.nameFontPx));
            shownName = Ellipsize(gui, name != nullptr ? name : "", std::max(8.0f, firstEdge - in.text.x - reserved - 6.0f));
        }

        Flow r{gui, ctx, {}, 0.0f};
        r.Text(shownName.c_str(), nameColor, false, 1);
        if (lv[0] != '\0')
            r.Text(lv, art::amber, false, 0);
        if (info != nullptr && info->notorious)
            r.Text("NM", art::ember, false, 0);
        if (info != nullptr)
        {
            r.Gap(4.0f);
            r.Icon(icons + (info->aggro ? "AggroNQ.png" : "PassiveNQ.png"), info->aggro ? "Aggressive" : "Passive");
            if (info->link)
                r.Icon(icons + "Link.png", "Links");
            if (info->trueSight)
                r.Icon(icons + "TrueSight.png", "True sight");
            else if (info->sight)
                r.Icon(icons + "Sight.png", "Detects by sight");
            if (info->sound)
                r.Icon(icons + "Sound.png", "Detects by sound");
            if (info->scent)
                r.Icon(icons + "Scent.png", "Detects by scent");
            if (info->blood)
                r.Icon(icons + "Blood.png", "Detects low HP");
            if (info->magic)
                r.Icon(icons + "Magic.png", "Detects magic");
            if (info->ja)
                r.Icon(icons + "JA.png", "Detects job abilities");
            r.Gap(8.0f);
            // Damage taken: > 1 is a weakness, < 1 a resistance (e.g. 1.25 -> +25%, 0.875 -> -12%).
            for (int i = 0; i < MobInfo::kModCount; ++i)
            {
                const float m = info->mods[i];
                if (std::abs(m - 1.0f) < 0.01f || (m < 1.0f && !showResists_))
                    continue;
                char tip[64]{}, label[16]{};
                ::sprintf_s(tip, "%s: takes %d%% damage", MobInfo::kModNames[i], static_cast<int>(std::lround(m * 100.0f)));
                ::sprintf_s(label, "%+d%%", static_cast<int>(std::lround((m - 1.0f) * 100.0f)));
                r.Icon(icons + MobInfo::kModNames[i] + ".png", tip);
                r.Text(label, m > 1.0f ? kWeak : kResist, true, 3); // icon and value stay together
            }
            if (showImmunities_ && info->immunities != 0)
            {
                r.Gap(4.0f);
                for (const auto& im : kImmunities)
                    if ((info->immunities & im.flag) != 0)
                    {
                        char tip[48]{};
                        ::sprintf_s(tip, "Immune: %s", im.label);
                        r.Icon(icons + im.icon + ".png", tip);
                    }
            }
        }
        if (monster && !slim_)
        {
            r.Gap(8.0f);
            const auto magic = targetbar::MagicLandBadges(ctx, idx, name); // [0] is the "Magic" label; [1] stays beside it
            for (size_t i = 0; i < magic.size(); ++i)
                r.Text(magic[i].text.c_str(), magic[i].label ? art::amber : magic[i].better ? kWeak : kResist, i == 1, magic[i].label ? 0 : 3, magic[i].tip.c_str());
        }
        // Line 1 stops short of the HP% / distance. Later lines stop at the book, not under it.
        lines_ = r.Layout(ImVec2(in.text.x, textTop), firstEdge, textStop, lineH, true);
        NpcDetails::Shared().Button(ctx, gui, idx, firstEdge, textTop, lineH);
        const float hp = static_cast<float>(pct) / 100.0f;
        DrawHpTrack(ctx, gui, in, hp, hp > 0.5f ? Rgba{0.55f, 0.82f, 0.62f, 1.0f} : hp > 0.25f ? art::amber : ctx.palette->danger);
    }
} // namespace farplaneui
