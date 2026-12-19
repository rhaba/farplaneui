#ifndef FARPLANEUI_VERSION_HPP_INCLUDED
#define FARPLANEUI_VERSION_HPP_INCLUDED

#include <stdio.h>

namespace farplaneui
{

// Ashita's plugin list prints GetVersion() with two digits after the decimal
// ("Loaded plugin: FarplaneUI - Version: 0.12"). A three-part label does not
// survive that print: returning 0.118 (meant as 0.11.8) was shown as 0.12,
// while the chat lines still said v0.11.8. This double is the number Ashita shows.
constexpr double kPluginVersion = 3.33;

// Call sites format into char[8]. sprintf_s aborts when the text does not fit,
// so a typo such as 10000.12 would take the game down on load. Two decimals
// below 1000 stay inside that buffer ("999.99" plus a NUL).
static_assert(kPluginVersion >= 0.0 && kPluginVersion < 1000.0, "plugin version must fit a two-decimal Ashita print in char[8]");

inline void FormatPluginVersion(char* dst, size_t cap)
{
    if (dst == nullptr || cap == 0)
        return;
    ::sprintf_s(dst, cap, "%.2f", kPluginVersion);
}

} // namespace farplaneui

#endif // FARPLANEUI_VERSION_HPP_INCLUDED
