// Headless test for src/phtimers.hpp (the Timers panel's Respawns group).
#include "phtimers.hpp"

#include <cstdio>
#include <string>

using namespace farplaneui;
using namespace farplaneui::phtimers;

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

    // South Gustaberg (zone 107) from assets/mobdb/107.dat: Rock Lizard (17215867) respawns in 300 s and can pop
    // Leaping Lizzy. Ornery Sheep (17215612) is a lottery PH for Carnero.
    constexpr uint32_t kGustaberg = 107, kKonschtat = 108;
    constexpr uint32_t kRockLizard = 17215867, kOrnerySheep = 17215612;
}

int main(void)
{
    // Start: a PH death shows a waiting timer counting to respawnMin.
    {
        Tracker tr;
        Check(tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {"Leaping Lizzy"}, 300, 300, 1000.0), "a PH with a 300 s respawn starts a timer");
        auto a = tr.Active(kGustaberg, 1000.0);
        Check(a.size() == 1, "one timer right after the death");
        Check(a.size() == 1 && a[0].state == State::Waiting && a[0].left == 300.0 && a[0].total == 300.0, "waiting, 5:00 left of 5:00");
        Check(a.size() == 1 && Label(*a[0].timer) == "Rock Lizard \xE2\x86\x92 Leaping Lizzy", "label: PH -> NM, got " + (a.empty() ? "" : Label(*a[0].timer)));
        a = tr.Active(kGustaberg, 1180.0);
        Check(a.size() == 1 && a[0].left == 120.0 && Status(a[0]) == "respawns in 2:00", "three minutes later: respawns in 2:00, got " + (a.empty() ? "" : Status(a[0])));
    }

    // Window open: from respawnMin until respawnMax, counting to respawnMax.
    {
        Tracker tr;
        tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {"Leaping Lizzy"}, 300, 420, 0.0);
        auto a = tr.Active(kGustaberg, 300.0);
        Check(a.size() == 1 && a[0].state == State::Open, "the window opens exactly at respawnMin");
        a = tr.Active(kGustaberg, 330.0);
        Check(a.size() == 1 && a[0].left == 90.0 && a[0].total == 120.0, "open: 1:30 left of a 2:00 window");
        Check(a.size() == 1 && Status(a[0]) == "window open, ends in 1:30", "status text while open, got " + (a.empty() ? "" : Status(a[0])));
        a = tr.Active(kGustaberg, 420.0);
        Check(a.size() == 1 && a[0].state == State::Overdue && Status(a[0]) == "window closed", "past respawnMax: window closed");
    }

    // Expiry: respawnMax + 10 minutes, then the timer is gone (from Active, and from storage on Expire).
    {
        Tracker tr;
        tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {}, 300, 300, 0.0);
        Check(tr.Active(kGustaberg, 300.0 + kExpireAfterMax).size() == 1, "still listed exactly 10 minutes after the window");
        Check(tr.Active(kGustaberg, 300.0 + kExpireAfterMax + 1.0).empty(), "gone a second after that");
        tr.Expire(300.0 + kExpireAfterMax + 1.0);
        Check(tr.Size() == 0, "Expire drops it from storage");
    }

    // Duplicate death replaces: the PH died again, so its timer restarts rather than doubling.
    {
        Tracker tr;
        tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {"Leaping Lizzy"}, 300, 300, 0.0);
        tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {"Leaping Lizzy"}, 300, 300, 350.0);
        auto a = tr.Active(kGustaberg, 400.0);
        Check(tr.Size() == 1 && a.size() == 1, "a second death of the same mob keeps one timer");
        Check(a.size() == 1 && a[0].state == State::Waiting && a[0].left == 250.0, "the second death restarts it (4:10 left)");
    }

    // Zone filter: only the current zone's timers are shown; the other zone's are kept for when you return.
    {
        Tracker tr;
        tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {}, 300, 300, 0.0);
        tr.OnDefeat(kKonschtat, 17219999, "Other PH", {}, 300, 300, 0.0);
        Check(tr.Active(kGustaberg, 10.0).size() == 1 && tr.Active(kGustaberg, 10.0)[0].timer->name == "Rock Lizard", "Gustaberg shows only its own");
        Check(tr.Active(kKonschtat, 10.0).size() == 1 && tr.Active(kKonschtat, 10.0)[0].timer->name == "Other PH", "Konschtat shows only its own");
        Check(tr.Active(999, 10.0).empty(), "a third zone shows nothing");
        Check(tr.Size() == 2, "both kept in memory");
    }

    // Sort: soonest respawn first; an open window (respawned earliest) comes before one still waiting; ties by name.
    {
        Tracker tr;
        tr.OnDefeat(kGustaberg, 1, "Late", {}, 900, 900, 0.0);    // respawn at 900
        tr.OnDefeat(kGustaberg, 2, "Open", {}, 60, 1200, 0.0);    // respawn at 60, open at t=100
        tr.OnDefeat(kGustaberg, 3, "Bravo", {}, 300, 300, 100.0); // respawn at 400
        tr.OnDefeat(kGustaberg, 4, "Alpha", {}, 350, 350, 50.0);  // respawn at 400, ties with Bravo
        const auto a = tr.Active(kGustaberg, 100.0);
        std::string order;
        for (const auto& v : a)
            order += (order.empty() ? "" : ",") + v.timer->name;
        Check(order == "Open,Alpha,Bravo,Late", "soonest first, ties by name: got " + order);
        Check(!a.empty() && a[0].state == State::Open, "the first row is the open window");
    }

    // Rejected input: scripted spawns (no respawn) and a zero server id never start a timer.
    {
        Tracker tr;
        Check(!tr.OnDefeat(kGustaberg, 28, "Leaping Lizzy", {}, 0, 0, 0.0), "respawn 0 (spawned by a script) starts nothing");
        Check(!tr.OnDefeat(kGustaberg, 0, "Nobody", {}, 300, 300, 0.0), "server id 0 starts nothing");
        Check(tr.OnDefeat(kGustaberg, kRockLizard, "Rock Lizard", {}, 300, 100, 0.0) && tr.Active(kGustaberg, 0.0)[0].timer->respawnMax == 300.0,
            "a max below min is read as a fixed respawn");
        tr.Clear();
        Check(tr.Size() == 0, "Clear empties every zone");
    }

    // The storage cap: the oldest death goes first.
    {
        Tracker tr;
        for (uint32_t i = 1; i <= kMaxTimers + 5; ++i)
            tr.OnDefeat(kGustaberg, i, "PH", {}, 3600, 3600, static_cast<double>(i));
        Check(tr.Size() == kMaxTimers, "never more than kMaxTimers stored");
        const auto a = tr.Active(kGustaberg, 300.0);
        Check(!a.empty() && a[0].timer->serverId == 6, "the five oldest were dropped (first left is id 6)");
    }

    // PoppableNms: Placeholder and Lottery links, each NM once; locks and inactive links pop nothing.
    {
        NmRecord rock;
        rock.name  = "Rock Lizard";
        NmLink a, b, c, d;
        a.name = "Leaping Lizzy", a.type = "Placeholder";
        b.name = "Leaping Lizzy", b.type = "Placeholder"; // the data lists one link per NM spawn point
        c.name = "Carnero", c.type = "Lottery";
        d.name = "Locked One", d.type = "Lottery lock";
        rock.links = {a, b, c, d};
        const auto nms = PoppableNms(rock);
        Check(nms.size() == 2 && nms[0] == "Leaping Lizzy" && nms[1] == "Carnero", "two NMs, once each, in order");
        Timer t{kGustaberg, kOrnerySheep, "Ornery Sheep", nms, 0, 60, 60};
        Check(Label(t) == "Ornery Sheep \xE2\x86\x92 Leaping Lizzy / Carnero", "several NMs joined with ' / ', got " + Label(t));
        Timer nm{kGustaberg, 5, "Some NM", {}, 0, 3600, 3600};
        Check(Label(nm) == "Some NM", "an NM's own timer is just its name");
    }

    // Clock.
    Check(Clock(0.2) == "0:01" && Clock(0.0) == "0:00", "a running timer never reads 0:00");
    Check(Clock(3600.0) == "1:00:00" && Clock(75900.0) == "21:05:00", "hours (a 21-hour HNM window), got " + Clock(75900.0));

    std::printf("phtimers: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
