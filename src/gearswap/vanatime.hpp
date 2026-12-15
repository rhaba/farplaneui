/**
 * Farplane UI - GearSwap host: Vana'diel day, time of day and moon from the real clock.
 *
 * What windower.ffxi.get_info() reports as day, time, moon and moon_phase (GearSwap turns them into
 * world.day, world.time, world.moon_pct, world.moon; Mote / Selindrile use them for obis and
 * elemental gear). Same arithmetic as the server (LandSandBoat src/common/vana_time.h,
 * vanadiel_clock.h, earth_time.h):
 *   - Vana'diel time runs 25x real time from the Vana'diel epoch, Unix time 1009810800, which is
 *     day 0 (a Firesday) at 00:00.
 *   - weekday = days % 8 (0 Firesday ... 7 Darksday, res.days order).
 *   - moon: daysmod = (days + 886 years * 360 + 26) % 84; daysmod 0 = full (100%), 42 = new (0%);
 *     percent = round(100 * (1 - daysmod / 42)) while waning, round(100 * ((daysmod - 42) / 42)) waxing.
 *   - moon_phase (res.moon_phases 0 New Moon ... 6 Full Moon ... 11 Waning Crescent): the 84-day cycle
 *     cut into 12 phases of 7 days centred on new moon. This naming split is our approximation; the
 *     percentage is exact.
 * It relies on the PC clock being right (Windows time sync): Vana'diel time runs 25x, so one real
 * minute of clock error is 25 Vana'diel minutes, which can matter near a day change. Reading the
 * client's own Vana'diel clock from memory would remove that; not done yet.
 */

#ifndef FARPLANEUI_GEARSWAP_VANATIME_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_VANATIME_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cmath>
#include <cstdint>

namespace farplaneui::gearswap
{
    struct VanaTime
    {
        uint8_t weekday{0};   // 0 Firesday ... 7 Darksday
        uint16_t minutes{0};  // minutes since Vana'diel midnight (0-1439), as get_info().time
        uint8_t moonPct{0};   // 0-100
        uint8_t moonPhase{0}; // res.moon_phases id 0-11
    };

    // unixSeconds: real time in seconds since 1970-01-01 UTC.
    inline auto VanaTimeAt(double unixSeconds) -> VanaTime
    {
        constexpr double kEpoch      = 1009810800.0;
        constexpr int64_t kDay       = 86400;              // Vana'diel seconds per day
        constexpr int64_t kYearDays  = 360;
        const double vana            = (unixSeconds - kEpoch) * 25.0; // Vana'diel seconds since the epoch
        const int64_t seconds        = static_cast<int64_t>(std::floor(vana));
        const int64_t days           = seconds >= 0 ? seconds / kDay : -((-seconds + kDay - 1) / kDay);
        const int64_t secondOfDay    = seconds - days * kDay;
        VanaTime t;
        t.weekday                    = static_cast<uint8_t>(((days % 8) + 8) % 8);
        t.minutes                    = static_cast<uint16_t>(secondOfDay / 60);
        const int64_t daysmod        = (((days + 886 * kYearDays + 26) % 84) + 84) % 84;
        const double d               = static_cast<double>(daysmod);
        t.moonPct = static_cast<uint8_t>(daysmod >= 42 ? std::lround(100.0 * ((d - 42.0) / 42.0)) : std::lround(100.0 * (1.0 - d / 42.0)));
        // Days since new moon (daysmod 42), then 7-day phases centred on new / full.
        const int64_t sinceNew = (daysmod - 42 + 84) % 84;
        t.moonPhase            = static_cast<uint8_t>(((sinceNew + 3) / 7) % 12);
        return t;
    }
} // namespace farplaneui::gearswap

#endif
