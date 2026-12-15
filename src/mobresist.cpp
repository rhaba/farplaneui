/**
 * Farplane UI - monster magic resistance data (see mobresist.hpp; file format in tools/gen_mobresist.py).
 */

#include "mobresist.hpp"

#include "mobdb.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>

namespace farplaneui
{
    namespace
    {
        constexpr int kMaxCapLevel = 99; // mobutils::GetMagicEvasion caps the level at 99

        auto Split(const std::string& s) -> std::vector<std::string>
        {
            std::vector<std::string> out;
            size_t b = 0;
            for (;;)
            {
                const size_t e = s.find('\t', b);
                out.push_back(s.substr(b, e == std::string::npos ? std::string::npos : e - b));
                if (e == std::string::npos)
                    return out;
                b = e + 1;
            }
        }
        auto Lines(std::istream& in) -> std::vector<std::vector<std::string>>
        {
            std::vector<std::vector<std::string>> out;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty() || line[0] == '#')
                    continue;
                out.push_back(Split(line));
            }
            return out;
        }
        auto SameResist(const MobResist& a, const MobResist& b) -> bool
        {
            return std::memcmp(a.ranks, b.ranks, sizeof(a.ranks)) == 0 && std::memcmp(a.elementalMeva, b.elementalMeva, sizeof(a.elementalMeva)) == 0;
        }
    } // namespace

    void MobResistDb::Load(const std::string& dir, uint32_t zone)
    {
        if (zone == zone_ && dir == dir_)
            return;
        zone_ = zone, dir_ = dir;
        if (!mevaLoaded_)
        {
            mevaLoaded_ = true;
            std::ifstream meva(dir + "meva.dat");
            ParseMeva(meva);
        }
        std::ifstream in(dir + std::to_string(zone) + ".dat");
        if (!in)
        {
            byIndex_.clear(), byName_.clear(), levelCorrected_ = false;
            status_ = "no resistance data for zone " + std::to_string(zone) + " in " + dir;
            return;
        }
        ParseZone(in);
        status_ = std::to_string(byIndex_.size()) + " mobs with resistance data (zone " + std::to_string(zone) + ")";
    }

    void MobResistDb::ParseMeva(std::istream& in)
    {
        mevaCaps_.clear();
        for (const auto& f : Lines(in))
            if (f[0] == "C" && f.size() == kMaxCapLevel + 2)
                for (size_t i = 1; i < f.size(); ++i)
                    mevaCaps_.push_back(std::atoi(f[i].c_str()));
    }

    void MobResistDb::ParseZone(std::istream& in)
    {
        byIndex_.clear(), byName_.clear(), levelCorrected_ = false;
        constexpr size_t kProfileFields = 2 + 2 * MobResist::kElementCount;
        std::unordered_map<int, MobResist> profiles;
        std::set<std::string> ambiguous;
        for (const auto& f : Lines(in))
        {
            if (f[0] == "L" && f.size() >= 2)
                levelCorrected_ = f[1] == "1";
            else if (f[0] == "P" && f.size() >= kProfileFields)
            {
                MobResist& p = profiles[std::atoi(f[1].c_str())];
                for (int e = 0; e < MobResist::kElementCount; ++e)
                {
                    p.ranks[e]         = std::atoi(f[2 + static_cast<size_t>(e)].c_str());
                    p.elementalMeva[e] = std::atoi(f[2 + MobResist::kElementCount + static_cast<size_t>(e)].c_str());
                }
            }
            else if (f[0] == "E" && f.size() >= 6)
            {
                const auto p = profiles.find(std::atoi(f[5].c_str()));
                if (p == profiles.end())
                    continue; // a spawn before its profile: the generator never writes one
                MobResist m = p->second;
                m.name = f[2], m.minLevel = std::atoi(f[3].c_str()), m.maxLevel = std::atoi(f[4].c_str());
                byIndex_[static_cast<uint32_t>(std::strtoul(f[1].c_str(), nullptr, 10))] = m;

                const std::string key = MobDb::NameKey(m.name.c_str());
                if (ambiguous.count(key) != 0)
                    continue;
                const auto known = byName_.find(key);
                if (known == byName_.end())
                    byName_.emplace(key, std::move(m));
                else if (!SameResist(known->second, m))
                    byName_.erase(known), ambiguous.insert(key);
                else
                {
                    known->second.minLevel = std::min(known->second.minLevel, m.minLevel);
                    known->second.maxLevel = std::max(known->second.maxLevel, m.maxLevel);
                }
            }
        }
    }

    auto MobResistDb::Find(uint32_t targetIndex, const char* memoryName) const -> const MobResist*
    {
        const std::string memory = MobDb::NameKey(memoryName);
        if (memory.empty())
            return nullptr;
        if (const auto it = byIndex_.find(targetIndex); it != byIndex_.end())
            if (MobDb::NameKey(it->second.name.c_str()).rfind(memory, 0) == 0)
                return &it->second;
        const auto it = byName_.find(memory);
        return it != byName_.end() ? &it->second : nullptr;
    }

    auto MobResistDb::NaturalMeva(int level) const -> int
    {
        if (mevaCaps_.empty())
            return -1;
        return mevaCaps_[static_cast<size_t>(std::clamp(level, 0, static_cast<int>(mevaCaps_.size()) - 1))];
    }
} // namespace farplaneui
