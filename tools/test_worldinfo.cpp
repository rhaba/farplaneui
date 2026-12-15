// Headless checks for src/worldinfo.hpp: weather calendars against Phoenix's zone_weather.sql, guild hours,
// ship timetables, RSE, moon and the JST clocks, and the guild turn-in reader.
#include "worldinfo.hpp"

#include <cstdio>
#include <cstring>

using namespace farplaneui::worldinfo;

static int g_fail = 0;
#define CHECK(cond, ...)                                                                                 \
    do                                                                                                   \
    {                                                                                                    \
        if (!(cond))                                                                                     \
        {                                                                                                \
            ++g_fail;                                                                                    \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);                                             \
            std::printf(__VA_ARGS__);                                                                    \
            std::printf("\n");                                                                           \
        }                                                                                                \
    } while (0)

struct Case
{
    int zone, day, normal, common, rare;
};
// Decoded straight from sql/zone_weather.sql (each day reads the last entry at or before it).
static const Case kCases[] = {
    {165, 153, 12, 2, 2},
    {165, 352, 12, 2, 2},
    {165, 1776, 12, 2, 2},
    {165, 1712, 12, 2, 2},
    {165, 286, 12, 12, 12},
    {165, 0, 12, 18, 18},
    {165, 2159, 12, 12, 12},
    {77, 985, 16, 16, 16},
    {77, 371, 16, 16, 16},
    {77, 1738, 16, 16, 16},
    {77, 242, 16, 16, 16},
    {77, 507, 16, 16, 16},
    {77, 0, 16, 16, 16},
    {77, 2159, 16, 16, 16},
    {202, 914, 15, 15, 15},
    {202, 253, 15, 15, 15},
    {202, 1624, 15, 15, 15},
    {202, 203, 15, 15, 15},
    {202, 905, 15, 15, 15},
    {202, 0, 15, 15, 15},
    {202, 2159, 15, 15, 15},
    {24, 190, 2, 14, 14},
    {24, 545, 2, 14, 14},
    {24, 1186, 2, 14, 14},
    {24, 1716, 2, 1, 1},
    {24, 590, 2, 14, 14},
    {24, 0, 2, 14, 14},
    {24, 2159, 2, 2, 2},
    {37, 482, 17, 17, 17},
    {37, 1263, 17, 17, 17},
    {37, 740, 17, 17, 17},
    {37, 422, 17, 17, 17},
    {37, 769, 17, 17, 17},
    {37, 0, 17, 17, 17},
    {37, 2159, 17, 17, 17},
    {274, 1525, 1, 1, 1},
    {274, 399, 1, 1, 1},
    {274, 257, 1, 1, 1},
    {274, 244, 1, 1, 1},
    {274, 843, 1, 1, 1},
    {274, 0, 1, 1, 1},
    {274, 2159, 1, 1, 1},
    {48, 2033, 2, 1, 1},
    {48, 1751, 1, 2, 2},
    {48, 1286, 2, 1, 1},
    {48, 1907, 2, 2, 2},
    {48, 1856, 2, 1, 1},
    {48, 0, 2, 1, 1},
    {48, 2159, 2, 1, 1},
    {187, 1481, 19, 19, 19},
    {187, 1227, 19, 19, 19},
    {187, 1017, 19, 19, 19},
    {187, 736, 19, 19, 19},
    {187, 999, 19, 19, 19},
    {187, 0, 19, 19, 19},
    {187, 2159, 19, 19, 19},
    {298, 335, 19, 19, 19},
    {298, 1229, 19, 19, 19},
    {298, 2151, 19, 19, 19},
    {298, 2027, 19, 19, 19},
    {298, 1406, 19, 19, 19},
    {298, 0, 19, 19, 19},
    {298, 2159, 19, 19, 19},
    {29, 1838, 1, 1, 1},
    {29, 1179, 1, 10, 11},
    {29, 299, 1, 1, 1},
    {29, 483, 1, 1, 1},
    {29, 2096, 1, 2, 2},
    {29, 0, 1, 1, 1},
    {29, 2159, 1, 1, 1},
    {259, 1712, 1, 1, 1},
    {259, 675, 1, 1, 1},
    {259, 1401, 1, 1, 1},
    {259, 622, 1, 1, 1},
    {259, 2002, 1, 1, 1},
    {259, 0, 1, 1, 1},
    {259, 2159, 1, 1, 1},
    {109, 1727, 2, 6, 6},
    {109, 160, 6, 2, 2},
    {109, 317, 6, 1, 1},
    {109, 1285, 6, 14, 14},
    {109, 1393, 6, 14, 14},
    {109, 0, 6, 14, 14},
    {109, 2159, 6, 6, 6},
    {0, 1434, 1, 1, 1},
    {0, 2034, 1, 1, 1},
    {0, 1868, 1, 1, 1},
    {0, 281, 1, 1, 1},
    {0, 383, 1, 1, 1},
    {0, 0, 1, 1, 1},
    {0, 2159, 1, 1, 1},
    {230, 1105, 1, 2, 2},
    {230, 1941, 2, 1, 1},
    {230, 266, 1, 2, 2},
    {230, 248, 1, 2, 2},
    {230, 1268, 1, 2, 2},
    {230, 0, 1, 2, 2},
    {230, 2159, 2, 1, 1},
    {100, 1825, 2, 1, 1},
    {100, 1165, 2, 1, 1},
    {100, 1580, 1, 2, 2},
    {100, 1421, 2, 1, 1},
    {100, 92, 2, 1, 1},
    {100, 0, 1, 2, 2},
    {100, 2159, 2, 1, 1},
};

int main()
{
    // ---- weather calendars
    for (const Case& c : kCases)
    {
        Odds o{};
        const int64_t day = 2160LL * 523 + c.day; // the calendar repeats every 2160 days
        CHECK(OddsFor(static_cast<uint16_t>(c.zone), day, &o), "zone %d has a calendar", c.zone);
        CHECK(o.normal == c.normal && o.common == c.common && o.rare == c.rare, "zone %d day %d: %d/%d/%d, want %d/%d/%d", c.zone, c.day,
            o.normal, o.common, o.rare, c.normal, c.common, c.rare);
    }
    CHECK(!OddsFor(65000, 0, nullptr), "unknown zone has no calendar");
    {
        const auto ch = Chances(Odds{1, 1, 2});
        CHECK(ch.size() == 2 && ch[0].weather == 1 && ch[0].percent == 85 && ch[1].weather == 2 && ch[1].percent == 15, "merged chances");
        const auto all = Chances(Odds{5, 4, 4});
        CHECK(all.size() == 2 && all[0].weather == 5 && all[0].percent == 50 && all[1].percent == 50, "tie keeps normal first");
    }
    CHECK(WeatherElement(5) == 0 && WeatherElement(13) == 1 && WeatherElement(11) == 2 && WeatherElement(9) == 3 && WeatherElement(15) == 4 &&
              WeatherElement(7) == 5 && WeatherElement(17) == 6 && WeatherElement(19) == 7 && WeatherElement(2) == -1,
        "weather elements");
    {
        int total = 0;
        for (int e = 0; e < kElements; ++e)
            for (const auto& z : ZonesRolling(e, 123456))
            {
                ++total;
                CHECK(z.percent > 0 && z.percent <= 100, "roll percent %d", z.percent);
                for (const auto& w : z.weathers)
                    CHECK(WeatherElement(w.weather) == e, "zone %d lists a weather of another element", z.zone);
            }
        CHECK(total > 0, "some zone rolls some element");
    }

    // ---- time
    CHECK(VanaDay(static_cast<double>(kVanaEpoch)) == 0 && Weekday(0) == 0, "epoch is day 0, a Firesday");
    CHECK(VanaDay(kVanaEpoch + 3455.9) == 0 && VanaDay(kVanaEpoch + 3456.0) == 1, "a day is 3456 s");
    CHECK(static_cast<int>(VanaHour(kVanaEpoch + 144.0 * 7 + 1)) == 7, "hour 7");
    CHECK(Span(3723) == "1:02:03" && Span(65) == "1:05" && Span(-5) == "0:00", "span text");
    CHECK(Span(6 * 86400 + 19 * 3600 + 55 * 60 + 30) == "6d 19:55" && Span(86399) == "23:59:59" && Span(86400) == "1d 0:00", "span over a day");

    // ---- guild hours: Maymunah, Alchemy, 8-23, Lightsday holiday (6)
    {
        const GuildShop* m = nullptr;
        for (size_t i = 0; i < data::kGuildShopCount; ++i)
            if (std::strcmp(data::kGuildShops[i].npc, "Maymunah") == 0)
                m = &data::kGuildShops[i];
        CHECK(m != nullptr && m->opens == 8 && m->closes == 23 && m->holiday == 6, "Maymunah's hours");
        if (m != nullptr)
        {
            const double firesday = static_cast<double>(kVanaEpoch) + 3456.0 * 8 * 1000; // a Firesday, 0:00
            Hours h = GuildAt(*m, firesday + 144.0 * 7 + 10);
            CHECK(!h.open && !h.holiday && std::fabs(h.changeIn - 134.0) < 0.01, "closed at 7:04, opens in 134 s (%.1f)", h.changeIn);
            h = GuildAt(*m, firesday + 144.0 * 22.5);
            CHECK(h.open && std::fabs(h.changeIn - 72.0) < 0.01, "open at 22:30, closes in 72 s (%.1f)", h.changeIn);
            const double lightsday = firesday + 3456.0 * 6;
            h = GuildAt(*m, lightsday + 144.0 * 12);
            CHECK(!h.open && h.holiday, "shut on its holiday");
            // From Lightsday noon it opens on Darksday at 8:00: 12 + 8 Vana'diel hours.
            CHECK(std::fabs(h.changeIn - 144.0 * 20) < 0.01, "reopens Darksday 8:00 (%.1f)", h.changeIn);
        }
    }

    // ---- ships: Bastok to Jeuno, every 864, offset 2, door 29..176
    {
        const Route* r = nullptr;
        for (size_t i = 0; i < data::kRouteCount; ++i)
            if (std::strcmp(data::kRoutes[i].name, "Bastok to Jeuno") == 0)
                r = &data::kRoutes[i];
        CHECK(r != nullptr && r->every == 864 && r->offset == 2 && r->board == 29 && r->leave == 176, "Bastok to Jeuno timetable");
        if (r != nullptr)
        {
            const double cycle = static_cast<double>(kVanaEpoch) + 864.0 * 5000 + 2; // a cycle start
            Sailing s = NextSailing(*r, cycle + 10);
            CHECK(!s.boarding && std::fabs(s.boardIn - 19) < 0.01 && std::fabs(s.leaveIn - 166) < 0.01, "before boarding");
            s = NextSailing(*r, cycle + 100);
            CHECK(s.boarding && std::fabs(s.leaveIn - 76) < 0.01, "boarding");
            s = NextSailing(*r, cycle + 500);
            CHECK(!s.boarding && std::fabs(s.boardIn - (864 - 500 + 29)) < 0.01, "after it left");
        }
        CHECK(data::kRouteCount == 22, "22 passenger routes (%d)", static_cast<int>(data::kRouteCount));
    }

    // ---- RSE, moon, JST clocks
    {
        const double week0 = static_cast<double>(kVanaEpoch) + 1.0;
        Rse r = RseAt(week0);
        CHECK(std::strcmp(r.race, "Hume (male)") == 0 && std::strcmp(r.place, "Ordelle's Caves") == 0, "week 0: Hume male, Ordelle's");
        CHECK(std::fabs(r.endsIn - (3456.0 * 8 - 1)) < 0.01, "week ends after 8 days");
        r = RseAt(week0, 7);
        CHECK(std::strcmp(r.race, "Galka") == 0 && std::strcmp(r.place, "Gusgen Mines") == 0, "week 7: Galka, Gusgen");
        CHECK(MoonDay(0) == 38, "day 0 is moon day 38");
        CHECK(MoonPercent(46) == 100 && MoonPercent(4) == 0, "full and new");
        const double day46 = static_cast<double>(kVanaEpoch) + 3456.0 * 46;
        CHECK(UntilMoon(day46 + 5, 0) == 0.0, "full moon today");
        CHECK(std::fabs(UntilMoon(day46 + 5, 42) - (3456.0 * 42 - 5)) < 0.01, "new moon in 42 days");
        // 2026-12-06 12:00 UTC is 21:00 JST on a Sunday: midnight JST (Monday) is 3 h away, and it is the tally.
        const double t = 1796558400.0;
        CHECK(std::fabs(UntilJstMidnight(t) - 3 * 3600.0) < 0.01, "daily reset in 3 h (%.0f)", UntilJstMidnight(t));
        CHECK(std::fabs(UntilConquestTally(t) - 3 * 3600.0) < 0.01, "tally in 3 h (%.0f)", UntilConquestTally(t));
        CHECK(std::fabs(UntilConquestTally(t + 4 * 3600.0) - (7 * 86400.0 - 3600.0)) < 0.01, "then a week later");
        CHECK(JstDay(t) == JstDay(t + 2 * 3600.0) && JstDay(t) + 1 == JstDay(t + 4 * 3600.0), "JST day turns at 15:00 UTC");
        CHECK(!PatternFetchDue(JstDay(t), t) && PatternFetchDue(JstDay(t) - 1, t), "fetch once per JST day");
        CHECK(!PatternFetchDue(JstDay(t), t + 3 * 3600.0 + 60) && PatternFetchDue(JstDay(t), t + 3 * 3600.0 + 16 * 60), "waits 15 min past midnight");
    CHECK(PatternFetchDue(JstDay(t), t + 3 * 3600.0 + 60, true) && !PatternFetchDue(JstDay(t + 3 * 3600.0 + 60), t + 3 * 3600.0 + 60, true), "refresh skips the settle, not a day already kept");
    }

    // ---- turn-in reader
    {
        const std::string text = R"({"data":{"pattern":7,"guilds":[{"guildId":7,"pointsName":"guild_alchemy","ranks":[)"
                                 R"({"rank":0,"rankName":"Amateur","itemId":4150,"itemName":"Water Tank","itemIconUrl":"x","points":210,"maxPoints":2160},)"
                                 R"({"rank":2,"rankName":"Initiate","itemId":16900,"itemName":"Mokuto","points":894,"maxPoints":4320},)"
                                 R"({"rank":2,"rankName":"Initiate","itemId":16901,"itemName":"Mokuto +1","points":902,"maxPoints":4320}]},)"
                                 R"({"guildId":42,"ranks":[]}]}})";
        const Patterns p = ReadPatterns(text);
        CHECK(p.valid() && p.pattern == 7, "pattern read");
        CHECK(p.guild[7].size() == 3 && p.guild[7][0].name == "Water Tank" && p.guild[7][0].points == 210 && p.guild[7][2].name == "Mokuto +1",
            "alchemy rows");
        CHECK(p.guild[0].empty(), "other guilds empty");
        CHECK(!ReadPatterns("{\"data\":").valid() && !ReadPatterns("<html>").valid() && !ReadPatterns("").valid(), "bad answers rejected");
        CHECK(ReadPatterns(R"({"data":{"pattern":1,"guilds":[{"guildId":0,"ranks":[{"rank":0,"itemName":"Été","points":1}]}]}})").guild[0][0].name ==
                  "\xC3\x89t\xC3\xA9",
            "unicode escapes");
    }

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
