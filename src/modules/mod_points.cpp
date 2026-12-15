/**
 * Farplane UI - points strip.
 *
 * Port of the points addon by Shinzaku (Ashita4-Addons, BSD-style licence), itself based on the
 * Pointwatch addon by Byrthnoth. Same data and layout as the user's points bar:
 *   [Job Lv] XP cur/next [merits] (XP/hr) lvl in H:MM XP chain > n (time) | CP JP (JP/hr) CP chain (lv 99) |
 *   with the XP (or LP) progress bar underneath. (Gil lives under the equipment grid.)
 * XP, LP and merits are read from host::Player each frame; kills and chains come from packet 0x02D
 * (offsets as in points.lua, converted to 0-based).
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../ember_style.h"
#include "../ember_rail.h"
#include "../pointsmath.hpp"

#include <chrono>
#include <cmath>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kJobs[] = {"---", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG",
            "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};

        // Experience chain windows by job level (seconds for chain 0..5+), from points' globals.lua.
        struct ChainWindow
        {
            int maxLevel;
            int seconds[6];
        };
        constexpr ChainWindow kXpChain[] = {{9, {50, 40, 30, 20, 10, 10}}, {19, {100, 80, 60, 40, 20, 20}}, {29, {150, 120, 90, 60, 30, 30}},
            {39, {200, 160, 120, 80, 40, 40}}, {49, {250, 200, 150, 100, 50, 50}}, {59, {300, 240, 180, 120, 60, 60}},
            {99, {350, 280, 210, 140, 70, 70}}};

        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        auto U16(const uint8_t* d, uint32_t size, uint32_t o) -> uint32_t { return o + 2 <= size ? static_cast<uint32_t>(d[o] | (d[o + 1] << 8)) : 0; }
        auto U32(const uint8_t* d, uint32_t size, uint32_t o) -> uint32_t
        {
            return o + 4 <= size ? static_cast<uint32_t>(d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (static_cast<uint32_t>(d[o + 3]) << 24)) : 0;
        }
        // 1234567 -> "1,234,567"
        auto Sep(uint64_t v) -> std::string
        {
            std::string s = std::to_string(v);
            for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
                s.insert(static_cast<size_t>(i), ",");
            return s;
        }
        // 12345 -> "12.3k"
        auto Abbrev(double v) -> std::string
        {
            char b[32]{};
            if (v >= 1000000.0)
                ::sprintf_s(b, "%.1fM", v / 1000000.0);
            else if (v >= 1000.0)
                ::sprintf_s(b, "%.1fk", v / 1000.0);
            else
                ::sprintf_s(b, "%.0f", v);
            return b;
        }
        // Average value per kill over the average gap (including the time since the last kill), per hour.
        auto PerHour(const std::vector<PointsModule::Kill>& kills, double last) -> double
        {
            if (kills.empty())
                return 0.0;
            double value = 0, gaps = 0;
            for (const auto& k : kills)
                value += k.value, gaps += k.gap;
            const double avgGap = (gaps + (Now() - last)) / static_cast<double>(kills.size() + 1);
            return avgGap > 0 ? value / static_cast<double>(kills.size()) * 3600.0 / avgGap : 0.0;
        }
        void AddKill(std::vector<PointsModule::Kill>& kills, double& last, uint32_t value)
        {
            const double now = Now();
            kills.push_back({last != 0 ? now - last : 1.0, value});
            if (kills.size() > 200)
                kills.erase(kills.begin());
            last = now;
        }

    } // namespace

    void PointsModule::ClearRates(void)
    {
        xpKills_.clear();
        cpKills_.clear();
        lastXpKill_ = lastCpKill_ = 0;
        xpChain_ = cpChain_ = 0;
        xpChainEnd_ = cpChainEnd_ = 0;
    }

    // Every reset path (the strip's button, its Shift-click, settings, /fpui points reset) says so in chat.
    void PointsModule::ResetRates(Context& ctx)
    {
        ClearRates();
        ctx.Print("Points: XP/hr, CP/hr and chains reset.");
    }

    void PointsModule::Load(host::Config* cfg, const char* alias)
    {
        mod::LoadDock(cfg, alias, "points", show_, docked_, locked_, user_);
    }
    void PointsModule::Save(host::Config* cfg, const char* alias) const
    {
        mod::SaveDock(cfg, alias, "points", show_, docked_, locked_, user_);
    }
    auto PointsModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "reset")
        {
            ResetRates(ctx);
            return true;
        }
        if (mod::DockCommand(ctx, "points", args, show_, docked_, locked_))
            return true;
        ctx.Print("/fpui points [show|hide|dock|undock|lock|unlock] | reset (clears XP/hr, CP/hr, and chain timers)");
        return true;
    }
    void PointsModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        mod::DockSettings(g, ctx, show_, docked_, locked_);
        if (g.Button("Reset rates", "Clear the XP/hr, CP/hr, and chain timers. The bar stays on your current XP.", "Reset"))
            ResetRates(ctx);
        g.Info("Credits", "Port of the points addon (Shinzaku), based on Pointwatch by Byrthnoth.");
    }

    void PointsModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        auto* mm     = ctx.core->GetMemoryManager();
        auto* party  = mm != nullptr ? mm->GetParty() : nullptr;
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        if (data == nullptr || party == nullptr || player == nullptr)
            return;
        if (id == 0x02D) // action message: points gained
        {
            if (U32(data, size, 0x04) != party->GetMemberServerId(0))
                return;
            const uint32_t value = U32(data, size, 0x10), chain = U32(data, size, 0x14);
            const uint32_t msg   = U16(data, size, 0x18) % 1024;
            if (msg == 8 || msg == 105 || msg == 253 || msg == 371 || msg == 372) // experience / limit points
            {
                AddKill(xpKills_, lastXpKill_, value);
                xpChain_ = chain;
                const int level = player->GetMainJobLevel();
                int window      = 60;
                for (const auto& w : kXpChain)
                    if (level <= w.maxLevel)
                    {
                        window = w.seconds[std::min<uint32_t>(chain, 5)];
                        break;
                    }
                xpChainEnd_ = Now() + window;
            }
            else if (msg == 718 || msg == 735) // capacity points
            {
                AddKill(cpKills_, lastCpKill_, value);
                cpChain_    = chain;
                cpChainEnd_ = Now() + 30.0;
            }
        }
    }

    void PointsModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_)
            return;
        auto* mm     = ctx.core->GetMemoryManager();
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        if (player == nullptr)
            return;
        const double now = Now();
        if (now > xpChainEnd_)
            xpChain_ = 0;
        if (now > cpChainEnd_)
            cpChain_ = 0;

        const uint8_t job  = player->GetMainJob();
        const int level    = player->GetMainJobLevel();
        const uint32_t exp = player->GetExpCurrent(), tnl = player->GetExpNeeded();
        // Limit point mode, as points decides it.
        const bool lp = exp == 55999 || ((player->GetIsLimitModeEnabled() || player->GetIsExperiencePointsLocked()) && level >= 75);
        const uint32_t limit = player->GetLimitPoints();
        const int merits = player->GetMeritPoints(), meritsMax = player->GetMeritPointsMax();

        // The row owner sets the width. A long line shrinks to fit, down to 70%. It does not grow the pill.
        struct Seg
        {
            std::string text;
            Rgba color;
        };
        std::vector<Seg> segs;
        char b[96]{};
        ::sprintf_s(b, "%s %d", job < sizeof(kJobs) / sizeof(kJobs[0]) ? kJobs[job] : "???", level);
        segs.push_back({b, art::ember});
        segs.push_back({lp ? "LP " + Sep(limit) + "/10,000" : "XP " + Sep(exp) + "/" + Sep(tnl), art::gold_hi});
        segs.push_back({"[" + std::to_string(merits) + "]", merits >= meritsMax && meritsMax > 0 ? art::ember : art::amber});
        const double xpHour = PerHour(xpKills_, lastXpKill_);
        segs.push_back({lp ? "(" + Abbrev(xpHour / 10000.0) + " merits/hr)" : "(" + Abbrev(xpHour) + " XP/hr)", art::amber});
        if (!lp)
            if (const auto hours = pointsmath::HoursToLevel(exp, tnl, xpHour))
                segs.push_back({"lvl in " + pointsmath::Clock(*hours), art::amber});
        const int xpLeft = static_cast<int>(std::max(0.0, xpChainEnd_ - now));
        ::sprintf_s(b, "%s chain %u (%ds)", lp ? "LP" : "XP", xpChain_, xpLeft);
        segs.push_back({b, xpChain_ > 0 || xpLeft > 0 ? art::orb_cyan : Rgba{art::amber.r, art::amber.g, art::amber.b, 0.6f}});
        if (level >= 99)
        {
            segs.push_back({"|", Rgba{art::amber.r, art::amber.g, art::amber.b, 0.35f}});
            const uint32_t cp = player->GetCapacityPoints(job), jp = player->GetJobPoints(job);
            segs.push_back({"CP " + Sep(cp) + "/30,000", art::gold_hi});
            segs.push_back({"JP " + std::to_string(jp), art::amber});
            segs.push_back({"(" + Abbrev(PerHour(cpKills_, lastCpKill_) / 30000.0) + " JP/hr)", art::amber});
            ::sprintf_s(b, "CP chain %u (%ds)", cpChain_, static_cast<int>(std::max(0.0, cpChainEnd_ - now)));
            segs.push_back({b, cpChain_ > 0 ? art::orb_cyan : Rgba{art::amber.r, art::amber.g, art::amber.b, 0.6f}});
        }
        // The row owner sets this rect. Do not grow it: XP stays the same width as the target bar.
        const Rect dock = ctx.layout.points;

        auto p = mod::BeginPanel(ctx, gui, "##fpui_points", nullptr, docked_, dock, user_, locked_, 0.82f, false, 0, true, true);
        if (p.open)
        {
            const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
            const PillInner in = DockPill(ctx.layout, ctx.layout.pointsIn, docked_, Rect{wp.x, wp.y, ws.x, ws.y}, false);
            const float bodyPx = std::max(1.0f, ctx.layout.bodyFontPx);
            const float gap = 6.0f;
            const float scale = ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
            const float isz   = std::round(14.0f * std::max(0.75f, scale));
            const float btnGap = std::round(6.0f * scale);
            float textW = 0.0f;
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, bodyPx);
                for (size_t i = 0; i < segs.size(); ++i)
                    textW += (i == 0 ? 0.0f : gap) + gui->CalcTextSize(segs[i].text.c_str()).x;
            }
            const float room = std::max(1.0f, in.text.w - 4.0f - isz - btnGap);
            const float fit = textW > room ? std::max(0.70f, room / textW) : 1.0f;
            // Share the name line's top with the target and the resting bar. The body face is the smaller one.
            float textTop = in.band.y;
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(1.0f, ctx.layout.nameFontPx));
                textTop = TextTopInBand(in.band, gui->GetTextLineHeight());
            }
            float lineH = bodyPx;
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(1.0f, bodyPx * fit));
                lineH = gui->GetTextLineHeight();
                float x = in.text.x;
                for (size_t i = 0; i < segs.size(); ++i)
                {
                    if (i != 0)
                        x += gap;
                    ember::Text(gui, ImVec2(x, textTop), segs[i].color, segs[i].text.c_str());
                    x += gui->CalcTextSize(segs[i].text.c_str()).x;
                }
            }
            // Same reset glyph as the DPS meter. The bar itself is the character's XP and is not cleared.
            {
                const float bx = in.text.x + in.text.w - isz;
                float iy       = std::round(textTop + (lineH - isz) * 0.5f);
                if (iy < in.band.y)
                    iy = in.band.y;
                gui->SetCursorScreenPos(ImVec2(bx, iy));
                // The click comes from the button itself: the icon drawn below is an item too, so IsItemClicked after
                // it asked about the image and never fired.
                const bool clicked = gui->InvisibleButton("##fpui_points_reset", ImVec2(isz, isz));
                const bool hover   = gui->IsItemHovered();
                const bool down  = hover && gui->IsMouseDown(ImGuiMouseButton_Left);
                const char* res  = scale > 1.25f ? "@2x" : "";
                const char* state = down ? "pressed" : hover ? "hover" : "idle";
                char file[128]{};
                ::sprintf_s(file, "ember_dock\\textures\\dps\\dps_reset_%s_14%s.png", state, res);
                IDirect3DTexture8* tex = ctx.textures != nullptr ? ctx.textures->File(ctx.resourceDir + file) : nullptr;
                if (tex == nullptr && ctx.textures != nullptr)
                {
                    ::sprintf_s(file, "ember_dock\\icons\\dps_reset_idle_14%s.png", res);
                    tex = ctx.textures->File(ctx.resourceDir + file);
                }
                if (hover)
                    ember::RoundRect(gui, ImVec2(bx - 2.0f, iy - 2.0f), ImVec2(isz + 4.0f, isz + 4.0f), ember::Hex(0xffb06726), ember::Hex(0xe8c27acc), 6.0f, 1.0f);
                if (tex != nullptr)
                    ui::ImageAt(gui, tex, ImVec2(bx, iy), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, 1.0f);
                else
                    ember::RoundRect(gui, ImVec2(bx, iy), ImVec2(isz, isz), ember::T().track, ember::T().amber, isz * 0.5f, 1.0f);
                if (hover)
                    ember::rail::Tip(gui, "Reset XP/hr, CP/hr, and chains (Shift-click: no confirm)");
                if (clicked)
                {
                    if (gui->GetIO().KeyShift)
                        ResetRates(ctx);
                    else
                        gui->OpenPopup("##fpui_points_clear");
                }
                if (gui->BeginPopup("##fpui_points_clear"))
                {
                    gui->TextUnformatted("Clear XP/hr, CP/hr, and chains?");
                    if (gui->Button("Clear"))
                    {
                        ResetRates(ctx);
                        gui->CloseCurrentPopup();
                    }
                    gui->SameLine();
                    if (gui->Button("Cancel"))
                        gui->CloseCurrentPopup();
                    gui->EndPopup();
                }
            }
            const float frac = lp ? static_cast<float>(limit) / 10000.0f : tnl > 0 ? static_cast<float>(exp) / static_cast<float>(tnl) : 0.0f;
            if (in.track.w >= 1.0f && in.track.h >= 1.0f)
                mod::DrawBar(ctx, gui, ImVec2(in.track.x, in.track.y), ImVec2(in.track.w, in.track.h), frac, ember::FromU32(ember::style::kXp), 1.0f, true);
        }
        mod::EndPanel(p, &user_, docked_, ctx, "points");
    }
} // namespace farplaneui
