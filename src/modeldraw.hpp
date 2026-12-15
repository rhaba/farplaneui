/**
 * Farplane UI - which character's model the game is drawing right now, for Ember Glow (emberglow.hpp).
 *
 * The client draws one character's model through one routine, reached from two calls. Install points both calls at a
 * small gate of ours that notes the character, then runs the game's routine as usual; the note is dropped when the
 * routine returns. Every draw in between is that character's. See modeldraw.cpp for the facts and where they come from.
 */
#pragma once

#include <cstdint>
#include <string>

namespace farplaneui::modeldraw
{
    // Only at a render boundary (Present), where the game cannot be inside a model draw. False and why if the client's
    // calls were not found exactly as expected; nothing is changed then.
    auto Install(std::string& why) -> bool;
    // Puts the game's calls back if they are still ours. Not inside a model draw.
    void Remove(void);
    auto Installed(void) -> bool;
    // The actor whose model the game is drawing, or 0 between models. Game render thread only.
    auto Drawing(void) -> uintptr_t;
} // namespace farplaneui::modeldraw
