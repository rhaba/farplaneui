/**
 * What can be on the line. Same rules as Phoenix Tracker's catch pool: zone and
 * spot, rod, bait, skill, moon, and the hook message. The fish tables are in
 * tracker_fish.hpp.
 */
#pragma once

#include "../data/tracker_fish.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <iterator>
#include <string>
#include <vector>

namespace farplaneui::fishpool
{
    struct Row
    {
        const char* name{""};
        int skill{-1};
        double odds{-1};
        bool legendary{false};
        const char* note{nullptr};
    };
    struct Pool
    {
        bool known{false};
        bool baitOk{false};
        const char* area{nullptr};
        std::vector<Row> kind[4]; // small, large, item, monster
    };
    struct Moon
    {
        int phase{0}, direction{0}, roll{0};
        const char* name{"New Moon"};
        const char* dir{""};
    };
    struct SkillUp
    {
        bool possible{false};
        double chance{0};
    };

    inline auto KindOf(int message) -> int
    {
        switch (message)
        {
        case 0x08: return 0;
        case 0x32: return 1;
        case 0x33: return 2;
        case 0x34: return 3;
        default: return -1;
        }
    }

    inline auto FindFish(uint16_t id) -> const Fish*
    {
        const auto* begin = kFish;
        const auto* end   = begin + std::size(kFish);
        const auto* it    = std::lower_bound(begin, end, id, [](const Fish& f, uint16_t w) { return f.id < w; });
        return it != end && it->id == id ? it : nullptr;
    }
    inline auto FindBait(uint16_t id) -> const Bait*
    {
        const auto* begin = kBaits;
        const auto* end   = begin + std::size(kBaits);
        const auto* it    = std::lower_bound(begin, end, id, [](const Bait& b, uint16_t w) { return b.id < w; });
        return it != end && it->id == id ? it : nullptr;
    }
    inline auto FindRod(uint16_t id) -> const Rod*
    {
        const auto* begin = kRods;
        const auto* end   = begin + std::size(kRods);
        const auto* it    = std::lower_bound(begin, end, id, [](const Rod& r, uint16_t w) { return r.id < w; });
        return it != end && it->id == id ? it : nullptr;
    }
    inline auto FindZone(uint16_t id) -> const Zone*
    {
        const auto* begin = kZones;
        const auto* end   = begin + std::size(kZones);
        const auto* it    = std::lower_bound(begin, end, id, [](const Zone& z, uint16_t w) { return z.id < w; });
        return it != end && it->id == id ? it : nullptr;
    }
    inline auto Affinity(uint16_t bait, uint16_t fish) -> int
    {
        const auto* begin = kAffinity;
        const auto* end   = begin + std::size(kAffinity);
        const auto* it    = std::lower_bound(begin, end, bait, [](const Aff& a, uint16_t w) { return a.bait < w; });
        for (; it != end && it->bait == bait; ++it)
            if (it->fish == fish)
                return it->power;
        return 0;
    }
    inline auto HasAreas(uint16_t zone) -> bool
    {
        for (const Area& a : kAreas)
            if (a.zone == zone)
                return true;
        return false;
    }
    // Fish this bait can catch. zone < 0 is every zone. Items (flag bit 1) are left out.
    // Used when the player is not standing where the live pool has a bite list.
    inline void CollectBaitFish(uint16_t baitId, int zone, std::vector<const char*>& names)
    {
        if (baitId == 0 || FindBait(baitId) == nullptr)
            return;
        auto add = [&](const Fish* fish) {
            if (fish == nullptr || fish->name == nullptr || fish->name[0] == '\0' || (fish->flags & 1) != 0)
                return;
            if (Affinity(baitId, fish->id) == 0)
                return;
            for (const char* have : names)
                if (std::strcmp(have, fish->name) == 0)
                    return;
            names.push_back(fish->name);
        };
        if (zone >= 0)
        {
            for (const Catch& c : kCatch)
            {
                if (c.zone != static_cast<uint16_t>(zone))
                    continue;
                const auto* begin = kGroups;
                const auto* end   = begin + std::size(kGroups);
                const auto* it    = std::lower_bound(begin, end, c.group, [](const Group& g, uint16_t w) { return g.id < w; });
                if (it == end || it->id != c.group)
                    continue;
                for (uint16_t n = 0; n < it->count; ++n)
                {
                    const size_t at = static_cast<size_t>(it->begin) + n;
                    if (at >= std::size(kGroupFish))
                        break;
                    add(FindFish(kGroupFish[at]));
                }
            }
        }
        else
        {
            const auto* begin = kAffinity;
            const auto* end   = begin + std::size(kAffinity);
            const auto* it    = std::lower_bound(begin, end, baitId, [](const Aff& a, uint16_t w) { return a.bait < w; });
            for (; it != end && it->bait == baitId; ++it)
                if (it->power != 0)
                    add(FindFish(it->fish));
        }
        std::sort(names.begin(), names.end(), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
    }

    inline auto ClampI(int v, int lo, int hi) -> int { return std::max(lo, std::min(hi, v)); }
    inline auto Floor(double v) -> int { return static_cast<int>(std::floor(v)); }
    inline auto RoundI(double v) -> int { return v < 0 ? -Floor(-v + 0.5) : Floor(v + 0.5); }
    inline auto Wave(double frequency, double phase, double x) -> double
    {
        return std::clamp(0.5 * std::cos(frequency * x + phase) + 0.5, 0.0, 1.0);
    }

    inline auto CurrentMoon(std::time_t now) -> Moon
    {
        static const char* kNames[] = {"New Moon", "Waxing Crescent", "First Quarter", "Waxing Gibbous", "Full Moon", "Waning Gibbous", "Last Quarter", "Waning Crescent"};
        const int days = static_cast<int>(std::floor((static_cast<double>(now) - 1009810800.0) * 25.0 / 86400.0));
        const int daysmod = ((days + 886 * 360 + 26) % 84 + 84) % 84;
        int phase = daysmod >= 42 ? Floor(100.0 * ((daysmod - 42) / 42.0) + 0.5) : Floor(100.0 * (1.0 - daysmod / 42.0) + 0.5);
        int direction = 2;
        if (daysmod == 42 || daysmod == 0)
            direction = 0;
        else if (daysmod < 42)
            direction = 1;
        auto band = [&]() {
            if (phase <= 5 || (phase <= 10 && direction == 1)) return 0;
            if (phase >= 7 && phase <= 38 && direction == 2) return 1;
            if (phase >= 40 && phase <= 55 && direction == 2) return 2;
            if (phase >= 57 && phase <= 88 && direction == 2) return 3;
            if (phase >= 95 || (phase >= 90 && direction == 2)) return 4;
            if (phase >= 62 && phase <= 93 && direction == 1) return 5;
            if (phase >= 45 && phase <= 60 && direction == 1) return 6;
            if (phase >= 12 && phase < 43 && direction == 1) return 7;
            return 0;
        };
        const int index = band();
        Moon moon{phase, direction, 0, kNames[index], direction == 1 ? "waning" : direction == 2 ? "waxing" : ""};
        if (direction == 0)
        {
            if (phase == 0) moon.roll = -20;
            else if (phase == 100) moon.roll = 10;
        }
        else if (direction == 1)
        {
            if (phase <= 10) moon.roll = -15;
            else if (phase >= 95) moon.roll = 5;
        }
        else if (direction == 2)
        {
            if (phase <= 5) moon.roll = -10;
        }
        return moon;
    }

    inline auto SkillChance(int level, int rank, int catchLevel, const Moon& moon, bool city, double multiplier) -> SkillUp
    {
        const int diff = catchLevel - level;
        if (diff <= 0 || diff > 50 || level >= (rank + 1) * 10)
            return {};
        const double norm = std::exp(-0.5 * std::log(2.0 * 3.141592653589793) - std::log(5.0) - ((diff - 11.0) * (diff - 11.0)) / 50.0);
        int maxChance = std::max(4, Floor(norm * 200.0) + Floor((100 - level) / 10.0) - Floor(level / 10.0));
        maxChance = Floor(maxChance * multiplier);
        int roll = 90 + moon.roll;
        if (!city)
            roll -= 10;
        if (level < 50)
            roll -= 20 - Floor(level / 3.0);
        if (roll < 1)
            roll = 1;
        return {true, std::min(1.0, static_cast<double>(maxChance) / static_cast<double>(roll))};
    }

    namespace
    {
        struct Hooked
        {
            const Fish* fish;
            int chance;
        };

        auto OnSegment(float px, float pz, float qx, float qz, float rx, float rz) -> bool
        {
            return qx <= std::max(px, rx) && qx >= std::min(px, rx) && qz <= std::max(pz, rz) && qz >= std::min(pz, rz);
        }
        auto Orient(float px, float pz, float qx, float qz, float rx, float rz) -> int
        {
            // round() applies to the one z delta. The other terms stay fractional, as in the addon.
            const double value = static_cast<double>(RoundI(static_cast<double>(qz) - pz)) * (static_cast<double>(rx) - qx) -
                                 (static_cast<double>(qx) - px) * (static_cast<double>(rz) - qz);
            if (value == 0.0)
                return 0;
            return value > 0.0 ? 1 : 2;
        }
        auto Intersects(float ax, float az, float bx, float bz, float cx, float cz, float dx, float dz) -> bool
        {
            const int o1 = Orient(ax, az, bx, bz, cx, cz);
            const int o2 = Orient(ax, az, bx, bz, dx, dz);
            const int o3 = Orient(cx, cz, dx, dz, ax, az);
            const int o4 = Orient(cx, cz, dx, dz, bx, bz);
            return (o1 != o2 && o3 != o4) || (o1 == 0 && OnSegment(ax, az, cx, cz, bx, bz)) || (o2 == 0 && OnSegment(ax, az, dx, dz, bx, bz)) ||
                   (o3 == 0 && OnSegment(cx, cz, ax, az, dx, dz)) || (o4 == 0 && OnSegment(cx, cz, bx, bz, dx, dz));
        }
        auto Inside(const Area& area, float x, float y, float z) -> bool
        {
            const int half = Floor(area.height / 2.0);
            if (y < area.y - half || y > area.y + half)
                return false;
            if (area.type == 1)
            {
                const int radius = area.radius % 256;
                const float dx = std::fabs(x - area.x), dz = std::fabs(z - area.z);
                if (dx > radius || dz > radius)
                    return false;
                return dx + dz <= radius || dx * dx + dz * dz <= static_cast<float>(radius * radius);
            }
            if (area.type != 2 || area.boundCount < 3)
                return false;
            int count = 0;
            for (uint16_t i = 0; i < area.boundCount; ++i)
            {
                const Bound& a = kBounds[area.boundBegin + i];
                const Bound& b = kBounds[area.boundBegin + ((i + 1) % area.boundCount)];
                if (Intersects(a.x, a.z, b.x, b.z, x, z, 10000.0f, 0.0f))
                {
                    if (Orient(a.x, a.z, x, z, b.x, b.z) == 0)
                        return OnSegment(a.x, a.z, x, z, b.x, b.z);
                    ++count;
                }
            }
            return count % 2 == 1;
        }
        auto FindArea(uint16_t zone, float x, float y, float z) -> const Area*
        {
            for (const Area& area : kAreas)
            {
                if (area.zone != zone)
                    continue;
                if (area.type == 0 || Inside(area, x, y, z))
                    return &area;
            }
            return nullptr;
        }
        auto HookChance(const Fish& fish, const Bait& bait, const Rod* rod, int skill) -> int
        {
            int chance = 50;
            const int power = Affinity(bait.id, fish.id);
            const bool lure = bait.type == 1;
            if (power == 1) chance += lure ? 30 : 35;
            else if (power == 2) chance += lure ? 60 : 65;
            else if (power == 3) chance += lure ? 75 : 80;
            if (skill >= 0)
            {
                if (fish.skill > skill)
                    chance -= std::min(Floor((fish.skill - skill) * 0.25), chance);
                if (skill - 10 > fish.skill)
                    chance -= std::min(Floor((skill - 10 - fish.skill) * 0.15), chance);
            }
            if (rod != nullptr && rod->legendary == 0)
            {
                if (fish.size < rod->size)
                    chance -= std::min(3, chance);
                else if (rod->size < fish.size)
                    chance -= std::min(5, chance);
            }
            if ((bait.flags & 0x40) != 0 && (fish.flags & 2) != 0)
                chance += 50;
            if (fish.rarity < 1000)
                chance = Floor(chance * static_cast<double>(fish.rarity) / 1000.0);
            return ClampI(chance, 20, 120);
        }
        void AddOdds(std::vector<Row>& rows)
        {
            double total = 0;
            for (const Row& row : rows)
                if (row.odds >= 0)
                    total += row.odds;
            for (Row& row : rows)
                if (row.odds >= 0 && total > 0)
                    row.odds = row.odds * 100.0 / total;
            std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
                const double ao = a.odds < 0 ? -1 : a.odds, bo = b.odds < 0 ? -1 : b.odds;
                if (ao == bo)
                    return std::string(a.name) < b.name;
                return ao > bo;
            });
        }
    } // namespace

    // hasKey(id) answers the player's key items. Pass true for every id when no player is available:
    // the addon treats a failed key-item check as held. Fish with keyitem 0 are not checked.
    // Position is server axes (y is height). Without a position, the whole zone's catch list is used.
    template <class KeyFn>
    inline auto Build(int zone, bool havePos, float x, float y, float z, uint16_t rodId, uint16_t baitId, uint16_t bodyId, int skill, KeyFn hasKey) -> Pool
    {
        auto held = [&](uint16_t id) {
            if (id == 0)
                return true;
            return static_cast<bool>(hasKey(id));
        };
        Pool pool;
        pool.known = HasAreas(static_cast<uint16_t>(zone));
        const Rod* rod = FindRod(rodId);
        const Bait* bait = FindBait(baitId);
        pool.baitOk = bait != nullptr;
        const Area* area = havePos ? FindArea(static_cast<uint16_t>(zone), x, y, z) : nullptr;
        pool.area = area != nullptr ? area->name : nullptr;

        std::vector<uint16_t> ids;
        auto takeGroup = [&](uint16_t group) {
            const auto* begin = kGroups;
            const auto* end = begin + std::size(kGroups);
            const auto* it = std::lower_bound(begin, end, group, [](const Group& g, uint16_t w) { return g.id < w; });
            if (it == end || it->id != group)
                return;
            for (uint16_t n = 0; n < it->count; ++n)
            {
                const size_t at = static_cast<size_t>(it->begin) + n;
                if (at >= std::size(kGroupFish))
                    break;
                const uint16_t id = kGroupFish[at];
                if (std::find(ids.begin(), ids.end(), id) == ids.end())
                    ids.push_back(id);
            }
        };
        if (area != nullptr)
        {
            for (const Catch& c : kCatch)
                if (c.zone == zone && c.area == area->id)
                    takeGroup(c.group);
        }
        else
        {
            for (const Catch& c : kCatch)
                if (c.zone == zone)
                    takeGroup(c.group);
        }

        std::vector<Hooked> hooked;
        if (bait != nullptr)
        {
            for (uint16_t id : ids)
            {
                const Fish* fish = FindFish(id);
                if (fish == nullptr || (fish->flags & 1) != 0 || Affinity(baitId, id) == 0)
                    continue;
                if (skill >= 0 && !(skill >= fish->skill || fish->skill - skill <= 100))
                    continue;
                if (!held(fish->keyitem))
                    continue;
                hooked.push_back({fish, HookChance(*fish, *bait, rod, skill)});
            }
        }

        bool pooled = false;
        for (uint16_t id : ids)
        {
            const Fish* item = FindFish(id);
            if (item == nullptr || (item->flags & 1) == 0)
                continue;
            if ((item->flags & 16) == 0 && !held(item->keyitem))
                continue;
            if ((item->flags & 8) != 0)
                pool.kind[2].push_back({item->name, item->skill, -1, false, "quest"});
            else
            {
                pooled = true;
                const int weight = Floor(100.0 * item->rarity / 1000.0);
                if (weight > 0)
                    pool.kind[2].push_back({item->name, item->skill, static_cast<double>(weight), false, nullptr});
            }
        }
        AddOdds(pool.kind[2]);

        for (const Mob& mob : kMobs)
        {
            if (mob.zone != zone)
                continue;
            const bool here = area == nullptr || mob.area == 0 || mob.area == area->id;
            const bool baitHit = mob.bait == 0 || mob.bait == baitId || mob.alt == baitId;
            if (!here || ((mob.flags & 1) != 0 && !baitHit))
                continue;
            bool seen = false;
            for (const Row& row : pool.kind[3])
                if (std::strcmp(row.name, mob.name) == 0)
                    seen = true;
            if (seen)
                continue;
            const char* note = (mob.flags & 2) != 0 ? "quest" : (mob.flags & 1) != 0 ? "NM" : nullptr;
            pool.kind[3].push_back({mob.name, -1, -1, false, note});
        }
        std::sort(pool.kind[3].begin(), pool.kind[3].end(), [](const Row& a, const Row& b) {
            const bool an = a.note != nullptr, bn = b.note != nullptr;
            if (an != bn)
                return !an;
            return std::string(a.name) < b.name;
        });

        const Zone* info = FindZone(static_cast<uint16_t>(zone));
        const bool city = info != nullptr && info->city != 0;
        const int difficulty = info != nullptr ? info->difficulty : 0;
        const int moon = ((static_cast<int>(std::floor((static_cast<double>(std::time(nullptr)) - 1009810800.0) * 25.0 / 86400.0)) + 886 * 360 + 26) % 84 + 84) % 84;
        auto pattern = [&]() {
            const int daysmod = moon;
            int phase = daysmod >= 42 ? Floor(100.0 * ((daysmod - 42) / 42.0) + 0.5) : Floor(100.0 * (1.0 - daysmod / 42.0) + 0.5);
            int direction = 2;
            if (daysmod == 42 || daysmod == 0)
                direction = 0;
            else if (daysmod < 42)
                direction = 1;
            if (phase <= 5 || (phase <= 10 && direction == 1)) return 0;
            if (phase >= 7 && phase <= 38 && direction == 2) return 1;
            if (phase >= 40 && phase <= 55 && direction == 2) return 2;
            if (phase >= 57 && phase <= 88 && direction == 2) return 3;
            if (phase >= 95 || (phase >= 90 && direction == 2)) return 4;
            if (phase >= 62 && phase <= 93 && direction == 1) return 5;
            if (phase >= 45 && phase <= 60 && direction == 1) return 6;
            if (phase >= 12 && phase < 43 && direction == 1) return 7;
            return 0;
        };
        const double m = pattern();
        int fishW, itemW, mobW, noneW;
        if (city)
        {
            fishW = Floor(15 * Wave(0.90, 3.14, m));
            itemW = 25 + Floor(20 * Wave(1.75, 3.30, m));
            mobW = 0;
            noneW = 30 + Floor(15 * Wave(0.90, 0.00, m));
        }
        else
        {
            fishW = Floor(25 * Wave(0.90, 3.14, m));
            itemW = 10 + Floor(15 * Wave(1.75, 3.30, m));
            // moon_mob is a step, not a cosine: 1 through phase index 6, then 0.
            mobW = 15 + Floor(15 * std::clamp(1.0 - std::floor(m / 7.0), 0.0, 1.0));
            noneW = 15 + Floor(20 * Wave(0.90, 0.00, m));
        }
        int best = 0;
        for (const Hooked& entry : hooked)
            best = std::max(best, entry.chance);
        if (!hooked.empty())
            fishW = ClampI(best + fishW, 10, 120);
        noneW += difficulty * 25;
        if ((bodyId == 14400 || bodyId == 11337) && itemW > 0)
        {
            const int moved = Floor(itemW * 0.25);
            itemW -= moved;
            noneW += moved;
        }
        if (bait != nullptr && (bait->flags & 0x08) != 0 && fishW > 0)
        {
            fishW -= Floor(fishW * 0.25);
            itemW = fishW + Floor(fishW * 0.10);
            noneW += Floor(noneW * 0.25);
        }
        if (!pooled)
        {
            noneW += Floor(itemW / 2.0);
            itemW = 0;
        }
        if (pool.kind[3].empty())
        {
            noneW += Floor(mobW / 2.0);
            mobW = 0;
        }
        const int other = itemW + mobW + noneW;
        auto rowsFor = [&](int size, std::vector<Row>& out) {
            for (const Hooked& entry : hooked)
            {
                if (entry.fish->size != size)
                    continue;
                int bonus = 0;
                if ((rodId == 17386 || rodId == 17011) && skill > entry.fish->skill + 7)
                {
                    const int gap = skill - entry.fish->skill;
                    const bool lu = rodId == 17386;
                    const int mult = 1 + Floor(gap / static_cast<double>(lu ? 15 : 13));
                    bonus = (lu ? 10 : 15) + Floor(gap * static_cast<double>(mult) / (entry.fish->size + 1)) % 256;
                }
                const int weight = fishW + bonus;
                const double share = other + weight == 0 ? 0 : entry.chance * static_cast<double>(weight) / (weight + other);
                out.push_back({entry.fish->name, entry.fish->skill, share, (entry.fish->flags & 4) != 0, nullptr});
            }
            AddOdds(out);
        };
        if (!hooked.empty())
        {
            rowsFor(0, pool.kind[0]);
            rowsFor(1, pool.kind[1]);
        }
        return pool;
    }
} // namespace farplaneui::fishpool
