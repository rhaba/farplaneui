/**
 * Farplane UI - target bar: magic land chance badges ("Fire -20%"), next to the damage-taken icons.
 */
#ifndef FARPLANEUI_MODULES_TARGETBAR_MAGIC_HPP_INCLUDED
#define FARPLANEUI_MODULES_TARGETBAR_MAGIC_HPP_INCLUDED
#pragma once

#include "../module.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace farplaneui::targetbar
{
    struct LandBadge
    {
        std::string text; // "Magic", then "Fire -20%", "Ice +3%", "Dark resists"
        std::string tip;
        bool label{false};  // the leading "Magic" label (dim)
        bool better{false}; // lands more often than on a neutral mob
    };

    // Badges for a monster target: one per element whose resistance moves your land chance off a neutral mob's,
    // after a "Magic" label. Neutral elements are left out; empty when every element is neutral, the mob has no
    // resistance data, or neither data set knows its level. Loads <resources>\mobdb\resist\<zone>.dat when the zone
    // changes. Reads the player's main job level and zone from the party; no writes, no packets.
    auto MagicLandBadges(Context& ctx, uint32_t targetIndex, const char* name) -> std::vector<LandBadge>;
} // namespace farplaneui::targetbar

#endif // FARPLANEUI_MODULES_TARGETBAR_MAGIC_HPP_INCLUDED
