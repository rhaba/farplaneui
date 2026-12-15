// Headless test for src/timergroup.hpp (the Timers panel's "group by name").
#include "timergroup.hpp"

#include <cstdio>
#include <string>

using namespace farplaneui::timergroup;

namespace
{
    int failures = 0, checks = 0;
    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::printf("FAIL: %s\n", what.c_str());
        }
    }
}

int main(void)
{
    // The screenshot of 2026-12-05: five Mage's Ballads at 1:35, five Army's Paeon IV at 1:22.
    std::vector<Entry> songs;
    const char* who[] = {"Teshlor", "Nain", "Eriwyn", "Duck", "Retainer"};
    size_t i = 0;
    for (const char* w : who)
        songs.push_back({"Mage's Ballad", w, 95.0, 120.0, i++});
    for (const char* w : who)
        songs.push_back({"Army's Paeon IV", w, 82.0, 120.0, i++});
    auto g = Build(songs);
    Check(g.size() == 2, "ten song rows become two groups");
    Check(g.size() == 2 && g[0].members.size() == 5 && g[1].members.size() == 5, "five members each");
    Check(g.size() == 2 && Label(g[0], true) == "Mage's Ballad \xC3\x97" "5", "label: name and count");
    Check(g.size() == 2 && g[1].left == 82.0, "the group keeps its time");

    // Recasts with different times: the soonest sets the bar, the tooltip lists everyone soonest first.
    std::vector<Entry> recasts = {{"Warcry", "Nain", 157.0, 300.0, 0}, {"Warcry", "Duck", 116.0, 300.0, 1}, {"Berserk", "Duck", 96.0, 300.0, 2},
        {"Berserk", "Nain", 84.0, 300.0, 3}, {"Divine Seal", "Eriwyn", 480.0, 600.0, 4}};
    g = Build(recasts);
    Check(g.size() == 3, "three abilities");
    Check(g.size() == 3 && g[0].name == "Warcry" && g[0].left == 116.0 && g[0].index == 1, "Warcry: Duck's 1:56 is the soonest (row 1)");
    Check(g.size() == 3 && g[1].left == 84.0 && g[1].index == 3, "Berserk: Nain's 1:24 is the soonest (row 3)");
    Check(g.size() == 3 && Tooltip(g[0]) == "Warcry\nDuck  1:56\nNain  2:37", "tooltip soonest first: " + (g.size() == 3 ? Tooltip(g[0]) : ""));
    Check(g.size() == 3 && Label(g[2], true) == "Eriwyn: Divine Seal", "a single member keeps \"Name: Ability\"");
    Check(g.size() == 3 && Label(g[2], false) == "Divine Seal", "member names off: just the ability");

    // Clock.
    Check(Clock(0.0) == "ready" && Clock(-3.0) == "ready", "0 and below read ready");
    Check(Clock(0.2) == "0:01", "a running timer never reads 0:00");
    Check(Clock(95.0) == "1:35" && Clock(600.0) == "10:00", "mm:ss");

    // Ties: same time, the alphabetically first member sets the row.
    g = Build({{"Haste", "Zed", 60.0, 180.0, 0}, {"Haste", "Amy", 60.0, 180.0, 1}});
    Check(g.size() == 1 && g[0].index == 1 && g[0].members.front().name == "Amy", "ties go to the first name");
    Check(Build({}).empty(), "nothing in, nothing out");

    // A recast that missed someone (out of range): they get their own named row; the refreshed row keeps its 2:00.
    g = Build({{"Mage's Ballad II", "You", 120.0, 120.0, 0, 0.5}, {"Mage's Ballad II", "Stig", 120.0, 120.0, 1, 0.5},
        {"Mage's Ballad II", "Duck", 6.0, 120.0, 2, 114.0}, {"Mage's Ballad II", "Nain", 119.0, 120.0, 3, 1.5}});
    Check(g.size() == 2, "missed member splits off");
    Check(g.size() == 2 && !g[0].missed && g[0].members.size() == 3 && g[0].left == 119.0, "refreshed row: three members, its own soonest");
    Check(g.size() == 2 && g[1].missed && g[1].members.size() == 1 && g[1].left == 6.0 && g[1].index == 2, "missed row: Duck's 0:06");
    Check(g.size() == 2 && Label(g[1], false) == "Mage's Ballad II \xC2\xB7 Duck", "missed row names them even with member names off: " +
                                                                                       (g.size() == 2 ? Label(g[1], false) : ""));
    Check(g.size() == 2 && Tooltip(g[1]) == "Mage's Ballad II\nMissed the last cast (out of range?)\nDuck  0:06", "missed tooltip");
    // Pianissimo, one member at a time a few seconds apart: still one cast.
    g = Build({{"Haste", "A", 170.0, 180.0, 0, 10.0}, {"Haste", "B", 175.0, 180.0, 1, 5.0}, {"Haste", "C", 180.0, 180.0, 2, 0.0}});
    Check(g.size() == 1 && !g[0].missed, "casts within 30 s stay together");
    // Three missed: two named, then +1.
    g = Build({{"March", "New", 120.0, 120.0, 0, 0.0}, {"March", "Aa", 5.0, 120.0, 1, 115.0}, {"March", "Bb", 6.0, 120.0, 2, 114.0},
        {"March", "Cc", 7.0, 120.0, 3, 113.0}});
    Check(g.size() == 2 && Label(g[1], true) == "March \xC2\xB7 Aa, Bb +1", "missed label: two names then +n");
    // No age (recasts): never split.
    g = Build({{"Warcry", "A", 10.0, 300.0, 0}, {"Warcry", "B", 290.0, 300.0, 1}});
    Check(g.size() == 1, "recasts never split");

    std::printf("timergroup: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
