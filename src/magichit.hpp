// FarplaneUI - magic land chance against a mob's elemental resistance, relative to a neutral mob. Header only, no
// Ashita types (tools/test_magichit.cpp).
//
// Phoenix (phoenixffxi/Phoenix, GPL-3.0) scripts/combat/basic/magic_hit_rate.lua, read and re-written here:
//   - a mob's resistance rank per element is clamped to -3..11 (calculateTargetResistanceRank, line 36);
//   - magic evasion = floor((MEVA + elemental MEVA) * resistRankMultiplier[rank]) (lines 418-455);
//   - hit = macc - meva + 25, halved (floored) below 0, then -4 per level the mob is above you in a
//     level-corrected zone, then clamp((50 + hit) / 100, 5%, 95%) (calculateMagicHitRate, lines 460-483);
//   - rank 10 skips the sum and keeps the 5% floor (lines 569-572); rank 11 auto-resists: a nuke always lands at a
//     quarter, a status effect never lands (lines 560-567).
// Your side (skill, gear, buffs, stats, merits, weather) is unknown here, so the baseline is a caster whose magic
// accuracy equals a neutral mob's magic evasion: 75% against a rank 0 mob, before level correction.

#pragma once

#include <algorithm>
#include <cmath>

namespace farplaneui::magichit
{
    constexpr int kMinRank = -3;
    constexpr int kMaxRank = 11;
    constexpr int kFloorRank = 10;      // from here the hit rate is the 5% floor
    constexpr int kAutoResistRank = 11; // nukes always a quarter, status effects never land
    constexpr int kMinPercent = 5, kMaxPercent = 95;
    constexpr int kPercentPerLevel = 4; // per level the mob is above you, in a level-corrected zone

    // resistRankMultiplier, magic_hit_rate.lua lines 418-436 (rank -3 first). Doubles, as Lua's numbers are.
    constexpr double kRankMultiplier[kMaxRank - kMinRank + 1] = {
        0.95, 0.96019, 0.98, 1, 1.023, 1.049, 1.0905, 1.126, 1.2075, 1.3475, 1.70065, 2.141, 2.2, 2.275, 2.35};

    inline auto ClampRank(int rank) -> int { return std::clamp(rank, kMinRank, kMaxRank); }

    inline auto RankMultiplier(int rank) -> double { return kRankMultiplier[ClampRank(rank) - kMinRank]; }

    // calculateTargetMagicEvasion for an element: base and elemental magic evasion, scaled by the rank.
    inline auto MagicEvasion(int meva, int elementalMeva, int rank) -> int
    {
        return static_cast<int>(std::floor(static_cast<double>(meva + elementalMeva) * RankMultiplier(rank)));
    }

    // calculateMagicHitRate, in whole percent. levelsAbove = mob level - your level (a lower mob is no bonus).
    inline auto HitPercent(int macc, int meva, int levelsAbove, bool levelCorrected) -> int
    {
        int hit = macc - meva + 25;
        if (hit < 0)
            hit = static_cast<int>(std::floor(static_cast<double>(hit) / 2.0)); // math.floor: -5 / 2 is -3
        if (levelCorrected)
            hit -= std::clamp(levelsAbove, 0, 100) * kPercentPerLevel;
        return std::clamp(50 + hit, kMinPercent, kMaxPercent);
    }

    struct LandChance
    {
        int neutral{0};         // percent against the same mob at rank 0 with no elemental magic evasion
        int ranked{0};          // percent against this element's rank (0 when it auto-resists)
        bool autoResist{false}; // rank 11
        auto Shift(void) const -> int { return ranked - neutral; }
    };

    // Land chance for one element against a mob whose natural magic evasion is `meva`, the caster's accuracy set to
    // that same `meva` (the neutral baseline). elementalMeva is the mob's extra magic evasion for this element.
    inline auto VersusNeutral(int rank, int meva, int elementalMeva, int levelsAbove, bool levelCorrected) -> LandChance
    {
        LandChance c;
        c.neutral = HitPercent(meva, meva, levelsAbove, levelCorrected);
        rank      = ClampRank(rank);
        if (rank >= kAutoResistRank)
            c.autoResist = true, c.ranked = 0;
        else if (rank >= kFloorRank)
            c.ranked = kMinPercent;
        else
            c.ranked = HitPercent(meva, MagicEvasion(meva, elementalMeva, rank), levelsAbove, levelCorrected);
        return c;
    }
} // namespace farplaneui::magichit
