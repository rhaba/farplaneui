#pragma once

#include <cstdint>

// Who the game is drawing. Callers pass the flags they already read. The masks stay here.
// A party member only needs the rendered bit. An enemy also has to be a living monster.

namespace farplaneui::rendered
{
    inline auto IsMonster(uint32_t spawnFlags) -> bool { return (spawnFlags & 0x10u) != 0; }

    inline auto IsRendered(uint32_t renderFlags) -> bool { return (renderFlags & 0x4200u) == 0x200u; }

    inline auto IsPartyVisible(uint32_t renderFlags) -> bool { return (renderFlags & 0x200u) != 0; }

    inline auto IsLivingEnemy(bool exists, uint32_t spawnFlags, uint32_t renderFlags, uint32_t hp) -> bool
    {
        return exists && IsMonster(spawnFlags) && IsRendered(renderFlags) && hp != 0;
    }
}
