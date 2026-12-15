#pragma once

// Arithmetic for the points strip's "lvl in H:MM" segment. Header only, no Ashita types (tools/test_pointsmath.cpp).

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace farplaneui::pointsmath
{
    // Past this the countdown is noise (a rate from one kill an hour ago), so the strip hides it.
    constexpr double kMaxHoursToLevel = 99.0;

    // Hours until exp reaches tnl at perHour XP an hour. Nothing when the rate is zero, negative or not a number,
    // when there is nothing left to earn (exp >= tnl), or when the answer is over kMaxHoursToLevel.
    inline auto HoursToLevel(uint32_t exp, uint32_t tnl, double perHour) -> std::optional<double>
    {
        if (!(perHour > 0.0) || !std::isfinite(perHour) || exp >= tnl)
            return std::nullopt;
        const double hours = static_cast<double>(tnl - exp) / perHour;
        if (!std::isfinite(hours) || hours > kMaxHoursToLevel)
            return std::nullopt;
        return hours;
    }

    // "H:MM", minutes rounded up so a countdown that still runs never reads 0:00.
    inline auto Clock(double hours) -> std::string
    {
        const long minutes = static_cast<long>(std::ceil(hours * 60.0 - 1e-9));
        char b[24]{};
        std::snprintf(b, sizeof(b), "%ld:%02ld", minutes / 60, minutes % 60);
        return b;
    }
} // namespace farplaneui::pointsmath
