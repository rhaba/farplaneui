/**
 * Farplane UI - auto-translate dictionary and encoding (see autotrans.hpp).
 */

#include "autotrans.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace farplaneui::at
{
    namespace
    {
        auto Lower(std::string s) -> std::string
        {
            for (auto& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
        // Shift-JIS (cp 932) <-> UTF-8 through UTF-16.
        auto Convert(const std::string& in, UINT from, UINT to, bool* lossy = nullptr) -> std::string
        {
            if (in.empty())
                return {};
            const int wn = ::MultiByteToWideChar(from, 0, in.data(), static_cast<int>(in.size()), nullptr, 0);
            if (wn <= 0)
                return {};
            std::wstring w(static_cast<size_t>(wn), L'\0');
            ::MultiByteToWideChar(from, 0, in.data(), static_cast<int>(in.size()), w.data(), wn);
            BOOL usedDefault = FALSE;
            const bool sjis = to == 932;
            const int n = ::WideCharToMultiByte(to, sjis ? WC_NO_BEST_FIT_CHARS : 0, w.data(), wn, nullptr, 0, nullptr, sjis ? &usedDefault : nullptr);
            if (n <= 0)
                return {};
            std::string out(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(to, sjis ? WC_NO_BEST_FIT_CHARS : 0, w.data(), wn, out.data(), n, nullptr, sjis ? &usedDefault : nullptr);
            if (lossy != nullptr)
                *lossy = usedDefault != FALSE;
            return out;
        }
        // The game's own brace characters inside phrase texts (Shift-JIS EF 27 / EF 28) are dropped: we add our braces.
        auto StripGameBraces(const std::string& sjis) -> std::string
        {
            std::string out;
            for (size_t i = 0; i < sjis.size(); ++i)
            {
                const auto c = static_cast<unsigned char>(sjis[i]);
                if (c == 0xEF && i + 1 < sjis.size() && (sjis[i + 1] == 0x27 || sjis[i + 1] == 0x28))
                {
                    ++i;
                    continue;
                }
                out += sjis[i];
            }
            return out;
        }
    } // namespace

    auto Dictionary::Load(host::Core* core) -> bool
    {
        auto* rm = core != nullptr ? core->GetResourceManager() : nullptr;
        if (rm == nullptr)
            return false;
        if (rm == loadedFor_)
            return !phrases_.empty();
        loadedFor_ = rm;
        phrases_.clear();
        byLower_.clear();

        // Client language: a Japanese client's default "jobs.names" equals the Japanese one.
        const char* def = rm->GetString("jobs.names", 1);
        const char* jp  = rm->GetString("jobs.names", 1, 1);
        const bool japanese = def != nullptr && jp != nullptr && std::string(def) == jp;
        char path[MAX_PATH * 2]{};
        rm->GetFilePath(japanese ? 55545u : 55665u, path, sizeof(path));
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (path[0] == '\0' || !f)
        {
            status_ = std::string("auto-translate DAT not found (") + (path[0] != '\0' ? path : "no path") + ")";
            return false;
        }
        const std::streamoff size = f.tellg();
        if (size <= 0 || size > 0x100000)
        {
            status_ = "auto-translate DAT has an unexpected size";
            return false;
        }
        std::vector<uint8_t> d(static_cast<size_t>(size));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(d.data()), size);

        size_t p = 0;
        while (p + 5 <= d.size() && phrases_.size() < 0x4000)
        {
            if (d[p] != 0x02 || (d[p + 1] != 1 && d[p + 1] != 2))
                break; // not a record: stop (keep what was read)
            const uint8_t lang = d[p + 1], group = d[p + 2], index = d[p + 3];
            if (index == 0) // group header
            {
                p += 0x4C;
                continue;
            }
            const size_t len = d[p + 4];
            if (len == 0 || p + 5 + len > d.size())
                break;
            std::string sjis(reinterpret_cast<const char*>(&d[p + 5]), len);
            if (const size_t z = sjis.find('\0'); z != std::string::npos)
                sjis.resize(z);
            p += 5 + len;
            if (lang == 1 && p < d.size()) // Japanese record: one more length-prefixed blob
                p += 1 + d[p];
            if (group == 0 || sjis.empty())
                continue;
            std::string text;
            if (sjis[0] == '@' && sjis.size() > 2) // a name from another table
            {
                const char* table = sjis[1] == 'A' ? "zones.names" : sjis[1] == 'C' ? "spells.names" : sjis[1] == 'J' ? "jobs.names" : sjis[1] == 'Y' ? "abilities.names" : nullptr;
                char* end = nullptr;
                const unsigned long id = std::strtoul(sjis.c_str() + 2, &end, 16);
                const char* name = table != nullptr && end != nullptr && *end == '\0' ? rm->GetString(table, static_cast<uint32_t>(id)) : nullptr;
                if (name == nullptr || name[0] == '\0')
                    continue;
                text = Convert(name, 932, CP_UTF8);
            }
            else
                text = Convert(StripGameBraces(sjis), 932, CP_UTF8);
            if (text.empty())
                continue;
            Phrase ph;
            ph.text  = text;
            ph.lower = Lower(text);
            ph.token = std::string{static_cast<char>(0xFD), 0x02, static_cast<char>(lang), static_cast<char>(group), static_cast<char>(index), static_cast<char>(0xFD)};
            byLower_.emplace(ph.lower, phrases_.size());
            phrases_.push_back(std::move(ph));
        }
        std::sort(phrases_.begin(), phrases_.end(), [](const Phrase& a, const Phrase& b) { return a.text < b.text; });
        byLower_.clear();
        for (size_t i = 0; i < phrases_.size(); ++i)
            byLower_.emplace(phrases_[i].lower, i);
        char b[96]{};
        ::sprintf_s(b, "%zu phrases (%s client)", phrases_.size(), japanese ? "Japanese" : "English");
        status_ = b;
        return !phrases_.empty();
    }

    auto Dictionary::Match(const std::string& prefix, size_t limit) const -> std::vector<const Phrase*>
    {
        std::vector<const Phrase*> out;
        const std::string lp = Lower(prefix);
        if (lp.empty())
            return out;
        for (const auto& ph : phrases_)
            if (ph.lower.compare(0, lp.size(), lp) == 0)
            {
                out.push_back(&ph);
                if (out.size() >= limit)
                    break;
            }
        return out;
    }

    auto Dictionary::Encode(const std::string& utf8, bool& ok) const -> std::string
    {
        ok = true;
        std::string out, plain;
        auto flush = [&] {
            if (plain.empty())
                return;
            bool lossy = false;
            const std::string s = Convert(plain, CP_UTF8, 932, &lossy);
            if (lossy || s.empty())
                ok = false;
            out += s.empty() ? plain : s;
            plain.clear();
        };
        for (size_t i = 0; i < utf8.size();)
        {
            if (utf8[i] == '{')
                if (const size_t close = utf8.find('}', i + 1); close != std::string::npos)
                    if (const auto it = byLower_.find(Lower(utf8.substr(i + 1, close - i - 1))); it != byLower_.end())
                    {
                        flush();
                        out += phrases_[it->second].token;
                        i = close + 1;
                        continue;
                    }
            plain += utf8[i++];
        }
        flush();
        return out;
    }
} // namespace farplaneui::at
