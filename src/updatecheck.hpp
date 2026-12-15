/**
 * Farplane UI - update check logic (no Windows or Ashita calls, so tools/test_updatecheck.cpp can test it).
 *
 * The site answers GET https://farplane.org/api/farplaneui/latest with a small JSON object, e.g.
 *   {"version":"1.1","released":"2026-12-20","page":"https://farplane.org/portal/#farplaneui"}
 * Versions compare as Ashita shows them: two decimals ("1.1" == 1.10, newer than 1.05).
 */
#ifndef FARPLANEUI_UPDATECHECK_HPP_INCLUDED
#define FARPLANEUI_UPDATECHECK_HPP_INCLUDED

#include <cmath>
#include <cstdlib>
#include <string>

namespace farplaneui::update
{
    // How often the plugin asks (seconds): once a day, and the first time a short while after it loads.
    constexpr double kInterval   = 24.0 * 60.0 * 60.0;
    constexpr double kFirstDelay = 30.0;
    // After a failed check (no network, site down): try again in an hour rather than a day.
    constexpr double kRetry = 60.0 * 60.0;

    // The string value of "key" in a flat JSON object ('' when missing or not a string). Handles \" and \\.
    inline auto JsonString(const std::string& json, const std::string& key) -> std::string
    {
        const std::string quoted = "\"" + key + "\"";
        size_t p                 = json.find(quoted);
        if (p == std::string::npos)
            return {};
        p += quoted.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n'))
            ++p;
        if (p >= json.size() || json[p] != ':')
            return {};
        ++p;
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n'))
            ++p;
        if (p >= json.size() || json[p] != '"')
            return {};
        std::string out;
        for (++p; p < json.size(); ++p)
        {
            const char c = json[p];
            if (c == '"')
                return out;
            if (c == '\\' && p + 1 < json.size())
                ++p;
            out += json[p];
            if (out.size() > 256) // nothing we read is that long: not the answer we expect
                return {};
        }
        return {}; // no closing quote
    }

    // "1.1" -> 110, "1.05" -> 105, "0.12" -> 12 (hundredths, as Ashita prints it). -1 when it isn't a version.
    inline auto Hundredths(const std::string& s) -> long
    {
        if (s.empty() || s.size() > 12)
            return -1;
        for (const char c : s)
            if ((c < '0' || c > '9') && c != '.')
                return -1;
        if (s.front() == '.' || s.back() == '.' || s.find('.') != s.rfind('.'))
            return -1;
        char* end      = nullptr;
        const double v = std::strtod(s.c_str(), &end);
        if (end == s.c_str() || *end != '\0' || !(v >= 0.0) || v >= 1000.0)
            return -1;
        return std::lround(v * 100.0);
    }
    inline auto Hundredths(double v) -> long { return v >= 0.0 && v < 1000.0 ? std::lround(v * 100.0) : -1; }

    // True when `latest` (the site's text) is a newer version than the one running.
    inline auto IsNewer(const std::string& latest, double installed) -> bool
    {
        const long l = Hundredths(latest), i = Hundredths(installed);
        return l >= 0 && i >= 0 && l > i;
    }

    // Seconds are a wall clock (time()). lastCheck 0 = never; a clock that went backwards counts as due.
    inline auto Due(double lastCheck, double now, double interval = kInterval) -> bool
    {
        return lastCheck <= 0.0 || now < lastCheck || now - lastCheck >= interval;
    }
} // namespace farplaneui::update

#endif // FARPLANEUI_UPDATECHECK_HPP_INCLUDED
