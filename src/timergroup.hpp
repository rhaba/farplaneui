#pragma once

// Groups timer rows that share a name (the same song, spell or ability on several party members) into one row:
// the soonest one sets the bar (the buff that falls off first, the recast that is ready first), and the members
// are listed soonest first for the tooltip. Header only, no Ashita types (tools/test_timergroup.cpp).
//
// Buffs carry their age (seconds since they landed). A member whose buff landed more than kMissedAfter before that
// buff's newest cast missed the recast (out of range): they get a row of their own, named, so the refreshed row's bar
// is not held down by them. Recasts have no age and never split.

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace farplaneui::timergroup
{
    struct Entry
    {
        std::string name;   // what is grouped on: the spell / ability name
        std::string member; // who has it
        double left{0}, total{0};
        size_t index{0};    // caller's row, for the icon
        double age{-1};     // seconds since it landed; < 0 unknown (recasts)
    };
    inline constexpr double kMissedAfter = 30.0; // Pianissimo casts one member at a time, seconds apart: still one cast
    struct Member
    {
        std::string name;
        double left{0};
    };
    struct Group
    {
        std::string name;
        double left{0}, total{0}; // the soonest member's
        size_t index{0};          // the soonest member's row
        std::vector<Member> members; // soonest first
        bool missed{false};          // these members missed the newest cast of it
    };

    // Groups by exact name, in first-seen order; each group's members sorted by time left (then name).
    inline auto Build(const std::vector<Entry>& entries) -> std::vector<Group>
    {
        std::vector<Group> out;
        // The newest cast of each name (smallest known age).
        auto newest = [&](const std::string& name) {
            double best = -1;
            for (const auto& o : entries)
                if (o.name == name && o.age >= 0 && (best < 0 || o.age < best))
                    best = o.age;
            return best;
        };
        for (const auto& e : entries)
        {
            const double fresh = e.age >= 0 ? newest(e.name) : -1;
            const bool missed  = fresh >= 0 && e.age > fresh + kMissedAfter;
            auto it = std::find_if(out.begin(), out.end(), [&](const Group& g) { return g.name == e.name && g.missed == missed; });
            if (it == out.end())
            {
                out.push_back(Group{e.name, e.left, e.total, e.index, {}, missed});
                it = std::prev(out.end());
            }
            else if (e.left < it->left || (e.left == it->left && e.member < it->members.front().name))
            {
                it->left  = e.left;
                it->total = e.total;
                it->index = e.index;
            }
            it->members.push_back(Member{e.member, e.left});
            std::sort(it->members.begin(), it->members.end(),
                [](const Member& a, const Member& b) { return a.left == b.left ? a.name < b.name : a.left < b.left; });
        }
        return out;
    }

    // "1:35" (whole seconds, rounded up so a timer never reads 0:00 while it still runs); "ready" at 0 or less.
    inline auto Clock(double left) -> std::string
    {
        if (left <= 0.0)
            return "ready";
        const long s = static_cast<long>(left + 0.999);
        char b[24]{};
        std::snprintf(b, sizeof(b), "%ld:%02ld", s / 60, s % 60);
        return b;
    }

    // Row label: "Mage's Ballad x5" for a group, "Nain: Warcry" (or "Warcry") for one member. Members who missed the
    // newest cast are always named: "Mage's Ballad · Duck", "Mage's Ballad · Duck, Stig", "... · Duck, Stig +2".
    inline auto Label(const Group& g, bool memberName) -> std::string
    {
        if (g.missed)
        {
            std::string s = g.name + " \xC2\xB7 "; // U+00B7 middle dot
            for (size_t i = 0; i < g.members.size() && i < 2; ++i)
                s += (i == 0 ? "" : ", ") + g.members[i].name;
            if (g.members.size() > 2)
                s += " +" + std::to_string(g.members.size() - 2);
            return s;
        }
        if (g.members.size() > 1)
            return g.name + " \xC3\x97" + std::to_string(g.members.size()); // U+00D7 multiplication sign
        return memberName && !g.members.empty() ? g.members.front().name + ": " + g.name : g.name;
    }

    // Tooltip: the name, then one "Member  1:35" line per member, soonest first.
    inline auto Tooltip(const Group& g) -> std::string
    {
        std::string t = g.missed ? g.name + "\nMissed the last cast (out of range?)" : g.name;
        for (const auto& m : g.members)
            t += "\n" + m.name + "  " + Clock(m.left);
        return t;
    }
} // namespace farplaneui::timergroup
