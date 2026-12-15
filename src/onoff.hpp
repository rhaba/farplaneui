#pragma once

// The [on|off] argument of a toggle command (/fpui shadows party on): "on" and "off" set it, anything else (nothing
// at all, usually) flips it. Case doesn't matter. Tested by tools/test_tracelog.cpp.

#include <string_view>

namespace farplaneui::ui
{
    inline auto OnOff(std::string_view arg, bool current) -> bool
    {
        auto is = [&](std::string_view word) {
            if (arg.size() != word.size())
                return false;
            for (size_t i = 0; i < arg.size(); ++i)
                if ((arg[i] >= 'A' && arg[i] <= 'Z' ? arg[i] + ('a' - 'A') : arg[i]) != word[i])
                    return false;
            return true;
        };
        return is("on") ? true : is("off") ? false : !current;
    }
}
