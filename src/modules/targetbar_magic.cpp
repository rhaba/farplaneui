/**
 * Farplane UI - target bar: magic land chance badges (see targetbar_magic.hpp).
 *
 * Mob side only: the resistance rank per element (tools/gen_mobresist.py, from Phoenix) run through Phoenix's hit
 * rate formula (magichit.hpp) against a caster whose magic accuracy equals a neutral mob's magic evasion. The badge
 * is the difference from that neutral mob in percentage points, at your level against the mob's highest level.
 */
#include "targetbar_magic.hpp"

#include "../magichit.hpp"
#include "../mobdb.hpp"
#include "../mobresist.hpp"

#include <algorithm>
#include <cstdio>

namespace farplaneui::targetbar
{
    namespace
    {
        constexpr int kFirstElementMod = 4; // MobInfo::kModNames: Fire is index 4, then Ice ... Dark

        auto ElementName(int e) -> const char* { return MobInfo::kModNames[kFirstElementMod + e]; }

        auto LevelLine(int minLevel, int maxLevel, int playerLevel, bool corrected) -> std::string
        {
            char b[160]{};
            if (minLevel != maxLevel)
                ::sprintf_s(b, "Against Lv.%d (top of %d-%d) at your Lv.%d", maxLevel, minLevel, maxLevel, playerLevel);
            else
                ::sprintf_s(b, "Against Lv.%d at your Lv.%d", maxLevel, playerLevel);
            std::string s = b;
            if (corrected)
                s += "; this zone takes 4 points per level the monster is above you";
            return s;
        }

        auto Badge(int e, int rank, const magichit::LandChance& c, const std::string& context) -> LandBadge
        {
            LandBadge b;
            char text[32]{}, head[160]{};
            if (c.autoResist)
            {
                ::sprintf_s(text, "%s resists", ElementName(e));
                ::sprintf_s(head, "%s: auto-resists (rank %d). Nukes always land for a quarter; status effects never land.", ElementName(e), rank);
            }
            else
            {
                ::sprintf_s(text, "%s %+d%%", ElementName(e), c.Shift());
                ::sprintf_s(head, "%s: lands %d%% where a neutral monster takes %d%% (resistance rank %+d)", ElementName(e), c.ranked, c.neutral, rank);
            }
            b.text   = text;
            b.tip    = std::string(head) + "\n" + context + "\nRelative to a neutral monster, ignores your gear, skill and buffs. Data: Phoenix.";
            b.better = !c.autoResist && c.Shift() > 0;
            return b;
        }
    } // namespace

    auto MagicLandBadges(Context& ctx, uint32_t targetIndex, const char* name) -> std::vector<LandBadge>
    {
        std::vector<LandBadge> out;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        if (party == nullptr)
            return out;
        MobResistDb& db = MobResistDb::Shared();
        db.Load(ctx.resourceDir + "mobdb\\resist\\", party->GetMemberZone(0));
        const MobResist* m = db.Find(targetIndex, name);
        if (m == nullptr)
            return out;
        // Some spawns leave the level to their script; the mobdb data (loaded by the target bar) usually has it.
        int minLevel = m->minLevel, maxLevel = m->maxLevel;
        if (maxLevel <= 0)
            if (const MobInfo* info = MobDb::Shared().Find(targetIndex, name); info != nullptr)
                minLevel = info->minLevel, maxLevel = info->maxLevel;
        const int meva = maxLevel > 0 ? db.NaturalMeva(maxLevel) : -1;
        if (meva < 0)
            return out; // no level, or no meva.dat: the shift is unknown
        const int playerLevel = static_cast<int>(party->GetMemberMainJobLevel(0));
        const int levelsAbove = maxLevel - playerLevel;
        const std::string context = LevelLine(minLevel, maxLevel, playerLevel, db.LevelCorrected());
        for (int e = 0; e < MobResist::kElementCount; ++e)
        {
            const magichit::LandChance c = magichit::VersusNeutral(m->ranks[e], meva, m->elementalMeva[e], levelsAbove, db.LevelCorrected());
            if (c.autoResist || c.Shift() != 0)
                out.push_back(Badge(e, magichit::ClampRank(m->ranks[e]), c, context));
        }
        if (!out.empty())
        {
            LandBadge label;
            label.text  = "Magic";
            label.tip   = "Magic land chance by element, in percentage points against a neutral monster.\n" + context +
                          "\nRelative to a neutral monster, ignores your gear, skill and buffs. Neutral elements are hidden.";
            label.label = true;
            out.insert(out.begin(), std::move(label));
        }
        return out;
    }
} // namespace farplaneui::targetbar
