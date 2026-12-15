/**
 * Farplane UI - the DPS meter's kill counter.
 *
 * A defeat arrives as battle message 0x029 with message 6, "${actor} defeats ${target}." (Windower res/action_messages.lua;
 * the loot and respawn trackers read the same message). The caller says whether the actor counts (you or your pet, or
 * also your party when that is on); this counts it once per target, as the same defeat can come twice.
 *
 * No Ashita here, so tools/test_killcount.cpp checks it headless.
 */
#pragma once

#include <cstdint>
#include <string>

namespace farplaneui::kills
{
    constexpr uint32_t kMsgDefeats = 6;
    constexpr uint32_t kMax        = 9999999; // what the field takes

    class Counter
    {
        uint32_t count_{0};
        uint32_t lastTarget_{0};
        double lastAt_{-1.0e9};

    public:
        static constexpr double kRepeatSeconds = 5.0; // the same target again within this is the same defeat

        auto Count(void) const -> uint32_t { return count_; }
        void Set(uint32_t n) { count_ = n > kMax ? kMax : n; }

        // One battle message. `ours`: the actor is you or your pet (or your party, when counted). True when it counted.
        auto OnMessage(uint32_t message, uint32_t target, bool ours, double now) -> bool
        {
            if (message != kMsgDefeats || !ours || target == 0)
                return false;
            if (target == lastTarget_ && now - lastAt_ < kRepeatSeconds)
                return false;
            lastTarget_ = target;
            lastAt_     = now;
            if (count_ < kMax)
                ++count_;
            return true;
        }
    };

    // The field's text: digits only (anything else is dropped), capped at kMax. Empty reads 0.
    inline auto Parse(const std::string& text) -> uint32_t
    {
        uint64_t n = 0;
        for (const char c : text)
            if (c >= '0' && c <= '9')
            {
                n = n * 10 + static_cast<uint64_t>(c - '0');
                if (n > kMax)
                    return kMax;
            }
        return static_cast<uint32_t>(n);
    }
} // namespace farplaneui::kills
