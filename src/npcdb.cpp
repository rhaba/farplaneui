/**
 * Farplane UI - NPC data loader (see npcdb.hpp; file format in tools/gen_npcs.py).
 */

#include "npcdb.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace farplaneui
{
    namespace
    {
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
        // A whole unsigned decimal number, or false.
        auto ToU32(const std::string& s, uint32_t& out) -> bool
        {
            if (s.empty() || s.size() > 10 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; }))
                return false;
            const unsigned long long v = std::strtoull(s.c_str(), nullptr, 10);
            if (v > 0xFFFFFFFFull)
                return false;
            out = static_cast<uint32_t>(v);
            return true;
        }
        auto ToPrice(const std::string& s, int32_t& out) -> bool
        {
            if (s == "-1")
                return out = -1, true;
            uint32_t v = 0;
            if (!ToU32(s, v) || v > 0x7FFFFFFFu)
                return false;
            out = static_cast<int32_t>(v);
            return true;
        }
        auto ZoneKey(uint32_t zone, const std::string& nameKey) -> std::string { return std::to_string(zone) + ":" + nameKey; }

        // Guild ranks by xi.craftRank value (scripts/enum/craft_rank.lua).
        constexpr const char* kRanks[] = {"Amateur", "Recruit", "Initiate", "Novice", "Apprentice", "Journeyman", "Craftsman", "Artisan",
            "Adept", "Veteran", "Expert", "Authority", "Luminary", "Master", "Grandmaster"};
        auto RankName(const std::string& cond) -> const char*
        {
            uint32_t r = 0;
            if (cond.size() < 2 || cond[0] != 'r' || !ToU32(cond.substr(1), r) || r >= std::size(kRanks))
                return nullptr;
            return kRanks[r];
        }
    } // namespace

    auto NpcDb::Key(const char* name) -> std::string
    {
        std::string k;
        for (const char* p = name != nullptr ? name : ""; *p != '\0'; ++p)
            if (std::isalnum(static_cast<unsigned char>(*p)))
                k += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
            else if (*p == '?')
                k += '?'; // "???" spots have no letters at all
        return k;
    }

    auto NpcDb::Parse(std::istream& in) -> bool
    {
        byKey_.clear();
        count_ = skipped_ = 0;
        std::string line;
        bool header = false;
        NpcRecord* rec = nullptr;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back(); // the release copies the working tree, which git may check out with CRLF
            if (line.empty() || line[0] == '#')
                continue;
            const auto f = Split(line);
            if (!header)
            {
                uint32_t v = 0;
                if (f.size() < 2 || f[0] != "FPNPC" || !ToU32(f[1], v))
                {
                    status_ = "not an npcs.dat (no FPNPC header)";
                    return false;
                }
                if (v != static_cast<uint32_t>(kFormatVersion))
                {
                    status_ = "npcs.dat is format " + f[1] + ", this build reads " + std::to_string(kFormatVersion);
                    return false;
                }
                header = true;
                continue;
            }
            uint32_t a = 0, b = 0;
            int32_t price = 0;
            if (f[0] == "N" && f.size() >= 3 && ToU32(f[1], a) && !f[2].empty())
            {
                auto& list = byKey_[ZoneKey(a, Key(f[2].c_str()))];
                list.push_back(NpcRecord{});
                rec = &list.back();
                rec->name = f[2];
                ++count_;
            }
            else if (rec == nullptr)
                ++skipped_;
            else if (f[0] == "D")
            {
                for (size_t i = 1; i < f.size(); ++i)
                    if (ToU32(f[i], a))
                        rec->ids.push_back(a);
            }
            else if (f[0] == "S" && f.size() >= 2)
            {
                rec->hasShop = true;
                const std::string& fl = f[1];
                rec->shop.pricesVary  = fl.find('P') != std::string::npos;
                rec->shop.guild       = fl.find('G') != std::string::npos;
                rec->shop.conditional = fl.find('C') != std::string::npos;
                rec->shop.regional    = fl.find('R') != std::string::npos;
                rec->shop.region      = f.size() > 2 ? f[2] : std::string();
            }
            else if (f[0] == "I" && f.size() >= 3 && rec->hasShop && ToU32(f[1], b) && ToPrice(f[2], price))
                rec->shop.items.push_back(NpcShopItem{b, price, f.size() > 3 ? f[3] : std::string()});
            else if (f[0] == "T")
            {
                rec->trades = true;
                for (size_t i = 1; i < f.size(); ++i)
                    if (ToU32(f[i], b))
                        rec->tradeItems.push_back(b);
            }
            else
                ++skipped_;
        }
        if (!header)
        {
            status_ = "npcs.dat is empty";
            return false;
        }
        status_ = std::to_string(count_) + " NPCs" + (skipped_ != 0 ? ", " + std::to_string(skipped_) + " bad lines skipped" : std::string());
        return true;
    }

    auto NpcDb::Load(const std::string& path) -> bool
    {
        if (path == path_)
            return count_ != 0;
        path_ = path;
        std::ifstream in(path, std::ios::binary);
        if (!in)
        {
            byKey_.clear();
            count_ = 0;
            status_ = "cannot open " + path;
            return false;
        }
        return Parse(in);
    }

    auto NpcDb::Find(uint32_t zone, const char* name, uint32_t serverId) const -> const NpcRecord*
    {
        const auto it = byKey_.find(ZoneKey(zone, Key(name)));
        if (it == byKey_.end())
            return nullptr;
        const NpcRecord* anyId = nullptr;
        for (const auto& r : it->second)
        {
            if (r.ids.empty())
                anyId = &r;
            else if (std::find(r.ids.begin(), r.ids.end(), serverId) != r.ids.end())
                return &r;
        }
        return anyId; // a shared name and an id no record lists: no guess
    }

    auto NpcConditionShort(const std::string& cond) -> std::string
    {
        if (cond == "n1")
            return "nation 1st";
        if (cond == "n2")
            return "nation top 2";
        if (cond == "k")
            return "key item";
        if (cond == "c")
            return "sometimes";
        if (const char* rank = RankName(cond))
            return rank;
        return {};
    }

    auto NpcConditionLong(const std::string& cond) -> std::string
    {
        if (cond == "n1")
            return "Only for citizens, while the nation is 1st in conquest";
        if (cond == "n2")
            return "Only while the nation is 1st or 2nd in conquest";
        if (cond == "k")
            return "Needs a key item";
        if (cond == "c")
            return "Stocked only when the script's condition is met (conquest, missions, ...)";
        if (const char* rank = RankName(cond))
            return std::string("Needs guild rank ") + rank;
        return {};
    }

    auto NpcPriceText(int32_t price) -> std::string
    {
        if (price < 0)
            return "prices vary";
        std::string digits = std::to_string(price), out;
        for (size_t i = 0; i < digits.size(); ++i)
        {
            if (i != 0 && (digits.size() - i) % 3 == 0)
                out += ',';
            out += digits[i];
        }
        return out + " gil";
    }
} // namespace farplaneui
