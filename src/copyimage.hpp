#pragma once

// Utsusemi's Copy Image: how many shadows a buff list shows, and the animation of that count (a shadow lost, new ones
// cast, the last one gone). Shared by your shadows and party members'. Tested by tools/test_copyimage.cpp.

#include <algorithm>

namespace farplaneui::copyimage
{
    // Copy Image status ids: 66 = 1 shadow, 444 = 2, 445 = 3, 446 = 4 or more.
    inline auto Shadows(int id) -> int
    {
        switch (id)
        {
        case 66: return 1;
        case 444: return 2;
        case 445: return 3;
        case 446: return 4;
        default: return 0;
        }
    }

    // The shadow count in a list of buff ids (0: no Copy Image).
    template <class It>
    inline auto Count(It first, It last) -> int
    {
        int n = 0;
        for (; first != last; ++first)
            n = std::max(n, Shadows(static_cast<int>(*first)));
        return n;
    }

    constexpr float kInTime = 0.25f; // new shadows fade in over this (seconds)
    constexpr float kNever  = 99.0f; // a timer that has long run out

    // One character's count over time. Step once a frame with the count shown.
    class Anim
    {
    public:
        void Step(int n, float dt)
        {
            if (n < prev_)
                lostIdx_ = n, lostT_ = 0.0f; // the slot at index n was just lost
            if (prev_ > 0 && n == 0)
                outT_ = 0.0f;                // all gone: fade and grow
            if (n > prev_)
                inT_ = 0.0f, outT_ = kNever; // recast: fade the new ones in
            prev_ = n;
            lostT_ += dt, outT_ += dt, inT_ += dt;
        }
        auto Shown(void) const -> int { return prev_; }
        // Something to draw: shadows up, or the last one still fading.
        auto Showing(float outTime) const -> bool { return prev_ > 0 || outT_ < outTime; }
        // The slot flashing as it is lost (-1: none), and that flash's strength (1 -> 0).
        auto LostIdx(float lostTime) const -> int { return lostT_ < lostTime ? lostIdx_ : -1; }
        auto LostA(float lostTime) const -> float { return 1.0f - std::min(1.0f, lostT_ / lostTime); }
        auto InA(void) const -> float { return std::min(1.0f, inT_ / kInTime); }
        auto InT(void) const -> float { return inT_; }
        // 0 -> 1 as the effect fades after the last shadow goes (0 while any are up).
        auto OutFade(float outTime) const -> float { return prev_ == 0 ? std::min(1.0f, outT_ / outTime) : 0.0f; }

    private:
        int prev_{0}, lostIdx_{-1};
        float lostT_{kNever}, outT_{kNever}, inT_{kNever};
    };
}
