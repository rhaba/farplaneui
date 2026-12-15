/**
 * Farplane UI - Phoenix Tracker panel.
 *
 * A second panel on the right edge. Opening one closes the other. Both use the shared edge tab.
 * Counts come from the packets the game already receives. Today's totals start from
 * Phoenix Tracker's saved files (config\addons\phoenixtracker) and from this plugin's
 * own copy, then move as packets arrive. This does not write the addon's files.
 *
 * Phoenix Tracker is by Skold, Grimwald, and Slowed:
 * https://github.com/Skold177/PhoenixTracker
 * Catch odds, hook alerts, and skill-up chances follow that addon. The fish tables
 * are compiled from its fishdata. The two wav cues stay in the addon's audio folder.
 * This does not write the addon's files.
 *
 * Panel art is the Ember tracker set: resources\farplaneui\ember_dock\textures\tracker.
 * Close, collapse, and the alert toggles reuse the config button textures.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../ember_rail.h"
#include "../data/tracker_ids.hpp"
#include "tracker_pool.hpp"
#include "../fishcast.hpp"

#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <map>
#include <string>

namespace farplaneui
{
    namespace
    {
        constexpr int kFishCap = 200;
        constexpr int kDigCap  = 100;
        // A cast's lifecycle and the fishing messages live in fishcast.hpp (tested by tools/test_fishcast.cpp).
        using fishcast::FeelingName;
        using fishcast::FreeCatch;
        using fishcast::HookName;
        static_assert(std::size(fishpool::Pool{}.kind) == fishcast::kBiteKinds, "fishpool and fishcast agree on the bite kinds");
        constexpr uint16_t kGreens = 4545;
        constexpr int kStableZone[] = {230, 234, 241};
        constexpr int kStableEvent[] = {846, 534, 761};

        auto Now(void) -> double { return static_cast<double>(::GetTickCount64()) / 1000.0; }
        auto U16(const uint8_t* d, uint32_t size, uint32_t off) -> uint32_t
        {
            return off + 2 <= size ? static_cast<uint32_t>(d[off]) | (static_cast<uint32_t>(d[off + 1]) << 8) : 0u;
        }
        auto U32(const uint8_t* d, uint32_t size, uint32_t off) -> uint32_t
        {
            return off + 4 <= size ? static_cast<uint32_t>(d[off]) | (static_cast<uint32_t>(d[off + 1]) << 8) |
                                         (static_cast<uint32_t>(d[off + 2]) << 16) | (static_cast<uint32_t>(d[off + 3]) << 24)
                                   : 0u;
        }
        // The fishing cues FarplaneUI installs (from the PhoenixTracker addon), under the Ashita folder.
        constexpr const char* kFishingClips = "resources\\farplaneui\\sounds\\fishing";
        auto Install(host::Core* core) -> std::string
        {
            std::string dir = core != nullptr ? core->GetInstallPath() : std::string();
            while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
                dir.pop_back();
            return dir.empty() ? dir : dir + "\\";
        }
        auto Today(void) -> std::string
        {
            std::time_t t = std::time(nullptr) + 9 * 3600;
            std::tm tm{};
            ::gmtime_s(&tm, &t);
            char b[16]{};
            ::sprintf_s(b, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            return b;
        }
        auto ResetSeconds(void) -> int
        {
            const std::time_t jst = std::time(nullptr) + 9 * 3600;
            return static_cast<int>(86400 - (jst % 86400));
        }
        void FormatLeft(char* b, size_t n, int sec)
        {
            if (sec < 0)
                sec = 0;
            const int h = sec / 3600, m = (sec % 3600) / 60, s = sec % 60;
            if (h > 0)
                ::sprintf_s(b, n, "%dh %02dm", h, m);
            else
                ::sprintf_s(b, n, "%dm %02ds", m, s);
        }
        auto FishBase(int zone) -> int
        {
            const auto* begin = trackdata::kFishZones;
            const auto* end   = begin + std::size(trackdata::kFishZones);
            const auto* it    = std::lower_bound(begin, end, static_cast<uint16_t>(zone), [](const trackdata::FishZone& z, uint16_t w) { return z.zone < w; });
            return it != end && it->zone == static_cast<uint16_t>(zone) ? it->base : -1;
        }
        auto DigOf(int zone) -> const trackdata::DigZone*
        {
            const auto* begin = trackdata::kDigZones;
            const auto* end   = begin + std::size(trackdata::kDigZones);
            const auto* it    = std::lower_bound(begin, end, static_cast<uint16_t>(zone), [](const trackdata::DigZone& z, uint16_t w) { return z.zone < w; });
            return it != end && it->zone == static_cast<uint16_t>(zone) ? it : nullptr;
        }
        auto HelmOf(uint32_t npc) -> const trackdata::HelmPoint*
        {
            const auto* begin = trackdata::kHelmPoints;
            const auto* end   = begin + std::size(trackdata::kHelmPoints);
            const auto* it    = std::lower_bound(begin, end, npc, [](const trackdata::HelmPoint& p, uint32_t n) { return p.npc < n; });
            return it != end && it->npc == npc ? it : nullptr;
        }
        auto HelmHere(int zone, int kind) -> bool
        {
            for (const auto& p : trackdata::kHelmPoints)
                if (p.zone == static_cast<uint16_t>(zone) && p.kind == static_cast<uint8_t>(kind))
                    return true;
            return false;
        }
        auto ReadAll(const std::string& path) -> std::string
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return {};
            return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        auto BraceAt(const std::string& s, size_t brace) -> std::string
        {
            if (brace >= s.size() || s[brace] != '{')
                return {};
            int depth = 0;
            for (size_t i = brace; i < s.size(); ++i)
            {
                if (s[i] == '{')
                    ++depth;
                else if (s[i] == '}' && --depth == 0)
                    return s.substr(brace, i - brace + 1);
            }
            return {};
        }
        auto LabelBlock(const std::string& file, const std::string& label) -> std::string
        {
            const std::string key = "[\"" + label + "\"]";
            const size_t at       = file.find(key);
            if (at == std::string::npos)
                return {};
            const size_t br = file.find('{', at + key.size());
            return br == std::string::npos ? std::string() : BraceAt(file, br);
        }
        auto FieldStr(const std::string& b, const char* key) -> std::string
        {
            const std::string forms[] = {std::string(key) + " = \"", std::string("[\"") + key + "\"]=\"", std::string("[\"") + key + "\"] = \""};
            for (const auto& f : forms)
            {
                const size_t p = b.find(f);
                if (p == std::string::npos)
                    continue;
                const size_t e = b.find('"', p + f.size());
                if (e != std::string::npos)
                    return b.substr(p + f.size(), e - (p + f.size()));
            }
            return {};
        }
        auto CleanTarget(std::string text) -> std::string
        {
            std::string out;
            out.reserve(text.size());
            for (char c : text)
            {
                if (c == '\r' || c == '\n' || c == '\t')
                    continue;
                out.push_back(c);
                if (out.size() >= 48)
                    break;
            }
            return out;
        }
        auto IsWav(const std::string& path) -> bool
        {
            return path.size() >= 4 && ::_stricmp(path.c_str() + path.size() - 4, ".wav") == 0;
        }
        auto CleanWav(std::string text) -> std::string
        {
            std::string out;
            out.reserve(text.size());
            for (char c : text)
            {
                if (c == '\r' || c == '\n' || c == '\t')
                    continue;
                out.push_back(c);
                if (out.size() >= MAX_PATH - 1)
                    break;
            }
            const bool absolute = (out.size() > 2 && out[1] == ':') || (out.size() > 2 && out[0] == '\\' && out[1] == '\\');
            return absolute && IsWav(out) ? out : std::string();
        }
        auto FileLeaf(const std::string& path) -> std::string
        {
            const size_t slash = path.find_last_of("\\/");
            std::string leaf   = slash == std::string::npos ? path : path.substr(slash + 1);
            if (leaf.size() > 22)
                leaf = leaf.substr(0, 19) + "...";
            return leaf;
        }
        auto FieldInt(const std::string& b, const char* key, int& out) -> bool
        {
            const std::string forms[] = {std::string(key) + " = ", std::string("[\"") + key + "\"]=", std::string("[\"") + key + "\"] = "};
            for (const auto& f : forms)
            {
                size_t p = b.find(f);
                if (p == std::string::npos)
                    continue;
                p += f.size();
                while (p < b.size() && std::isspace(static_cast<unsigned char>(b[p])) != 0)
                    ++p;
                if (p < b.size() && (b[p] == '-' || std::isdigit(static_cast<unsigned char>(b[p])) != 0))
                {
                    out = std::atoi(b.c_str() + p);
                    return true;
                }
            }
            return false;
        }
        void ReadItems(const std::string& block, std::map<uint16_t, int>& items)
        {
            const std::string forms[] = {"catches = {", "items = {", "[\"catches\"]={", "[\"items\"]={", "[\"catches\"] = {", "[\"items\"] = {"};
            std::string sub;
            for (const auto& f : forms)
            {
                const size_t p = block.find(f);
                if (p == std::string::npos)
                    continue;
                sub = BraceAt(block, p + f.size() - 1);
                break;
            }
            if (sub.empty())
                return;
            for (size_t p = 0; p < sub.size();)
            {
                const size_t br = sub.find('[', p);
                if (br == std::string::npos)
                    break;
                if (br + 1 < sub.size() && sub[br + 1] == '"')
                {
                    p = br + 1;
                    continue;
                }
                char* end = nullptr;
                const long id = std::strtol(sub.c_str() + br + 1, &end, 10);
                if (end == sub.c_str() + br + 1)
                {
                    p = br + 1;
                    continue;
                }
                const size_t from = static_cast<size_t>(end - sub.c_str());
                const size_t eq   = sub.find('=', from);
                if (eq == std::string::npos || eq > from + 8)
                {
                    p = br + 1;
                    continue;
                }
                const int qty = std::atoi(sub.c_str() + eq + 1);
                if (id > 0 && id < 65535 && qty > 0)
                {
                    const auto key = static_cast<uint16_t>(id);
                    items[key]     = std::max(items[key], qty);
                }
                p = eq + 1;
            }
        }
        auto IndexBlock(const std::string& b, int index) -> std::string
        {
            const std::string key = "[" + std::to_string(index) + "]";
            for (size_t p = 0; (p = b.find(key, p)) != std::string::npos; p += key.size())
            {
                size_t q = p + key.size();
                while (q < b.size() && std::isspace(static_cast<unsigned char>(b[q])) != 0)
                    ++q;
                if (q >= b.size() || b[q] != '=')
                    continue;
                const size_t br = b.find('{', q);
                if (br != std::string::npos && br < q + 6)
                    return BraceAt(b, br);
            }
            return {};
        }
        auto CharacterDir(const std::string& root, const char* name) -> std::string
        {
            if (root.empty() || name == nullptr || name[0] == '\0')
                return {};
            const std::string pattern = root + "config\\addons\\phoenixtracker\\" + name + "_*";
            WIN32_FIND_DATAA fd{};
            const HANDLE h = ::FindFirstFileA(pattern.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE)
                return {};
            std::string best;
            FILETIME bestTime{};
            do
            {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    continue;
                const std::string folder = fd.cFileName;
                const size_t us          = folder.rfind('_');
                if (us == std::string::npos || us == 0 || folder.compare(0, us, name) != 0)
                    continue;
                bool digits = us + 1 < folder.size();
                for (size_t i = us + 1; digits && i < folder.size(); ++i)
                    digits = std::isdigit(static_cast<unsigned char>(folder[i])) != 0;
                if (!digits)
                    continue;
                if (best.empty() || ::CompareFileTime(&fd.ftLastWriteTime, &bestTime) > 0)
                {
                    best     = root + "config\\addons\\phoenixtracker\\" + folder + "\\";
                    bestTime = fd.ftLastWriteTime;
                }
            } while (::FindNextFileA(h, &fd) != 0);
            ::FindClose(h);
            return best;
        }
        auto QuotedSetting(const std::string& file, const char* key) -> std::string
        {
            const std::string pat = std::string("settings[\"") + key + "\"] = \"";
            const size_t p        = file.find(pat);
            if (p == std::string::npos)
                return {};
            const size_t e = file.find('"', p + pat.size());
            return e == std::string::npos ? std::string() : file.substr(p + pat.size(), e - (p + pat.size()));
        }
        auto WeatherName(int id) -> const char*
        {
            static const char* k[] = {"Clear", "Sunshine", "Clouds", "Fog", "Hot Spell", "Heat Wave", "Rain", "Squall", "Dust Storm", "Sand Storm", "Wind",
                "Gales", "Snow", "Blizzards", "Thunder", "Thunderstorms", "Auroras", "Stellar Glare", "Gloom", "Darkness"};
            return id >= 0 && id < static_cast<int>(std::size(k)) ? k[id] : "unknown";
        }
        auto RankName(int level) -> const char*
        {
            static const char* k[] = {"Amateur", "Recruit", "Initiate", "Novice", "Apprentice", "Journeyman", "Craftsman", "Artisan", "Adept", "Veteran", "Expert"};
            const int r            = level < 0 ? 0 : std::min(10, level / 10);
            return k[r];
        }
        auto TabOf(const std::string& s) -> int
        {
            if (s == "fish" || s == "fishing")
                return 0;
            if (s == "dig" || s == "digging")
                return 1;
            if (s == "harvest" || s == "harvesting")
                return 2;
            if (s == "log" || s == "logging")
                return 3;
            if (s == "mine" || s == "mining")
                return 4;
            if (s == "excavate" || s == "excavation")
                return 5;
            return -1;
        }
        auto HelmKind(int tab) -> int
        {
            switch (tab)
            {
            case 2: return 1;
            case 5: return 2;
            case 3: return 3;
            case 4: return 4;
            default: return 0;
            }
        }
        auto TabForKind(int kind) -> int
        {
            switch (kind)
            {
            case 1: return 2;
            case 2: return 5;
            case 3: return 3;
            case 4: return 4;
            default: return 2;
            }
        }
        auto CountItem(IInventory* inv, uint16_t id, const int* bags, int bagCount) -> int
        {
            if (inv == nullptr || id == 0)
                return 0;
            int total = 0;
            for (int b = 0; b < bagCount; ++b)
            {
                const uint32_t slots = inv->GetContainerCountMax(static_cast<uint32_t>(bags[b]));
                for (uint32_t i = bags[b] == 0 ? 1u : 0u; i <= slots && i <= 80; ++i)
                {
                    const auto* it = inv->GetContainerItem(static_cast<uint32_t>(bags[b]), i);
                    if (it != nullptr && it->Id == id)
                        total += static_cast<int>(it->Count);
                }
            }
            return total;
        }
        auto Equipped(IInventory* inv, int slot) -> uint16_t
        {
            if (inv == nullptr)
                return 0;
            const auto* e = inv->GetEquippedItem(static_cast<uint32_t>(slot));
            if (e == nullptr || e->Index == 0)
                return 0;
            const auto* it = inv->GetContainerItem((e->Index & 0xFF00u) >> 8, e->Index & 0xFFu);
            return it != nullptr && it->Id != 0 && it->Id != 0xFFFF ? it->Id : 0;
        }
    } // namespace

    struct TrackerModule::Impl
    {
        struct Tally
        {
            std::string day;
            int points{0}, thrown{0}, attempts{0}, nothing{0}, broken{0};
            std::map<uint16_t, int> items;
        };
        struct DigSession
        {
            int digs{0}, found{0}, nothing{0}, tooClose{0}, afterCap{0};
            double started{0};
        };
        struct HelmSession
        {
            int attempts{0}, finds{0}, nothing{0}, broken{0};
            double started{0};
        };
        using Out = fishcast::Out;
        struct Pend
        {
            double at{0};
            std::string day;
            bool capped{false}, close{false};
        };

        bool show_{true}, open_{false}, auto_{true};
        int tab_{0};
        float slide_{0}, scroll_{0}, contentH_{240};
        double lastAt_{0}, gearAt_{0}, savedAt_{0};
        bool stateDirty_{false}, haveChar_{false};
        std::string who_, path_;
        Tally fish_, dig_, helm_[5];
        fishcast::Casts casts_{}; // the open cast and the fishing session
        DigSession digSes_{};
        HelmSession helmSes_[5]{};
        int wing_{-1};
        bool fishLimit_{false}, digLimit_{false};
        int anim_{-1}, hook_{-1}, feeling_{-1};
        bool fishing_{false};
        std::deque<Pend> pending_;
        double zoneInAt_{0}, lastDigAt_{0};
        float spotX_{0}, spotY_{0}, spotZ_{0};
        bool spotOn_{false};
        int weather_{-1};
        uint16_t dupSeq_{0};
        uint32_t dupNpc_{0}, dupItem_{0};
        double dupAt_{0};
        std::string rod_{"none"}, bait_{"none"}, zone_{"-"};
        int baitLeft_{0}, greens_{0}, tools_{0}, fishSkill_{-1}, fishRank_{0};
        uint16_t rodId_{0}, baitId_{0}, bodyId_{0};
        bool vib_[fishcast::kBiteKinds]{true, true, true, true}, vibNone_{false};
        bool want_[fishcast::kBiteKinds]{true, true, true, true}, breakLine_{false};
        bool tts_{false}, ttsRelease_{true}, targetOpen_{false}, alertsOpen_{true}, noPad_{false};
        std::string ttsTarget_, cueFish_, cueRelease_;
        HWND wavHwnd_{nullptr};
        HMODULE wavInst_{nullptr};
        bool wavClass_{false}, wavBusy_{false}, wavReady_{false};
        int wavReadySlot_{0};
        std::string wavReadyPath_;
        Context* wavCtx_{nullptr};
        float skillMult_{1.0f};
        fishpool::Pool hookPool_{}, livePool_{};
        float hookX_{48.0f}, hookY_{80.0f};
        double poolAt_{0}, rumbleUntil_{0};
        HMODULE xinputLib_{nullptr}, winmm_{nullptr};
        struct PadMotor
        {
            unsigned short left;
            unsigned short right;
        };
        using XInputSetFn = unsigned long(__stdcall*)(unsigned long, PadMotor*);
        using PlayFn      = int(__stdcall*)(const char*, void*, unsigned int);
        XInputSetFn xinput_{nullptr};
        PlayFn play_{nullptr};
        bool xinputTried_{false}, winmmTried_{false};
        std::map<uint32_t, std::string> names_;
        ~Impl()
        {
            CloseWavWindow();
            StopAlerts();
        }

        auto ItemName(Context& ctx, uint32_t id) -> std::string
        {
            const auto it = names_.find(id);
            if (it != names_.end())
                return it->second;
            std::string name = "Item " + std::to_string(id);
            if (ctx.core != nullptr)
                if (host::Item* item = ctx.core->GetResourceManager()->GetItemById(id); item != nullptr && item->Name[0] != nullptr && item->Name[0][0] != '\0')
                    name = item->Name[0];
            names_[id] = name;
            return name;
        }
        void EnsureDay(void)
        {
            const std::string day = Today();
            auto roll             = [&](Tally& t) {
                if (t.day == day)
                    return;
                t       = {};
                t.day   = day;
                stateDirty_ = true;
            };
            roll(fish_);
            roll(dig_);
            for (int i = 1; i <= 4; ++i)
                roll(helm_[i]);
            if (fish_.points < kFishCap)
                fishLimit_ = false;
            if (dig_.points < kDigCap)
                digLimit_ = false;
        }
        void Write(void)
        {
            if (who_.empty() || path_.empty())
                return;
            EnsureDay();
            std::ofstream out(path_, std::ios::trunc);
            if (!out)
                return;
            out << "day=" << Today() << "\nwing=" << wing_ << "\n";
            out << "fish=" << fish_.points << "\n";
            for (const auto& [id, n] : fish_.items)
                out << "fishi=" << id << "," << n << "\n";
            out << "dig=" << dig_.points << "\ndigt=" << dig_.thrown << "\n";
            for (const auto& [id, n] : dig_.items)
                out << "digi=" << id << "," << n << "\n";
            for (int i = 1; i <= 4; ++i)
            {
                const Tally& h = helm_[i];
                out << "h" << i << "=" << h.points << "," << h.attempts << "," << h.nothing << "," << h.broken << "\n";
                for (const auto& [id, n] : h.items)
                    out << "hi" << i << "=" << id << "," << n << "\n";
            }
            stateDirty_ = false;
            savedAt_    = Now();
        }
        void ReadOurs(void)
        {
            std::ifstream in(path_);
            if (!in)
                return;
            const std::string today = Today();
            std::string line, day;
            while (std::getline(in, line))
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (k == "day")
                    day = v;
                else if (k == "wing")
                    wing_ = std::max(wing_, std::atoi(v.c_str()));
            }
            if (day != today)
                return;
            in.clear();
            in.seekg(0);
            auto putItem = [](std::map<uint16_t, int>& items, const std::string& v) {
                const size_t c = v.find(',');
                if (c == std::string::npos)
                    return;
                const int id = std::atoi(v.c_str()), n = std::atoi(v.c_str() + c + 1);
                if (id > 0 && n > 0)
                    items[static_cast<uint16_t>(id)] = std::max(items[static_cast<uint16_t>(id)], n);
            };
            while (std::getline(in, line))
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (k == "fish")
                    fish_.points = std::max(fish_.points, std::atoi(v.c_str()));
                else if (k == "fishi")
                    putItem(fish_.items, v);
                else if (k == "dig")
                    dig_.points = std::max(dig_.points, std::atoi(v.c_str()));
                else if (k == "digt")
                    dig_.thrown = std::max(dig_.thrown, std::atoi(v.c_str()));
                else if (k == "digi")
                    putItem(dig_.items, v);
                else if (k.size() == 2 && k[0] == 'h' && k[1] >= '1' && k[1] <= '4')
                {
                    Tally& h = helm_[k[1] - '0'];
                    int pts = 0, att = 0, noth = 0, brk = 0;
                    ::sscanf_s(v.c_str(), "%d,%d,%d,%d", &pts, &att, &noth, &brk);
                    h.points   = std::max(h.points, pts);
                    h.attempts = std::max(h.attempts, att);
                    h.nothing  = std::max(h.nothing, noth);
                    h.broken   = std::max(h.broken, brk);
                }
                else if (k.size() == 3 && k[0] == 'h' && k[1] == 'i' && k[2] >= '1' && k[2] <= '4')
                    putItem(helm_[k[2] - '0'].items, v);
            }
            fish_.day = dig_.day = today;
            for (int i = 1; i <= 4; ++i)
                helm_[i].day = today;
        }
        void ReadAddon(Context& ctx)
        {
            const std::string root = Install(ctx.core);
            if (root.empty() || who_.empty())
                return;
            const std::string dir   = root + "config\\addons\\phoenixtracker\\";
            const std::string setup = ReadAll(CharacterDir(root, who_.c_str()) + "settings.lua");
            std::string fishLabel   = QuotedSetting(setup, "account");
            std::string digLabel    = QuotedSetting(setup, "dig_account");
            if (fishLabel.empty())
                fishLabel = who_;
            if (digLabel.empty())
                digLabel = who_;
            const std::string today = Today();
            const std::string fishB = LabelBlock(ReadAll(dir + "fish_daily.lua"), fishLabel);
            if (FieldStr(fishB, "day") == today)
            {
                int pts = 0;
                if (FieldInt(fishB, "points", pts))
                    fish_.points = std::max(fish_.points, pts);
                ReadItems(fishB, fish_.items);
                fish_.day = today;
            }
            const std::string digB = LabelBlock(ReadAll(dir + "dig_daily.lua"), digLabel);
            if (FieldStr(digB, "day") == today)
            {
                int finds = 0, thrown = 0;
                if (FieldInt(digB, "finds", finds))
                    dig_.points = std::max(dig_.points, finds);
                if (FieldInt(digB, "thrown", thrown))
                    dig_.thrown = std::max(dig_.thrown, thrown);
                ReadItems(digB, dig_.items);
                dig_.day = today;
            }
            const std::string helmB = LabelBlock(ReadAll(dir + "helm_daily.lua"), who_);
            for (int kind = 1; kind <= 4; ++kind)
            {
                const std::string one = IndexBlock(helmB, kind);
                if (FieldStr(one, "day") != today)
                    continue;
                Tally& h = helm_[kind];
                int v    = 0;
                if (FieldInt(one, "finds", v))
                    h.points = std::max(h.points, v);
                if (FieldInt(one, "attempts", v))
                    h.attempts = std::max(h.attempts, v);
                if (FieldInt(one, "nothing", v))
                    h.nothing = std::max(h.nothing, v);
                if (FieldInt(one, "broken", v))
                    h.broken = std::max(h.broken, v);
                ReadItems(one, h.items);
                h.day = today;
            }
            const std::string wingB = LabelBlock(ReadAll(dir + "wing.lua"), who_);
            int level               = -1;
            if (FieldInt(wingB, "level", level))
                wing_ = std::max(wing_, level);
            fishLimit_ = fish_.points >= kFishCap;
            digLimit_  = dig_.points >= kDigCap;
        }
        void Bind(Context& ctx, const std::string& name)
        {
            who_  = name;
            path_.clear();
            names_.clear();
            fish_ = {};
            dig_  = {};
            for (int i = 1; i <= 4; ++i)
                helm_[i] = {};
            wing_ = -1;
            const std::string dir = Install(ctx.core) + "config\\farplaneui";
            ::CreateDirectoryA(dir.c_str(), nullptr);
            path_ = dir + "\\tracker_" + who_ + ".txt";
            ReadOurs();
            ReadAddon(ctx);
            EnsureDay();
            haveChar_   = true;
            stateDirty_ = true;
        }
        void Note(Context&)
        {
            // Frame writes the tally once the 0.4 s quiet period has passed. Writing here
            // truncates the file on the packet callback.
            stateDirty_ = true;
        }
        void UseTab(int tab)
        {
            if (auto_)
                tab_ = tab;
        }
        auto Me(Context& ctx) -> uint32_t
        {
            auto* party = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
            return party != nullptr ? party->GetMemberServerId(0) : 0u;
        }
        auto Zone(Context& ctx) -> int
        {
            auto* party = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
            return party != nullptr ? static_cast<int>(party->GetMemberZone(0)) : 0;
        }
        auto SpotOf(Context& ctx) -> bool
        {
            auto* mm = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            if (mm == nullptr || mm->GetParty() == nullptr || mm->GetEntity() == nullptr)
                return false;
            const uint32_t idx = mm->GetParty()->GetMemberTargetIndex(0);
            if (mm->GetEntity()->GetRawEntity(idx) == nullptr)
                return false;
            spotX_ = mm->GetEntity()->GetLocalPositionX(idx);
            spotY_ = mm->GetEntity()->GetLocalPositionY(idx);
            spotZ_ = mm->GetEntity()->GetLocalPositionZ(idx);
            return true;
        }
        void FishMessage(Context& ctx, int msg, uint16_t id, uint32_t size, const uint8_t* data)
        {
            if (HookName(msg) != nullptr)
            {
                if (!casts_.Bite(Now()))
                    return;
                hook_     = msg;
                feeling_  = -1;
                hookPool_ = MakePool(ctx, true);
                livePool_ = hookPool_;
                poolAt_   = Now();
                const int kind = fishpool::KindOf(msg);
                if (const fishcast::Pulse* p = fishcast::BitePulse(kind, vib_))
                    Pulse(*p);
                const bool known   = kind >= 0 && kind < fishcast::kBiteKinds;
                const bool canBite = known && fishcast::CanBite(hookPool_.kind[kind], ttsTarget_);
                switch (fishcast::ClipFor({tts_, ttsTarget_, ttsRelease_}, known, canBite))
                {
                case fishcast::Clip::FishOn: Cue(ctx, 0); break;
                case fishcast::Clip::Release: Cue(ctx, 1); break;
                case fishcast::Clip::None: break;
                }
                UseTab(0);
                return;
            }
            if (FeelingName(msg) != nullptr)
            {
                if (hook_ >= 0)
                    feeling_ = msg;
                return;
            }
            const Out outcome = fishcast::OutcomeOf(msg);
            if (outcome == Out::None)
                return;
            hook_ = feeling_ = -1;
            if (!casts_.Record(outcome, true, Now()))
                return;
            UseTab(0);
            if (const fishcast::Pulse* p = fishcast::EndPulse(msg, vibNone_))
                Pulse(*p);
            if (id == 0x027 && outcome == Out::Caught)
            {
                const uint32_t item = U32(data, size, 0x10);
                uint32_t qty        = msg == fishcast::kMsgMulti ? U32(data, size, 0x14) : 1u;
                if (qty < 1 || qty > 99)
                    qty = 1;
                if (item != 0 && item < 65535)
                {
                    fish_.items[static_cast<uint16_t>(item)] += static_cast<int>(qty);
                    if (!FreeCatch(item))
                    {
                        ++fish_.points;
                        casts_.AddPoint();
                        if (fish_.points >= kFishCap && !fishLimit_)
                        {
                            fishLimit_ = true;
                            char left[24]{};
                            FormatLeft(left, sizeof left, ResetSeconds());
                            ctx.Print(std::string("Tracker: fishing limit reached (200). Resets in ") + left + ".");
                        }
                    }
                    Note(ctx);
                }
            }
        }
        void OnDig(Context& ctx)
        {
            EnsureDay();
            if (digSes_.started == 0)
                digSes_.started = Now();
            ++digSes_.digs;
            lastDigAt_ = Now();
            Pend dig;
            dig.at  = lastDigAt_;
            dig.day = Today();
            if (dig_.points >= kDigCap)
                dig.capped = true;
            else
            {
                const float x = spotX_, y = spotY_, z = spotZ_;
                const bool had = spotOn_;
                if (SpotOf(ctx))
                {
                    const float dx = spotX_ - x, dy = spotY_ - y, dz = spotZ_ - z;
                    if (had && std::sqrt(dx * dx + dy * dy + dz * dz) < 4.0f)
                    {
                        dig.close = true;
                        spotX_ = x;
                        spotY_ = y;
                        spotZ_ = z;
                    }
                    else
                        spotOn_ = true;
                }
            }
            pending_.push_back(dig);
            UseTab(1);
        }
        auto TakeDig(void) -> Pend
        {
            const double now = Now();
            while (!pending_.empty() && now - pending_.front().at > 10.0)
                pending_.pop_front();
            if (pending_.empty())
                return {};
            const Pend dig = pending_.front();
            pending_.pop_front();
            return dig;
        }
        void DigFind(Context& ctx, uint32_t item, bool thrown)
        {
            EnsureDay();
            const Pend dig = TakeDig();
            if (!thrown && dig.at == 0.0)
                return;
            ++digSes_.found;
            if (dig.at == 0.0 || dig.day == dig_.day)
            {
                ++dig_.points;
                if (thrown)
                    ++dig_.thrown;
                else if (item != 0 && item < 65535)
                    dig_.items[static_cast<uint16_t>(item)] += 1;
                if (dig_.points >= kDigCap && !digLimit_)
                {
                    digLimit_ = true;
                    char left[24]{};
                    FormatLeft(left, sizeof left, ResetSeconds());
                    ctx.Print(std::string("Tracker: digging limit reached (100). Resets in ") + left + ".");
                }
                Note(ctx);
            }
        }
        void HelmResult(Context& ctx, int kind, uint32_t item, bool broke, bool lost)
        {
            EnsureDay();
            HelmSession& ses = helmSes_[kind];
            Tally& tally     = helm_[kind];
            if (ses.started == 0)
                ses.started = Now();
            ++ses.attempts;
            ++tally.attempts;
            if (broke)
            {
                ++ses.broken;
                ++tally.broken;
            }
            if (item == 0 || lost)
            {
                ++ses.nothing;
                ++tally.nothing;
            }
            else if (item < 65535)
            {
                ++ses.finds;
                ++tally.points;
                tally.items[static_cast<uint16_t>(item)] += 1;
            }
            UseTab(TabForKind(kind));
            Note(ctx);
        }
        void RefreshGear(Context& ctx)
        {
            auto* mm = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            if (mm == nullptr)
                return;
            auto* inv = mm->GetInventory();
            auto* res = ctx.core->GetResourceManager();
            const uint16_t rod = Equipped(inv, 2), bait = Equipped(inv, 3);
            rod_  = "none";
            bait_ = "none";
            if (res != nullptr && rod != 0)
                if (host::Item* it = res->GetItemById(rod); it != nullptr && it->Name[0] != nullptr)
                    rod_ = it->Name[0];
            if (res != nullptr && bait != 0)
                if (host::Item* it = res->GetItemById(bait); it != nullptr && it->Name[0] != nullptr)
                    bait_ = it->Name[0];
            static const int kBags[] = {0, 8, 10, 11, 12, 13, 14, 15, 16};
            baitLeft_ = CountItem(inv, bait, kBags, static_cast<int>(std::size(kBags)));
            greens_   = CountItem(inv, kGreens, kBags, 1);
            const int kind = HelmKind(tab_);
            tools_     = kind != 0 ? CountItem(inv, trackdata::kHelmTool[kind], kBags, 1) : 0;
            fishSkill_ = -1;
            fishRank_  = 0;
            rodId_     = rod;
            baitId_    = bait;
            bodyId_    = Equipped(inv, 5);
            if (auto* player = mm->GetPlayer(); player != nullptr)
            {
                const auto craft = player->GetCraftSkill(0);
                fishSkill_       = static_cast<int>(craft.GetSkill());
                fishRank_        = static_cast<int>(craft.GetRank());
            }
            const int zone = Zone(ctx);
            zone_          = "-";
            if (res != nullptr && zone != 0)
                if (const char* zn = res->GetString("zones.names", static_cast<uint32_t>(zone)); zn != nullptr && zn[0] != '\0')
                    zone_ = zn;
            if (weather_ < 0)
                weather_ = mod::CurrentWeather();
            if (auto* ent = mm->GetEntity(); ent != nullptr && mm->GetParty() != nullptr)
            {
                const uint32_t idx = mm->GetParty()->GetMemberTargetIndex(0);
                const uint32_t st  = ent->GetRawEntity(idx) != nullptr ? ent->GetStatus(idx) : 0u;
                fishing_           = (st >= 38 && st <= 43) || (st >= 50 && st <= 53) || (st >= 56 && st <= 62);
            }
        }
        void Frame(Context& ctx)
        {
            wavCtx_ = &ctx;
            if (wavReady_)
            {
                wavReady_ = false;
                if (wavReadySlot_ == 1)
                    cueFish_ = std::move(wavReadyPath_);
                else if (wavReadySlot_ == 2)
                    cueRelease_ = std::move(wavReadyPath_);
                wavReadyPath_.clear();
                ctx.MarkDirty();
            }
            auto* party = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
            const char* me = party != nullptr ? party->GetMemberName(0) : nullptr;
            if (me != nullptr && me[0] != '\0' && who_ != me)
                Bind(ctx, me);
            const double now = Now();
            if (rumbleUntil_ > 0.0 && now >= rumbleUntil_)
                PulseStop();
            if (haveChar_)
                EnsureDay();
            casts_.Tick(now);
            if (!fishing_)
                hook_ = feeling_ = -1;
            if (stateDirty_ && now - savedAt_ > 0.4)
                Write();
            if (now - gearAt_ > 0.5)
            {
                gearAt_ = now;
                RefreshGear(ctx);
            }
            auto& rail = ember::rail::Get();
            rail.SetShown("tracker", show_);
            rail.SetWidth("tracker", 368.0f);
            const bool bite = HookName(hook_) != nullptr;
            rail.SetBadge("tracker", bite ? ember::rail::Badge{ember::rail::BadgeKind::Dot, 0} : ember::rail::Badge{});
            if (!show_ && rail.IsOpen("tracker"))
                rail.Close("tracker");
            const bool railOpen = rail.IsOpen("tracker");
            if (open_ != railOpen)
                open_ = railOpen;
        }
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
        {
            if (!haveChar_ || data == nullptr)
                return;
            const uint32_t me = Me(ctx);
            if (id == 0x00A)
            {
                zoneInAt_ = Now();
                lastDigAt_ = 0;
                spotOn_    = false;
                pending_.clear();
                if (size >= 0x6A)
                    weather_ = static_cast<int>(U16(data, size, 0x68));
                return;
            }
            if (id == 0x057 && size >= 0x0A)
            {
                weather_ = static_cast<int>(U16(data, size, 0x08));
                return;
            }
            if (id == 0x037 && size >= 0x31 && U32(data, size, 0x24) == me)
            {
                // The addon reads Lua byte 0x31, which is this offset.
                const int anim = data[0x30];
                const int prev = anim_;
                anim_          = anim;
                if (casts_.Animation(prev, anim, Now()))
                    hook_ = feeling_ = -1;
                return;
            }
            if (id == 0x052 && U32(data, size, 0x04) == 4)
            {
                casts_.End(Now()); // the line came in
                hook_ = feeling_ = -1;
                return;
            }
            if (id == 0x029 && U32(data, size, 0x08) == me && U32(data, size, 0x0C) == 48 && U16(data, size, 0x18) == 38)
            {
                casts_.AddSkill(static_cast<float>(U32(data, size, 0x10)) / 10.0f);
                return;
            }
            if ((id == 0x027 || id == 0x036 || id == 0x043) && U32(data, size, 0x04) == me)
            {
                const int base = FishBase(Zone(ctx));
                if (base >= 0 && size >= 0x0C)
                {
                    const int msg = static_cast<int>(U16(data, size, 0x0A) % 0x8000) - base;
                    if (msg >= 0 && msg <= 0x80)
                        FishMessage(ctx, msg, id, size, data);
                }
                if (id == 0x036)
                {
                    const auto* dig = DigOf(Zone(ctx));
                    if (dig != nullptr && U16(data, size, 0x0A) % 0x8000 == dig->nothing)
                    {
                        const Pend got = TakeDig();
                        ++digSes_.nothing;
                        if (got.capped)
                            ++digSes_.afterCap;
                        else if (got.close)
                            ++digSes_.tooClose;
                    }
                }
            }
            if (id == 0x034 && size >= 0x2E)
            {
                const int zone = static_cast<int>(U16(data, size, 0x2A));
                const int ev   = static_cast<int>(U16(data, size, 0x2C));
                for (int i = 0; i < 3; ++i)
                    if (kStableZone[i] == zone && kStableEvent[i] == ev)
                    {
                        const int level = std::clamp(static_cast<int>(U32(data, size, 0x0C)), 0, 100);
                        if (level != wing_)
                        {
                            wing_ = level;
                            ctx.Print("Tracker: wing skill " + std::to_string(wing_) + ".");
                            Note(ctx);
                        }
                    }
                const auto* point = HelmOf(U32(data, size, 0x04));
                if (point != nullptr && point->zone == static_cast<uint16_t>(Zone(ctx)) && point->event == static_cast<uint16_t>(ev))
                {
                    const uint16_t seq  = static_cast<uint16_t>(U16(data, size, 0x02));
                    const uint32_t npc  = point->npc;
                    const uint32_t item = U32(data, size, 0x08);
                    const double now    = Now();
                    if (seq != 0 && seq == dupSeq_ && npc == dupNpc_ && item == dupItem_ && now - dupAt_ < 30.0)
                        return;
                    dupSeq_  = seq;
                    dupNpc_  = npc;
                    dupItem_ = item;
                    dupAt_   = now;
                    HelmResult(ctx, point->kind, item, U32(data, size, 0x0C) != 0, U32(data, size, 0x10) != 0);
                }
                return;
            }
            if (id == 0x032 && size >= 0x0E)
            {
                const int zone = static_cast<int>(U16(data, size, 0x0A));
                const int ev   = static_cast<int>(U16(data, size, 0x0C));
                for (int i = 0; i < 3; ++i)
                    if (kStableZone[i] == zone && kStableEvent[i] == ev && wing_ != 0)
                    {
                        wing_ = 0;
                        ctx.Print("Tracker: wing skill 0.");
                        Note(ctx);
                    }
                return;
            }
            if (id == 0x02F && U32(data, size, 0x04) == me)
            {
                OnDig(ctx);
                return;
            }
            if (id == 0x02A && size >= 0x1C && U32(data, size, 0x04) == me)
            {
                const auto* dig = DigOf(Zone(ctx));
                if (dig == nullptr)
                    return;
                const uint32_t message = U16(data, size, 0x1A) % 0x8000;
                const uint32_t param   = U32(data, size, 0x08);
                if (message == dig->obtained)
                    DigFind(ctx, param, false);
                else if (message == dig->discard)
                    DigFind(ctx, param, true);
                else if (message == static_cast<uint32_t>(dig->skill) + 5u && param <= 100 && static_cast<int>(param) != wing_)
                {
                    wing_ = static_cast<int>(param);
                    ctx.Print("Tracker: wing skill " + std::to_string(wing_) + ".");
                    Note(ctx);
                }
            }
        }
        void EnsureXInput(void)
        {
            if (xinputTried_)
                return;
            xinputTried_ = true;
            const char* libs[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
            for (const char* name : libs)
            {
                HMODULE lib = ::LoadLibraryA(name);
                if (lib == nullptr)
                    continue;
                FARPROC proc = ::GetProcAddress(lib, "XInputSetState");
                if (proc == nullptr)
                {
                    ::FreeLibrary(lib);
                    continue;
                }
                static_assert(sizeof(proc) == sizeof(xinput_));
                std::memcpy(&xinput_, &proc, sizeof(xinput_));
                xinputLib_ = lib;
                return;
            }
        }
        void EnsureSound(void)
        {
            if (winmmTried_)
                return;
            winmmTried_ = true;
            winmm_ = ::LoadLibraryA("winmm.dll");
            if (winmm_ == nullptr)
                return;
            FARPROC proc = ::GetProcAddress(winmm_, "PlaySoundA");
            if (proc == nullptr)
            {
                ::FreeLibrary(winmm_);
                winmm_ = nullptr;
                return;
            }
            static_assert(sizeof(proc) == sizeof(play_));
            std::memcpy(&play_, &proc, sizeof(play_));
        }
        void PulseStop(void)
        {
            rumbleUntil_ = 0;
            if (xinput_ == nullptr)
                return;
            PadMotor motor{};
            for (unsigned long pad = 0; pad < 4; ++pad)
                xinput_(pad, &motor);
        }
        void StopAlerts(void)
        {
            if (xinput_ != nullptr)
            {
                PadMotor motor{};
                for (unsigned long pad = 0; pad < 4; ++pad)
                    xinput_(pad, &motor);
            }
            if (play_ != nullptr)
                play_(nullptr, nullptr, 0);
            rumbleUntil_ = 0;
            xinput_ = nullptr;
            play_   = nullptr;
            if (xinputLib_ != nullptr)
            {
                ::FreeLibrary(xinputLib_);
                xinputLib_ = nullptr;
            }
            if (winmm_ != nullptr)
            {
                ::FreeLibrary(winmm_);
                winmm_ = nullptr;
            }
            xinputTried_ = false;
            winmmTried_  = false;
        }
        void Pulse(const fishcast::Pulse& p) { Pulse(p.strong, p.weak, p.seconds); }
        void Pulse(int strong, int weak, double seconds)
        {
            EnsureXInput();
            if (xinput_ == nullptr)
            {
                noPad_ = true;
                return;
            }
            PadMotor motor{static_cast<unsigned short>(std::clamp(strong, 0, 255) * 257), static_cast<unsigned short>(std::clamp(weak, 0, 255) * 257)};
            bool sent = false;
            for (unsigned long pad = 0; pad < 4; ++pad)
                if (xinput_(pad, &motor) == 0)
                    sent = true;
            if (!sent)
            {
                noPad_ = true;
                return;
            }
            noPad_       = false;
            rumbleUntil_ = Now() + seconds;
        }
        auto CueFile(Context& ctx, int which) -> std::string
        {
            const std::string& custom = which == 0 ? cueFish_ : cueRelease_;
            if (!custom.empty() && ::GetFileAttributesA(custom.c_str()) != INVALID_FILE_ATTRIBUTES)
                return custom;
            // FarplaneUI installs the clips (from the PhoenixTracker addon); the addon's own folder is the fallback.
            const char* leaf = which == 0 ? "fishon.wav" : "releaseit.wav";
            const std::string ours = Install(ctx.core) + kFishingClips + "\\" + leaf;
            if (::GetFileAttributesA(ours.c_str()) != INVALID_FILE_ATTRIBUTES)
                return ours;
            return Install(ctx.core) + "addons\\phoenixtracker\\audio\\" + leaf;
        }
        auto PickWav(Context& ctx, const std::string& current) -> std::string
        {
            char file[MAX_PATH]{};
            if (!current.empty() && current.size() < MAX_PATH)
                ::strcpy_s(file, current.c_str());
            const std::string folder = Install(ctx.core) + kFishingClips;
            char initial[MAX_PATH]{};
            if (current.empty() && folder.size() < MAX_PATH)
                ::strcpy_s(initial, folder.c_str());
            static const char kFilter[] = "Wave audio (*.wav)\0*.wav\0";
            OPENFILENAMEA ofn{};
            ofn.lStructSize     = sizeof(ofn);
            ofn.hwndOwner       = ::GetForegroundWindow();
            ofn.lpstrFilter     = kFilter;
            ofn.lpstrFile       = file;
            ofn.nMaxFile        = MAX_PATH;
            ofn.lpstrInitialDir = initial[0] != '\0' ? initial : nullptr;
            ofn.lpstrTitle      = "Choose a wave file";
            ofn.lpstrDefExt     = "wav";
            ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
            if (::GetOpenFileNameA(&ofn) == 0)
            {
                if (::CommDlgExtendedError() != 0)
                    ctx.Print("Tracker: couldn't open the file list. Use a windowed client and try again.");
                return {};
            }
            const std::string picked = CleanWav(file);
            if (picked.empty())
            {
                ctx.Print("Tracker: fish alerts play a .wav file.");
                return {};
            }
            return picked;
        }
        // The file list is a modal dialog. Opening it from Render re-enters Ashita's UI and faults the tracker.
        // The click only posts a message; the dialog runs later, on the game's own message pump.
        void CloseWavWindow(void)
        {
            if (wavHwnd_ != nullptr)
            {
                ::SetWindowLongPtrA(wavHwnd_, GWLP_USERDATA, 0);
                ::DestroyWindow(wavHwnd_);
                wavHwnd_ = nullptr;
            }
            if (wavClass_ && wavInst_ != nullptr)
            {
                ::UnregisterClassA("FarplaneUIWavPick", wavInst_);
                wavClass_ = false;
            }
            wavBusy_ = false;
        }
        static LRESULT CALLBACK WavProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
        {
            if (msg == WM_APP + 41)
            {
                auto* self = reinterpret_cast<Impl*>(::GetWindowLongPtrA(hwnd, GWLP_USERDATA));
                if (self != nullptr)
                    self->RunWavDialog(static_cast<int>(wp));
                return 0;
            }
            return ::DefWindowProcA(hwnd, msg, wp, lp);
        }
        void EnsureWavWindow(void)
        {
            if (wavHwnd_ != nullptr)
                return;
            if (wavInst_ == nullptr)
            {
                auto* proc = &Impl::WavProc;
                if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                        reinterpret_cast<LPCSTR>(reinterpret_cast<void*>(proc)), &wavInst_) == 0)
                    wavInst_ = ::GetModuleHandleA(nullptr);
            }
            WNDCLASSA wc{};
            wc.lpfnWndProc   = &Impl::WavProc;
            wc.hInstance     = wavInst_;
            wc.lpszClassName = "FarplaneUIWavPick";
            if (::RegisterClassA(&wc) != 0)
                wavClass_ = true;
            else if (::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                return;
            wavHwnd_ = ::CreateWindowExA(0, wc.lpszClassName, "", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wavInst_, nullptr);
            if (wavHwnd_ != nullptr)
                ::SetWindowLongPtrA(wavHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        }
        void RequestWav(int slot)
        {
            if ((slot != 1 && slot != 2) || wavBusy_)
                return;
            EnsureWavWindow();
            if (wavHwnd_ == nullptr)
            {
                if (wavCtx_ != nullptr)
                    wavCtx_->Print("Tracker: couldn't open the file list. Use a windowed client and try again.");
                return;
            }
            wavBusy_ = true;
            if (::PostMessageA(wavHwnd_, WM_APP + 41, static_cast<WPARAM>(slot), 0) == 0)
            {
                wavBusy_ = false;
                if (wavCtx_ != nullptr)
                    wavCtx_->Print("Tracker: couldn't open the file list. Use a windowed client and try again.");
            }
        }
        void RunWavDialog(int slot)
        {
            struct Clear
            {
                bool& busy;
                ~Clear() { busy = false; }
            } clear{wavBusy_};
            if ((slot != 1 && slot != 2) || wavCtx_ == nullptr)
                return;
            const std::string current = slot == 1 ? cueFish_ : cueRelease_;
            const std::string picked  = PickWav(*wavCtx_, current);
            if (picked.empty())
                return;
            wavReadySlot_ = slot;
            wavReadyPath_ = picked;
            wavReady_     = true;
        }
        void Cue(Context& ctx, int which)
        {
            EnsureSound();
            if (play_ == nullptr)
                return;
            const std::string path = CueFile(ctx, which);
            if (path.empty() || ::GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                return;
            play_(path.c_str(), nullptr, 0x00020003u);
        }
        auto MakePool(Context& ctx, bool freshGear) -> fishpool::Pool
        {
            if (freshGear || Now() - gearAt_ > 0.5)
            {
                gearAt_ = Now();
                RefreshGear(ctx);
            }
            float x = 0, y = 0, z = 0;
            bool have          = false;
            auto* mm           = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            auto* player       = mm != nullptr ? mm->GetPlayer() : nullptr;
            if (mm != nullptr && mm->GetEntity() != nullptr && mm->GetParty() != nullptr)
            {
                const uint32_t idx = mm->GetParty()->GetMemberTargetIndex(0);
                if (mm->GetEntity()->GetRawEntity(idx) != nullptr)
                {
                    // The client stores height in Z. The fishing spots use Y as height.
                    x    = mm->GetEntity()->GetLocalPositionX(idx);
                    y    = mm->GetEntity()->GetLocalPositionZ(idx);
                    z    = mm->GetEntity()->GetLocalPositionY(idx);
                    have = true;
                }
            }
            return fishpool::Build(Zone(ctx), have, x, y, z, rodId_, baitId_, bodyId_, fishSkill_, [player](uint16_t id) {
                return player == nullptr || player->HasKeyItem(static_cast<uint32_t>(id));
            });
        }
        auto CachedPool(Context& ctx) -> const fishpool::Pool&
        {
            if (poolAt_ == 0.0 || Now() - poolAt_ >= 1.0)
            {
                livePool_ = MakePool(ctx, false);
                poolAt_   = Now();
            }
            return livePool_;
        }
        // Baked Ember tracker icons. @2x when the UI scale is at least 1.5, same rule as the quest pins.
        // A missing file draws nothing; the click target is still there.
        static constexpr const char* kTrackerArt = "ember_dock\\textures\\tracker\\";
        static constexpr const char* kButtonArt  = "ember_dock\\textures\\config\\buttons\\";
        auto TrackerIcon(Context& ctx, const char* stem, int logical, float scale) -> IDirect3DTexture8*
        {
            if (ctx.textures == nullptr || stem == nullptr)
                return nullptr;
            char name[96]{};
            ::sprintf_s(name, "%s_%d%s", stem, logical, scale >= 1.5f ? "@2x" : "");
            return ctx.textures->Under(ctx.resourceDir, kTrackerArt, name);
        }
        auto StateIcon(Context& ctx, const char* sub, const char* stem, int which, float scale) -> IDirect3DTexture8*
        {
            if (ctx.textures == nullptr || stem == nullptr)
                return nullptr;
            static const char* kState[] = {"normal", "hover", "pressed", "disabled"};
            which = std::clamp(which, 0, 3);
            char name[96]{};
            ::sprintf_s(name, "%s_%s%s", stem, kState[which], scale >= 1.5f ? "@2x" : "");
            return ctx.textures->Under(ctx.resourceDir, sub, name);
        }
        void PaintIcon(host::Gui* gui, IDirect3DTexture8* tex, float x, float y, float logical, float scale)
        {
            if (tex == nullptr)
                return;
            const float d = std::floor(logical * scale + 0.5f);
            ui::ImageAt(gui, tex, ImVec2(std::floor(x), std::floor(y)), ImVec2(d, d), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
        }
        void Fit(host::Gui* gui, char* dst, size_t n, const char* src, float maxW)
        {
            if (dst == nullptr || n == 0)
                return;
            dst[0] = '\0';
            if (src == nullptr || src[0] == '\0')
                return;
            if (gui->CalcTextSize(src).x <= maxW)
            {
                ::sprintf_s(dst, n, "%s", src);
                return;
            }
            size_t len = std::strlen(src);
            if (len > 80)
                len = 80;
            char buf[96]{};
            while (len > 0)
            {
                --len;
                while (len > 0 && (static_cast<unsigned char>(src[len]) & 0xC0) == 0x80)
                    --len;
                ::sprintf_s(buf, "%.*s...", static_cast<int>(len), src);
                if (gui->CalcTextSize(buf).x <= maxW)
                    break;
            }
            if (len > 0)
                ::sprintf_s(dst, n, "%s", buf);
        }
        auto ArtButton(host::Gui* gui, Context& ctx, const char* id, const char* sub, const char* stem, float x, float y, float lw, float lh, float scale, const char* tip) -> bool
        {
            const float w = std::floor(lw * scale + 0.5f);
            const float h = std::floor(lh * scale + 0.5f);
            const ImVec2 p(std::floor(x), std::floor(y));
            gui->SetCursorScreenPos(p);
            const bool pressed = gui->InvisibleButton(id, ImVec2(w, h));
            const int which    = gui->IsItemActive() ? 2 : gui->IsItemHovered() ? 1 : 0;
            IDirect3DTexture8* tex = StateIcon(ctx, sub, stem, which, scale);
            if (tex == nullptr)
                tex = StateIcon(ctx, sub, stem, 0, scale);
            if (tex != nullptr)
                ui::ImageAt(gui, tex, p, ImVec2(w, h), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            else
                ember::RoundRect(gui, p, ImVec2(w, h), ember::T().track, ember::T().edgeDim, h * 0.5f, 1.0f);
            if (tip != nullptr && gui->IsItemHovered())
                ember::rail::Tip(gui, "%s", tip);
            return pressed;
        }
        auto ArtCheck(host::Gui* gui, Context& ctx, const char* id, bool& value, float x, float y, float scale) -> bool
        {
            const float d = std::floor(18.0f * scale + 0.5f);
            const ImVec2 p(std::floor(x), std::floor(y));
            gui->SetCursorScreenPos(p);
            const bool pressed = gui->InvisibleButton(id, ImVec2(d, d));
            if (pressed)
                value = !value;
            const int which = gui->IsItemActive() ? 2 : gui->IsItemHovered() ? 1 : 0;
            IDirect3DTexture8* tex = StateIcon(ctx, kTrackerArt, value ? "check_on" : "check_off", which, scale);
            if (tex == nullptr)
                tex = StateIcon(ctx, kTrackerArt, value ? "check_on" : "check_off", 0, scale);
            if (tex != nullptr)
                ui::ImageAt(gui, tex, p, ImVec2(d, d), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            else
                ember::RoundRect(gui, p, ImVec2(d, d), value ? ember::T().emberLow : ember::T().track, value ? ember::T().amber : ember::T().edgeDim, 4.0f * scale, 1.0f);
            return pressed;
        }
        void SectionTitle(host::Gui* gui, Context& ctx, float s, float x, float iw, float& y, float body, const char* title, const char* icon)
        {
            const auto& th = ember::T();
            y += std::floor(8.0f * s);
            const float isz = std::floor(16.0f * s);
            const float hh  = std::max(std::floor(28.0f * s), body + std::floor(10.0f * s));
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(iw, hh), ember::Hex(0x1a1f38cd), ember::Hex(0xe6b47948), std::floor(8.0f * s), 1.0f);
            float tx = x + std::floor(8.0f * s);
            if (icon != nullptr)
            {
                PaintIcon(gui, TrackerIcon(ctx, icon, 16, s), tx, y + (hh - isz) * 0.5f, 16.0f, s);
                tx += isz + std::floor(6.0f * s);
            }
            cfg::PushFont(gui, cfg::Font::Caps, std::max(10.0f, 11.5f * s));
            ember::Text(gui, ImVec2(tx, y + (hh - gui->GetTextLineHeight()) * 0.5f), th.amber, title);
            cfg::PopFont(gui);
            y += hh + std::floor(6.0f * s);
        }
        void Tile(host::Gui* gui, Context& ctx, float scale, float x, float y, float w, float h, const char* icon, int logical, const char* cap, const char* value, const Rgba& valueColor, bool warn)
        {
            const auto& th  = ember::T();
            const float rad = std::floor(8.0f * scale);
            const Rgba fill{warn ? th.bad.r : th.track.r, warn ? th.bad.g : th.track.g, warn ? th.bad.b : th.track.b, warn ? 0.18f : th.track.a};
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, h), fill, warn ? th.bad : th.edgeDim, rad, 1.0f);
            float tx = x + std::floor(8.0f * scale);
            if (icon != nullptr)
            {
                const float isz = std::floor(static_cast<float>(logical) * scale + 0.5f);
                PaintIcon(gui, TrackerIcon(ctx, icon, logical, scale), tx, y + (h - isz) * 0.5f, static_cast<float>(logical), scale);
                tx += isz + std::floor(6.0f * scale);
            }
            const float maxW = std::max(8.0f, x + w - std::floor(6.0f * scale) - tx);
            const float capPx = std::max(9.0f, 9.5f * scale);
            const float valPx = std::max(11.0f, 12.5f * scale);
            cfg::PushFont(gui, cfg::Font::Caps, capPx);
            char capFit[48]{};
            Fit(gui, capFit, sizeof capFit, cap, maxW);
            const float capH = gui->GetTextLineHeight();
            cfg::PopFont(gui);
            cfg::PushFont(gui, cfg::Font::Medium, valPx);
            char valFit[80]{};
            Fit(gui, valFit, sizeof valFit, value, maxW);
            const float valH = gui->GetTextLineHeight();
            cfg::PopFont(gui);
            const float block = capH + std::floor(2.0f * scale) + valH;
            const float ty    = y + std::max(0.0f, (h - block) * 0.5f);
            cfg::PushFont(gui, cfg::Font::Caps, capPx);
            ember::Text(gui, ImVec2(tx, ty), th.muted, capFit);
            cfg::PopFont(gui);
            cfg::PushFont(gui, cfg::Font::Medium, valPx);
            ember::Text(gui, ImVec2(tx, ty + capH + std::floor(2.0f * scale)), valueColor, valFit);
            cfg::PopFont(gui);
        }
        void DrawFishGear(Context& ctx, host::Gui* gui, float s, float px, float pad, float iw, float& y)
        {
            const auto& th    = ember::T();
            const float gap   = std::floor(6.0f * s);
            const float rodW  = std::floor(iw * 132.0f / 344.0f);
            const float baitW = rodW;
            const float skillW = std::max(36.0f, iw - rodW - baitW - 2.0f * gap);
            const float h     = std::floor(48.0f * s);
            const float x     = px + pad;
            char bait[80]{};
            if (bait_ == "none")
                ::sprintf_s(bait, "None");
            else
                ::sprintf_s(bait, "%s x%d", bait_.c_str(), baitLeft_);
            char skill[32]{};
            if (fishSkill_ < 0)
                ::sprintf_s(skill, "-");
            else if (casts_.Session().skill > 0.05f)
                ::sprintf_s(skill, "%d +%.1f", fishSkill_, casts_.Session().skill);
            else
                ::sprintf_s(skill, "%d", fishSkill_);
            Tile(gui, ctx, s, x, y, rodW, h, "rod", 24, "ROD", rod_ == "none" ? "None" : rod_.c_str(), rod_ == "none" ? th.bad : th.ivory, rod_ == "none");
            Tile(gui, ctx, s, x + rodW + gap, y, baitW, h, "bait", 24, "BAIT", bait, bait_ == "none" ? th.bad : th.ivory, bait_ == "none" || baitLeft_ <= 0);
            Tile(gui, ctx, s, x + rodW + baitW + 2.0f * gap, y, skillW, h, nullptr, 24, "SKILL", skill, th.ivory, false);
            y += h + std::floor(8.0f * s);
        }
        // The bite card's banner (fishcast::VerdictFor) in theme colours.
        auto CatchVerdict(int kind, Rgba& banner) -> const char*
        {
            const fishcast::Verdict v = fishcast::VerdictFor(kind, want_, feeling_, breakLine_);
            switch (v.tone)
            {
            case fishcast::Tone::Ok: banner = ember::T().ok; break;
            case fishcast::Tone::Amber: banner = ember::T().amber; break;
            case fishcast::Tone::Bad: banner = ember::T().bad; break;
            }
            return v.text;
        }
        auto PoolEmpty(const fishpool::Pool& pool, int hook) -> const char*
        {
            if (!pool.known)
                return "No Phoenix fishing data for this zone.";
            if (!pool.baitOk && (hook == fishcast::kMsgSmall || hook == fishcast::kMsgLarge))
                return "This bait isn't in the Phoenix fishing data.";
            return "Nothing in the Phoenix data matches.";
        }
        // The bite card Phoenix draws beside the water: hook size, spot, break verdict, and what can be on the line.
        // It stays up for the bite even when the side panel is closed. Drag the title row to move it.
        void DrawHookNotice(Context& ctx, host::Gui* gui)
        {
            const int kind = fishpool::KindOf(hook_);
            if (hook_ < 0 || kind < 0)
                return;
            const auto& t = ember::T();
            const float s = ctx.layout.screenH / 1080.0f;
            const float pad = std::floor(10.0f * s);
            const float inner = std::floor(268.0f * s);
            auto v4 = [](const Rgba& c) { return ImVec4(c.r, c.g, c.b, c.a); };
            Rgba banner = t.bad;
            const char* verdict = CatchVerdict(kind, banner);
            gui->SetNextWindowPos(ImVec2(hookX_, hookY_), ImGuiCond_Appearing);
            gui->PushStyleColor(ImGuiCol_WindowBg, v4(t.glass));
            gui->PushStyleColor(ImGuiCol_Border, v4(t.edge));
            gui->PushStyleColor(ImGuiCol_Text, v4(t.muted));
            gui->PushStyleColor(ImGuiCol_TableHeaderBg, v4(t.track));
            gui->PushStyleColor(ImGuiCol_TableRowBg, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_TableRowBgAlt, ImVec4(1, 1, 1, 0.05f));
            gui->PushStyleColor(ImGuiCol_TableBorderLight, v4(t.rowSep));
            gui->PushStyleColor(ImGuiCol_TableBorderStrong, v4(t.edgeDim));
            gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f * s);
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
            gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
            gui->PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f * s);
            const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
                                            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
            if (gui->Begin("##fpui_hooknotice", nullptr, flags))
            {
                gui->PushFont(nullptr, std::max(11.0f, 13.0f * s));
                const char* title = HookName(hook_);
                const char* area  = hookPool_.area != nullptr ? hookPool_.area : "Area unknown";
                const float rowH  = gui->GetTextLineHeight();
                const ImVec2 row0 = gui->GetCursorScreenPos();
                gui->InvisibleButton("##fpui_hookdrag", ImVec2(inner, rowH));
                if (gui->IsItemActive() && gui->IsMouseDragging(ImGuiMouseButton_Left))
                {
                    const ImVec2 d = gui->GetIO().MouseDelta;
                    const ImVec2 p = gui->GetWindowPos();
                    gui->SetWindowPos(ImVec2(p.x + d.x, p.y + d.y), ImGuiCond_Always);
                }
                if (gui->IsItemHovered())
                    ember::rail::Tip(gui, "Drag to move the catch card.");
                ember::Text(gui, row0, t.amber, title != nullptr ? title : "Hooked");
                ember::TextRight(gui, row0.x + inner, row0.y, t.muted, area);
                if (verdict != nullptr)
                {
                    char id[64]{};
                    ::sprintf_s(id, "%s##fpui_verdict", verdict);
                    const float bh = rowH + 8.0f * s;
                    const Rgba ink = ember::Hex(0x1A1020FF);
                    gui->PushStyleColor(ImGuiCol_Button, v4(banner));
                    gui->PushStyleColor(ImGuiCol_ButtonHovered, v4(banner));
                    gui->PushStyleColor(ImGuiCol_ButtonActive, v4(banner));
                    gui->PushStyleColor(ImGuiCol_Text, v4(ink));
                    (void)gui->Button(id, ImVec2(inner, bh));
                    gui->PopStyleColor(4);
                }
                const auto& rows = hookPool_.kind[kind];
                if (rows.empty())
                    gui->TextUnformatted(PoolEmpty(hookPool_, hook_));
                else
                {
                    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX;
                    ImVec2 tsize(inner, 0);
                    if (rows.size() > 8u)
                    {
                        tf |= ImGuiTableFlags_ScrollY;
                        tsize.y = 9.0f * (rowH + 4.0f * s);
                    }
                    if (gui->BeginTable("##fpui_hooknotice_tbl", 3, tf, tsize))
                    {
                        gui->TableSetupColumn("Could be", ImGuiTableColumnFlags_WidthStretch);
                        gui->TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed, 48.0f * s);
                        gui->TableSetupColumn("Odds", ImGuiTableColumnFlags_WidthFixed, 52.0f * s);
                        gui->TableHeadersRow();
                        for (const fishpool::Row& row : rows)
                        {
                            char skill[16]{}, odds[16]{};
                            if (row.skill >= 0)
                                ::sprintf_s(skill, "%d", row.skill);
                            else
                                ::sprintf_s(skill, "-");
                            if (row.odds >= 0)
                                ::sprintf_s(odds, "%.0f%%", row.odds);
                            else
                                ::sprintf_s(odds, "%s", row.note != nullptr ? row.note : "-");
                            const Rgba nameC = row.legendary ? t.amber : t.ivory;
                            gui->TableNextRow();
                            gui->TableNextColumn();
                            gui->TextColored(v4(nameC), "%s", row.name != nullptr ? row.name : "-");
                            gui->TableNextColumn();
                            gui->TextColored(v4(t.muted), "%s", skill);
                            gui->TableNextColumn();
                            gui->TextColored(v4(t.ivory), "%s", odds);
                        }
                        gui->EndTable();
                    }
                }
                const ImVec2 p = gui->GetWindowPos();
                const int nx   = static_cast<int>(std::lround(p.x));
                const int ny   = static_cast<int>(std::lround(p.y));
                if (nx != static_cast<int>(std::lround(hookX_)) || ny != static_cast<int>(std::lround(hookY_)))
                {
                    hookX_ = static_cast<float>(nx);
                    hookY_ = static_cast<float>(ny);
                    ctx.MarkDirty();
                }
                gui->PopFont();
            }
            gui->End();
            gui->PopStyleVar(4);
            gui->PopStyleColor(8);
        }
        void DrawFishBlock(Context& ctx, host::Gui* gui, float s, float px, float pad, float W, float& y, float body, int part)
        {
            const auto& t   = ember::T();
            const float iw = W - 2.0f * pad;
            auto header    = [&](const char* text, const char* icon = nullptr) {
                SectionTitle(gui, ctx, s, px + pad, iw, y, body, text, icon);
            };
            auto line = [&](const char* left, const Rgba& lc, const char* right, const Rgba& rc) {
                ember::Text(gui, ImVec2(px + pad, y), lc, left);
                if (right != nullptr && right[0] != '\0')
                    ember::TextRight(gui, px + W - pad, y, rc, right);
                y += body + 2.0f * s;
            };
            auto wrap = [&](const Rgba& color, const char* text) {
                gui->SetCursorScreenPos(ImVec2(px + pad, y));
                gui->PushStyleColor(ImGuiCol_Text, ImVec4(color.r, color.g, color.b, color.a));
                gui->PushTextWrapPos(gui->GetCursorPos().x + iw);
                gui->TextUnformatted(text);
                gui->PopTextWrapPos();
                gui->PopStyleColor();
                y = gui->GetCursorScreenPos().y + 2.0f * s;
            };
            auto chip = [&](const char* id, const char* label, bool on, float x, float w) -> bool {
                const float bh = body + 8.0f * s;
                ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, bh), on ? t.emberLow : t.track, on ? t.amber : t.edgeDim, bh * 0.5f, 1.0f);
                ember::TextCenter(gui, x + w * 0.5f, y + (bh - body) * 0.5f, on ? t.ivory : t.muted, label);
                gui->SetCursorScreenPos(ImVec2(x, y));
                return gui->InvisibleButton(id, ImVec2(w, bh));
            };
            if (part == 0)
            {
                const int kind = fishpool::KindOf(hook_);
                if (hook_ >= 0 && kind >= 0)
                {
                    static const char* kHookIcon[] = {"hook_small", "hook_big", "hook_item", "hook_monster"};
                    header("ON THE LINE", kHookIcon[kind]);
                    line(HookName(hook_), t.amber, hookPool_.area != nullptr ? hookPool_.area : "Area unknown", t.muted);
                    Rgba banner         = t.bad;
                    const char* verdict = CatchVerdict(kind, banner);
                    if (verdict != nullptr)
                    {
                        const float bh = body + 8.0f * s;
                        ember::RoundRect(gui, ImVec2(px + pad, y), ImVec2(iw, bh), banner, banner, 4.0f * s, 0.0f);
                        ember::TextCenter(gui, px + pad + iw * 0.5f, y + (bh - body) * 0.5f, ember::Hex(0x1A1020FF), verdict);
                        y += bh + 4.0f * s;
                    }
                    const auto& rows = hookPool_.kind[kind];
                    if (rows.empty())
                        wrap(t.muted, PoolEmpty(hookPool_, hook_));
                    else
                    {
                        gui->SetCursorScreenPos(ImVec2(px + pad, y));
                        if (gui->BeginTable("##fpui_hook", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX, ImVec2(iw, 0)))
                        {
                            gui->TableSetupColumn("Could be", ImGuiTableColumnFlags_WidthStretch);
                            gui->TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed, 48.0f * s);
                            gui->TableSetupColumn("Odds", ImGuiTableColumnFlags_WidthFixed, 52.0f * s);
                            gui->TableHeadersRow();
                            for (const fishpool::Row& row : rows)
                            {
                                char skill[16]{}, odds[16]{};
                                if (row.skill >= 0)
                                    ::sprintf_s(skill, "%d", row.skill);
                                else
                                    ::sprintf_s(skill, "-");
                                if (row.odds >= 0)
                                    ::sprintf_s(odds, "%.0f%%", row.odds);
                                else
                                    ::sprintf_s(odds, "%s", row.note != nullptr ? row.note : "-");
                                gui->TableNextRow();
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4((row.legendary ? t.amber : t.ivory).r, (row.legendary ? t.amber : t.ivory).g, (row.legendary ? t.amber : t.ivory).b, (row.legendary ? t.amber : t.ivory).a), "%s", row.name);
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4(t.muted.r, t.muted.g, t.muted.b, t.muted.a), "%s", skill);
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4(t.ivory.r, t.ivory.g, t.ivory.b, t.ivory.a), "%s", odds);
                            }
                            gui->EndTable();
                        }
                        y = gui->GetCursorScreenPos().y + 4.0f * s;
                    }
                }

                const fishpool::Pool& live = CachedPool(ctx);
                header("TARGET AND CUES", "bell");
                auto cueRow = [&](const char* icon, const char* label, bool& flag, const char* togId, const char* testId, const char* tip, int cueKind) {
                    const float isz   = std::floor(16.0f * s);
                    const float tw    = std::floor(52.0f * s);
                    const float th    = std::floor(22.0f * s);
                    const float testW = std::max(std::floor(64.0f * s), gui->CalcTextSize("Test").x + std::floor(16.0f * s));
                    const float rowH  = std::max(th, body + 8.0f * s);
                    PaintIcon(gui, TrackerIcon(ctx, icon, 16, s), px + pad, y + (rowH - isz) * 0.5f, 16.0f, s);
                    ember::Text(gui, ImVec2(px + pad + isz + std::floor(6.0f * s), y + (rowH - body) * 0.5f), t.ivory, label);
                    const float testX = px + pad + iw - testW;
                    const float togX  = testX - std::floor(6.0f * s) - tw;
                    if (ArtButton(gui, ctx, togId, kButtonArt, flag ? "toggle_on" : "toggle_off", togX, y + (rowH - th) * 0.5f, 52.0f, 22.0f, s, flag ? "On" : "Off"))
                    {
                        flag = !flag;
                        ctx.MarkDirty();
                    }
                    if (chip(testId, "Test", false, testX, testW))
                        Cue(ctx, cueKind);
                    if (gui->IsItemHovered())
                        ember::rail::Tip(gui, "%s", tip);
                    y += rowH + std::floor(4.0f * s);
                };
                cueRow("bell", "Target alert", tts_, "##fpui_ttson", "##fpui_ttstest", "Play the fish-on clip.", 0);
                cueRow("speaker", "Release cue", ttsRelease_, "##fpui_ttsrel", "##fpui_ttsreltest", "Play the release clip.", 1);
                auto soundRow = [&](const char* title, std::string& slot, const char* changeId, const char* defaultId, int pickSlot) {
                    const bool custom  = !slot.empty();
                    const bool missing = custom && ::GetFileAttributesA(slot.c_str()) == INVALID_FILE_ATTRIBUTES;
                    const std::string leaf = !custom ? std::string("default") : missing ? std::string("missing") : FileLeaf(slot);
                    line(title, t.muted, leaf.c_str(), missing ? t.bad : t.ivory);
                    const float rowGap = 4.0f * s;
                    const float bw     = custom ? (iw - rowGap) * 0.5f : iw;
                    if (chip(changeId, "Change", false, px + pad, bw))
                        RequestWav(pickSlot);
                    if (gui->IsItemHovered())
                        ember::rail::Tip(gui, "%s", custom ? slot.c_str() : CueFile(ctx, pickSlot - 1).c_str());
                    if (custom && chip(defaultId, "Default", false, px + pad + bw + rowGap, bw))
                    {
                        slot.clear();
                        ctx.MarkDirty();
                    }
                    y += body + 8.0f * s + 4.0f * s;
                };
                soundRow("Fish-on", cueFish_, "##fpui_wavfish", "##fpui_wavfishdef", 1);
                soundRow("Release", cueRelease_, "##fpui_wavrel", "##fpui_wavreldef", 2);
                std::vector<const char*> names;
                for (int k = 0; k < 2; ++k)
                    for (const fishpool::Row& row : live.kind[k])
                    {
                        if (row.name == nullptr)
                            continue;
                        bool seen = false;
                        for (const char* have : names)
                            if (std::strcmp(have, row.name) == 0)
                                seen = true;
                        if (!seen)
                            names.push_back(row.name);
                    }
                std::sort(names.begin(), names.end(), [](const char* a, const char* b) { return std::strcmp(a, b) < 0; });
                // 0 = fish that can bite at this spot. 1 = this bait somewhere in the zone. 2 = this bait anywhere.
                int scope = 0;
                if (names.empty() && baitId_ != 0)
                {
                    fishpool::CollectBaitFish(baitId_, Zone(ctx), names);
                    scope = 1;
                    if (names.empty())
                    {
                        fishpool::CollectBaitFish(baitId_, -1, names);
                        scope = 2;
                    }
                }
                bool listed = ttsTarget_.empty();
                for (const char* name : names)
                    if (ttsTarget_ == name)
                        listed = true;
                line("Listen for", t.muted, ttsTarget_.empty() ? "(none)" : ttsTarget_.c_str(), t.ivory);
                if (chip("##fpui_pick", targetOpen_ ? "Hide list" : "Choose fish", targetOpen_, px + pad, iw))
                    targetOpen_ = !targetOpen_;
                y += body + 8.0f * s + 4.0f * s;
                if (targetOpen_)
                {
                    int pickN = 0;
                    auto pick = [&](const char* stored, const char* label, bool selected) {
                        const float bh = body + 4.0f * s;
                        if (selected)
                            ember::RoundRect(gui, ImVec2(px + pad, y), ImVec2(iw, bh), t.emberLow, t.amber, 4.0f * s, 1.0f);
                        ember::Text(gui, ImVec2(px + pad + 6.0f * s, y + 2.0f * s), selected ? t.ivory : t.muted, label);
                        gui->SetCursorScreenPos(ImVec2(px + pad, y));
                        char id[24]{};
                        ::sprintf_s(id, "##fpui_n%d", pickN++);
                        if (gui->InvisibleButton(id, ImVec2(iw, bh)) && ttsTarget_ != stored)
                        {
                            ttsTarget_  = stored;
                            targetOpen_ = false;
                            ctx.MarkDirty();
                        }
                        y += bh + 2.0f * s;
                    };
                    pick("", "(none)", ttsTarget_.empty());
                    for (const char* name : names)
                        pick(name, name, ttsTarget_ == name);
                    if (!ttsTarget_.empty() && !listed)
                    {
                        char extra[80]{};
                        ::sprintf_s(extra, "%s  (not here)", ttsTarget_.c_str());
                        pick(ttsTarget_.c_str(), extra, true);
                    }
                }
                if (::GetFileAttributesA(CueFile(ctx, 0).c_str()) == INVALID_FILE_ATTRIBUTES)
                    wrap(t.bad, "Fish-on clip missing. Change it, or reinstall FarplaneUI to restore fishon.wav.");
                if (ttsRelease_ && ::GetFileAttributesA(CueFile(ctx, 1).c_str()) == INVALID_FILE_ATTRIBUTES)
                    wrap(t.bad, "Release clip missing. Change it, or reinstall FarplaneUI to restore releaseit.wav.");
                if (bait_ == "none" || baitId_ == 0)
                    wrap(t.muted, "Equip bait to choose a fish.");
                else if (names.empty())
                    wrap(t.muted, "This bait is not in the fishing list, so there is nothing to target.");
                else if (scope == 1)
                    wrap(t.muted, "Nothing at this spot takes this bait. These are the fish it can catch in this zone.");
                else if (scope == 2)
                    wrap(t.muted, "This zone has no fish for this bait. These are the fish it can catch.");
                else if (!ttsTarget_.empty())
                    wrap(t.muted, ttsRelease_ ? "Fish-on plays when that fish can be on the bite. Release plays for anything else."
                                              : "Fish-on plays when that fish can be on the bite.");
                else
                    wrap(t.muted, "Choose the fish you want. A bite that can be that fish plays the fish-on clip.");

                if (anim_ == fishcast::kAnimCasting || anim_ == fishcast::kAnimHooked)
                {
                    header("MOON AND SKILL-UPS", nullptr);
                    const fishpool::Moon moon = fishpool::CurrentMoon(std::time(nullptr));
                    const fishpool::Zone* zone = fishpool::FindZone(static_cast<uint16_t>(Zone(ctx)));
                    const bool city            = zone != nullptr && zone->city != 0;
                    const int level            = fishSkill_ >= 0 ? fishSkill_ : 0;
                    const int cap              = (fishRank_ + 1) * 10;
                    char phase[80]{};
                    if (moon.dir[0] != '\0')
                        ::sprintf_s(phase, "%s  %d%% %s", moon.name, moon.phase, moon.dir);
                    else
                        ::sprintf_s(phase, "%s  %d%%", moon.name, moon.phase);
                    line("Moon", t.muted, phase, t.ivory);
                    char effect[40]{};
                    if (moon.roll == 0)
                        ::sprintf_s(effect, "neutral");
                    else
                        ::sprintf_s(effect, "%+d skill-up roll", moon.roll);
                    line("Effect", t.muted, effect, moon.roll > 0 ? t.ok : moon.roll < 0 ? t.bad : t.muted);
                    char skill[24]{};
                    ::sprintf_s(skill, "%d / %d", level, cap);
                    line("Skill", t.muted, skill, t.ivory);
                    struct Up
                    {
                        const char* name;
                        int skill;
                        double chance;
                        bool legendary;
                    };
                    std::vector<Up> ups;
                    for (int k = 0; k < 2; ++k)
                        for (const fishpool::Row& row : live.kind[k])
                        {
                            if (row.name == nullptr)
                                continue;
                            bool seen = false;
                            for (const Up& have : ups)
                                if (std::strcmp(have.name, row.name) == 0)
                                    seen = true;
                            if (seen)
                                continue;
                            const fishpool::SkillUp up = fishpool::SkillChance(level, fishRank_, row.skill, moon, city, skillMult_);
                            if (up.possible)
                                ups.push_back({row.name, row.skill, up.chance, row.legendary});
                        }
                    std::sort(ups.begin(), ups.end(), [](const Up& a, const Up& b) {
                        if (a.chance == b.chance)
                            return std::strcmp(a.name, b.name) < 0;
                        return a.chance > b.chance;
                    });
                    if (ups.empty())
                    {
                        if (level >= cap)
                            wrap(t.muted, "Fishing is capped for your rank. No more skill-ups until you rank up.");
                        else if (!live.known)
                            wrap(t.muted, "No Phoenix fishing data for this zone, so skill-up odds are unknown.");
                        else
                            wrap(t.muted, "Nothing here is above your skill. Skill-ups come from fish above your level.");
                    }
                    else
                    {
                        wrap(t.muted, "Catch these to skill up (chance per catch):");
                        gui->SetCursorScreenPos(ImVec2(px + pad, y));
                        if (gui->BeginTable("##fpui_skill", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX, ImVec2(iw, 0)))
                        {
                            gui->TableSetupColumn("Fish", ImGuiTableColumnFlags_WidthStretch);
                            gui->TableSetupColumn("Lvl", ImGuiTableColumnFlags_WidthFixed, 40.0f * s);
                            gui->TableSetupColumn("Skill-up", ImGuiTableColumnFlags_WidthFixed, 64.0f * s);
                            gui->TableHeadersRow();
                            for (const Up& row : ups)
                            {
                                char lvl[16]{}, pct[16]{};
                                ::sprintf_s(lvl, "%d", row.skill);
                                ::sprintf_s(pct, "%.0f%%", row.chance * 100.0);
                                const Rgba col = row.chance >= 0.5 ? t.ok : row.chance >= 0.2 ? t.ivory : t.muted;
                                gui->TableNextRow();
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4((row.legendary ? t.amber : t.ivory).r, (row.legendary ? t.amber : t.ivory).g, (row.legendary ? t.amber : t.ivory).b, (row.legendary ? t.amber : t.ivory).a), "%s", row.name);
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4(t.muted.r, t.muted.g, t.muted.b, t.muted.a), "%s", lvl);
                                gui->TableNextColumn();
                                gui->TextColored(ImVec4(col.r, col.g, col.b, col.a), "%s", pct);
                            }
                            gui->EndTable();
                        }
                        y = gui->GetCursorScreenPos().y + 4.0f * s;
                    }
                    ember::Text(gui, ImVec2(px + pad, y + 2.0f * s), t.muted, "Skill mult");
                    gui->SetCursorScreenPos(ImVec2(px + pad + iw * 0.42f, y));
                    gui->PushItemWidth(iw * 0.58f);
                    if (gui->DragFloat("##fpui_skmult", &skillMult_, 0.05f, 0.1f, 10.0f, "%.2f"))
                        ctx.MarkDirty();
                    gui->PopItemWidth();
                    if (gui->IsItemHovered())
                        ember::rail::Tip(gui, "The server's fishing skill-up multiplier. 1.0 is the usual value.");
                    y += gui->GetFrameHeight() + 4.0f * s;
                }
                return;
            }

            const float isz = std::floor(16.0f * s);
            const float box = std::floor(18.0f * s);
            y += std::floor(8.0f * s);
            const float rowH = std::max(body, isz);
            if (ArtButton(gui, ctx, "##fpui_alertchev", kButtonArt, alertsOpen_ ? "collapse_down" : "collapse_right", px + pad, y + (rowH - isz) * 0.5f, 16.0f, 16.0f, s, alertsOpen_ ? "Hide alerts" : "Show alerts"))
            {
                alertsOpen_ = !alertsOpen_;
                ctx.MarkDirty();
            }
            PaintIcon(gui, TrackerIcon(ctx, "vibrate", 16, s), px + pad + isz + std::floor(6.0f * s), y + (rowH - isz) * 0.5f, 16.0f, s);
            cfg::PushFont(gui, cfg::Font::Caps, std::max(10.0f, 11.5f * s));
            ember::Text(gui, ImVec2(px + pad + isz * 2.0f + std::floor(12.0f * s), y + (rowH - gui->GetTextLineHeight()) * 0.5f), t.amber, "ALERTS AND FILTERS");
            cfg::PopFont(gui);
            y += rowH + std::floor(4.0f * s);
            if (ctx.white != nullptr)
                ui::ImageAt(gui, ctx.white, ImVec2(px + pad, y), ImVec2(iw, 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 40.0f / 255.0f});
            y += std::floor(6.0f * s);
            if (!alertsOpen_)
            {
                char vib[24]{}, show[24]{}, sum[96]{};
                auto letters = [](char* dst, size_t n, const bool* flags) {
                    int used = 0;
                    dst[0]   = '\0';
                    const char mark[] = {'S', 'B', 'I', 'M'};
                    for (int i = 0; i < fishcast::kBiteKinds; ++i)
                    {
                        if (!flags[i])
                            continue;
                        if (used > 0 && used + 3 < static_cast<int>(n))
                        {
                            dst[used++] = ',';
                            dst[used++] = ' ';
                        }
                        if (used + 1 < static_cast<int>(n))
                            dst[used++] = mark[i];
                        dst[used] = '\0';
                    }
                    if (used == 0)
                        ::sprintf_s(dst, n, "off");
                };
                letters(vib, sizeof vib, vib_);
                letters(show, sizeof show, want_);
                ::sprintf_s(sum, "Vibrate %s   Show %s   %s", vib, show, breakLine_ ? "Rod + line" : "Rod");
                line(sum, t.muted, nullptr, t.muted);
                return;
            }
            const float eyeX = px + pad + iw - box;
            const float vibX = eyeX - std::floor(12.0f * s) - box;
            gui->SetCursorScreenPos(ImVec2(vibX, y));
            gui->InvisibleButton("##fpui_vibh", ImVec2(box, isz));
            if (gui->IsItemHovered())
                ember::rail::Tip(gui, "Vibrate");
            gui->SetCursorScreenPos(ImVec2(eyeX, y));
            gui->InvisibleButton("##fpui_eyeh", ImVec2(box, isz));
            if (gui->IsItemHovered())
                ember::rail::Tip(gui, "Show on the hook");
            PaintIcon(gui, TrackerIcon(ctx, "vibrate", 16, s), vibX + (box - isz) * 0.5f, y, 16.0f, s);
            PaintIcon(gui, TrackerIcon(ctx, "eye", 16, s), eyeX + (box - isz) * 0.5f, y, 16.0f, s);
            y += isz + std::floor(4.0f * s);
            static const char* kHookName[] = {"Small", "Big", "Item", "Monster"};
            static const char* kHookIcon[] = {"hook_small", "hook_big", "hook_item", "hook_monster"};
            for (int i = 0; i < fishcast::kBiteKinds; ++i)
            {
                const float rh = std::max(box, std::max(body, isz));
                PaintIcon(gui, TrackerIcon(ctx, kHookIcon[i], 16, s), px + pad, y + (rh - isz) * 0.5f, 16.0f, s);
                ember::Text(gui, ImVec2(px + pad + isz + std::floor(6.0f * s), y + (rh - body) * 0.5f), t.ivory, kHookName[i]);
                char vibId[24]{}, wantId[24]{};
                ::sprintf_s(vibId, "##fpui_vib%d", i);
                ::sprintf_s(wantId, "##fpui_want%d", i);
                if (ArtCheck(gui, ctx, vibId, vib_[i], vibX, y + (rh - box) * 0.5f, s))
                {
                    ctx.MarkDirty();
                    if (const fishcast::Pulse* p = fishcast::BitePulse(i, vib_))
                        Pulse(*p); // a taste of the rumble just turned on
                }
                if (ArtCheck(gui, ctx, wantId, want_[i], eyeX, y + (rh - box) * 0.5f, s))
                    ctx.MarkDirty();
                y += rh + std::floor(4.0f * s);
            }
            {
                const float rh = std::max(box, body);
                ember::Text(gui, ImVec2(px + pad, y + (rh - body) * 0.5f), t.ivory, "Nothing");
                if (ArtCheck(gui, ctx, "##fpui_vnone", vibNone_, vibX, y + (rh - box) * 0.5f, s))
                {
                    ctx.MarkDirty();
                    if (vibNone_)
                        Pulse(60, 60, 0.25);
                }
                y += rh + std::floor(4.0f * s);
            }
            if (noPad_)
                wrap(t.muted, "No XInput pad found.");
            PaintIcon(gui, TrackerIcon(ctx, "warn_break", 16, s), px + pad, y + (body - isz) * 0.5f, 16.0f, s);
            ember::Text(gui, ImVec2(px + pad + isz + std::floor(6.0f * s), y), t.muted, "Warn on");
            y += std::max(body, isz) + std::floor(4.0f * s);
            const float gap  = 4.0f * s;
            const float half = (iw - gap) * 0.5f;
            if (chip("##fpui_brod", "Rod breaks", !breakLine_, px + pad, half) && breakLine_)
            {
                breakLine_ = false;
                ctx.MarkDirty();
            }
            if (chip("##fpui_bline", "Rod + line", breakLine_, px + pad + half + gap, half) && !breakLine_)
            {
                breakLine_ = true;
                ctx.MarkDirty();
            }
            y += body + 8.0f * s + 4.0f * s;
        }
        void Render(Context& ctx, host::Gui* gui)
        {
            if (!show_ || gui == nullptr)
                return;
            const auto& t  = ember::T();
            const float s  = ctx.layout.screenH / 1080.0f;
            ember::rail::Get().SetWidth("tracker", 368.0f);
            const ember::rail::PanelSlide slide = ember::rail::SlideOf("tracker", std::max(contentH_, 80.0f));
            if (!slide.visible)
            {
                DrawHookNotice(ctx, gui);
                return;
            }
            const float e   = slide.e;
            const float W   = slide.w;
            const float top = slide.y;
            const float px  = slide.x;
            const float h   = slide.h;
            const float headerH = std::floor(40.0f * s);
            const bool overPanel = e >= 1.0f;
            gui->SetNextWindowPos(ImVec2(slide.winX, slide.winY), ImGuiCond_Always);
            gui->SetNextWindowSize(ImVec2(std::max(1.0f, slide.winW), std::max(1.0f, slide.winH)), ImGuiCond_Always);
            ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove;
            if (e < 1.0f)
                flags |= ImGuiWindowFlags_NoInputs;
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            if (gui->Begin("##fpui_tracker", nullptr, flags))
            {
                if (e > 0.0f)
                {
                    if (overPanel && gui->GetIO().MouseWheel != 0.0f)
                        scroll_ = std::max(0.0f, scroll_ - gui->GetIO().MouseWheel * 40.0f * s);
                    ember::RoundRect(gui, ImVec2(px, top), ImVec2(W, h), t.glass, t.edge, 10.0f * s, 1.0f);
                    const float pad = 16.0f * s, iw = W - 2 * pad;
                    const bool hi   = s >= 1.5f;
                    float y = top + pad - scroll_;
                    const char* state = "Idle";
                    const char* stateIcon = nullptr;
                    Rgba stateColor = t.muted;
                    if (tab_ == 0)
                    {
                        if (hook_ == fishcast::kMsgSmall) { state = "Small"; stateIcon = "hook_small"; stateColor = t.amber; }
                        else if (hook_ == fishcast::kMsgLarge) { state = "Big"; stateIcon = "hook_big"; stateColor = t.amber; }
                        else if (hook_ == fishcast::kMsgItem) { state = "Item"; stateIcon = "hook_item"; stateColor = t.amber; }
                        else if (hook_ == fishcast::kMsgHookMob) { state = "Monster"; stateIcon = "hook_monster"; stateColor = t.amber; }
                        else if (anim_ == fishcast::kAnimCasting) { state = "Casting"; stateColor = t.ivory; }
                        else if (anim_ == fishcast::kAnimHooked || fishing_) { state = "Fishing"; stateColor = t.ivory; }
                    }
                    else
                    {
                        static const char* kMode[] = {"", "Digging", "Harvest", "Logging", "Mining", "Excavating"};
                        static const char* kModeIcon[] = {"", "gysahl", "sickle", "hatchet", "pickaxe", "excavate"};
                        state = kMode[tab_];
                        stateIcon = kModeIcon[tab_];
                        stateColor = t.ivory;
                    }
                    const float btn     = std::floor(22.0f * s);
                    const float gapb    = std::floor(6.0f * s);
                    const float closeX  = px + W - pad - btn;
                    const float gearX   = closeX - gapb - btn;
                    const float statePx = std::max(11.0f, 12.5f * s);
                    cfg::PushFont(gui, cfg::Font::Medium, statePx);
                    const float stateTextW = gui->CalcTextSize(state).x;
                    const float stateH     = gui->GetTextLineHeight();
                    cfg::PopFont(gui);
                    const float isz16  = std::floor(16.0f * s);
                    const float pillPad = std::floor(8.0f * s);
                    const float pillW  = stateTextW + (stateIcon != nullptr ? isz16 + std::floor(4.0f * s) : 0.0f) + pillPad * 2.0f;
                    const float pillH  = std::floor(22.0f * s);
                    const float pillX  = gearX - gapb - pillW;
                    const float pillY  = y + (headerH - pillH) * 0.5f;
                    cfg::PushFont(gui, cfg::Font::Title, std::max(13.0f, 15.5f * s));
                    char titleFit[24]{};
                    Fit(gui, titleFit, sizeof titleFit, "TRACKER", std::max(48.0f, pillX - (px + pad) - gapb));
                    ember::Text(gui, ImVec2(px + pad, y + (headerH - gui->GetTextLineHeight()) * 0.5f), t.amber, titleFit);
                    cfg::PopFont(gui);
                    ember::RoundRect(gui, ImVec2(pillX, pillY), ImVec2(pillW, pillH), t.track, t.edgeDim, pillH * 0.5f, 1.0f);
                    float stateX = pillX + pillPad;
                    if (stateIcon != nullptr)
                    {
                        PaintIcon(gui, TrackerIcon(ctx, stateIcon, 16, s), stateX, pillY + (pillH - isz16) * 0.5f, 16.0f, s);
                        stateX += isz16 + std::floor(4.0f * s);
                    }
                    cfg::PushFont(gui, cfg::Font::Medium, statePx);
                    ember::Text(gui, ImVec2(stateX, pillY + (pillH - stateH) * 0.5f), stateColor, state);
                    cfg::PopFont(gui);
                    if (ArtButton(gui, ctx, "##fpui_gear", kTrackerArt, "gear_btn", gearX, y + (headerH - btn) * 0.5f, 22.0f, 22.0f, s, alertsOpen_ ? "Hide alerts" : "Alerts and filters"))
                    {
                        alertsOpen_ = !alertsOpen_;
                        ctx.MarkDirty();
                    }
                    if (ArtButton(gui, ctx, "##fpui_trclose", kButtonArt, "close", closeX, y + (headerH - btn) * 0.5f, 22.0f, 22.0f, s, "Hide tracker"))
                    {
                        ember::rail::Get().Close("tracker");
                        open_ = false;
                    }
                    y += headerH + std::floor(6.0f * s);
                    gui->PushFont(nullptr, std::max(9.0f, 11.0f * s));
                    const float body = gui->GetTextLineHeight();
                    static const char* kLabels[] = {"Fish", "Dig", "Harvest", "Log", "Mine", "Excavate"};
                    static const char* kTabIcon[] = {"rod", "gysahl", "sickle", "hatchet", "pickaxe", "excavate"};
                    auto tabs        = [&](int begin, int end) {
                        const int n     = end - begin;
                        const float gap = 4.0f * s;
                        const float bw  = (iw - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
                        const float bh  = std::max(body + 8.0f * s, std::floor(28.0f * s));
                        for (int i = begin; i < end; ++i)
                        {
                            const float x  = px + pad + static_cast<float>(i - begin) * (bw + gap);
                            const bool on  = tab_ == i;
                            ember::RoundRect(gui, ImVec2(x, y), ImVec2(bw, bh), on ? t.emberLow : t.track, on ? t.amber : t.edgeDim, bh * 0.5f, 1.0f);
                            const float textW = gui->CalcTextSize(kLabels[i]).x;
                            const float contentW = isz16 + std::floor(4.0f * s) + textW;
                            float ix = x + (bw - contentW) * 0.5f;
                            if (ix < x + std::floor(4.0f * s))
                                ix = x + std::floor(4.0f * s);
                            PaintIcon(gui, TrackerIcon(ctx, kTabIcon[i], 16, s), ix, y + (bh - isz16) * 0.5f, 16.0f, s);
                            ember::Text(gui, ImVec2(ix + isz16 + std::floor(4.0f * s), y + (bh - body) * 0.5f), on ? t.ivory : t.muted, kLabels[i]);
                            gui->SetCursorScreenPos(ImVec2(x, y));
                            char bid[16]{};
                            ::sprintf_s(bid, "##tr%d", i);
                            if (gui->InvisibleButton(bid, ImVec2(bw, bh)))
                                tab_ = i;
                        }
                        y += bh + 4.0f * s;
                    };
                    tabs(0, 3);
                    tabs(3, 6);
                    auto header = [&](const char* text, const char* icon = nullptr) {
                        SectionTitle(gui, ctx, s, px + pad, iw, y, body, text, icon);
                    };
                    auto row = [&](const char* left, const Rgba& lc, const char* right, const Rgba& rc) {
                        ember::Text(gui, ImVec2(px + pad, y), lc, left);
                        if (right != nullptr && right[0] != '\0')
                            ember::TextRight(gui, px + W - pad, y, rc, right);
                        y += body + 2.0f * s;
                    };
                    auto bar = [&](int value, int cap) {
                        char num[32]{}, left[32]{}, when[32]{};
                        ::sprintf_s(num, "%d / %d", value, cap);
                        ::sprintf_s(left, "%d left", std::max(0, cap - value));
                        FormatLeft(when, sizeof when, ResetSeconds());
                        row(num, t.ivory, left, value >= cap ? t.bad : t.muted);
                        const float frac = cap > 0 ? std::clamp(static_cast<float>(value) / static_cast<float>(cap), 0.0f, 1.0f) : 0.0f;
                        const float bh   = std::floor(8.0f * s);
                        IDirect3DTexture8* grad = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, "ember_dock\\", hi ? "config\\slider_grad@2x" : "config\\slider_grad") : nullptr;
                        if (grad != nullptr)
                        {
                            ember::RoundRect(gui, ImVec2(px + pad, y), ImVec2(iw, bh), t.track, ember::Hex(0), bh * 0.5f, 0.0f);
                            if (frac > 0.0f)
                            {
                                const float fw = std::max(bh, std::floor((iw - 2.0f) * frac));
                                ui::ImageAt(gui, grad, ImVec2(std::floor(px + pad + 1.0f), std::floor(y + 1.0f)), ImVec2(fw, std::max(1.0f, bh - 2.0f)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                            }
                        }
                        else
                            ember::Bar(ctx, gui, ImVec2(px + pad, y), ImVec2(iw, bh), frac, value >= cap ? t.bad : t.ember);
                        y += bh + std::floor(4.0f * s);
                        char reset[64]{};
                        ::sprintf_s(reset, "Midnight JST  ·  %s", when);
                        row(reset, t.muted, nullptr, t.muted);
                    };
                    auto rate = [&](int count, double started, char* buf, size_t n) {
                        if (started <= 0 || Now() - started < 60.0 || count <= 0)
                            ::sprintf_s(buf, n, "-");
                        else
                            ::sprintf_s(buf, n, "%.1f", static_cast<double>(count) / ((Now() - started) / 3600.0));
                    };
                    auto iconLine = [&](const char* icon, const char* left, const Rgba& lc, const char* right, const Rgba& rc) {
                        const float rh = std::max(body, isz16);
                        PaintIcon(gui, TrackerIcon(ctx, icon, 16, s), px + pad, y + (rh - isz16) * 0.5f, 16.0f, s);
                        ember::Text(gui, ImVec2(px + pad + isz16 + std::floor(6.0f * s), y + (rh - body) * 0.5f), lc, left);
                        if (right != nullptr && right[0] != '\0')
                            ember::TextRight(gui, px + W - pad, y + (rh - body) * 0.5f, rc, right);
                        y += rh + 2.0f * s;
                    };
                    auto items = [&](const std::map<uint16_t, int>& list, const char* icon, const char* empty) {
                        if (list.empty())
                        {
                            row(empty, t.muted, nullptr, t.muted);
                            return;
                        }
                        std::vector<std::pair<uint16_t, int>> rows(list.begin(), list.end());
                        std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
                        for (const auto& [id, n] : rows)
                        {
                            char cnt[16]{};
                            ::sprintf_s(cnt, "%d", n);
                            std::string name = ItemName(ctx, id);
                            const bool mark  = std::strcmp(icon, "catch_fish") == 0 && !ttsTarget_.empty() && name == ttsTarget_;
                            const float rh   = std::max(body, isz16);
                            if (mark)
                                ember::RoundRect(gui, ImVec2(px + pad, y), ImVec2(iw, rh), ember::Hex(0xcf733e1c), ember::Hex(0), 4.0f * s, 0.0f);
                            PaintIcon(gui, TrackerIcon(ctx, icon, 16, s), px + pad, y + (rh - isz16) * 0.5f, 16.0f, s);
                            if (FreeCatch(id))
                                name += " (no point)";
                            ember::Text(gui, ImVec2(px + pad + isz16 + std::floor(6.0f * s), y + (rh - body) * 0.5f), mark ? t.amber : t.ivory, name.c_str());
                            float edge = px + W - pad;
                            if (mark)
                            {
                                PaintIcon(gui, TrackerIcon(ctx, "bell", 16, s), edge - isz16, y + (rh - isz16) * 0.5f, 16.0f, s);
                                edge -= isz16 + std::floor(4.0f * s);
                            }
                            ember::TextRight(gui, edge, y + (rh - body) * 0.5f, t.amber, cnt);
                            y += rh + 2.0f * s;
                        }
                    };
                    if (!haveChar_)
                        row("Log in to start today's counts.", t.muted, nullptr, t.muted);
                    else if (tab_ == 0)
                    {
                        DrawFishGear(ctx, gui, s, px, pad, iw, y);
                        DrawFishBlock(ctx, gui, s, px, pad, W, y, body, 0);
                        header("DAILY CATCHES", "catch_fish");
                        bar(fish_.points, kFishCap);
                        DrawFishBlock(ctx, gui, s, px, pad, W, y, body, 1);
                        header("SESSION", "catch_fish");
                        char per[16]{};
                        const fishcast::Session& ses = casts_.Session();
                        rate(ses.points, ses.started, per, sizeof per);
                        char a[16]{}, b[16]{}, c[16]{};
                        ::sprintf_s(a, "%d", ses.casts);
                        ::sprintf_s(b, "%d", ses.bites);
                        ::sprintf_s(c, "%d", ses.points);
                        row("Casts", t.muted, a, t.ivory);
                        row("Bites", t.muted, b, t.ivory);
                        row("Catches", t.muted, c, t.ivory);
                        auto stat = [&](const char* name, Out o) {
                            char n[16]{};
                            ::sprintf_s(n, "%d", ses.Of(o));
                            row(name, t.muted, n, t.ivory);
                        };
                        stat("Nothing", Out::Nothing);
                        stat("Lost", Out::Lost);
                        stat("Broke", Out::Broke);
                        stat("Gave up", Out::GaveUp);
                        row("Per hour", t.muted, per, t.amber);
                        header("TODAY'S CATCH", "catch_fish");
                        items(fish_.items, "catch_fish", "Nothing landed yet today.");
                    }
                    else if (tab_ == 1)
                    {
                        header("DIGGING", "gysahl");
                        const bool here = DigOf(Zone(ctx)) != nullptr;
                        row("Zone", t.muted, here ? zone_.c_str() : "No digging here", here ? t.ivory : t.bad);
                        row("Weather", t.muted, WeatherName(weather_), t.ivory);
                        char greens[16]{};
                        ::sprintf_s(greens, "%d", greens_);
                        iconLine("gysahl", "Greens", t.muted, greens, greens_ > 0 ? t.ivory : t.bad);
                        if (here)
                        {
                            const int rank = wing_ < 0 ? 0 : std::min(10, wing_ / 10);
                            const double now = Now();
                            const double zoneWait = zoneInAt_ > 0 ? zoneInAt_ + std::min(60.0, std::max(10.0, 60.0 - rank * 5.0)) : 0;
                            const double digWait  = lastDigAt_ > 0 ? lastDigAt_ + std::min(16.0, std::max(3.0, 15.0 - rank * 5.0)) : 0;
                            const int wait        = static_cast<int>(std::ceil(std::max(0.0, std::max(zoneWait, digWait) - now)));
                            char ready[32]{};
                            if (wait > 0)
                                ::sprintf_s(ready, "next dig in %ds", wait);
                            else
                                ::sprintf_s(ready, "ready");
                            row("Dig", t.muted, ready, wait > 0 ? t.amber : t.ok);
                        }
                        header("DAILY DIG CAP", "gysahl");
                        bar(dig_.points, kDigCap);
                        if (dig_.thrown > 0)
                        {
                            char th[16]{};
                            ::sprintf_s(th, "%d", dig_.thrown);
                            row("Thrown away", t.muted, th, t.amber);
                        }
                        header("SESSION", "gysahl");
                        char per[16]{}, d0[16]{}, d1[16]{}, d2[16]{};
                        rate(digSes_.found, digSes_.started, per, sizeof per);
                        ::sprintf_s(d0, "%d", digSes_.digs);
                        ::sprintf_s(d1, "%d", digSes_.found);
                        ::sprintf_s(d2, "%d", digSes_.nothing);
                        row("Digs", t.muted, d0, t.ivory);
                        row("Finds", t.muted, d1, t.ivory);
                        row("Nothing", t.muted, d2, t.ivory);
                        if (digSes_.tooClose > 0)
                        {
                            char tc[16]{};
                            ::sprintf_s(tc, "%d", digSes_.tooClose);
                            row("Too close", t.muted, tc, t.amber);
                        }
                        row("Per hour", t.muted, per, t.amber);
                        header("WING");
                        if (wing_ < 0)
                            row("Unknown", t.bad, "Talk to a stable clerk", t.muted);
                        else
                        {
                            char lv[24]{};
                            ::sprintf_s(lv, "%d", wing_);
                            row(RankName(wing_), t.ivory, lv, t.amber);
                        }
                        header("TODAY'S HAUL", "catch_ore");
                        items(dig_.items, "catch_ore", "Nothing dug up yet today.");
                    }
                    else
                    {
                        const int kind = HelmKind(tab_);
                        const char* title = tab_ == 2 ? "HARVESTING" : tab_ == 3 ? "LOGGING" : tab_ == 4 ? "MINING" : "EXCAVATION";
                        const char* toolIcon = kind == 1 ? "sickle" : kind == 3 ? "hatchet" : kind == 2 ? "excavate" : "pickaxe";
                        header(title, toolIcon);
                        const bool here = HelmHere(Zone(ctx), kind);
                        row("Zone", t.muted, here ? zone_.c_str() : "No points here", here ? t.ivory : t.bad);
                        const char* tool = kind == 1 ? "Sickles" : kind == 3 ? "Hatchets" : kind == 2 ? "Pickaxes" : "Pickaxes";
                        char cnt[16]{};
                        ::sprintf_s(cnt, "%d", tools_);
                        iconLine(toolIcon, tool, t.muted, cnt, tools_ > 0 ? t.ivory : t.bad);
                        header("SESSION", toolIcon);
                        const HelmSession& ses = helmSes_[kind];
                        char per[16]{}, n0[16]{}, n1[16]{}, n2[16]{}, n3[16]{};
                        rate(ses.finds, ses.started, per, sizeof per);
                        ::sprintf_s(n0, "%d", ses.attempts);
                        ::sprintf_s(n1, "%d", ses.finds);
                        ::sprintf_s(n2, "%d", ses.nothing);
                        ::sprintf_s(n3, "%d", ses.broken);
                        row("Attempts", t.muted, n0, t.ivory);
                        row("Finds", t.muted, n1, t.ivory);
                        row("Nothing", t.muted, n2, t.ivory);
                        row("Broken", t.muted, n3, t.ivory);
                        row("Per hour", t.muted, per, t.amber);
                        header("TODAY'S HAUL", "catch_ore");
                        char finds[16]{};
                        ::sprintf_s(finds, "%d", helm_[kind].points);
                        row("Finds", t.muted, finds, t.ivory);
                        items(helm_[kind].items, "catch_ore", "Nothing gathered yet today.");
                    }
                    y += 8.0f * s;
                    gui->PopFont();
                    contentH_ = y + scroll_ - top + pad;
                    scroll_   = std::min(scroll_, std::max(0.0f, contentH_ - h));
                }
                gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
            }
            gui->End();
            gui->PopStyleVar();
            DrawHookNotice(ctx, gui);
        }
        void RenderSettings(Context& ctx, host::Gui* gui)
        {
            cfg::Grid g(gui, ctx);
            bool ch = g.Toggle("Enabled", "Tracker on the right rail.", show_);
            open_ = ember::rail::Get().IsOpen("tracker");
            const bool wasOpen = open_;
            g.Toggle("Open", "Panel slid in. The right rail tab toggles it too. Opening it closes quests.", open_);
            if (open_ != wasOpen)
            {
                if (open_)
                    ember::rail::Get().Open("tracker");
                else
                    ember::rail::Get().Close("tracker");
            }
            ch |= g.Toggle("Auto tab", "Switch to the activity you just started.", auto_);
            g.Section("Fishing");
            ch |= g.Toggle("Vibrate small", "Pad pulse for a small fish.", vib_[0]);
            ch |= g.Toggle("Vibrate large", "Pad pulse for a large fish.", vib_[1]);
            ch |= g.Toggle("Vibrate item", "Pad pulse for an item.", vib_[2]);
            ch |= g.Toggle("Vibrate monster", "Pad pulse for a monster.", vib_[3]);
            ch |= g.Toggle("Vibrate nothing", "Pad pulse when the cast catches nothing.", vibNone_);
            ch |= g.Toggle("Want small", "A small fish counts as a catch you want.", want_[0]);
            ch |= g.Toggle("Want large", "A large fish counts as a catch you want.", want_[1]);
            ch |= g.Toggle("Want item", "An item counts as a catch you want.", want_[2]);
            ch |= g.Toggle("Want monster", "A monster counts as a catch you want.", want_[3]);
            int breakMode = breakLine_ ? 1 : 0;
            static const char* kBreak[] = {"Rod breaks", "Rod and line"};
            if (g.Choice("Warn on", "A terrible feeling can break the rod. Line also flags a bad feeling.", breakMode, kBreak, 2))
            {
                breakLine_ = breakMode == 1;
                ch         = true;
            }
            ch |= g.Toggle("Fish-on cue", "Play the fish-on clip when the chosen fish can be on this bite.", tts_);
            ch |= g.Toggle("Release cue", "Play the release clip when the bite is something else.", ttsRelease_);
            g.Info("Fish-on clip", cueFish_.empty() ? "default" : FileLeaf(cueFish_).c_str());
            if (g.Button("Fish-on clip", "Wave file for a bite that can be your chosen fish.", "Change"))
                RequestWav(1);
            if (!cueFish_.empty() && g.Button("Fish-on clip", "Go back to the fishon.wav FarplaneUI installs.", "Default"))
            {
                cueFish_.clear();
                ch = true;
            }
            g.Info("Release clip", cueRelease_.empty() ? "default" : FileLeaf(cueRelease_).c_str());
            if (g.Button("Release clip", "Wave file when the bite is not your chosen fish.", "Change"))
                RequestWav(2);
            if (!cueRelease_.empty() && g.Button("Release clip", "Go back to the releaseit.wav FarplaneUI installs.", "Default"))
            {
                cueRelease_.clear();
                ch = true;
            }
            ch |= g.Slider("Skill multiplier", "The server's fishing skill-up multiplier. 1.0 is the usual value.", skillMult_, 0.1f, 10.0f, "%.2f");
            if (ch)
                ctx.MarkDirty();
            char fish[32]{}, digs[32]{};
            ::sprintf_s(fish, "%d / %d", fish_.points, kFishCap);
            ::sprintf_s(digs, "%d / %d", dig_.points, kDigCap);
            g.Info("Fishing today", haveChar_ ? fish : "not logged in");
            g.Info("Digging today", haveChar_ ? digs : "not logged in");
            g.Info("Credit", "Skold, Grimwald, and Slowed. Catch odds follow Phoenix Tracker.");
        }
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool
        {
            const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
            const int named       = TabOf(sub);
            if (sub.empty() || sub == "toggle")
            {
                const bool showWas = show_;
                ember::rail::Get().Toggle("tracker");
                open_ = ember::rail::Get().IsOpen("tracker");
                if (open_)
                    show_ = true;
                if (show_ != showWas)
                    ctx.MarkDirty();
                return true;
            }
            else if (sub == "open")
            {
                const bool showWas = show_;
                show_ = true;
                ember::rail::Get().Open("tracker");
                open_ = true;
                if (show_ != showWas)
                    ctx.MarkDirty();
                return true;
            }
            else if (sub == "close")
            {
                ember::rail::Get().Close("tracker");
                open_ = false;
                return true;
            }
            else if (named >= 0)
            {
                tab_  = named;
                show_ = true;
                ember::rail::Get().Open("tracker");
                open_ = true;
            }
            else if (sub == "show")
            {
                show_ = true;
                ember::rail::Get().Open("tracker");
                open_ = true;
            }
            else if (sub == "hide")
            {
                show_ = false;
                ember::rail::Get().Close("tracker");
                open_ = false;
            }
            else if (sub == "auto")
            {
                auto_ = !auto_;
                ctx.Print(auto_ ? "Tracker: auto tab on." : "Tracker: auto tab off.");
            }
            else if (sub == "reset")
            {
                if (tab_ == 0)
                    casts_.ResetSession();
                else if (tab_ == 1)
                    digSes_ = {};
                else
                    helmSes_[HelmKind(tab_)] = {};
                casts_.ResetCast();
                hook_ = feeling_ = -1;
                ctx.Print("Tracker: session cleared.");
            }
            else if (sub == "set" && args.size() > 1)
            {
                const int n = std::max(0, std::atoi(args[1].c_str()));
                if (tab_ == 0)
                {
                    fish_.points = n;
                    fishLimit_   = n >= kFishCap;
                    ctx.Print("Tracker: fishing count set to " + std::to_string(n) + " / 200.");
                }
                else if (tab_ == 1)
                {
                    dig_.points = n;
                    digLimit_   = n >= kDigCap;
                    ctx.Print("Tracker: digging count set to " + std::to_string(n) + " / 100.");
                }
                else
                {
                    ctx.Print("Tracker: set changes the Fish or Dig daily count. Open that tab first.");
                    return true;
                }
                Note(ctx);
            }
            else if (sub == "skill" && args.size() > 1)
            {
                wing_ = std::clamp(std::atoi(args[1].c_str()), 0, 100);
                ctx.Print("Tracker: wing skill " + std::to_string(wing_) + ".");
                Note(ctx);
            }
            else if (sub == "pool")
            {
                const fishpool::Pool pool = MakePool(ctx, true);
                const int fish            = static_cast<int>(pool.kind[0].size() + pool.kind[1].size());
                std::string line          = "Tracker: ";
                if (!pool.known)
                    line += "no fishing data for this zone.";
                else
                {
                    line += pool.area != nullptr ? pool.area : "whole zone";
                    line += ". ";
                    line += std::to_string(fish);
                    line += pool.baitOk ? " fish can bite on this bait." : " fish. Equip bait the data knows.";
                }
                ctx.Print(line);
                return true;
            }
            else
            {
                ctx.Print("Tracker: /fpui tracker [fish|dig|harvest|log|mine|excavate|open|close|reset|auto|pool] | set <count> | skill <level>");
                return true;
            }
            ctx.MarkDirty();
            return true;
        }
    };

    TrackerModule::TrackerModule() : impl_(std::make_unique<Impl>()) {}
    TrackerModule::~TrackerModule() = default;
    void TrackerModule::Load(host::Config* cfg, const char* alias)
    {
        impl_->show_ = cfg->GetBool(alias, "tracker", "show", impl_->show_);
        impl_->auto_ = cfg->GetBool(alias, "tracker", "auto", impl_->auto_);
        impl_->tab_  = std::clamp(cfg->GetInt32(alias, "tracker", "tab", impl_->tab_), 0, 5);
        impl_->open_ = cfg->GetBool(alias, "tracker", "open", impl_->open_);
        impl_->vib_[0]     = cfg->GetBool(alias, "tracker", "vibSmall", true);
        impl_->vib_[1]     = cfg->GetBool(alias, "tracker", "vibLarge", true);
        impl_->vib_[2]     = cfg->GetBool(alias, "tracker", "vibItem", true);
        impl_->vib_[3]     = cfg->GetBool(alias, "tracker", "vibMonster", true);
        impl_->vibNone_    = cfg->GetBool(alias, "tracker", "vibNone", false);
        impl_->want_[0]    = cfg->GetBool(alias, "tracker", "wantSmall", true);
        impl_->want_[1]    = cfg->GetBool(alias, "tracker", "wantLarge", true);
        impl_->want_[2]    = cfg->GetBool(alias, "tracker", "wantItem", true);
        impl_->want_[3]    = cfg->GetBool(alias, "tracker", "wantMonster", true);
        impl_->breakLine_  = cfg->GetBool(alias, "tracker", "breakLine", false);
        impl_->tts_        = cfg->GetBool(alias, "tracker", "tts", false);
        impl_->ttsRelease_ = cfg->GetBool(alias, "tracker", "ttsRelease", true);
        impl_->alertsOpen_ = cfg->GetBool(alias, "tracker", "alertsOpen", true);
        impl_->ttsTarget_   = CleanTarget(ui::GetS(cfg, alias, "tracker", "ttsTarget", ""));
        impl_->cueFish_     = CleanWav(ui::GetS(cfg, alias, "tracker", "cueFish", ""));
        impl_->cueRelease_  = CleanWav(ui::GetS(cfg, alias, "tracker", "cueRelease", ""));
        impl_->hookX_ = static_cast<float>(cfg->GetInt32(alias, "tracker", "hookX", 48));
        impl_->hookY_ = static_cast<float>(cfg->GetInt32(alias, "tracker", "hookY", 80));
        impl_->skillMult_  = cfg->GetFloat(alias, "tracker", "skillMult", 1.0f);
        if (impl_->skillMult_ < 0.1f || impl_->skillMult_ > 10.0f)
            impl_->skillMult_ = 1.0f;
        ember::rail::Install();
        if (impl_->open_ && impl_->show_)
            ember::rail::Get().Open("tracker");
    }
    void TrackerModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "tracker", "show", impl_->show_);
        ui::SetB(cfg, alias, "tracker", "open", impl_->open_);
        ui::SetB(cfg, alias, "tracker", "auto", impl_->auto_);
        ui::SetI(cfg, alias, "tracker", "tab", impl_->tab_);
        ui::SetB(cfg, alias, "tracker", "vibSmall", impl_->vib_[0]);
        ui::SetB(cfg, alias, "tracker", "vibLarge", impl_->vib_[1]);
        ui::SetB(cfg, alias, "tracker", "vibItem", impl_->vib_[2]);
        ui::SetB(cfg, alias, "tracker", "vibMonster", impl_->vib_[3]);
        ui::SetB(cfg, alias, "tracker", "vibNone", impl_->vibNone_);
        ui::SetB(cfg, alias, "tracker", "wantSmall", impl_->want_[0]);
        ui::SetB(cfg, alias, "tracker", "wantLarge", impl_->want_[1]);
        ui::SetB(cfg, alias, "tracker", "wantItem", impl_->want_[2]);
        ui::SetB(cfg, alias, "tracker", "wantMonster", impl_->want_[3]);
        ui::SetB(cfg, alias, "tracker", "breakLine", impl_->breakLine_);
        ui::SetB(cfg, alias, "tracker", "tts", impl_->tts_);
        ui::SetB(cfg, alias, "tracker", "ttsRelease", impl_->ttsRelease_);
        ui::SetB(cfg, alias, "tracker", "alertsOpen", impl_->alertsOpen_);
        cfg->SetValue(alias, "tracker", "ttsTarget", impl_->ttsTarget_.c_str());
        cfg->SetValue(alias, "tracker", "cueFish", impl_->cueFish_.c_str());
        cfg->SetValue(alias, "tracker", "cueRelease", impl_->cueRelease_.c_str());
        ui::SetF(cfg, alias, "tracker", "skillMult", impl_->skillMult_);
        ui::SetI(cfg, alias, "tracker", "hookX", static_cast<int>(std::lround(impl_->hookX_)));
        ui::SetI(cfg, alias, "tracker", "hookY", static_cast<int>(std::lround(impl_->hookY_)));
    }
    void TrackerModule::Frame(Context& ctx) { impl_->Frame(ctx); }
    void TrackerModule::Render(Context& ctx, host::Gui* gui) { impl_->Render(ctx, gui); }
    void TrackerModule::RenderSettings(Context& ctx, host::Gui* gui) { impl_->RenderSettings(ctx, gui); }
    auto TrackerModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool { return impl_->Command(ctx, args); }
    void TrackerModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) { impl_->IncomingPacket(ctx, id, size, data); }
    void TrackerModule::Release(void)
    {
        impl_->CloseWavWindow();
        impl_->StopAlerts();
        if (impl_->stateDirty_)
            impl_->Write();
    }
} // namespace farplaneui
