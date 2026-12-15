#pragma once

// A Corsair roll's effect at a total. Shared by the CoR panel and the party buff timers. Tested by tools/test_corroll.cpp.

#include "data/cor_rolls.hpp"

#include <iterator>

namespace farplaneui::cor
{
    // The effect at a total of 1..11; 0 for anything else (no roll yet, or 12: a bust, which gives no effect).
    inline auto PowerAt(const Roll& r, int total) -> int
    {
        return total >= 1 && total <= static_cast<int>(std::size(r.powers)) ? r.powers[total - 1] : 0;
    }
} // namespace farplaneui::cor
