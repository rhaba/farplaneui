/**
 * Farplane UI - World Info panel (Ember Glass, ember_dock_world pack, Prompt G). Opened by clicking the weather icon at the end
 * of the clock pill (mod_compass.cpp) or /fpui world (/fpui worldinfo still works). Four tabs:
 *   Weather   your zone's next five days, and which zones can roll an element today and tomorrow
 *   Guilds    every guild shop's hours (open, closed, holiday, time until that changes) and, for the craft
 *             guilds, today's guild point turn-ins grouped by rank
 *   Travel    every airship, boat, manaclipper and barge, boarding first, then soonest
 *   Calendar  Vana'diel time, the moon, RSE this week and next, and the resets
 * Everything is worked out locally from worldinfo.hpp except the turn-ins, which only Phoenix's site knows:
 * fetched from api.phoenix-xi.com once per Japanese day (after the 15-minute settle), only while this panel is
 * open, and kept in <Ashita>\config\farplaneui\guild_patterns.txt.
 *
 * Layout and drawing helpers are in ember_world.h: every rect is floored once from 1080p tokens times
 * k = screenH / 1080, and the same Rect is used to paint and to hit-test. Render does no per-frame allocation;
 * WorldCache rebuilds when the Vana'diel day, hour, element or filter changes.
 */
#include "common.hpp"
#include "ember_world.h"
#include "../httpget.hpp"

#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

namespace farplaneui
{
    namespace wi = worldinfo;
    namespace W  = world;
    using W::Geo;
    using W::kTok;

    namespace
    {
        constexpr const wchar_t* kHost        = L"api.phoenix-xi.com";
        constexpr const wchar_t* kPath        = L"/api/v1/server/guild-patterns";
        constexpr const char* kTabNames[4]    = {"Weather", "Guilds", "Travel", "Calendar"};
        constexpr const char* kTravelChips[5] = {"All", "Airships", "Boats", "Manaclipper", "Barge"};
        constexpr const char* kTravelGlyph[5] = {nullptr, "airship", "boat", "clipper", "barge"};
        // Phoenix's server data, the commit tools/gen_worldinfo.py reads.
        constexpr const char* kPhoenixCommit = "9785020";

        auto CraftIndex(const char* guild) -> int
        {
            for (int i = 0; i < wi::kCraftGuilds; ++i)
                if (std::strcmp(wi::kCraftGuildNames[i], guild) == 0)
                    return i;
            return -1;
        }
        auto Fade(const Rgba& c, float a) -> Rgba { return Rgba{c.r, c.g, c.b, c.a * a}; }

        // One rank's turn-ins as a single line, "Name 120 · Name 240", built when the patterns arrive.
        struct RankLine
        {
            int rank{0};
            int maxPoints{0};
            std::string text;
        };

        // A pill that only shows something (the header's day and moon). Returns its width.
        auto InfoChipWidth(host::Gui* gui, const Geo& g, const char* a, const char* b) -> float
        {
            const float gap = g.F(6);
            float w         = g.F(kTok.chipPadL) + g.F(kTok.chipIcon) + gap + W::TextW(gui, cfg::Font::SemiBold, g.F(12), a);
            if (b != nullptr)
                w += gap + W::TextW(gui, cfg::Font::Num, g.F(kTok.fNum), b);
            return std::floor(w + g.F(kTok.chipPadR));
        }
        void InfoChip(Context& ctx, host::Gui* gui, const Geo& g, const Rect& r, const char* glyph, int moon, const char* a, const char* b)
        {
            ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), ember::T().glassDeep, ember::T().edgeDim, std::floor(r.h * 0.5f), g.Stroke());
            float x        = r.x + g.F(kTok.chipPadL);
            const float cy = r.y + std::floor(r.h * 0.5f);
            if (moon >= 0)
                W::MoonIcon(ctx, gui, moon, kTok.chipIcon, g, x, cy);
            else
                W::Icon(ctx, gui, glyph, kTok.chipIcon, g, x, cy);
            x += g.F(kTok.chipIcon) + g.F(6);
            W::TextInBand(gui, cfg::Font::SemiBold, g.F(12), Rect{x, r.y, r.w, r.h}, ember::T().ivory, a, -1);
            if (b != nullptr)
            {
                x += W::TextW(gui, cfg::Font::SemiBold, g.F(12), a) + g.F(6);
                W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fNum), Rect{x, r.y, r.w, r.h}, ember::T().amber, b, -1);
            }
        }

        // A 28 px tall checkbox: box, check glyph, label. Paint and hit share r.
        auto CheckBox(Context& ctx, host::Gui* gui, const Geo& g, const char* id, const Rect& r, const char* label, bool& v) -> bool
        {
            bool hov       = false;
            const bool hit = W::HitRect(gui, id, r, &hov);
            if (hit)
                v = !v;
            const float box = g.F(16), by = r.y + std::floor((r.h - box) * 0.5f);
            ember::RoundRect(gui, ImVec2(r.x, by), ImVec2(box, box), v ? Rgba{0xcf / 255.0f, 0x73 / 255.0f, 0x3e / 255.0f, 0.55f} : ember::T().track,
                hov || v ? ember::T().edge : ember::T().edgeDim, g.F(4), g.Stroke());
            if (v)
                W::Icon(ctx, gui, "check", 16, g, r.x, by + std::floor(box * 0.5f));
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall + 1.0f), Rect{r.x + box + g.F(8), r.y, r.w, r.h}, hov ? ember::T().ivory : ember::T().muted, label, -1);
            return hit;
        }
        auto CheckBoxWidth(host::Gui* gui, const Geo& g, const char* label) -> float
        {
            return std::floor(g.F(16) + g.F(8) + W::TextW(gui, cfg::Font::Body, g.F(kTok.fSmall + 1.0f), label));
        }

        // A scrolling region the size of r with no scrollbar (the wheel scrolls it). Rows are laid out from Top().
        class Scroll
        {
        public:
            Scroll(host::Gui* gui, const char* id, const Rect& r) : gui_{gui}, r_{r}
            {
                gui_->SetCursorScreenPos(ImVec2(r.x, r.y));
                gui_->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
                open_ = gui_->BeginChild(id, ImVec2(std::max(1.0f, r.w), std::max(1.0f, r.h)), 0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
                top_  = gui_->GetCursorScreenPos().y;
            }
            ~Scroll(void)
            {
                gui_->EndChild();
                gui_->PopStyleVar();
            }
            Scroll(const Scroll&)            = delete;
            Scroll& operator=(const Scroll&) = delete;

            auto Open(void) const -> bool { return open_; }
            auto Top(void) const -> float { return top_; }
            // Rows wholly or partly in view (skip the rest: nothing is drawn or hit-tested off screen).
            auto Visible(float y, float h) const -> bool { return y + h >= r_.y && y <= r_.y + r_.h; }
            // Tell ImGui how tall the content is, so the wheel stops at the end.
            void End(float contentH)
            {
                gui_->SetCursorScreenPos(ImVec2(r_.x, top_ + contentH));
                gui_->Dummy(ImVec2(1.0f, 0.0f));
            }
            // Rows below the fold, given a row height.
            auto Hidden(float contentH, float rowH) const -> int
            {
                const float below = (top_ + contentH) - (r_.y + r_.h);
                return below > 1.0f && rowH > 0.0f ? static_cast<int>(std::ceil(below / rowH)) : 0;
            }

        private:
            host::Gui* gui_;
            Rect r_;
            bool open_{false};
            float top_{0};
        };
    } // namespace

    struct WorldInfoModule::Impl
    {
        bool show{false};
        Rect user{420, 140, 0, 0}; // size 0 means "the 680 x 640 default at this resolution"
        bool place{false};         // /fpui world reset: apply `user` once with ImGuiCond_Always
        int tab{0}, element{0}, guild{0}, travel{-1};
        bool openOnly{true};
        W::WorldCache cache;
        std::vector<size_t> routeOrder; // reused every frame
        bool scrollTurnIns{true};       // put your rank second from the top on the next frame

        // Turn-ins: the kept answer and the background fetch.
        wi::Patterns patterns;
        std::vector<RankLine> lines[wi::kCraftGuilds];
        int64_t keptDay{-1};
        std::string status; // shown in the turn-ins card head
        std::string cacheFile;
        std::thread worker;
        std::atomic<bool> busy{false};
        std::mutex mu;
        bool done{false};
        std::string fetched, fetchError;
        double fetchedAt{0};
        double nextTry{0};
        bool force{false};
        http::HttpCancel cancel; // Release aborts a fetch in flight instead of waiting out its timeouts

        ~Impl()
        {
            cancel.Cancel();
            Join();
        }
        void Join(void)
        {
            if (worker.joinable())
                worker.join();
        }

        void SetPatterns(wi::Patterns p)
        {
            patterns = std::move(p);
            for (int gi = 0; gi < wi::kCraftGuilds; ++gi)
            {
                std::vector<wi::TurnIn> rows = patterns.guild[gi];
                std::stable_sort(rows.begin(), rows.end(), [](const wi::TurnIn& a, const wi::TurnIn& b) {
                    return a.rank != b.rank ? a.rank < b.rank : a.points < b.points;
                });
                auto& out = lines[gi];
                out.clear();
                for (const wi::TurnIn& t : rows)
                {
                    if (out.empty() || out.back().rank != t.rank)
                        out.push_back(RankLine{t.rank, 0, std::string()});
                    RankLine& l = out.back();
                    if (!l.text.empty())
                        l.text += "  \xC2\xB7  "; // " · "
                    l.text += t.name.empty() ? "#" + std::to_string(t.item) : t.name;
                    l.text += " " + std::to_string(t.points);
                    l.maxPoints = std::max(l.maxPoints, t.maxPoints);
                }
            }
            scrollTurnIns = true;
        }

        void LoadCache(void)
        {
            if (cacheFile.empty())
                return;
            std::ifstream f(cacheFile, std::ios::binary);
            if (!f)
                return;
            std::string first;
            std::getline(f, first);
            std::stringstream rest;
            rest << f.rdbuf();
            const long long day = std::atoll(first.c_str());
            wi::Patterns p      = wi::ReadPatterns(rest.str());
            if (day > 0 && p.valid())
            {
                SetPatterns(std::move(p));
                keptDay = day;
            }
        }
        void SaveCache(int64_t day, const std::string& text) const
        {
            if (cacheFile.empty())
                return;
            std::ofstream f(cacheFile, std::ios::binary | std::ios::trunc);
            if (f)
                f << day << "\n" << text;
        }

        void StartFetch(double now)
        {
            if (busy.load())
                return;
            Join();
            busy      = true;
            force     = false;
            fetchedAt = now;
            status    = "Fetching today's turn-ins...";
            worker    = std::thread([this] {
                std::string body, error;
                const bool ok = http::Get(kHost, kPath, 1024 * 1024, &body, &error, &cancel);
                std::lock_guard<std::mutex> lock(mu);
                fetched    = ok ? std::move(body) : std::string();
                fetchError = ok ? std::string() : (error.empty() ? std::string("the download failed") : error);
                done       = true;
                busy       = false;
            });
        }
        // Main thread: take a finished download, start one when today's is due.
        void Pump(double now)
        {
            {
                std::lock_guard<std::mutex> lock(mu);
                if (done)
                {
                    done = false;
                    if (!fetchError.empty())
                    {
                        status  = "Turn-ins: " + fetchError + ". Trying again in a few minutes.";
                        nextTry = now + 300.0;
                    }
                    else
                    {
                        wi::Patterns p = wi::ReadPatterns(fetched);
                        if (!p.valid())
                        {
                            status  = "The site's answer couldn't be read. Trying again in a few minutes.";
                            nextTry = now + 300.0;
                        }
                        else
                        {
                            SetPatterns(std::move(p));
                            keptDay = wi::JstDay(fetchedAt);
                            SaveCache(keptDay, fetched);
                            status.clear();
                        }
                    }
                    fetched.clear();
                }
            }
            if (!busy.load() && (force || now >= nextTry) && wi::PatternFetchDue(keptDay, now, force))
                StartFetch(now);
        }
    };

    WorldInfoModule::WorldInfoModule() : impl_(std::make_unique<Impl>()) {}
    WorldInfoModule::~WorldInfoModule() = default;

    void WorldInfoModule::Initialize(Context& ctx)
    {
        if (ctx.core != nullptr)
        {
            impl_->cacheFile = std::string(ctx.core->GetInstallPath()) + "\\config\\farplaneui\\guild_patterns.txt";
            impl_->LoadCache();
        }
    }
    void WorldInfoModule::Release(void)
    {
        impl_->cancel.Cancel(); // unload never waits on api.phoenix-xi.com
        impl_->Join();
    }

    void WorldInfoModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "worldinfo"; // the old module name: keeps saved settings
        Impl& m    = *impl_;
        m.show     = cfg->GetBool(alias, S, "show", m.show);
        m.tab      = std::clamp(cfg->GetInt32(alias, S, "tab", m.tab), 0, 3);
        m.guild    = std::clamp(cfg->GetInt32(alias, S, "guild", m.guild), 0, W::kGuildCount - 1);
        m.travel   = std::clamp(cfg->GetInt32(alias, S, "travel", m.travel), -1, 3);
        m.element  = std::clamp(cfg->GetInt32(alias, S, "element", m.element), 0, wi::kElements - 1);
        m.openOnly = cfg->GetBool(alias, S, "openonly", m.openOnly);
        ui::LoadRect(cfg, alias, S, "win", m.user);
    }
    void WorldInfoModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "worldinfo";
        const Impl& m = *impl_;
        ui::SetB(cfg, alias, S, "show", m.show);
        ui::SetI(cfg, alias, S, "tab", m.tab);
        ui::SetI(cfg, alias, S, "guild", m.guild);
        ui::SetI(cfg, alias, S, "travel", m.travel);
        ui::SetI(cfg, alias, S, "element", m.element);
        ui::SetB(cfg, alias, S, "openonly", m.openOnly);
        ui::SaveRect(cfg, alias, S, "win", m.user);
    }

    void WorldInfoModule::Render(Context& ctx, host::Gui* gui)
    {
        Impl& m = *impl_;
        if (ctx.worldInfoToggle)
        {
            ctx.worldInfoToggle = false;
            m.show              = !m.show;
            ctx.MarkDirty();
        }
        if (!m.show || ctx.core == nullptr || mod::Zoning(ctx))
            return;
        const double now    = static_cast<double>(mod::EarthTime());
        const Geo g         = W::GeoFor(ctx);
        const uint16_t zone = static_cast<uint16_t>(ctx.core->GetMemoryManager()->GetParty()->GetMemberZone(0));
        m.Pump(now);
        m.cache.Update(ctx, now, zone, m.element, m.openOnly);

        if (m.user.w < 1.0f || m.user.h < 1.0f)
        {
            m.user.w = g.F(kTok.winW);
            m.user.h = g.F(kTok.winH);
        }
        const ImGuiCond cond = m.place ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
        m.place              = false;
        gui->SetNextWindowPos(ImVec2(m.user.x, m.user.y), cond);
        gui->SetNextWindowSize(ImVec2(m.user.w, m.user.h), cond);
        gui->SetNextWindowSizeConstraints(ImVec2(g.F(kTok.minW), g.F(kTok.minH)), ImVec2(100000, 100000));
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        const bool shown = gui->Begin("##fpui_worldinfo", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                                                                       ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        gui->PopStyleVar(2);
        bool close = false;
        if (shown)
        {
            if (ui::ReadBack(gui, m.user))
                ctx.MarkDirty();
            const W::WorldLayout L = W::MakeWorldLayout(g, gui->GetWindowPos(), gui->GetWindowSize());
            W::WorldFrame(ctx, gui, L.win, g.F(kTok.radius), false);

            // ---- header: globe, title, day chip, moon chip, close ----
            const float cy = L.head.y + std::floor(L.head.h * 0.5f);
            W::Icon(ctx, gui, "globe", 20, g, L.title.x, cy);
            cfg::PushFont(gui, cfg::Font::Caps, g.F(kTok.fTitle));
            cfg::TrackedText(gui, ImVec2(L.title.x + g.F(28), L.head.y + std::floor((L.head.h - gui->GetTextLineHeight()) * 0.5f)), ember::T().ivory, "WORLD INFO",
                std::floor(g.k * 1.5f * 10.0f) / 10.0f);
            cfg::PopFont(gui);

            bool closeHov = false;
            if (W::HitRect(gui, "##wi_close", L.close, &closeHov))
                close = true;
            if (closeHov)
                ember::RoundRect(gui, ImVec2(L.close.x, L.close.y), ImVec2(L.close.w, L.close.h), ember::T().tabIdle, ember::T().edgeDim, g.F(6), g.Stroke());
            W::Icon(ctx, gui, "close", 16, g, L.close.x + std::floor((L.close.w - g.F(16)) * 0.5f), L.close.y + std::floor(L.close.h * 0.5f));

            const int64_t today = wi::VanaDay(now);
            const int weekday   = wi::Weekday(today);
            char clock[8], moon[32];
            W::VanaClockTo(clock, sizeof clock, now);
            std::snprintf(moon, sizeof moon, "%d%% %s", wi::MoonPercent(today), W::MoonWaxing(today) ? "Waxing" : "Waning");
            const float chipH = g.F(kTok.headChipH), chipY = std::floor(cy - chipH * 0.5f), gap = g.F(kTok.chipGap);
            const float moonW = InfoChipWidth(gui, g, moon, nullptr), dayW = InfoChipWidth(gui, g, wi::kDayNames[weekday], clock);
            const Rect moonR{L.close.x - g.F(10) - moonW, chipY, moonW, chipH};
            const Rect dayR{moonR.x - gap - dayW, chipY, dayW, chipH};
            if (dayR.x > L.title.x + g.F(160))
                InfoChip(ctx, gui, g, dayR, W::kElementGlyph[W::kDayElement[weekday]], -1, wi::kDayNames[weekday], clock);
            InfoChip(ctx, gui, g, moonR, nullptr, W::MoonIndex(today), moon, nullptr);
            W::Hairline(ctx, gui, L.win.x + g.F(1), L.head.y + L.head.h, L.win.w - g.F(2), ember::T().rowSep);

            // ---- tabs: four floored segments; paint and hit share L.tab[i] ----
            ember::RoundRect(gui, ImVec2(L.tabs.x, L.tabs.y), ImVec2(L.tabs.w, L.tabs.h), ember::T().track, ember::T().edgeDim, g.F(8), g.Stroke());
            for (int i = 0; i < 4; ++i)
            {
                const Rect& r = L.tab[i];
                char id[16];
                std::snprintf(id, sizeof id, "##wi_tab%d", i);
                bool hov = false;
                if (W::HitRect(gui, id, r, &hov) && m.tab != i)
                {
                    m.tab = i;
                    if (i == static_cast<int>(W::Tab::Guilds))
                        m.scrollTurnIns = true;
                    ctx.MarkDirty();
                }
                const bool on = m.tab == i;
                const float in = g.F(2);
                if (on)
                    ember::RoundRect(gui, ImVec2(r.x + in, r.y + in), ImVec2(r.w - 2.0f * in, r.h - 2.0f * in), Rgba{0xcf / 255.0f, 0x73 / 255.0f, 0x3e / 255.0f, 0.69f},
                        ember::T().edgeDim, g.F(6), g.Stroke());
                else if (hov)
                    ember::RoundRect(gui, ImVec2(r.x + in, r.y + in), ImVec2(r.w - 2.0f * in, r.h - 2.0f * in), ember::T().tabIdle, Rgba{0, 0, 0, 0}, g.F(6), 0.0f);
                W::TextInBand(gui, on ? cfg::Font::SemiBold : cfg::Font::Body, g.F(kTok.fTab), r, on ? ember::T().ivory : ember::T().muted, kTabNames[i], 0);
            }

            // ---- body ----
            const char* hint = "";
            const char* note = "";
            switch (static_cast<W::Tab>(m.tab))
            {
            case W::Tab::Weather:
                RenderWeather(ctx, gui, now);
                hint = "/fpui world weather <element>  \xC2\xB7  where <element>";
                note = "Weather rerolls every 3\xE2\x80\x93" "30 min";
                break;
            case W::Tab::Guilds:
                RenderGuilds(ctx, gui, now);
                hint = "/fpui world shop <guild>  \xC2\xB7  turnins <guild>";
                note = "Hours are Vana'diel time";
                break;
            case W::Tab::Travel:
                RenderTravel(ctx, gui, now);
                hint = "/fpui world next <place>";
                note = "Countdowns are Earth time";
                break;
            default:
                RenderCalendar(ctx, gui, now);
                hint = "/fpui world rse  \xC2\xB7  moon  \xC2\xB7  conquest  \xC2\xB7  time";
                note = "Resets follow midnight in Japan";
                break;
            }

            // ---- footer ----
            W::Hairline(ctx, gui, L.win.x + g.F(1), L.foot.y, L.win.w - g.F(2), ember::T().rowSep);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), L.foot, ember::T().dim, hint, -1);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), L.foot, ember::T().dim, note, 1);
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
        if (close)
        {
            m.show = false;
            ctx.MarkDirty();
        }
    }

    // ---- Weather ----------------------------------------------------------------------------------------------------
    void WorldInfoModule::RenderWeather(Context& ctx, host::Gui* gui, double now)
    {
        (void)now; // the cache was brought up to date in Render
        Impl& m                = *impl_;
        W::WorldCache& c       = m.cache;
        const Geo g            = W::GeoFor(ctx);
        const W::WorldLayout L = W::MakeWorldLayout(g, gui->GetWindowPos(), gui->GetWindowSize());
        const auto& T          = ember::T();

        // Forecast: five day tiles.
        const Rect fc{L.body.x, L.body.y, L.body.w, g.F(kTok.forecastH)};
        W::Card(ctx, gui, g, fc);
        const int weather = mod::CurrentWeather();
        char right[96];
        std::snprintf(right, sizeof right, "%s%s%s", c.ZoneName(ctx, c.zone).c_str(), weather >= 0 && weather < 20 ? "  \xC2\xB7  now " : "",
            weather >= 0 && weather < 20 ? wi::kWeatherNames[weather] : "");
        W::CardHead(gui, g, fc, "FORECAST", right);
        const float in = g.F(12);
        const Rect tiles{fc.x + in, fc.y + g.F(kTok.cardHeadH), fc.w - 2.0f * in, fc.h - g.F(kTok.cardHeadH) - in};
        if (!c.hasCalendar)
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), tiles, T.muted, "This zone has no weather calendar.", 0);
        else
        {
            const float dg = g.F(kTok.dayGap), tw = std::floor((tiles.w - 4.0f * dg) / 5.0f);
            for (int d = 0; d < 5; ++d)
            {
                const W::DayForecast& f = c.forecast[d];
                const Rect t{tiles.x + static_cast<float>(d) * (tw + dg), tiles.y, d == 4 ? tiles.x + tiles.w - (tiles.x + 4.0f * (tw + dg)) : tw, tiles.h};
                ember::RoundRect(gui, ImVec2(t.x, t.y), ImVec2(t.w, t.h), d == 0 ? Fade(T.ember, 0.18f) : T.track, d == 0 ? T.edge : T.edgeDim, g.F(kTok.tileRadius), g.Stroke());
                const float tp = g.F(8);
                W::TextInBand(gui, cfg::Font::Caps, g.F(kTok.fCapsSmall), Rect{t.x, t.y + tp, t.w, g.F(14)}, d == 0 ? T.amber : T.muted,
                    d == 0 ? "TODAY" : wi::kDayNames[wi::Weekday(f.day)], 0);
                if (f.count == 0)
                    continue;
                const int top = f.c[0].weather;
                W::Icon(ctx, gui, W::WeatherGlyph(top), 24, g, t.x + std::floor((t.w - g.F(24)) * 0.5f), t.y + tp + g.F(14) + g.F(18));
                char line[40];
                std::snprintf(line, sizeof line, "%s %d%%", wi::kWeatherNames[top], f.c[0].percent);
                const int e = wi::WeatherElement(top);
                W::TextInBand(gui, cfg::Font::SemiBold, g.F(12), Rect{t.x, t.y + tp + g.F(46), t.w, g.F(16)}, e >= 0 ? W::kElementTint[e] : T.ivory, line, 0);
                if (f.count > 1)
                {
                    std::snprintf(line, sizeof line, "%s %d%%", wi::kWeatherNames[f.c[1].weather], f.c[1].percent);
                    W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{t.x, t.y + tp + g.F(62), t.w, g.F(14)}, T.muted, line, 0);
                }
                W::StackBar(ctx, gui, Rect{t.x + g.F(10), t.y + t.h - g.F(14), t.w - g.F(20), g.F(6)}, f);
            }
        }

        // Find weather: element chips and the zones that roll it.
        const Rect fw{L.body.x, fc.y + fc.h + g.F(kTok.cardGap), L.body.w, L.body.y + L.body.h - (fc.y + fc.h + g.F(kTok.cardGap))};
        if (fw.h < g.F(80))
            return;
        W::Card(ctx, gui, g, fw);
        W::CardHead(gui, g, fw, "FIND WEATHER", nullptr);
        {
            const char* label = "Open zones only";
            const float cw    = CheckBoxWidth(gui, g, label);
            const Rect cb{fw.x + fw.w - in - cw, fw.y + std::floor((g.F(kTok.cardHeadH) - g.F(kTok.minHit)) * 0.5f) + g.F(2), cw, g.F(kTok.minHit)};
            if (CheckBox(ctx, gui, g, "##wi_open", cb, label, m.openOnly))
                ctx.MarkDirty();
        }
        float x = fw.x + in, y = fw.y + g.F(kTok.cardHeadH) + g.F(4);
        const float ch = g.F(kTok.chipH), cg = g.F(kTok.chipGap);
        for (int e = 0; e < wi::kElements; ++e)
        {
            const float w = W::ChipWidth(gui, g, W::kElementChip[e], true);
            if (x > fw.x + in && x + w > fw.x + fw.w - in)
            {
                x = fw.x + in;
                y += ch + cg;
            }
            char id[16];
            std::snprintf(id, sizeof id, "##wi_el%d", e);
            if (W::Chip(ctx, gui, g, id, Rect{x, y, w, ch}, W::kElementChip[e], W::kElementGlyph[e], m.element == e) && m.element != e)
            {
                m.element = e;
                ctx.MarkDirty();
            }
            x += w + cg;
        }
        y += ch + g.F(10);

        // Column heads.
        const float rowH = g.F(kTok.rowH), barW = g.F(28), barH = g.F(6);
        const float colZone = fw.x + in, colToday = fw.x + std::floor(fw.w * 0.46f), colTom = fw.x + std::floor(fw.w * 0.73f);
        const Rect heads{fw.x, y, fw.w, g.F(kTok.headRowH)};
        cfg::PushFont(gui, cfg::Font::Caps, g.F(kTok.fCapsSmall));
        const float hy = heads.y + std::floor((heads.h - gui->GetTextLineHeight()) * 0.5f), tr = std::floor(g.k * 1.2f * 10.0f) / 10.0f;
        cfg::TrackedText(gui, ImVec2(colZone, hy), T.dim, "ZONE", tr);
        cfg::TrackedText(gui, ImVec2(colToday, hy), T.dim, "TODAY", tr);
        cfg::TrackedText(gui, ImVec2(colTom, hy), T.dim, "TOMORROW", tr);
        cfg::PopFont(gui);
        W::Hairline(ctx, gui, fw.x + in, heads.y + heads.h, fw.w - 2.0f * in, T.rowSep);

        const Rect list{fw.x + g.F(2), heads.y + heads.h + g.F(1), fw.w - g.F(4), fw.y + fw.h - in - (heads.y + heads.h + g.F(1))};
        if (list.h < rowH)
            return;
        const float contentH = static_cast<float>(c.rolls.size()) * rowH;
        int hidden           = 0;
        {
            Scroll sc(gui, "##wi_rolls", list);
            if (sc.Open())
            {
                if (c.rolls.empty())
                    W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{list.x, sc.Top(), list.w, rowH * 2.0f}, T.muted,
                        "No zone rolls this element today or tomorrow.", 0);
                for (size_t i = 0; i < c.rolls.size(); ++i)
                {
                    const float ry = sc.Top() + static_cast<float>(i) * rowH;
                    if (!sc.Visible(ry, rowH))
                        continue;
                    const W::RollRow& r = c.rolls[i];
                    const Rect band{list.x, ry, list.w, rowH};
                    if (i % 2 == 1)
                        ember::RoundRect(gui, ImVec2(band.x, band.y), ImVec2(band.w, band.h), Fade(T.ivory, 0.04f), Rgba{0, 0, 0, 0}, 0.0f, 0.0f);
                    const bool here = r.zone == c.zone;
                    float zx        = colZone;
                    if (here)
                    {
                        W::Icon(ctx, gui, "pin", 16, g, zx, ry + std::floor(rowH * 0.5f));
                        zx += g.F(20);
                    }
                    W::TextInBand(gui, here ? cfg::Font::SemiBold : cfg::Font::Body, g.F(kTok.fBody), Rect{zx, ry, colToday - zx - g.F(8), rowH},
                        here ? T.amber : r.instanced ? T.dim : T.ivory, c.ZoneName(ctx, r.zone).c_str(), -1);
                    auto cell = [&](float cx, uint8_t pct, const uint8_t* ws, uint8_t n) {
                        if (pct == 0)
                        {
                            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{cx, ry, barW, rowH}, T.dim, "\xE2\x80\x94", -1);
                            return;
                        }
                        W::FillBar(ctx, gui, Rect{cx, ry + std::floor((rowH - barH) * 0.5f), barW, barH}, static_cast<float>(pct) / 100.0f, W::kElementTint[m.element]);
                        char txt[48];
                        std::snprintf(txt, sizeof txt, "%d%%  %s%s%s", pct, n > 0 ? wi::kWeatherNames[ws[0]] : "", n > 1 ? " / " : "", n > 1 ? wi::kWeatherNames[ws[1]] : "");
                        W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fNum), Rect{cx + barW + g.F(8), ry, g.F(150), rowH}, T.ivory, txt, -1);
                    };
                    cell(colToday, r.today, r.wToday, r.nToday);
                    cell(colTom, r.tomorrow, r.wTomorrow, r.nTomorrow);
                }
                sc.End(contentH);
                hidden = sc.Hidden(contentH, rowH);
            }
        }
        if (hidden > 0)
        {
            char more[32];
            std::snprintf(more, sizeof more, "+%d more  \xC2\xB7  scroll", hidden);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{fw.x + in, fw.y + fw.h - in, fw.w - 2.0f * in, in}, T.dim, more, 1);
        }
    }

    // ---- Guilds -----------------------------------------------------------------------------------------------------
    void WorldInfoModule::RenderGuilds(Context& ctx, host::Gui* gui, double now)
    {
        Impl& m                = *impl_;
        W::WorldCache& c       = m.cache;
        const Geo g            = W::GeoFor(ctx);
        const W::WorldLayout L = W::MakeWorldLayout(g, gui->GetWindowPos(), gui->GetWindowSize());
        const auto& T          = ember::T();

        // Left: the guild list (30 px rows, an open dot, open / total).
        const Rect left{L.body.x, L.body.y, g.F(kTok.guildListW), L.body.h};
        W::Card(ctx, gui, g, left);
        const float rh = g.F(kTok.guildRowH), rg = g.F(kTok.guildRowGap), lp = g.F(6);
        {
            Scroll sc(gui, "##wi_guilds", Rect{left.x + lp, left.y + lp, left.w - 2.0f * lp, left.h - 2.0f * lp});
            if (sc.Open())
            {
                for (int gi = 0; gi < W::kGuildCount; ++gi)
                {
                    const Rect r{left.x + lp, sc.Top() + static_cast<float>(gi) * (rh + rg), left.w - 2.0f * lp, rh};
                    if (!sc.Visible(r.y, r.h))
                        continue;
                    int open = 0, total = 0;
                    for (size_t i = 0; i < wi::data::kGuildShopCount && i < c.shopHours.size(); ++i)
                        if (std::strcmp(wi::data::kGuildShops[i].guild, W::kGuildNames[gi]) == 0)
                            ++total, open += c.shopHours[i].open ? 1 : 0;
                    char id[16];
                    std::snprintf(id, sizeof id, "##wi_g%d", gi);
                    bool hov = false;
                    if (W::HitRect(gui, id, r, &hov) && m.guild != gi)
                    {
                        m.guild         = gi;
                        m.scrollTurnIns = true;
                        ctx.MarkDirty();
                    }
                    const bool on = m.guild == gi;
                    if (on || hov)
                        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), on ? Rgba{0xcf / 255.0f, 0x73 / 255.0f, 0x3e / 255.0f, 0.45f} : T.tabIdle,
                            on ? T.edgeDim : Rgba{0, 0, 0, 0}, g.F(6), on ? g.Stroke() : 0.0f);
                    const float dot = g.F(6);
                    ember::RoundRect(gui, ImVec2(r.x + g.F(8), r.y + std::floor((r.h - dot) * 0.5f)), ImVec2(dot, dot), open > 0 ? T.ok : T.bad, Rgba{0, 0, 0, 0}, dot * 0.5f, 0.0f);
                    W::TextInBand(gui, on ? cfg::Font::SemiBold : cfg::Font::Body, g.F(kTok.fBody), Rect{r.x + g.F(20), r.y, r.w - g.F(56), r.h}, on ? T.ivory : T.muted,
                        W::kGuildNames[gi], -1);
                    char cnt[12];
                    std::snprintf(cnt, sizeof cnt, "%d/%d", open, total);
                    W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fSmall), Rect{r.x, r.y, r.w - g.F(8), r.h}, open > 0 ? T.ok : T.dim, cnt, 1);
                }
                sc.End(static_cast<float>(W::kGuildCount) * (rh + rg));
            }
        }

        // Right: shops, then turn-ins for the craft guilds.
        const float rx = left.x + left.w + g.F(kTok.cardGap);
        const Rect right{rx, L.body.y, L.body.x + L.body.w - rx, L.body.h};
        const char* guild = W::kGuildNames[std::clamp(m.guild, 0, W::kGuildCount - 1)];
        int shops         = 0;
        for (size_t i = 0; i < wi::data::kGuildShopCount; ++i)
            shops += std::strcmp(wi::data::kGuildShops[i].guild, guild) == 0 ? 1 : 0;
        const int craft  = CraftIndex(guild);
        const float in   = g.F(12), sh = g.F(kTok.shopRowH);
        const float want = g.F(kTok.cardHeadH) + static_cast<float>(shops) * sh + g.F(6);
        const Rect shopCard{right.x, right.y, right.w, craft >= 0 ? std::min(want, std::floor(right.h * 0.5f)) : right.h};
        W::Card(ctx, gui, g, shopCard);
        W::CardHead(gui, g, shopCard, "SHOPS", nullptr);
        const double vh = wi::VanaHour(now);
        {
            const Rect list{shopCard.x + g.F(2), shopCard.y + g.F(kTok.cardHeadH), shopCard.w - g.F(4), shopCard.h - g.F(kTok.cardHeadH) - g.F(4)};
            Scroll sc(gui, "##wi_shops", list);
            if (sc.Open())
            {
                int row = 0;
                for (size_t i = 0; i < wi::data::kGuildShopCount && i < c.shopHours.size(); ++i)
                {
                    const wi::GuildShop& s = wi::data::kGuildShops[i];
                    if (std::strcmp(s.guild, guild) != 0)
                        continue;
                    const Rect r{list.x, sc.Top() + static_cast<float>(row++) * sh, list.w, sh};
                    if (!sc.Visible(r.y, r.h))
                        continue;
                    if (row > 1)
                        W::Hairline(ctx, gui, r.x + in, r.y, r.w - 2.0f * in, T.rowSep);
                    const wi::Hours& h = c.shopHours[i];
                    const Rgba bc      = h.open ? T.ok : h.holiday ? T.amber : T.bad;
                    const float midY   = r.y + std::floor(r.h * 0.5f);
                    W::Badge(gui, g, Rect{r.x + in, midY - std::floor(g.F(kTok.badgeH) * 0.5f), g.F(kTok.badgeW), g.F(kTok.badgeH)}, bc, h.open ? "Open" : h.holiday ? "Holiday" : "Closed");
                    const float tx = r.x + in + g.F(kTok.badgeW) + g.F(12);
                    const float cw = g.F(kTok.countdownW), tlw = g.F(kTok.timelineW);
                    const float tr = r.x + r.w - in - cw - g.F(12); // right edge of the text + timeline column
                    const float half = std::floor(r.h * 0.5f);
                    W::TextInBand(gui, cfg::Font::SemiBold, g.F(kTok.fBody), Rect{tx, r.y + g.F(6), tr - tx - tlw - g.F(10), half - g.F(6)}, T.ivory, s.npc, -1);
                    W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{tx, midY, tr - tx - tlw - g.F(10), half - g.F(6)}, T.muted, c.ZoneName(ctx, s.zone).c_str(), -1);
                    char hours[48];
                    std::snprintf(hours, sizeof hours, "%02d:00\xE2\x80\x93%02d:00  \xC2\xB7  %.5s off", s.opens, s.closes, wi::kDayNames[s.holiday % 8]);
                    W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fSmall), Rect{tr - tlw, r.y + g.F(6), tlw, half - g.F(6)}, T.muted, hours, 1);
                    W::Timeline24(ctx, gui, Rect{tr - tlw, midY + g.F(6), tlw, g.F(4)}, s.opens, s.closes, wi::Weekday(wi::VanaDay(now)) == s.holiday, vh);
                    char span[24];
                    W::SpanTo(span, sizeof span, c.ChangeIn(i, now));
                    const Rect cd{r.x + r.w - in - cw, r.y, cw, r.h};
                    W::TextInBand(gui, cfg::Font::NumBold, g.F(kTok.fNumMid), Rect{cd.x, r.y + g.F(6), cw, half - g.F(6)}, h.open ? T.ivory : T.muted, span, 1);
                    W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{cd.x, midY, cw, half - g.F(6)}, T.dim, h.open ? "closes in" : "opens in", 1);
                }
                sc.End(static_cast<float>(shops) * sh);
            }
        }
        if (craft >= 0)
        {
            const float ty = shopCard.y + shopCard.h + g.F(kTok.cardGap);
            const Rect tc{right.x, ty, right.w, right.y + right.h - ty};
            if (tc.h >= g.F(80))
                RenderTurnIns(ctx, gui, now, tc, craft);
        }
    }

    void WorldInfoModule::RenderTurnIns(Context& ctx, host::Gui* gui, double now, const Rect& card, int craft)
    {
        Impl& m       = *impl_;
        const Geo g   = W::GeoFor(ctx);
        const auto& T = ember::T();
        W::Card(ctx, gui, g, card);
        char right[96];
        if (!m.status.empty())
            std::snprintf(right, sizeof right, "%s", m.status.c_str());
        else if (m.patterns.valid())
        {
            char reset[32];
            W::LocalClockTo(reset, sizeof reset, now + wi::UntilJstMidnight(now));
            std::snprintf(right, sizeof right, "pattern %d  \xC2\xB7  resets %s%s", m.patterns.pattern, reset, m.keptDay != wi::JstDay(now) ? "  \xC2\xB7  old" : "");
        }
        else
            right[0] = '\0';
        W::CardHead(gui, g, card, "TURN-INS", right);
        const float in = g.F(12), rh = g.F(kTok.rowH);
        const Rect list{card.x + g.F(2), card.y + g.F(kTok.cardHeadH), card.w - g.F(4), card.h - g.F(kTok.cardHeadH) - g.F(4)};
        const auto& rows = m.lines[craft];
        if (rows.empty())
        {
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{list.x, list.y, list.w, rh * 2.0f}, T.muted,
                m.patterns.valid() ? "No turn-ins listed for this guild." : "Not loaded yet.", 0);
            return;
        }
        int myRank = -1;
        if (host::Player* pl = ctx.core->GetMemoryManager()->GetPlayer(); pl != nullptr)
            myRank = pl->GetCraftSkill(static_cast<uint32_t>(craft)).GetRank();
        Scroll sc(gui, "##wi_turnins", list);
        if (!sc.Open())
            return;
        if (m.scrollTurnIns)
        {
            m.scrollTurnIns = false;
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].rank == myRank)
                {
                    gui->SetScrollY(std::max(0.0f, static_cast<float>(static_cast<int>(i) - 1) * rh));
                    break;
                }
        }
        const float rankW = g.F(96), maxW = g.F(70);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const RankLine& l = rows[i];
            const Rect r{list.x, sc.Top() + static_cast<float>(i) * rh, list.w, rh};
            if (!sc.Visible(r.y, r.h))
                continue;
            const bool mine = l.rank == myRank;
            if (mine)
                ember::RoundRect(gui, ImVec2(r.x + g.F(4), r.y + g.F(1)), ImVec2(r.w - g.F(8), r.h - g.F(2)), Fade(T.ember, 0.22f), T.edgeDim, g.F(6), g.Stroke());
            else if (i % 2 == 1)
                ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), Fade(T.ivory, 0.04f), Rgba{0, 0, 0, 0}, 0.0f, 0.0f);
            W::TextInBand(gui, mine ? cfg::Font::SemiBold : cfg::Font::Body, g.F(kTok.fBody), Rect{r.x + in, r.y, rankW, r.h}, mine ? T.amber : T.muted,
                wi::kRankNames[std::clamp(l.rank, 0, 10)], -1);
            const float tx = r.x + in + rankW, tw = r.w - 2.0f * in - rankW - maxW;
            gui->PushClipRect(ImVec2(tx, r.y), ImVec2(tx + tw, r.y + r.h), true);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{tx, r.y, tw, r.h}, T.ivory, l.text.c_str(), -1);
            gui->PopClipRect();
            char mx[24];
            std::snprintf(mx, sizeof mx, "max %d", l.maxPoints);
            W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fSmall), Rect{r.x, r.y, r.w - in, r.h}, T.dim, mx, 1);
        }
        sc.End(static_cast<float>(rows.size()) * rh);
    }

    // ---- Travel -----------------------------------------------------------------------------------------------------
    void WorldInfoModule::RenderTravel(Context& ctx, host::Gui* gui, double now)
    {
        Impl& m                = *impl_;
        const Geo g            = W::GeoFor(ctx);
        const W::WorldLayout L = W::MakeWorldLayout(g, gui->GetWindowPos(), gui->GetWindowSize());
        const auto& T          = ember::T();

        // Chips: All, Airships, Boats, Manaclipper, Barge.
        float x = L.body.x, y = L.body.y;
        const float ch = g.F(kTok.chipH), cg = g.F(kTok.chipGap);
        for (int i = 0; i < 5; ++i)
        {
            const float w = W::ChipWidth(gui, g, kTravelChips[i], kTravelGlyph[i] != nullptr);
            if (x > L.body.x && x + w > L.body.x + L.body.w)
            {
                x = L.body.x;
                y += ch + cg;
            }
            char id[16];
            std::snprintf(id, sizeof id, "##wi_tr%d", i);
            if (W::Chip(ctx, gui, g, id, Rect{x, y, w, ch}, kTravelChips[i], kTravelGlyph[i], m.travel == i - 1) && m.travel != i - 1)
            {
                m.travel = i - 1;
                ctx.MarkDirty();
            }
            x += w + cg;
        }
        y += ch + g.F(kTok.cardGap);

        // The routes in this group, boarding first, then soonest. routeOrder is reused (no allocation after the first frame).
        m.routeOrder.clear();
        for (size_t i = 0; i < wi::data::kRouteCount; ++i)
            if (m.travel < 0 || std::strcmp(wi::data::kRoutes[i].group, W::kTravelGroups[m.travel]) == 0)
                m.routeOrder.push_back(i);
        auto key = [&](size_t i) {
            const wi::Sailing s = wi::NextSailing(wi::data::kRoutes[i], now);
            return s.boarding ? s.leaveIn - 1e9 : s.boardIn;
        };
        std::sort(m.routeOrder.begin(), m.routeOrder.end(), [&](size_t a, size_t b) { return key(a) < key(b); });

        const Rect card{L.body.x, y, L.body.w, L.body.y + L.body.h - y};
        if (card.h < g.F(80))
            return;
        W::Card(ctx, gui, g, card);
        W::CardHead(gui, g, card, "DEPARTURES", nullptr);
        const float in = g.F(12), rh = g.F(kTok.routeRowH);
        const Rect list{card.x + g.F(2), card.y + g.F(kTok.cardHeadH), card.w - g.F(4), card.h - g.F(kTok.cardHeadH) - g.F(4)};
        Scroll sc(gui, "##wi_routes", list);
        if (!sc.Open())
            return;
        for (size_t n = 0; n < m.routeOrder.size(); ++n)
        {
            const Rect r{list.x, sc.Top() + static_cast<float>(n) * rh, list.w, rh};
            if (!sc.Visible(r.y, r.h))
                continue;
            if (n > 0)
                W::Hairline(ctx, gui, r.x + in, r.y, r.w - 2.0f * in, T.rowSep);
            const size_t ri       = m.routeOrder[n];
            const wi::Route& rt   = wi::data::kRoutes[ri];
            const wi::Sailing s   = wi::NextSailing(rt, now);
            const float ic        = g.F(kTok.routeIcon);
            const float top       = r.y + g.F(8);
            W::Icon(ctx, gui, W::RouteGlyph(rt), 24, g, r.x + in, top + std::floor(g.F(18) * 0.5f) + g.F(4));
            const float tx = r.x + in + ic + g.F(12);
            const float cw = g.F(kTok.countdownW) + g.F(10);
            const float bw = s.boarding ? g.F(kTok.badgeW) + g.F(16) + g.F(10) : 0.0f;
            const float textW = r.x + r.w - in - cw - bw - tx;
            W::TextInBand(gui, cfg::Font::SemiBold, g.F(kTok.fBody + 1.0f), Rect{tx, top, textW, g.F(18)}, T.ivory, W::RouteTitle(ri), -1);
            char vt[8], lt[24], sub[96];
            W::VanaClockTo(vt, sizeof vt, now + s.leaveIn);
            W::LocalTimeTo(lt, sizeof lt, now + s.leaveIn);
            std::snprintf(sub, sizeof sub, "%s  \xC2\xB7  departs %s VT  \xC2\xB7  %s", W::RouteKind(rt), vt, lt);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{tx, top + g.F(18), textW, g.F(16)}, T.muted, sub, -1);
            double pos = std::fmod(wi::EarthSinceEpoch(now) - rt.offset, static_cast<double>(rt.every > 0 ? rt.every : 1));
            if (pos < 0)
                pos += rt.every;
            W::CycleTrack(ctx, gui, Rect{tx, r.y + r.h - g.F(10), textW, g.F(kTok.cycleH)}, rt, pos, s.boarding);

            const Rect cd{r.x + r.w - in - g.F(kTok.countdownW), top, g.F(kTok.countdownW), g.F(20)};
            char span[24];
            W::SpanTo(span, sizeof span, s.boarding ? s.leaveIn : s.boardIn);
            W::TextInBand(gui, cfg::Font::NumBold, g.F(kTok.fNumBig), cd, s.boarding ? T.ok : T.ivory, span, 1);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), Rect{cd.x - g.F(20), top + g.F(20), cd.w + g.F(20), g.F(16)}, T.dim, s.boarding ? "until it leaves" : "until boarding", 1);
            if (s.boarding)
                W::Badge(gui, g, Rect{cd.x - g.F(10) - g.F(kTok.badgeW) - g.F(16), top, g.F(kTok.badgeW) + g.F(16), g.F(kTok.badgeH)}, T.ok, "Boarding");
        }
        sc.End(static_cast<float>(m.routeOrder.size()) * rh);
    }

    // ---- Calendar ---------------------------------------------------------------------------------------------------
    void WorldInfoModule::RenderCalendar(Context& ctx, host::Gui* gui, double now)
    {
        Impl& m                = *impl_;
        const Geo g            = W::GeoFor(ctx);
        const W::WorldLayout L = W::MakeWorldLayout(g, gui->GetWindowPos(), gui->GetWindowSize());
        const auto& T          = ember::T();
        const float gap = g.F(kTok.cardGap), in = g.F(12);
        const float cw = std::floor((L.body.w - gap) * 0.5f), chh = std::floor((L.body.h - gap) * 0.5f);
        const Rect cards[4] = {{L.body.x, L.body.y, cw, chh}, {L.body.x + cw + gap, L.body.y, L.body.w - cw - gap, chh},
            {L.body.x, L.body.y + chh + gap, cw, L.body.h - chh - gap}, {L.body.x + cw + gap, L.body.y + chh + gap, L.body.w - cw - gap, L.body.h - chh - gap}};
        const int64_t day = wi::VanaDay(now);
        const float lineH = g.F(22);
        // Label left, value right, one line of a card at row `i` under the big content.
        auto pair = [&](const Rect& c, float y, const char* label, const char* value, const Rgba& vc) {
            const Rect band{c.x + in, y, c.w - 2.0f * in, lineH};
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), band, T.muted, label, -1);
            W::TextInBand(gui, cfg::Font::Num, g.F(kTok.fNum + 1.0f), band, vc, value, 1);
        };
        char a[48], b[48];

        // Vana'diel time.
        {
            const Rect& c = cards[0];
            W::Card(ctx, gui, g, c);
            W::CardHead(gui, g, c, "VANA'DIEL TIME", nullptr);
            const int wd = wi::Weekday(day);
            W::VanaClockTo(a, sizeof a, now);
            const float y = c.y + g.F(kTok.cardHeadH);
            W::TextInBand(gui, cfg::Font::NumBold, g.F(kTok.fClock), Rect{c.x + in, y, c.w - 2.0f * in, g.F(44)}, T.amber, a, -1);
            W::Icon(ctx, gui, W::kElementGlyph[W::kDayElement[wd]], 20, g, c.x + c.w - in - g.F(20), y + g.F(14));
            W::TextInBand(gui, cfg::Font::SemiBold, g.F(kTok.fBody + 1.0f), Rect{c.x + in, y, c.w - 2.0f * in - g.F(28), g.F(28)}, T.ivory, wi::kDayNames[wd], 1);
            float ly = y + g.F(48);
            W::SpanTo(b, sizeof b, wi::UntilDay(now, day + 1));
            std::snprintf(a, sizeof a, "%s in %s", wi::kDayNames[wi::Weekday(day + 1)], b);
            pair(c, ly, "Next day", a, T.ivory);
            ly += lineH;
            W::LocalClockTo(a, sizeof a, now);
            pair(c, ly, "Your clock", a, T.muted);
            // host::Player::GetHomepoint() is the home point's zone id (checked in game: 234 Bastok Mines while in zone 115).
            const host::Player* pl     = ctx.core->GetMemoryManager()->GetPlayer();
            const uint16_t hpZone = pl != nullptr ? pl->GetHomepoint() : 0;
            const char* hp        = hpZone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", hpZone) : nullptr;
            if (hp != nullptr && hp[0] != '\0')
            {
                ly += lineH;
                pair(c, ly, "Home point", hp, T.ivory);
            }
        }
        // Moon.
        {
            const Rect& c = cards[1];
            W::Card(ctx, gui, g, c);
            W::CardHead(gui, g, c, "MOON", nullptr);
            const float y = c.y + g.F(kTok.cardHeadH);
            W::MoonIcon(ctx, gui, W::MoonIndex(day), 64, g, c.x + in, y + g.F(32));
            std::snprintf(a, sizeof a, "%d%%", wi::MoonPercent(day));
            const float tx = c.x + in + g.F(64) + g.F(12);
            W::TextInBand(gui, cfg::Font::NumBold, g.F(kTok.fNumBig + 5.0f), Rect{tx, y + g.F(6), c.w - (tx - c.x) - in, g.F(28)}, T.ivory, a, -1);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{tx, y + g.F(34), c.w - (tx - c.x) - in, g.F(20)}, T.muted, W::MoonPhaseName(day), -1);
            float ly         = y + g.F(72);
            const double full = wi::UntilMoon(now, 0), fresh = wi::UntilMoon(now, 42);
            if (full <= 0.0)
                std::snprintf(a, sizeof a, "today");
            else
                W::SpanTo(a, sizeof a, full);
            pair(c, ly, "Full moon", a, full <= 0.0 ? T.amber : T.ivory);
            ly += lineH;
            if (fresh <= 0.0)
                std::snprintf(a, sizeof a, "today");
            else
                W::SpanTo(a, sizeof a, fresh);
            pair(c, ly, "New moon", a, fresh <= 0.0 ? T.amber : T.ivory);
        }
        // Race-specific gear.
        {
            const Rect& c = cards[2];
            W::Card(ctx, gui, g, c);
            W::CardHead(gui, g, c, "RACE-SPECIFIC GEAR", nullptr);
            const wi::Rse rse = wi::RseAt(now), next = wi::RseAt(now, 1);
            const float y     = c.y + g.F(kTok.cardHeadH);
            W::TextInBand(gui, cfg::Font::SemiBold, g.F(kTok.fNumMid), Rect{c.x + in, y, c.w - 2.0f * in, g.F(24)}, T.ivory, rse.race, -1);
            W::TextInBand(gui, cfg::Font::Body, g.F(kTok.fBody), Rect{c.x + in, y + g.F(24), c.w - 2.0f * in, g.F(18)}, T.muted, rse.place, -1);
            float ly = y + g.F(48);
            W::SpanTo(a, sizeof a, rse.endsIn);
            pair(c, ly, "Changes in", a, T.ivory);
            ly += lineH;
            std::snprintf(b, sizeof b, "%s", next.race);
            pair(c, ly, "Next week", b, T.muted);
        }
        // Resets.
        {
            const Rect& c = cards[3];
            W::Card(ctx, gui, g, c);
            W::CardHead(gui, g, c, "RESETS", nullptr);
            float ly = c.y + g.F(kTok.cardHeadH) + g.F(4);
            W::SpanTo(a, sizeof a, wi::UntilConquestTally(now));
            pair(c, ly, "Conquest tally", a, T.ivory);
            ly += lineH;
            W::LocalClockTo(b, sizeof b, now + wi::UntilConquestTally(now));
            pair(c, ly, "", b, T.dim);
            ly += lineH + g.F(4);
            W::SpanTo(a, sizeof a, wi::UntilJstMidnight(now));
            pair(c, ly, "Daily reset", a, T.ivory);
            ly += lineH;
            W::LocalTimeTo(b, sizeof b, now + wi::UntilJstMidnight(now));
            pair(c, ly, "", b, T.dim);
            if (m.patterns.valid())
            {
                ly += lineH + g.F(4);
                std::snprintf(a, sizeof a, "pattern %d", m.patterns.pattern);
                pair(c, ly, "Guild turn-ins", a, T.muted);
            }
        }
    }

    // ---- commands ---------------------------------------------------------------------------------------------------
    auto WorldInfoModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        Impl& m             = *impl_;
        // /fpui world homepoint: host::Player::GetHomepoint() is the home point's zone id (checked in game: 234 Bastok Mines).
        if (!args.empty() && ui::Lower(args[0]) == "homepoint")
        {
            host::Player* pl = ctx.core != nullptr ? ctx.core->GetMemoryManager()->GetPlayer() : nullptr;
            if (pl == nullptr)
                return true;
            const uint16_t hp   = pl->GetHomepoint();
            const uint16_t zone = static_cast<uint16_t>(ctx.core->GetMemoryManager()->GetParty()->GetMemberZone(0));
            char line[192];
            std::snprintf(line, sizeof line, "World Info: home point %s (zone %u). You are in %s.", m.cache.ZoneName(ctx, hp).c_str(), hp,
                m.cache.ZoneName(ctx, zone).c_str());
            ctx.Print(line);
            return true;
        }
        const W::WorldCmd c = W::ParseWorldCmd(args);
        const double now    = static_cast<double>(mod::EarthTime());
        auto say            = [&](const std::vector<std::string>& lines) {
            for (const auto& l : lines)
                ctx.Print("World Info: " + l);
        };
        switch (c.verb)
        {
        case W::Verb::Toggle: m.show = !m.show; break;
        case W::Verb::Show: m.show = true; break;
        case W::Verb::Hide: m.show = false; break;
        case W::Verb::Reset:
            m.user  = Rect{420, 140, 0, 0};
            m.place = true;
            m.show  = true;
            ctx.Print("World Info: window moved back and resized.");
            break;
        case W::Verb::Refresh:
            m.keptDay = -1;
            m.nextTry = 0;
            m.force   = true;
            m.show    = true;
            m.tab     = static_cast<int>(W::Tab::Guilds);
            ctx.Print("World Info: fetching today's guild turn-ins.");
            break;
        case W::Verb::OpenTab:
            m.show = true;
            m.tab  = static_cast<int>(c.tab);
            if (c.tab == W::Tab::Weather && c.element >= 0)
                m.element = c.element;
            if (c.tab == W::Tab::Guilds && c.guild >= 0)
            {
                m.guild         = c.guild;
                m.scrollTurnIns = true;
            }
            if (c.tab == W::Tab::Travel && c.travel >= -1)
                m.travel = c.travel;
            break;
        case W::Verb::Where:
            say(W::LinesWhere(ctx, m.cache, now, c.element, 8));
            return true;
        case W::Verb::Next:
            say(W::LinesNext(now, c.text));
            return true;
        case W::Verb::Shop:
            if (c.guild < 0)
                ctx.Print("World Info: /fpui world shop <alchemy|bonecraft|clothcraft|cooking|fishing|goldsmithing|leathercraft|smithing|woodworking|tenshodo|linkshell|chips>");
            else
                say(W::LinesShop(ctx, m.cache, now, W::kGuildNames[c.guild]));
            return true;
        case W::Verb::TurnIns:
            m.show = true;
            m.tab  = static_cast<int>(W::Tab::Guilds);
            if (c.guild >= 0)
                m.guild = c.guild;
            m.scrollTurnIns = true;
            break;
        case W::Verb::Rse:
        case W::Verb::Moon:
        case W::Verb::Conquest:
        case W::Verb::Time:
            say(W::LinesCalendar(now, c.verb));
            return true;
        default:
            ctx.Print("World Info: /fpui world [show|hide|toggle|reset|refresh]");
            ctx.Print("  weather [element]  guilds [guild]  travel [all|airships|boats|manaclipper|barge]  calendar");
            ctx.Print("  where <element>  next [place]  shop <guild>  turnins [guild]  rse  moon  conquest  time");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }

    void WorldInfoModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        Impl& m = *impl_;
        gui->PushTextWrapPos(0.0f);
        gui->Text("World Info opens when you click the weather icon at the right end of the clock pill, or /fpui world (/fpui worldinfo also works). "
                  "Weather, guild hours, ships and the calendar are worked out on your PC from Phoenix's server data (commit %s). "
                  "Today's guild turn-ins come from api.phoenix-xi.com, fetched once a day while the panel is open.",
            kPhoenixCommit);
        gui->TextUnformatted("Chat commands: /fpui world where <element>, next [place], shop <guild>, rse, moon, conquest, time. "
                             "/fpui world reset puts the window back if it ends up off screen.");
        gui->PopTextWrapPos();
        if (gui->Button(m.show ? "Close World Info" : "Open World Info"))
        {
            m.show = !m.show;
            ctx.MarkDirty();
        }
        gui->SameLine();
        if (gui->Checkbox("Open zones only (Find weather)", &m.openOnly))
            ctx.MarkDirty();
    }
} // namespace farplaneui
