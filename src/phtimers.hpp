#pragma once

// Placeholder respawn timers for the Timers panel's Respawns group. A placeholder (or an NM with its own respawn)
// that dies near you starts a timer: waiting until respawnMin, then "window open" until respawnMax, then gone
// kExpireAfterMax seconds later. Kept per zone for the session. Header only, no Ashita types and no clock: every
// call takes the time (tools/test_phtimers.cpp).

#include "mobdb.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace farplaneui::phtimers
{
    // A timer stays listed this long after its window closes: the mob is up by then, or someone else took it.
    constexpr double kExpireAfterMax = 10.0 * 60.0;
    // Defeats of placeholders all around you add up over a long session; past this the oldest goes first.
    constexpr size_t kMaxTimers = 256;

    enum class State
    {
        Waiting, // before respawnMin
        Open,    // respawnMin <= now < respawnMax
        Overdue  // past respawnMax, until it expires
    };

    struct Timer
    {
        uint32_t zone{0}, serverId{0};
        std::string name;             // the mob that died (the placeholder)
        std::vector<std::string> nms; // what it can pop; empty for an NM's own timer
        double died{0};
        double respawnMin{0}, respawnMax{0}; // seconds after death
    };

    struct View
    {
        const Timer* timer{nullptr};
        State state{State::Waiting};
        double left{0};  // Waiting: to respawnMin. Open: to respawnMax. Overdue: 0.
        double total{0}; // the span `left` counts down in (for the bar)
    };

    // The NMs a placeholder's death can pop, once each, in the data's order. "Lottery lock" and "Inactive" links
    // (mobdb nmdata) do not pop anything from this kill, so they are left out.
    inline auto PoppableNms(const NmRecord& placeholder) -> std::vector<std::string>
    {
        std::vector<std::string> out;
        for (const auto& l : placeholder.links)
            if ((l.type == "Placeholder" || l.type == "Lottery") && std::find(out.begin(), out.end(), l.name) == out.end())
                out.push_back(l.name);
        return out;
    }

    // "Rock Lizard → Leaping Lizzy" (several NMs joined with " / "); just the name for an NM's own timer.
    inline auto Label(const Timer& t) -> std::string
    {
        std::string s = t.name;
        for (size_t i = 0; i < t.nms.size(); ++i)
            s += (i == 0 ? " \xE2\x86\x92 " : " / ") + t.nms[i]; // U+2192 rightwards arrow
        return s;
    }

    // "m:ss", or "h:mm:ss" from an hour; seconds rounded up so a running timer never reads 0:00.
    inline auto Clock(double seconds) -> std::string
    {
        const long s = seconds <= 0.0 ? 0 : static_cast<long>(seconds + 0.999);
        char b[32]{};
        if (s >= 3600)
            std::snprintf(b, sizeof(b), "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
        else
            std::snprintf(b, sizeof(b), "%ld:%02ld", s / 60, s % 60);
        return b;
    }

    // What the row says about its window: "respawns in 4:12", "window open, ends in 2:00", "window closed".
    inline auto Status(const View& v) -> std::string
    {
        switch (v.state)
        {
        case State::Waiting:
            return "respawns in " + Clock(v.left);
        case State::Open:
            return "window open, ends in " + Clock(v.left);
        default:
            return "window closed";
        }
    }

    class Tracker
    {
    public:
        // A defeat at `now`. Rejected (returns false) without a positive respawnMin: scripted spawns have no timer.
        // A respawnMax below respawnMin is treated as a fixed respawn. A second death of the same mob replaces
        // its timer.
        auto OnDefeat(uint32_t zone, uint32_t serverId, const std::string& name, const std::vector<std::string>& nmNames, double respawnMin,
            double respawnMax, double now) -> bool
        {
            if (!(respawnMin > 0.0) || serverId == 0)
                return false;
            Expire(now);
            Timer t{zone, serverId, name, nmNames, now, respawnMin, std::max(respawnMin, respawnMax)};
            const auto same = std::find_if(timers_.begin(), timers_.end(), [&](const Timer& o) { return o.zone == zone && o.serverId == serverId; });
            if (same != timers_.end())
            {
                *same = std::move(t);
                return true;
            }
            if (timers_.size() >= kMaxTimers)
                timers_.erase(std::min_element(timers_.begin(), timers_.end(), [](const Timer& a, const Timer& b) { return a.died < b.died; }));
            timers_.push_back(std::move(t));
            return true;
        }

        // The zone's live timers, soonest respawn first (then by name). The pointers last until the next change.
        auto Active(uint32_t zone, double now) const -> std::vector<View>
        {
            std::vector<View> out;
            for (const auto& t : timers_)
            {
                if (t.zone != zone || Expired(t, now))
                    continue;
                const double since = now - t.died;
                View v{&t};
                if (since < t.respawnMin)
                    v.state = State::Waiting, v.left = t.respawnMin - since, v.total = t.respawnMin;
                else if (since < t.respawnMax)
                    v.state = State::Open, v.left = t.respawnMax - since, v.total = t.respawnMax - t.respawnMin;
                else
                    v.state = State::Overdue, v.left = 0.0, v.total = kExpireAfterMax;
                out.push_back(v);
            }
            std::sort(out.begin(), out.end(), [](const View& a, const View& b) {
                const double ra = a.timer->died + a.timer->respawnMin, rb = b.timer->died + b.timer->respawnMin;
                return ra == rb ? a.timer->name < b.timer->name : ra < rb;
            });
            return out;
        }

        // Drops every timer past its window by more than kExpireAfterMax.
        void Expire(double now)
        {
            timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return Expired(t, now); }), timers_.end());
        }
        void Clear(void) { timers_.clear(); }
        auto Size(void) const -> size_t { return timers_.size(); }

    private:
        static auto Expired(const Timer& t, double now) -> bool { return now - t.died > t.respawnMax + kExpireAfterMax; }
        std::vector<Timer> timers_;
    };
} // namespace farplaneui::phtimers
