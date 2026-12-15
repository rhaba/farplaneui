#pragma once

#include <cstdint>

namespace farplaneui::hptext
{
    // Discrete native-style HP warnings, independent of decorative bar gradients.
    // Input is the same 0..1 HP fraction used to draw the member's bar.
    constexpr auto Color(float fraction) -> uint32_t
    {
        if (fraction <= 0.25f) return 0xff4040;
        if (fraction <= 0.50f) return 0xffa040;
        if (fraction <= 0.75f) return 0xffff40;
        return 0xffffff;
    }
}
