// Headless test for src/magichit.hpp (land chance against a mob's resistance rank) and src/mobresist.cpp (the
// resistance data the target bar reads). Expected values are worked by hand from Phoenix's
// scripts/combat/basic/magic_hit_rate.lua; each check's comment shows the arithmetic.
#include "magichit.hpp"
#include "mobresist.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

using namespace farplaneui;
using namespace farplaneui::magichit;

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
    void Expect(int got, int want, const std::string& what)
    {
        Check(got == want, what + ": expected " + std::to_string(want) + ", got " + std::to_string(got));
    }

    // A level 75 mob: natural magic evasion is the rank C cap at 75, 225 (data/skills.yaml).
    constexpr int kMeva75 = 225;

    void RankMath(void)
    {
        // floor(MEVA * resistRankMultiplier[rank])
        Expect(MagicEvasion(kMeva75, 0, 0), 225, "rank 0 leaves magic evasion alone");
        Expect(MagicEvasion(kMeva75, 0, -3), 213, "rank -3: floor(225 * 0.95 = 213.75)");
        Expect(MagicEvasion(kMeva75, 0, 3), 245, "rank 3: floor(225 * 1.0905 = 245.3625)");
        Expect(MagicEvasion(kMeva75, 0, 5), 271, "rank 5: floor(225 * 1.2075 = 271.6875)");
        Expect(MagicEvasion(kMeva75, 0, 7), 382, "rank 7: floor(225 * 1.70065 = 382.64625)");
        Expect(MagicEvasion(1000, 0, 2), 1049, "rank 2: 1000 * 1.049 is 1049 in doubles, as in Lua");
        // Elemental magic evasion is added before the multiplier: blue sahagin's water_meva 128, rank 4, level 50 (142).
        Expect(MagicEvasion(142, 128, 4), 304, "rank 4 with +128 water: floor((142 + 128) * 1.126 = 304.02)");
        // Ranks clamp to -3..11 (calculateTargetResistanceRank).
        Expect(MagicEvasion(kMeva75, 0, 15), MagicEvasion(kMeva75, 0, 11), "rank 15 clamps to 11");
        Expect(MagicEvasion(kMeva75, 0, -9), MagicEvasion(kMeva75, 0, -3), "rank -9 clamps to -3");
    }

    void HitRate(void)
    {
        // hit = macc - meva + 25; 50 + hit, clamped 5..95.
        Expect(HitPercent(225, 225, 0, true), 75, "macc == meva is 75%");
        Expect(HitPercent(225, 213, 0, true), 87, "12 macc over: 50 + 37");
        Expect(HitPercent(1000, 950, 0, true), 95, "far over caps at 95%");
        // Below 0 the sum is halved with math.floor before the level penalty: -21 / 2 = -10.5 -> -11.
        Expect(HitPercent(225, 271, 0, true), 39, "225 - 271 + 25 = -21, floor(-10.5) = -11, 50 - 11");
        Expect(HitPercent(225, 382, 0, true), 5, "225 - 382 + 25 = -132, -66, 50 - 66 floors at 5%");
        // Level correction: -4 per level the mob is above you, never a bonus for a lower mob.
        Expect(HitPercent(225, 225, 5, true), 55, "5 levels above: 25 - 20");
        Expect(HitPercent(225, 225, 20, true), 5, "20 levels above: 25 - 80 = -55 floors at 5%");
        Expect(HitPercent(225, 225, -10, true), 75, "a lower mob gives no bonus");
        Expect(HitPercent(225, 225, 20, false), 75, "no level correction outside level-corrected zones");
        // Halving comes before the level penalty: -15 halves to -8, then -20.
        Expect(HitPercent(225, 265, 5, true), 22, "225 - 265 + 25 = -15, floor(-7.5) = -8, - 20, 50 - 28");
    }

    void VersusNeutralCases(void)
    {
        // The plan's grid: ranks -3, 0, 3, 11 at level gaps 0, 5, 20; level 75 mob in a level-corrected zone.
        struct Case
        {
            int rank, gap, neutral, ranked;
            bool autoResist;
            const char* why;
        };
        const Case cases[] = {
            {-3, 0, 75, 87, false, "rank -3, same level: meva 213, 225 - 213 + 25 = 37 -> 87% vs 75%"},
            {-3, 5, 55, 67, false, "rank -3, 5 above: 37 - 20 = 17 -> 67% vs 55%"},
            {-3, 20, 5, 7, false, "rank -3, 20 above: 37 - 80 = -43 -> 7% vs the 5% floor"},
            {0, 0, 75, 75, false, "rank 0 is the neutral baseline"},
            {0, 5, 55, 55, false, "rank 0, 5 above"},
            {0, 20, 5, 5, false, "rank 0, 20 above"},
            {3, 0, 75, 55, false, "rank 3, same level: meva 245, 225 - 245 + 25 = 5 -> 55%"},
            {3, 5, 55, 35, false, "rank 3, 5 above: 5 - 20 = -15 -> 35%"},
            {3, 20, 5, 5, false, "rank 3, 20 above: both on the 5% floor, no shift"},
            {11, 0, 75, 0, true, "rank 11 auto-resists"},
            {11, 5, 55, 0, true, "rank 11 auto-resists at any level"},
            {11, 20, 5, 0, true, "rank 11 auto-resists, 20 above"},
        };
        for (const auto& c : cases)
        {
            const LandChance l = VersusNeutral(c.rank, kMeva75, 0, c.gap, true);
            Expect(l.neutral, c.neutral, std::string(c.why) + " (neutral)");
            Expect(l.ranked, c.ranked, std::string(c.why) + " (ranked)");
            Check(l.autoResist == c.autoResist, std::string(c.why) + ": autoResist should be " + (c.autoResist ? "true" : "false"));
        }
        Expect(VersusNeutral(3, kMeva75, 0, 0, true).Shift(), -20, "rank 3 shifts -20 points");
        Expect(VersusNeutral(-3, kMeva75, 0, 0, true).Shift(), 12, "rank -3 shifts +12 points");
        // Rank 10 skips the sum and keeps the 5% floor even with a lot of accuracy to spare.
        Expect(VersusNeutral(10, kMeva75, 0, 0, true).ranked, 5, "rank 10 is the 5% floor");
        // A small magic evasion rounds a mild rank away: floor(5 * 0.98) = 4 is still a point.
        Expect(VersusNeutral(-1, 5, 0, 0, true).Shift(), 1, "rank -1 at meva 5: floor(4.9) = 4, +1");
        Expect(VersusNeutral(1, 5, 0, 0, true).Shift(), 0, "rank 1 at meva 5: floor(5.115) = 5, no shift");
        // Elemental magic evasion counts against the element even at rank 0; the neutral side ignores it.
        Expect(VersusNeutral(0, 142, 128, 0, true).ranked, 5, "+128 water at rank 0: 142 - 270 + 25 = -103 -> -52 -> 5%");
        Expect(VersusNeutral(0, 142, 128, 0, true).neutral, 75, "the neutral mob has no elemental magic evasion");
    }

    const char* kZone = "# header\r\n"
                        "L\t1\r\n"
                        "P\t0\t-2\t-3\t-2\t-2\t-3\t6\t-2\t-2\t0\t0\t0\t0\t0\t0\t0\t0\r\n"
                        "P\t1\t0\t0\t0\t0\t0\t4\t0\t0\t0\t0\t0\t0\t0\t128\t0\t0\r\n"
                        "E\t1\tPugil\t1\t5\t0\r\n"
                        "E\t2\tPugil\t9\t10\t0\r\n"
                        "E\t28\tMaat blm\t75\t75\t1\r\n"
                        "E\t30\tBat\t3\t4\t0\r\n"
                        "E\t31\tBat\t3\t4\t1\r\n"
                        "E\t40\tBlue Sahagin\t50\t52\t1\r\n";

    void Loader(void)
    {
        MobResistDb db;
        std::istringstream zone(kZone);
        db.ParseZone(zone);
        Check(db.LevelCorrected(), "L 1 marks the zone level-corrected");

        const MobResist* pugil = db.Find(1, "Pugil");
        Check(pugil != nullptr, "index 1 named Pugil is found");
        if (pugil != nullptr)
        {
            Expect(pugil->ranks[5], 6, "Pugil's water rank (profile 0, sixth element)");
            Expect(pugil->maxLevel, 5, "index 1 keeps its own level range");
        }
        // The server may add a suffix the client's name lacks.
        const MobResist* maat = db.Find(28, "Maat");
        Check(maat != nullptr && maat->ranks[5] == 4 && maat->elementalMeva[5] == 128, "Maat at index 28 matches the server's 'Maat blm'");
        // Index known but the name in memory is another mob: fall back to the name, here unambiguous.
        const MobResist* moved = db.Find(40, "Pugil");
        Check(moved != nullptr && moved->ranks[1] == -3, "a Pugil at another mob's index falls back to the Pugil name");
        if (moved != nullptr)
            Check(moved->minLevel == 1 && moved->maxLevel == 10, "the name record spans both Pugils' levels (1-10)");
        // Two Bats that resist differently: no name fallback.
        Check(db.Find(99, "Bat") == nullptr, "an ambiguous name has no fallback");
        Check(db.Find(30, "Bat") != nullptr, "the Bat at its own index is still found");
        Check(db.Find(99, "Nobody") == nullptr, "an unknown index and name is nullptr");
        Check(db.Find(1, "") == nullptr, "an empty name is nullptr");

        Expect(db.NaturalMeva(75), -1, "no meva.dat yet: -1");
        std::string caps = "C";
        for (int lv = 0; lv <= 99; ++lv)
            caps += "\t" + std::to_string(lv * 3);
        std::istringstream meva(caps + "\r\n");
        db.ParseMeva(meva);
        Expect(db.NaturalMeva(75), 225, "meva.dat level 75");
        Expect(db.NaturalMeva(120), 297, "past 99 uses the level 99 cap");
        Expect(db.NaturalMeva(-1), 0, "below 0 uses level 0");
    }

    // The shipped table must match data/skills.yaml's rank C column at the pinned commit. The public repository
    // doesn't carry it (it's generated from server data): skip there.
    void ShippedMeva(void)
    {
        MobResistDb db;
        std::ifstream in(std::string(FARPLANE_SOURCE_DIR) + "/assets/mobdb/resist/meva.dat");
        if (!in)
        {
            std::printf("assets/mobdb/resist/meva.dat not present: shipped-table checks skipped\n");
            return;
        }
        db.ParseMeva(in);
        Expect(db.NaturalMeva(1), 5, "shipped rank C cap at level 1");
        Expect(db.NaturalMeva(50), 142, "shipped rank C cap at level 50");
        Expect(db.NaturalMeva(75), 225, "shipped rank C cap at level 75");
        Expect(db.NaturalMeva(99), 373, "shipped rank C cap at level 99");
    }
} // namespace

int main(void)
{
    RankMath();
    HitRate();
    VersusNeutralCases();
    Loader();
    ShippedMeva();
    if (failures != 0)
    {
        std::printf("%d of %d checks failed\n", failures, checks);
        return EXIT_FAILURE;
    }
    std::printf("magichit: %d checks passed\n", checks);
    return EXIT_SUCCESS;
}
