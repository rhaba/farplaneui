// FarplaneUI - World Info, Ember Glass helpers (Prompt G, ember_dock_world pack).
#include "ember_world.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace farplaneui::world
{
    auto MakeWorldLayout(const Geo& g, const ImVec2& pos, const ImVec2& size) -> WorldLayout
    {
        const Tokens& t = kTok;
        WorldLayout L{};
        const float x = std::floor(pos.x), y = std::floor(pos.y), w = std::floor(size.x), h = std::floor(size.y);
        const float pad = g.F(t.pad);
        L.win   = Rect{x, y, w, h};
        L.head  = Rect{x, y, w, g.F(t.headH)};
        L.close = Rect{x + w - pad - g.F(t.closeSize), y + std::floor((g.F(t.headH) - g.F(t.closeSize)) * 0.5f), g.F(t.closeSize), g.F(t.closeSize)};
        L.title = Rect{x + pad, y, std::floor(w * 0.4f), g.F(t.headH)};
        L.tabs  = Rect{x + pad, y + g.F(t.tabY), w - 2.0f * pad, g.F(t.tabH)};
        const float seg = std::floor(L.tabs.w / 4.0f);
        for (int i = 0; i < 4; ++i)
            L.tab[i] = Rect{L.tabs.x + seg * static_cast<float>(i), L.tabs.y, i < 3 ? seg : L.tabs.w - 3.0f * seg, L.tabs.h};
        const float footTop = y + h - g.F(t.footH);
        L.body = Rect{x + pad, y + g.F(t.bodyY), w - 2.0f * pad, std::floor(footTop - g.F(t.cardGap) - (y + g.F(t.bodyY)))};
        L.foot = Rect{x + pad, footTop, w - 2.0f * pad, g.F(t.footH)};
        return L;
    }

    // ---- cache ------------------------------------------------------------------------------------------------
    auto IsInstancedZone(uint16_t z) -> bool
    {
        // Bearclaw Pinnacle 6, Boneyard Gully 8, The Shrouded Maw 10; Riverne A01/B01 29, 30; Temenos 37, Apollyon 38;
        // Dynamis 39-42, 134, 135, 185-188; Assault and other instances 55, 56, 60, 63, 64, 66, 67, 69, 73-76, 78;
        // Nyzul Isle 77; Throne Rooms 156, 165; the Cloisters 201-203, 207, 209, 211; Qu'Bia Arena 206.
        static constexpr uint16_t k[] = {6, 8, 10, 29, 30, 37, 38, 39, 40, 41, 42, 55, 56, 60, 63, 64, 66, 67, 69, 73, 74, 75, 76, 77, 78, 134, 135,
            156, 165, 185, 186, 187, 188, 201, 202, 203, 206, 207, 209, 211};
        return std::binary_search(std::begin(k), std::end(k), z);
    }

    auto WorldCache::ZoneName(Context& ctx, uint16_t z) -> const std::string&
    {
        if (zoneNames.size() <= z)
            zoneNames.resize(static_cast<size_t>(z) + 1);
        std::string& s = zoneNames[z];
        if (s.empty())
        {
            const char* n = ctx.core != nullptr ? ctx.core->GetResourceManager()->GetString("zones.names", z) : nullptr;
            s             = (n != nullptr && n[0] != '\0') ? std::string(n) : "Zone " + std::to_string(z);
        }
        return s;
    }

    namespace
    {
        // The three rolls of a day merged by weather, likeliest first (wi::Chances without the vector).
        void Merge(const wi::Odds& o, wi::Chance* c, int& count)
        {
            count           = 0;
            const int ws[3] = {o.normal, o.common, o.rare}, ps[3] = {wi::kNormalChance, wi::kCommonChance, wi::kRareChance};
            for (int j = 0; j < 3; ++j)
            {
                int k = 0;
                while (k < count && c[k].weather != ws[j])
                    ++k;
                if (k == count)
                    c[count++] = wi::Chance{ws[j], 0};
                c[k].percent += ps[j];
            }
            std::stable_sort(c, c + count, [](const wi::Chance& a, const wi::Chance& b) { return a.percent > b.percent; });
        }
    } // namespace

    void WorldCache::Update(Context& ctx, double now, uint16_t z, int el, bool open)
    {
        (void)ctx;
        const int64_t d = wi::VanaDay(now);
        if (d != day || z != zone)
        {
            hasCalendar = wi::OddsFor(z, d, nullptr);
            for (int i = 0; i < 5; ++i)
            {
                DayForecast& f = forecast[i];
                f              = DayForecast{d + i, 0, {}};
                wi::Odds o{};
                if (wi::OddsFor(z, d + i, &o))
                    Merge(o, f.c, f.count);
            }
        }
        if (d != day || el != element || open != openOnly)
        {
            rolls.clear();
            if (rolls.capacity() < wi::data::kZoneCalendarCount)
                rolls.reserve(wi::data::kZoneCalendarCount);
            if (el >= 0)
            {
                for (size_t i = 0; i < wi::data::kZoneCalendarCount; ++i)
                {
                    const auto& zc = wi::data::kZoneCalendars[i];
                    RollRow r{};
                    r.zone      = zc.zone;
                    r.instanced = IsInstancedZone(zc.zone);
                    if (open && r.instanced)
                        continue;
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        const wi::Odds o = wi::OddsOnCalendar(zc.calendar, d + pass);
                        const int ws[3] = {o.normal, o.common, o.rare}, ps[3] = {wi::kNormalChance, wi::kCommonChance, wi::kRareChance};
                        int sum = 0;
                        uint8_t* out = pass == 0 ? r.wToday : r.wTomorrow;
                        uint8_t& n   = pass == 0 ? r.nToday : r.nTomorrow;
                        for (int j = 0; j < 3; ++j)
                            if (wi::WeatherElement(ws[j]) == el)
                            {
                                sum += ps[j];
                                if (n < 2 && (n == 0 || out[0] != ws[j]))
                                    out[n++] = static_cast<uint8_t>(ws[j]);
                            }
                        (pass == 0 ? r.today : r.tomorrow) = static_cast<uint8_t>(sum);
                    }
                    if (r.today > 0 || r.tomorrow > 0)
                        rolls.push_back(r);
                }
                std::stable_sort(rolls.begin(), rolls.end(), [](const RollRow& a, const RollRow& b) {
                    return a.today != b.today ? a.today > b.today : a.tomorrow > b.tomorrow;
                });
            }
        }
        const int64_t hour = static_cast<int64_t>(std::floor(wi::EarthSinceEpoch(now) / wi::kEarthPerVanaHour));
        if (hour != shopHour)
        {
            shopHour = hour;
            shopAt   = now;
            shopHours.resize(wi::data::kGuildShopCount);
            for (size_t i = 0; i < wi::data::kGuildShopCount; ++i)
                shopHours[i] = wi::GuildAt(wi::data::kGuildShops[i], now);
        }
        day      = d;
        zone     = z;
        element  = el;
        openOnly = open;
    }

    auto MoonPhaseName(int64_t day) -> const char*
    {
        const int p = wi::MoonPercent(day);
        if (p <= 5)
            return "New moon";
        if (p >= 95)
            return "Full moon";
        const bool wax = MoonWaxing(day);
        if (p < 40)
            return wax ? "Waxing crescent" : "Waning crescent";
        if (p <= 60)
            return wax ? "First quarter" : "Last quarter";
        return wax ? "Waxing gibbous" : "Waning gibbous";
    }

    // ---- text ---------------------------------------------------------------------------------------------------
    void SpanTo(char* out, size_t n, double seconds)
    {
        const long long s = std::max(0LL, static_cast<long long>(seconds));
        if (s >= 86400)
            std::snprintf(out, n, "%lldd %lld:%02lld", s / 86400, s / 3600 % 24, s / 60 % 60);
        else if (s >= 3600)
            std::snprintf(out, n, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
        else
            std::snprintf(out, n, "%lld:%02lld", s / 60, s % 60);
    }
    void VanaClockTo(char* out, size_t n, double unix)
    {
        const double h = wi::VanaHour(unix);
        std::snprintf(out, n, "%02d:%02d", static_cast<int>(h), static_cast<int>((h - std::floor(h)) * 60.0));
    }
    void LocalClockTo(char* out, size_t n, double unix)
    {
        const std::time_t t = static_cast<std::time_t>(unix);
        std::tm tm{};
        if (localtime_s(&tm, &t) != 0 || std::strftime(out, n, "%a %I:%M %p", &tm) == 0)
        {
            if (n > 0)
                out[0] = '\0';
            return;
        }
        if (std::strlen(out) > 5 && out[4] == '0') // "Sun 09:00 AM" -> "Sun 9:00 AM"
            std::memmove(out + 4, out + 5, std::strlen(out + 5) + 1);
    }
    void LocalTimeTo(char* out, size_t n, double unix)
    {
        const std::time_t t = static_cast<std::time_t>(unix);
        std::tm tm{};
        if (localtime_s(&tm, &t) != 0 || std::strftime(out, n, "%I:%M %p", &tm) == 0)
        {
            if (n > 0)
                out[0] = '\0';
            return;
        }
        if (out[0] == '0') // "09:00 AM" -> "9:00 AM"
            std::memmove(out, out + 1, std::strlen(out + 1) + 1);
    }
    auto RouteTitle(size_t route) -> const char*
    {
        static const std::vector<std::string> titles = [] {
            std::vector<std::string> v;
            v.reserve(wi::data::kRouteCount);
            for (size_t i = 0; i < wi::data::kRouteCount; ++i)
            {
                std::string s     = wi::data::kRoutes[i].name;
                const size_t to   = s.find(" to ");
                if (to != std::string::npos)
                    s.replace(to, 4, "  \xE2\x86\x92  "); // "  →  "
                v.push_back(std::move(s));
            }
            return v;
        }();
        return route < titles.size() ? titles[route].c_str() : "";
    }
    auto RouteKind(const wi::Route& r) -> const char*
    {
        switch (r.group[0])
        {
        case 'A': return "Airship";
        case 'B': return r.group[1] == 'a' ? "Barge" : "Boat";
        default: return "Manaclipper";
        }
    }
    auto RouteGlyph(const wi::Route& r) -> const char*
    {
        switch (r.group[0])
        {
        case 'A': return "airship";
        case 'B': return r.group[1] == 'a' ? "barge" : "boat";
        default: return "clipper";
        }
    }
    auto WeatherGlyph(int weather) -> const char*
    {
        const int e = wi::WeatherElement(weather);
        if (e >= 0)
            return kElementGlyph[e];
        switch (weather)
        {
        case 1: return "sun";
        case 2: return "cloud";
        case 3: return "fog";
        default: return "clear";
        }
    }

    // ---- draw + hit ---------------------------------------------------------------------------------------------
    auto HitRect(IGuiManager* gui, const char* id, const Rect& r, bool* hovered) -> bool
    {
        assert(r.w >= 24.0f && r.h >= 24.0f && "World Info hit target below 24 px");
        gui->SetCursorScreenPos(ImVec2(r.x, r.y));
        const bool hit = gui->InvisibleButton(id, ImVec2(std::max(1.0f, r.w), std::max(1.0f, r.h)));
        if (hovered != nullptr)
            *hovered = gui->IsItemHovered();
        return hit;
    }

    void TextInBand(IGuiManager* gui, cfg::Font f, float px, const Rect& band, const Rgba& c, const char* s, int align)
    {
        cfg::PushFont(gui, f, px);
        const float lh = gui->GetTextLineHeight();
        const float y  = band.y + std::floor((band.h - lh) * 0.5f);
        if (align < 0)
            ember::Text(gui, ImVec2(std::floor(band.x), y), c, s);
        else if (align > 0)
            ember::TextRight(gui, std::floor(band.x + band.w), y, c, s);
        else
            ember::TextCenter(gui, std::floor(band.x + band.w * 0.5f), y, c, s);
        cfg::PopFont(gui);
    }
    auto TextW(IGuiManager* gui, cfg::Font f, float px, const char* s) -> float
    {
        cfg::PushFont(gui, f, px);
        const float w = gui->CalcTextSize(s).x;
        cfg::PopFont(gui);
        return std::ceil(w);
    }

    void WorldFrame(Context& ctx, IGuiManager* gui, const Rect& r, float radius, bool deep)
    {
        // Becomes ember::DrawFrame(Popout / Panel) once Prompt E's frame pack is in the tree.
        const Geo g    = GeoFor(ctx);
        const ImVec2 p(r.x, r.y), s(r.w, r.h);
        if (!deep)
            ember::Glass(ctx, gui, p, s, 0.90f);
        ember::RoundRect(gui, p, s, deep ? ember::T().glassDeep : Rgba{0, 0, 0, 0}, deep ? ember::T().edgeDim : ember::T().edge, radius, g.Stroke());
    }
    void Card(Context& ctx, IGuiManager* gui, const Geo& g, const Rect& r) { WorldFrame(ctx, gui, r, g.F(kTok.radius), true); }

    void CardHead(IGuiManager* gui, const Geo& g, const Rect& card, const char* titleCaps, const char* right)
    {
        const Rect band{card.x + g.F(12), card.y, card.w - g.F(24), g.F(kTok.cardHeadH)};
        cfg::PushFont(gui, cfg::Font::Caps, g.F(kTok.fCaps));
        cfg::TrackedText(gui, ImVec2(band.x, band.y + std::floor((band.h - gui->GetTextLineHeight()) * 0.5f)), ember::T().amber, titleCaps, std::floor(g.k * 1.3f * 10.0f) / 10.0f);
        cfg::PopFont(gui);
        if (right != nullptr && right[0] != '\0')
            TextInBand(gui, cfg::Font::Body, g.F(kTok.fSmall), band, ember::T().muted, right, 1);
    }
    void Hairline(Context& ctx, IGuiManager* gui, float x, float y, float w, const Rgba& c)
    {
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(std::floor(x), std::floor(y)), ImVec2(std::floor(w), GeoFor(ctx).Stroke()), ImVec2(0, 0), ImVec2(1, 1), c);
    }

    auto ChipWidth(IGuiManager* gui, const Geo& g, const char* label, bool hasIcon) -> float
    {
        return std::floor(g.F(kTok.chipPadL) + (hasIcon ? g.F(kTok.chipIcon) + g.F(6) : 0.0f) + TextW(gui, cfg::Font::SemiBold, g.F(12), label) + g.F(kTok.chipPadR));
    }

    auto Chip(Context& ctx, IGuiManager* gui, const Geo& g, const char* id, const Rect& r, const char* label, const char* glyph, bool on) -> bool
    {
        bool hov       = false;
        const bool hit = HitRect(gui, id, r, &hov); // hit first, on the same rect we paint
        const Rgba fill = on ? Rgba{0xcf / 255.0f, 0x73 / 255.0f, 0x3e / 255.0f, 0.55f} : hov ? ember::T().tabIdle : ember::T().glassDeep;
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), fill, on ? ember::T().edge : ember::T().edgeDim, std::floor(r.h * 0.5f), g.Stroke());
        float x = r.x + g.F(kTok.chipPadL);
        if (glyph != nullptr)
        {
            Icon(ctx, gui, glyph, kTok.chipIcon, g, x, r.y + std::floor(r.h * 0.5f));
            x += g.F(kTok.chipIcon) + g.F(6);
        }
        TextInBand(gui, cfg::Font::SemiBold, g.F(12), Rect{x, r.y, r.x + r.w - x, r.h}, on || hov ? ember::T().ivory : ember::T().muted, label, -1);
        return hit;
    }

    void Badge(IGuiManager* gui, const Geo& g, const Rect& r, const Rgba& c, const char* label)
    {
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), Rgba{c.r, c.g, c.b, 0.16f}, Rgba{c.r, c.g, c.b, 0.65f}, std::floor(r.h * 0.5f), g.Stroke());
        TextInBand(gui, cfg::Font::SemiBold, g.F(kTok.fSmall), r, c, label, 0);
    }

    void Timeline24(Context& ctx, IGuiManager* gui, const Rect& r, int opens, int closes, bool holiday, double vanaHour)
    {
        const float rad = std::floor(r.h * 0.5f);
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), ember::T().track, Rgba{0, 0, 0, 0}, rad, 0.0f);
        const float x0 = std::floor(r.x + r.w * static_cast<float>(opens) / 24.0f), x1 = std::floor(r.x + r.w * static_cast<float>(closes) / 24.0f);
        ember::RoundRect(gui, ImVec2(x0, r.y), ImVec2(std::max(r.h, x1 - x0), r.h), holiday ? ember::T().dim : ember::T().amber, Rgba{0, 0, 0, 0}, rad, 0.0f);
        if (ctx.white == nullptr)
            return;
        const float nx = std::floor(r.x + r.w * static_cast<float>(vanaHour) / 24.0f);
        const float th = GeoFor(ctx).Stroke(), ext = std::floor(r.h * 1.5f);
        ui::ImageAt(gui, ctx.white, ImVec2(nx, r.y - ext), ImVec2(th, r.h + 2.0f * ext), ImVec2(0, 0), ImVec2(1, 1), ember::T().ivory);
    }

    void CycleTrack(Context& ctx, IGuiManager* gui, const Rect& r, const wi::Route& route, double pos, bool boarding)
    {
        if (route.every == 0)
            return;
        const float every = static_cast<float>(route.every);
        const float rad   = std::floor(r.h * 0.5f);
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), ember::T().track, Rgba{0, 0, 0, 0}, rad, 0.0f);
        const float bx = std::floor(r.x + r.w * static_cast<float>(route.board) / every);
        const float bw = std::max(r.h, std::floor(r.w * static_cast<float>(route.leave - route.board) / every));
        ember::RoundRect(gui, ImVec2(bx, r.y), ImVec2(bw, r.h), boarding ? ember::T().ok : ember::T().amber, Rgba{0, 0, 0, 0}, rad, 0.0f);
        if (ctx.white == nullptr)
            return;
        const float px = std::floor(r.x + r.w * static_cast<float>(pos) / every);
        const float th = GeoFor(ctx).Stroke(), ext = std::floor(r.h * 0.75f);
        ui::ImageAt(gui, ctx.white, ImVec2(px, r.y - ext), ImVec2(th, r.h + 2.0f * ext), ImVec2(0, 0), ImVec2(1, 1), ember::T().ivory);
    }

    void StackBar(Context& ctx, IGuiManager* gui, const Rect& r, const DayForecast& f)
    {
        (void)ctx;
        const float rad = std::floor(r.h * 0.5f);
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), ember::T().track, Rgba{0, 0, 0, 0}, rad, 0.0f);
        float x = r.x;
        for (int i = 0; i < f.count; ++i)
        {
            const int e   = wi::WeatherElement(f.c[i].weather);
            const float w = i == f.count - 1 ? r.x + r.w - x : std::floor(r.w * static_cast<float>(f.c[i].percent) / 100.0f);
            if (w > 0.0f)
                ember::RoundRect(gui, ImVec2(x, r.y), ImVec2(w, r.h), e >= 0 ? kElementTint[e] : ember::T().muted, Rgba{0, 0, 0, 0}, rad, 0.0f);
            x += w;
        }
    }
    void FillBar(Context& ctx, IGuiManager* gui, const Rect& r, float frac, const Rgba& c)
    {
        (void)ctx;
        const float rad = std::floor(r.h * 0.5f);
        ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(r.w, r.h), ember::T().track, Rgba{0, 0, 0, 0}, rad, 0.0f);
        const float w = std::floor(r.w * std::clamp(frac, 0.0f, 1.0f));
        if (w > 0.0f)
            ember::RoundRect(gui, ImVec2(r.x, r.y), ImVec2(std::max(r.h, w), r.h), c, Rgba{0, 0, 0, 0}, rad, 0.0f);
    }

    namespace
    {
        // Baked sizes: 16/20/24 at 1080p are 21/27/32 at 1440p (rounded, not floored), 64 master.
        void Baked(Context& ctx, IGuiManager* gui, const char* stem, int px, int master, float x, float cy)
        {
            char file[96];
            std::snprintf(file, sizeof file, "world\\%s_%d", stem, px);
            IDirect3DTexture8* tex = ember::Tex(ctx, file);
            if (tex == nullptr)
            {
                std::snprintf(file, sizeof file, "world\\%s_%d", stem, master);
                tex = ember::Tex(ctx, file);
            }
            if (tex != nullptr)
                ui::ImageAt(gui, tex, ImVec2(std::floor(x), std::floor(cy - static_cast<float>(px) * 0.5f)), ImVec2(static_cast<float>(px), static_cast<float>(px)),
                    ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
        }
    } // namespace
    void Icon(Context& ctx, IGuiManager* gui, const char* name, float logicalPx, const Geo& g, float x, float cy)
    {
        Baked(ctx, gui, name, static_cast<int>(std::lround(logicalPx * g.k)), 64, x, cy);
    }
    void MoonIcon(Context& ctx, IGuiManager* gui, int index, float logicalPx, const Geo& g, float x, float cy)
    {
        char stem[16];
        std::snprintf(stem, sizeof stem, "moon_%02d", std::clamp(index, 0, 15));
        Baked(ctx, gui, stem, static_cast<int>(std::lround(logicalPx * g.k)), logicalPx > 40.0f ? 85 : 64, x, cy);
    }

    // ---- commands -------------------------------------------------------------------------------------------------
    namespace
    {
        auto Lower(std::string s) -> std::string { return ui::Lower(std::move(s)); }
        // s is a prefix of the full word p ("smith" -> "smithing").
        auto Prefix(const std::string& s, const char* p) -> bool { return !s.empty() && _strnicmp(p, s.c_str(), s.size()) == 0; }
        auto FindIn(const std::string& s, const char* const* list, int n) -> int
        {
            for (int i = 0; i < n; ++i)
                if (Prefix(s, list[i]))
                    return i;
            return -1;
        }
    } // namespace

    auto ParseElement(const std::string& in) -> int
    {
        const std::string s = Lower(in);
        if (s.empty())
            return -1;
        if (Prefix(s, "thunder"))
            return 4;
        for (int i = 0; i < wi::kElements; ++i)
            if (Prefix(s, wi::kElementNames[i]))
                return i;
        return -1;
    }

    auto ParseWorldCmd(const std::vector<std::string>& args) -> WorldCmd
    {
        WorldCmd c{};
        const std::string a = args.empty() ? std::string() : Lower(args[0]);
        const std::string b = args.size() > 1 ? Lower(args[1]) : std::string();
        if (a.empty() || a == "toggle")
            c.verb = Verb::Toggle;
        else if (a == "show" || a == "open")
            c.verb = Verb::Show;
        else if (a == "hide" || a == "close")
            c.verb = Verb::Hide;
        else if (a == "reset")
            c.verb = Verb::Reset;
        else if (a == "refresh")
            c.verb = Verb::Refresh;
        else if (Prefix(a, "weather") && a.size() >= 2)
        {
            c.verb    = Verb::OpenTab;
            c.tab     = Tab::Weather;
            c.element = ParseElement(b);
        }
        else if ((Prefix(a, "guilds") && a.size() >= 2) || a == "guild")
        {
            c.verb  = Verb::OpenTab;
            c.tab   = Tab::Guilds;
            c.guild = FindIn(b, kGuildNames, kGuildCount);
        }
        else if ((Prefix(a, "travel") && a.size() >= 2) || a == "ships")
        {
            c.verb   = Verb::OpenTab;
            c.tab    = Tab::Travel;
            c.travel = b.empty() ? -2 : b == "all" ? -1 : FindIn(b, kTravelGroups, 4);
        }
        else if (Prefix(a, "calendar") && a.size() >= 2)
        {
            c.verb = Verb::OpenTab;
            c.tab  = Tab::Calendar;
        }
        else if (a == "where")
        {
            c.verb    = Verb::Where;
            c.element = ParseElement(b);
        }
        else if (a == "next")
        {
            c.verb = Verb::Next;
            for (size_t i = 1; i < args.size(); ++i)
                c.text += (i > 1 ? " " : "") + Lower(args[i]);
        }
        else if (a == "shop")
        {
            c.verb  = Verb::Shop;
            c.guild = FindIn(b, kGuildNames, kGuildCount);
        }
        else if (a == "turnins")
        {
            c.verb  = Verb::TurnIns;
            c.guild = FindIn(b, kGuildNames, 9);
        }
        else if (a == "rse")
            c.verb = Verb::Rse;
        else if (a == "moon")
            c.verb = Verb::Moon;
        else if (a == "conquest")
            c.verb = Verb::Conquest;
        else if (a == "time")
            c.verb = Verb::Time;
        else
            c.verb = Verb::Help;
        return c;
    }

    auto LinesNext(double now, const std::string& text) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        for (size_t i = 0; i < wi::data::kRouteCount; ++i)
        {
            const wi::Route& r = wi::data::kRoutes[i];
            if (!text.empty() && Lower(r.name).find(text) == std::string::npos && Lower(r.group).find(text) == std::string::npos)
                continue;
            const wi::Sailing s = wi::NextSailing(r, now);
            char a[24], b[24], vt[8], lt[24], line[224];
            SpanTo(a, sizeof a, s.boarding ? s.leaveIn : s.boardIn);
            SpanTo(b, sizeof b, s.leaveIn);
            VanaClockTo(vt, sizeof vt, now + s.leaveIn);
            LocalTimeTo(lt, sizeof lt, now + s.leaveIn);
            if (s.boarding)
                std::snprintf(line, sizeof line, "%s (%s): boarding now, leaves in %s (%s VT, %s).", r.name, RouteKind(r), a, vt, lt);
            else
                std::snprintf(line, sizeof line, "%s (%s): boards in %s, leaves in %s (%s VT, %s).", r.name, RouteKind(r), a, b, vt, lt);
            out.emplace_back(line);
        }
        if (out.empty())
            out.emplace_back("No route matches \"" + text + "\". Try: jeuno, bastok, selbina, whitegate, nashmau, bibiki, barge.");
        return out;
    }

    auto LinesWhere(Context& ctx, WorldCache& c, double now, int element, int maxRows) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        if (element < 0)
        {
            out.emplace_back("Usage: /fpui world where <fire|ice|wind|earth|thunder|water|light|dark>");
            return out;
        }
        WorldCache scratch; // the window's cache keeps its own element and filter
        scratch.Update(ctx, now, c.zone, element, true);
        out.emplace_back(std::string(wi::kElementNames[element]) + " weather today, per roll (open zones):");
        int n = 0;
        for (const RollRow& r : scratch.rolls)
        {
            if (r.today == 0 || n >= maxRows)
                continue;
            ++n;
            char line[192];
            std::snprintf(line, sizeof line, "  %s %d%% (%s%s%s)", c.ZoneName(ctx, r.zone).c_str(), r.today, wi::kWeatherNames[r.wToday[0]],
                r.nToday > 1 ? ", " : "", r.nToday > 1 ? wi::kWeatherNames[r.wToday[1]] : "");
            out.emplace_back(line);
        }
        if (n == 0)
            out.emplace_back("  none today.");
        return out;
    }

    auto LinesShop(Context& ctx, WorldCache& c, double now, const char* guild) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        c.Update(ctx, now, c.zone, c.element, c.openOnly);
        for (size_t i = 0; i < wi::data::kGuildShopCount; ++i)
        {
            const wi::GuildShop& s = wi::data::kGuildShops[i];
            if (_stricmp(s.guild, guild) != 0)
                continue;
            const wi::Hours& h = c.shopHours[i];
            char sp[24], line[224];
            SpanTo(sp, sizeof sp, c.ChangeIn(i, now));
            std::snprintf(line, sizeof line, "%s (%s): %s, %s in %s. Hours %02d:00-%02d:00, %s off.", s.npc, c.ZoneName(ctx, s.zone).c_str(),
                h.open ? "open" : (h.holiday ? "holiday" : "closed"), h.open ? "closes" : "opens", sp, s.opens, s.closes, wi::kDayNames[s.holiday % 8]);
            out.emplace_back(line);
        }
        return out;
    }

    auto LinesCalendar(double now, Verb v) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        char a[24], b[24], lt[32], line[224];
        const int64_t day = wi::VanaDay(now);
        if (v == Verb::Rse)
        {
            const wi::Rse r = wi::RseAt(now), n = wi::RseAt(now, 1);
            SpanTo(a, sizeof a, r.endsIn);
            std::snprintf(line, sizeof line, "RSE: %s at %s, changes in %s. Next: %s at %s.", r.race, r.place, a, n.race, n.place);
        }
        else if (v == Verb::Moon)
        {
            const double full = wi::UntilMoon(now, 0), fresh = wi::UntilMoon(now, 42);
            SpanTo(a, sizeof a, full);
            SpanTo(b, sizeof b, fresh);
            std::snprintf(line, sizeof line, "Moon %d%%, %s. Full moon %s%s, new moon %s%s.", wi::MoonPercent(day), MoonPhaseName(day), full <= 0 ? "today" : "in ",
                full <= 0 ? "" : a, fresh <= 0 ? "today" : "in ", fresh <= 0 ? "" : b);
        }
        else if (v == Verb::Conquest)
        {
            SpanTo(a, sizeof a, wi::UntilConquestTally(now));
            LocalClockTo(lt, sizeof lt, now + wi::UntilConquestTally(now));
            SpanTo(b, sizeof b, wi::UntilJstMidnight(now));
            std::snprintf(line, sizeof line, "Conquest tally in %s (%s). Daily tally in %s.", a, lt, b);
        }
        else
        {
            VanaClockTo(a, sizeof a, now);
            SpanTo(b, sizeof b, wi::UntilDay(now, day + 1));
            std::snprintf(line, sizeof line, "%s %s VT. %s in %s.", wi::kDayNames[wi::Weekday(day)], a, wi::kDayNames[wi::Weekday(day + 1)], b);
        }
        out.emplace_back(line);
        return out;
    }
} // namespace farplaneui::world
