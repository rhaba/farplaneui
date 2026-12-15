// FarplaneUI - fishing fatigue bar: what to show, from the client's own fishing struct (pure, tested headless by
// tools/test_fishbar.cpp; the memory reads are in mod_fishbar.cpp).
//
// Found in FFXiMain.dll with Ghidra (our own analysis; see the comments in mod_fishbar.cpp for the evidence).
// When server packet 0x115 starts the fight, its handler allocates a 0x38-byte struct of int32 fields and keeps
// the pointer in a global; the fight update lowers `live` on a correct arrow, raises it on a wrong one, adds
// `regen` per tick and clamps it to 0..max. The game's gauge draws the smoothed `shown` value. The struct is
// freed (global back to 0) when the fight ends, you leave the fishing status, or you zone.
#pragma once

#include <cstddef>
#include <cstdint>

namespace farplaneui::fishbar
{
    // int32 fields of the struct, by index (byte offset = index * 4).
    enum Field : int
    {
        kMax       = 0,  // +0x00 starting stamina, the ceiling for live
        kLive      = 1,  // +0x04 live stamina; 0 means the fish is exhausted
        kShown     = 2,  // +0x08 the gauge's smoothed value
        kRegen     = 4,  // +0x10 per-tick regen (signed)
        kTimeLeft  = 8,  // +0x20 1/60 s left; counts down while fighting
        kWarned    = 9,  // +0x24 1 once the game posted "N seconds left"
        kFieldCount = 14 // 0x38 bytes
    };
    constexpr int32_t kTicksPerSecond = 60;
    constexpr int32_t kWarnTicks      = 0x1A4; // the game warns below 7 s

    struct View
    {
        bool valid{false};     // the numbers look like a real fight (else draw nothing)
        bool exhausted{false}; // live reached 0: reel it in
        bool warning{false};   // under the game's 7-second warning
        float live{0}, shown{0}; // 0..1 of max
        int32_t max{0}, liveRaw{0};
        double secondsLeft{0};
        bool gold{false};
    };

    // Raw fields -> what the bar shows. Anything out of range (a freed or wrong struct) gives valid = false.
    inline auto Interpret(const int32_t* f, size_t n, bool gold) -> View
    {
        View v{};
        if (f == nullptr || n < static_cast<size_t>(kFieldCount))
            return v;
        const int32_t max = f[kMax], live = f[kLive], shown = f[kShown], left = f[kTimeLeft];
        if (max <= 0 || max > 0xFFFF || live < 0 || live > max || shown < 0 || shown > max)
            return v;
        if (left < -kTicksPerSecond || left > 60 * 60 * kTicksPerSecond) // more than an hour: not a fishing fight
            return v;
        v.valid       = true;
        v.max         = max;
        v.liveRaw     = live;
        v.live        = static_cast<float>(live) / static_cast<float>(max);
        v.shown       = static_cast<float>(shown) / static_cast<float>(max);
        v.exhausted   = live == 0;
        v.secondsLeft = left > 0 ? static_cast<double>(left) / kTicksPerSecond : 0.0;
        v.warning     = left > 0 && left < kWarnTicks;
        v.gold        = gold;
        return v;
    }

    // The player's entity status while fishing (Phoenix data/enums/animation.yaml, commit 9785020): the old fishing
    // 38-43 (fish, caught, rod break, line break, monster, stop) and 50-53 (start, fight 1-3), and today's 56-62
    // (start, fish, caught, rod break, line break, monster, stop). The game folds its compass away for all of them.
    inline auto IsFishingStatus(uint32_t s) -> bool { return (s >= 38 && s <= 43) || (s >= 50 && s <= 53) || (s >= 56 && s <= 62); }

    // The compass fold: 0 open .. 1 folded, moving toward the target at a steady rate (kFoldSeconds end to end).
    constexpr float kFoldSeconds = 0.25f;
    inline auto StepFold(float fold, bool folded, float dt) -> float
    {
        const float step = dt > 0.0f ? dt / kFoldSeconds : 0.0f;
        const float next = folded ? fold + step : fold - step;
        return next < 0.0f ? 0.0f : next > 1.0f ? 1.0f : next;
    }
    // Ease in and out (smoothstep), so the fold starts and ends gently.
    inline auto Ease(float t) -> float
    {
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        return t * t * (3.0f - 2.0f * t);
    }

    // Both patterns must name the same global, or the client isn't the one this was found in.
    inline auto Agree(uintptr_t fromA, uintptr_t fromB) -> uintptr_t { return fromA != 0 && fromA == fromB ? fromA : 0; }
} // namespace farplaneui::fishbar
