/**
 * Farplane UI - World Info: weather forecasts, guild shop hours, ship timetables and the Vana'diel calendar.
 *
 * Pure logic, no Ashita calls, so tools/test_worldinfo.cpp can check it headless. The tables in
 * data/worldinfo_data.cpp are game facts generated from Phoenix's server data (see that file's header);
 * the rules below follow how Phoenix's server uses them:
 *   - Time: Vana'diel runs 25x Earth time from Unix 1009810800 (2002-01-01 00:00 JST), day 0 a Firesday.
 *     A Vana'diel day is 3456 Earth seconds, an hour 144, a week 8 days.
 *   - Weather (src/map/zone.cpp): each zone has a 2160-day calendar. A day uses the last entry at or before
 *     it (days % 2160); each roll picks rare under 15 of 100, common under 50, else normal, and rerolls
 *     every 3 to 30 Earth minutes. From 2:00 to 7:00 outside towns, the plain weathers become fog.
 *   - Ships (src/map/transports): a run's place in its cycle is (Earth seconds since the epoch - offset) % every;
 *     the door is open from `board` to `leave` seconds into that cycle.
 *   - RSE (vana_time.h): race = Vana'diel weeks % 8, place = weeks % 3.
 *   - Moon (vana_time.h): (days + 886 * 360 + 26) % 84; 0 is full, 42 is new.
 *   - Conquest (src/world/time_server.cpp): tallied at midnight JST on Mondays; the daily tally is midnight JST.
 */
#ifndef FARPLANEUI_WORLDINFO_HPP_INCLUDED
#define FARPLANEUI_WORLDINFO_HPP_INCLUDED
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace farplaneui::worldinfo
{
    struct ZoneCalendar
    {
        uint16_t zone, calendar;
    };
    struct GuildShop
    {
        const char* guild; // Alchemy ... Woodworking, Tenshodo, Linkshell, Chips
        const char* npc;
        uint16_t zone;
        uint8_t opens, closes, holiday; // Vana'diel hours; holiday 0 Firesday .. 7 Darksday
    };
    struct Route
    {
        const char* group; // Airships, Boats, Manaclipper, Barge
        const char* name;
        uint16_t every, offset, board, leave; // Earth seconds
    };
    namespace data
    {
        extern const ZoneCalendar kZoneCalendars[];
        extern const size_t kZoneCalendarCount;
        extern const uint32_t kCalendarStart[];
        extern const size_t kCalendarCount;
        extern const uint32_t kCalendarEntries[];
        extern const GuildShop kGuildShops[];
        extern const size_t kGuildShopCount;
        extern const Route kRoutes[];
        extern const size_t kRouteCount;
    } // namespace data

    // ---- time ------------------------------------------------------------------------------------------------
    constexpr int64_t kVanaEpoch     = 1009810800; // Unix
    constexpr double kEarthPerVanaDay = 3456.0, kEarthPerVanaHour = 144.0;
    constexpr int kWeatherCycle      = 2160;
    constexpr const char* kDayNames[8] = {"Firesday", "Earthsday", "Watersday", "Windsday", "Iceday", "Lightningday", "Lightsday", "Darksday"};

    inline auto EarthSinceEpoch(double unix) -> double { return unix - static_cast<double>(kVanaEpoch); }
    inline auto VanaDay(double unix) -> int64_t { return static_cast<int64_t>(std::floor(EarthSinceEpoch(unix) / kEarthPerVanaDay)); }
    inline auto Weekday(int64_t day) -> int { return static_cast<int>(((day % 8) + 8) % 8); }
    inline auto VanaHour(double unix) -> double
    {
        const double into = std::fmod(EarthSinceEpoch(unix), kEarthPerVanaDay);
        return (into < 0 ? into + kEarthPerVanaDay : into) / kEarthPerVanaHour;
    }
    // Earth seconds from `unix` until Vana'diel day `day` begins (0 or less once it has).
    inline auto UntilDay(double unix, int64_t day) -> double { return static_cast<double>(day) * kEarthPerVanaDay - EarthSinceEpoch(unix); }
    // "1:02:03", "4:05", "0:09".
    inline auto Span(double seconds) -> std::string
    {
        const int64_t s = std::max<int64_t>(0, static_cast<int64_t>(seconds));
        char b[32]{};
        if (s >= 86400) // "6d 19:55" rather than "163:55:00"
            std::snprintf(b, sizeof b, "%lldd %lld:%02lld", static_cast<long long>(s / 86400), static_cast<long long>(s / 3600 % 24), static_cast<long long>(s / 60 % 60));
        else if (s >= 3600)
            std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", static_cast<long long>(s / 3600), static_cast<long long>(s / 60 % 60), static_cast<long long>(s % 60));
        else
            std::snprintf(b, sizeof b, "%lld:%02lld", static_cast<long long>(s / 60), static_cast<long long>(s % 60));
        return b;
    }

    // ---- weather ---------------------------------------------------------------------------------------------
    constexpr const char* kWeatherNames[20] = {"Clear", "Sunshine", "Clouds", "Fog", "Hot Spell", "Heat Wave", "Rain", "Squall", "Dust Storm", "Sand Storm",
        "Wind", "Gales", "Snow", "Blizzards", "Thunder", "Thunderstorms", "Auroras", "Stellar Glare", "Gloom", "Darkness"};
    constexpr int kElements = 8;
    constexpr const char* kElementNames[kElements] = {"Fire", "Ice", "Wind", "Earth", "Lightning", "Water", "Light", "Dark"};
    constexpr int kNormalChance = 50, kCommonChance = 35, kRareChance = 15;

    // 0 Fire .. 7 Dark; -1 for clear, sunshine, clouds and fog.
    constexpr auto WeatherElement(int weather) -> int
    {
        switch (weather)
        {
        case 4: case 5: return 0;
        case 12: case 13: return 1;
        case 10: case 11: return 2;
        case 8: case 9: return 3;
        case 14: case 15: return 4;
        case 6: case 7: return 5;
        case 16: case 17: return 6;
        case 18: case 19: return 7;
        default: return -1;
        }
    }
    constexpr auto IsDoubleWeather(int weather) -> bool { return weather >= 4 && weather % 2 == 1; }

    struct Odds
    {
        uint8_t normal{0}, common{0}, rare{0};
    };
    struct Chance
    {
        int weather{0}, percent{0};
    };

    inline auto CalendarOf(uint16_t zone) -> int
    {
        const auto* b = data::kZoneCalendars;
        const auto* e = b + data::kZoneCalendarCount;
        const auto* it = std::lower_bound(b, e, zone, [](const ZoneCalendar& z, uint16_t id) { return z.zone < id; });
        return it != e && it->zone == zone ? it->calendar : -1;
    }
    // The three weathers a calendar gives a day.
    inline auto OddsOnCalendar(int calendar, int64_t day) -> Odds
    {
        Odds o{};
        if (calendar < 0 || static_cast<size_t>(calendar) >= data::kCalendarCount)
            return o;
        const uint32_t cycleDay = static_cast<uint32_t>(((day % kWeatherCycle) + kWeatherCycle) % kWeatherCycle);
        for (uint32_t i = data::kCalendarStart[calendar]; i < data::kCalendarStart[calendar + 1]; ++i)
        {
            const uint32_t entry = data::kCalendarEntries[i];
            if ((entry >> 16) > cycleDay)
                break;
            const uint32_t w = entry & 0xFFFFu;
            o = Odds{static_cast<uint8_t>(w >> 10), static_cast<uint8_t>((w >> 5) & 0x1F), static_cast<uint8_t>(w & 0x1F)};
        }
        return o;
    }
    // False for a zone without a calendar.
    inline auto OddsFor(uint16_t zone, int64_t day, Odds* out) -> bool
    {
        const int c = CalendarOf(zone);
        if (c < 0)
            return false;
        if (out != nullptr)
            *out = OddsOnCalendar(c, day);
        return true;
    }
    // Each weather once with its chances added, likeliest first (normal before common before rare on a tie).
    inline auto Chances(const Odds& o) -> std::vector<Chance>
    {
        std::vector<Chance> v;
        auto add = [&v](int w, int p) {
            for (auto& c : v)
                if (c.weather == w)
                {
                    c.percent += p;
                    return;
                }
            v.push_back({w, p});
        };
        add(o.normal, kNormalChance);
        add(o.common, kCommonChance);
        add(o.rare, kRareChance);
        std::stable_sort(v.begin(), v.end(), [](const Chance& a, const Chance& b) { return a.percent > b.percent; });
        return v;
    }
    struct ZoneRoll
    {
        uint16_t zone{0};
        int percent{0};
        std::vector<Chance> weathers; // only those of the element
    };
    // Every zone whose calendar can give a weather of `element` on `day`, likeliest first, then by zone id.
    inline auto ZonesRolling(int element, int64_t day) -> std::vector<ZoneRoll>
    {
        std::vector<ZoneRoll> out;
        for (size_t i = 0; i < data::kZoneCalendarCount; ++i)
        {
            const auto& z = data::kZoneCalendars[i];
            ZoneRoll r{z.zone, 0, {}};
            for (const Chance& c : Chances(OddsOnCalendar(z.calendar, day)))
                if (WeatherElement(c.weather) == element)
                {
                    r.percent += c.percent;
                    r.weathers.push_back(c);
                }
            if (r.percent > 0)
                out.push_back(std::move(r));
        }
        std::stable_sort(out.begin(), out.end(), [](const ZoneRoll& a, const ZoneRoll& b) { return a.percent > b.percent; });
        return out;
    }

    // ---- guild shops -----------------------------------------------------------------------------------------
    inline auto OpenAt(const GuildShop& s, int64_t day, int hour) -> bool
    {
        return Weekday(day) != s.holiday && hour >= s.opens && hour < s.closes;
    }
    struct Hours
    {
        bool open{false}, holiday{false};
        double changeIn{0}; // Earth seconds until it opens or closes
    };
    inline auto GuildAt(const GuildShop& s, double unix) -> Hours
    {
        Hours h{};
        const int64_t day = VanaDay(unix);
        const int hour    = static_cast<int>(VanaHour(unix));
        h.open            = OpenAt(s, day, hour);
        h.holiday         = Weekday(day) == s.holiday;
        // Shops change only on the hour: walk the coming hours (nine days covers any holiday).
        const double hourStart = std::floor(EarthSinceEpoch(unix) / kEarthPerVanaHour) * kEarthPerVanaHour;
        for (int k = 1; k <= 24 * 9; ++k)
        {
            const double t   = hourStart + k * kEarthPerVanaHour;
            const int64_t d2 = static_cast<int64_t>(std::floor(t / kEarthPerVanaDay));
            const int h2     = static_cast<int>(std::floor(std::fmod(t, kEarthPerVanaDay) / kEarthPerVanaHour));
            if (OpenAt(s, d2, h2) != h.open)
            {
                h.changeIn = t - EarthSinceEpoch(unix);
                break;
            }
        }
        return h;
    }

    // ---- ships -----------------------------------------------------------------------------------------------
    struct Sailing
    {
        bool boarding{false};
        double boardIn{0}, leaveIn{0}; // Earth seconds; boardIn is 0 while the door is open
    };
    inline auto NextSailing(const Route& r, double unix) -> Sailing
    {
        Sailing s{};
        if (r.every == 0)
            return s;
        const double into = EarthSinceEpoch(unix) - r.offset;
        double pos        = std::fmod(into, static_cast<double>(r.every));
        if (pos < 0)
            pos += r.every;
        if (pos < r.board)
        {
            s.boardIn = r.board - pos;
            s.leaveIn = r.leave - pos;
        }
        else if (pos < r.leave)
        {
            s.boarding = true;
            s.leaveIn  = r.leave - pos;
        }
        else
        {
            s.boardIn = r.every - pos + r.board;
            s.leaveIn = r.every - pos + r.leave;
        }
        return s;
    }

    // ---- calendar --------------------------------------------------------------------------------------------
    constexpr const char* kRseRaces[8]  = {"Hume (male)", "Hume (female)", "Elvaan (male)", "Elvaan (female)", "Tarutaru (male)", "Tarutaru (female)", "Mithra", "Galka"};
    constexpr const char* kRsePlaces[3] = {"Ordelle's Caves", "Gusgen Mines", "Maze of Shakhrami"};
    struct Rse
    {
        const char* race{""};
        const char* place{""};
        double startsIn{0}, endsIn{0};
    };
    inline auto RseAt(double unix, int weeksAhead = 0) -> Rse
    {
        const int64_t week = static_cast<int64_t>(std::floor(static_cast<double>(VanaDay(unix)) / 8.0)) + weeksAhead;
        Rse r{};
        r.race     = kRseRaces[((week % 8) + 8) % 8];
        r.place    = kRsePlaces[((week % 3) + 3) % 3];
        r.startsIn = UntilDay(unix, week * 8);
        r.endsIn   = UntilDay(unix, (week + 1) * 8);
        return r;
    }
    constexpr int kMoonCycle = 84;
    inline auto MoonDay(int64_t day) -> int { return static_cast<int>(((day + 886LL * 360 + 26) % kMoonCycle + kMoonCycle) % kMoonCycle); }
    // Percent shown in game: 100 at full (0), 0 at new (42).
    inline auto MoonPercent(int64_t day) -> int
    {
        const int m = MoonDay(day);
        return m >= 42 ? static_cast<int>(std::lround(100.0 * (m - 42) / 42.0)) : static_cast<int>(std::lround(100.0 * (1.0 - m / 42.0)));
    }
    // Earth seconds until the next day whose moon-cycle day is `target` (0 full, 42 new); 0 while it is that day.
    inline auto UntilMoon(double unix, int target) -> double
    {
        const int64_t day = VanaDay(unix);
        const int ahead   = ((target - MoonDay(day)) % kMoonCycle + kMoonCycle) % kMoonCycle;
        return ahead == 0 ? 0.0 : UntilDay(unix, day + ahead);
    }
    // Midnight JST is 15:00 UTC. The conquest tally is the one that starts a Monday in Japan (a Sunday 15:00 UTC).
    inline auto UntilJstMidnight(double unix) -> double
    {
        const double sinceJst = std::fmod(unix + 9.0 * 3600.0, 86400.0);
        return 86400.0 - (sinceJst < 0 ? sinceJst + 86400.0 : sinceJst);
    }
    inline auto UntilConquestTally(double unix) -> double
    {
        // Days since 1970-01-01 in JST; that day was a Thursday (4). Monday is 1.
        const double jst      = unix + 9.0 * 3600.0;
        const int64_t jstDay  = static_cast<int64_t>(std::floor(jst / 86400.0));
        const int weekday     = static_cast<int>(((jstDay + 4) % 7 + 7) % 7);
        const int daysToMonday = ((1 - weekday) % 7 + 7) % 7;
        const double next = static_cast<double>(jstDay + (daysToMonday == 0 ? 7 : daysToMonday)) * 86400.0 - 9.0 * 3600.0;
        return next - unix;
    }

    // ---- guild point turn-ins (api.phoenix-xi.com/api/v1/server/guild-patterns) ------------------------------
    constexpr int kCraftGuilds = 9; // site guild id 0 Fishing .. 8 Cooking (the game's craft skill order)
    constexpr const char* kCraftGuildNames[kCraftGuilds] = {"Fishing", "Woodworking", "Smithing", "Goldsmithing", "Clothcraft", "Leathercraft", "Bonecraft", "Alchemy", "Cooking"};
    constexpr const char* kRankNames[11] = {"Amateur", "Recruit", "Initiate", "Novice", "Apprentice", "Journeyman", "Craftsman", "Artisan", "Adept", "Veteran", "Expert"};
    struct TurnIn
    {
        int rank{0};
        uint16_t item{0};
        std::string name;
        int points{0}, maxPoints{0};
    };
    struct Patterns
    {
        int pattern{-1};
        std::vector<TurnIn> guild[kCraftGuilds];
        auto valid(void) const -> bool { return pattern >= 0; }
    };

    namespace json
    {
        // A small reader for the site's answer: objects, arrays, strings, numbers, true / false / null.
        struct Value
        {
            enum class Kind { Null, Bool, Number, String, Array, Object } kind{Kind::Null};
            double number{0};
            bool boolean{false};
            std::string text;
            std::vector<Value> items;
            std::vector<std::pair<std::string, Value>> fields;
            auto Get(const char* key) const -> const Value*
            {
                for (const auto& f : fields)
                    if (f.first == key)
                        return &f.second;
                return nullptr;
            }
            auto Num(const char* key, double def = 0) const -> double
            {
                const Value* v = Get(key);
                return v != nullptr && v->kind == Kind::Number ? v->number : def;
            }
            auto Str(const char* key) const -> std::string
            {
                const Value* v = Get(key);
                return v != nullptr && v->kind == Kind::String ? v->text : std::string();
            }
        };
        class Reader
        {
            const char* p_;
            const char* end_;
            int depth_{0};
            void Skip(void)
            {
                while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r'))
                    ++p_;
            }
            auto Literal(const char* word) -> bool
            {
                const size_t n = std::char_traits<char>::length(word);
                if (static_cast<size_t>(end_ - p_) < n || std::char_traits<char>::compare(p_, word, n) != 0)
                    return false;
                p_ += n;
                return true;
            }
            auto Hex4(unsigned* out) -> bool
            {
                if (end_ - p_ < 4)
                    return false;
                unsigned v = 0;
                for (int i = 0; i < 4; ++i, ++p_)
                {
                    const char c = *p_;
                    v <<= 4;
                    if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
                    else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
                    else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
                    else return false;
                }
                *out = v;
                return true;
            }
            static void Utf8(std::string& s, unsigned cp)
            {
                if (cp < 0x80) s += static_cast<char>(cp);
                else if (cp < 0x800) { s += static_cast<char>(0xC0 | (cp >> 6)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { s += static_cast<char>(0xE0 | (cp >> 12)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
                else { s += static_cast<char>(0xF0 | (cp >> 18)); s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
            }
            auto String(std::string& out) -> bool
            {
                if (p_ >= end_ || *p_ != '"')
                    return false;
                ++p_;
                while (p_ < end_ && *p_ != '"')
                {
                    if (*p_ != '\\')
                    {
                        out += *p_++;
                        continue;
                    }
                    if (++p_ >= end_)
                        return false;
                    const char e = *p_++;
                    switch (e)
                    {
                    case '"': case '\\': case '/': out += e; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u':
                    {
                        unsigned cp = 0;
                        if (!Hex4(&cp))
                            return false;
                        if (cp >= 0xD800 && cp < 0xDC00 && end_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u')
                        {
                            p_ += 2;
                            unsigned lo = 0;
                            if (!Hex4(&lo) || lo < 0xDC00 || lo >= 0xE000)
                                return false;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        Utf8(out, cp);
                        break;
                    }
                    default: return false;
                    }
                }
                if (p_ >= end_)
                    return false;
                ++p_;
                return true;
            }

        public:
            Reader(const char* s, size_t n) : p_(s), end_(s + n) {}
            auto Parse(Value& v) -> bool
            {
                if (++depth_ > 64)
                    return false;
                Skip();
                bool ok = false;
                if (p_ >= end_)
                    ok = false;
                else if (*p_ == '{')
                {
                    v.kind = Value::Kind::Object;
                    ++p_;
                    Skip();
                    if (p_ < end_ && *p_ == '}')
                    {
                        ++p_;
                        ok = true;
                    }
                    else
                        while (true)
                        {
                            Skip();
                            std::string key;
                            if (!String(key))
                                break;
                            Skip();
                            if (p_ >= end_ || *p_ != ':')
                                break;
                            ++p_;
                            Value child;
                            if (!Parse(child))
                                break;
                            v.fields.emplace_back(std::move(key), std::move(child));
                            Skip();
                            if (p_ < end_ && *p_ == ',') { ++p_; continue; }
                            if (p_ < end_ && *p_ == '}') { ++p_; ok = true; }
                            break;
                        }
                }
                else if (*p_ == '[')
                {
                    v.kind = Value::Kind::Array;
                    ++p_;
                    Skip();
                    if (p_ < end_ && *p_ == ']')
                    {
                        ++p_;
                        ok = true;
                    }
                    else
                        while (true)
                        {
                            Value child;
                            if (!Parse(child))
                                break;
                            v.items.push_back(std::move(child));
                            Skip();
                            if (p_ < end_ && *p_ == ',') { ++p_; continue; }
                            if (p_ < end_ && *p_ == ']') { ++p_; ok = true; }
                            break;
                        }
                }
                else if (*p_ == '"')
                {
                    v.kind = Value::Kind::String;
                    ok     = String(v.text);
                }
                else if (Literal("true")) { v.kind = Value::Kind::Bool; v.boolean = true; ok = true; }
                else if (Literal("false")) { v.kind = Value::Kind::Bool; ok = true; }
                else if (Literal("null")) { v.kind = Value::Kind::Null; ok = true; }
                else
                {
                    const char* start = p_;
                    if (p_ < end_ && (*p_ == '-' || *p_ == '+'))
                        ++p_;
                    while (p_ < end_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '.' || *p_ == 'e' || *p_ == 'E' || *p_ == '-' || *p_ == '+'))
                        ++p_;
                    if (p_ > start)
                    {
                        std::string num(start, p_);
                        char* stop = nullptr;
                        v.kind   = Value::Kind::Number;
                        v.number = std::strtod(num.c_str(), &stop);
                        ok       = stop != nullptr && *stop == '\0';
                    }
                }
                --depth_;
                return ok;
            }
            auto AtEnd(void) -> bool
            {
                Skip();
                return p_ == end_;
            }
        };
    } // namespace json

    // The site's answer. Unknown guild ids and malformed rows are skipped; anything unreadable gives an invalid Patterns.
    inline auto ReadPatterns(const std::string& text) -> Patterns
    {
        Patterns out{};
        json::Value root;
        json::Reader r(text.data(), text.size());
        if (!r.Parse(root) || !r.AtEnd() || root.kind != json::Value::Kind::Object)
            return out;
        const json::Value* d = root.Get("data");
        if (d == nullptr || d->kind != json::Value::Kind::Object)
            return out;
        const json::Value* guilds = d->Get("guilds");
        if (guilds == nullptr || guilds->kind != json::Value::Kind::Array)
            return out;
        for (const auto& g : guilds->items)
        {
            const int id = static_cast<int>(g.Num("guildId", -1));
            const json::Value* ranks = g.Get("ranks");
            if (id < 0 || id >= kCraftGuilds || ranks == nullptr || ranks->kind != json::Value::Kind::Array)
                continue;
            for (const auto& rk : ranks->items)
            {
                TurnIn t{};
                t.rank      = static_cast<int>(rk.Num("rank", -1));
                t.item      = static_cast<uint16_t>(rk.Num("itemId", 0));
                t.name      = rk.Str("itemName");
                t.points    = static_cast<int>(rk.Num("points", 0));
                t.maxPoints = static_cast<int>(rk.Num("maxPoints", 0));
                if (t.rank < 0 || t.rank > 10)
                    continue;
                out.guild[id].push_back(std::move(t));
            }
        }
        out.pattern = static_cast<int>(d->Num("pattern", 0));
        return out;
    }
    // The day in Japan (days since 1970-01-01 JST) an answer fetched at `unix` is for. The server picks the day's
    // pattern at midnight JST; an answer fetched in the first 15 minutes may still be yesterday's (site caching).
    inline auto JstDay(double unix) -> int64_t { return static_cast<int64_t>(std::floor((unix + 9.0 * 3600.0) / 86400.0)); }
    constexpr double kPatternSettle = 15.0 * 60.0;
    // force: a refresh the player asked for skips the 15-minute settle after JST midnight.
    inline auto PatternFetchDue(int64_t keptDay, double unix, bool force = false) -> bool
    {
        const double into = std::fmod(unix + 9.0 * 3600.0, 86400.0);
        return keptDay != JstDay(unix) && (force || into >= kPatternSettle);
    }
} // namespace farplaneui::worldinfo

#endif
