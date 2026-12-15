#pragma once
#include <cmath>

namespace farplaneui::panellayout
{
    // Persist editable geometry only. Content-driven sizes (and locked-window
    // clamping) must not schedule synchronous settings saves during combat.
    template<class Rect>
    auto ReadBack(Rect& saved, const Rect& current, bool movable, bool resizable) -> bool
    {
        const bool moved = movable && (std::abs(current.x - saved.x) > .5f || std::abs(current.y - saved.y) > .5f);
        const bool resized = resizable && (std::abs(current.w - saved.w) > .5f || std::abs(current.h - saved.h) > .5f);
        if (movable)
        {
            saved.x = current.x;
            saved.y = current.y;
        }
        if (resizable)
        {
            saved.w = current.w;
            saved.h = current.h;
        }
        return moved || resized;
    }
}
