/**
 * Farplane UI - merging changed settings into farplaneui.ini text in one pass.
 *
 * IConfigurationManager::Save rewrote the file a key at a time (the file's shape, keys appended to the end of their
 * section, no spaces around '=', is what WritePrivateProfileString leaves). With ~700 keys that was ~700 rewrites of
 * the file, on the render thread: 12.9 s per save on a tester's PC (farplaneui_perf_2026-12-07_190615.log,
 * "settings-save"). Merge applies every change to the text at once, the way WritePrivateProfileString would have
 * placed them: an existing key is changed where it stands (section and key matched without regard to case), a new
 * key goes after the last key of its section, and a new section goes at the end. Everything else is kept as it was.
 *
 * No Ashita and no Win32 here, so tools/test_iniwrite.cpp checks it headless; src/iniwriter.cpp does the file work.
 */
#pragma once

#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace farplaneui::ini
{
    struct Update
    {
        std::string section, key, value;
    };

    namespace detail
    {
        inline auto Lower(std::string s) -> std::string
        {
            for (char& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
        inline auto Trim(const std::string& s) -> std::string
        {
            size_t a = 0, b = s.size();
            while (a < b && (s[a] == ' ' || s[a] == '\t'))
                ++a;
            while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t'))
                --b;
            return s.substr(a, b - a);
        }
        // "[name]" (spaces allowed around it) -> name; otherwise false.
        inline auto SectionName(const std::string& line, std::string& name) -> bool
        {
            const std::string t = Trim(line);
            if (t.size() < 2 || t.front() != '[' || t.back() != ']')
                return false;
            name = Trim(t.substr(1, t.size() - 2));
            return true;
        }
        // "key=value" -> key; comments (';' or '#') and lines without '=' are not keys.
        inline auto KeyName(const std::string& line, std::string& key) -> bool
        {
            const std::string t = Trim(line);
            if (t.empty() || t[0] == ';' || t[0] == '#')
                return false;
            const size_t eq = t.find('=');
            if (eq == std::string::npos || eq == 0)
                return false;
            key = Trim(t.substr(0, eq));
            return !key.empty();
        }
    } // namespace detail

    // `text` with every update applied, in order (a later update to the same key wins). Lines end in CRLF.
    inline auto Merge(const std::string& text, const std::vector<Update>& updates) -> std::string
    {
        using namespace detail;
        // Lines, without their endings.
        std::vector<std::string> lines;
        {
            size_t at = 0;
            while (at < text.size())
            {
                size_t nl = text.find('\n', at);
                std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                lines.push_back(std::move(line));
                if (nl == std::string::npos)
                    break;
                at = nl + 1;
            }
        }
        // The file as sections: the lines before the first header are section -1 (kept, never matched).
        struct Section
        {
            std::string header;              // the header line as it was ("" for the part before any header)
            std::vector<std::string> body;   // its lines
        };
        std::vector<Section> sections;
        sections.push_back({});
        for (auto& line : lines)
        {
            std::string name;
            if (SectionName(line, name))
                sections.push_back({line, {}});
            else
                sections.back().body.push_back(std::move(line));
        }
        std::unordered_map<std::string, size_t> bySection; // lower name -> first section with that name
        for (size_t i = 1; i < sections.size(); ++i)
        {
            std::string name;
            SectionName(sections[i].header, name);
            bySection.emplace(Lower(name), i);
        }
        // Per section, lower key -> its line in body (the first one, as WritePrivateProfileString finds).
        std::unordered_map<size_t, std::unordered_map<std::string, size_t>> keyLine;
        auto keysOf = [&](size_t s) -> std::unordered_map<std::string, size_t>& {
            auto it = keyLine.find(s);
            if (it != keyLine.end())
                return it->second;
            auto& m = keyLine[s];
            for (size_t i = 0; i < sections[s].body.size(); ++i)
            {
                std::string key;
                if (KeyName(sections[s].body[i], key))
                    m.emplace(Lower(key), i);
            }
            return m;
        };
        for (const Update& u : updates)
        {
            if (u.section.empty() || u.key.empty())
                continue;
            const std::string ls = Lower(u.section);
            auto si               = bySection.find(ls);
            size_t s;
            if (si == bySection.end())
            {
                sections.push_back({"[" + u.section + "]", {}});
                s = sections.size() - 1;
                bySection.emplace(ls, s);
            }
            else
                s = si->second;
            auto& keys = keysOf(s);
            auto& body = sections[s].body;
            const std::string line = u.key + "=" + u.value;
            if (auto ki = keys.find(Lower(u.key)); ki != keys.end())
            {
                body[ki->second] = line;
                continue;
            }
            // After the section's last non-blank line, so a blank line before the next header stays there.
            size_t at = body.size();
            while (at > 0 && Trim(body[at - 1]).empty())
                --at;
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(at), line);
            for (auto& [k, idx] : keys)
                if (idx >= at)
                    ++idx;
            keys.emplace(Lower(u.key), at);
        }
        std::string out;
        out.reserve(text.size() + 256);
        for (size_t i = 0; i < sections.size(); ++i)
        {
            if (i > 0)
                out += sections[i].header + "\r\n";
            for (const auto& line : sections[i].body)
                out += line + "\r\n";
        }
        return out; // every line ends in CRLF, the last one too
    }
} // namespace farplaneui::ini
