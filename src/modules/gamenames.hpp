/**
 * Farplane UI - hides the game's own name over an entity that has a FarplaneUI nameplate (gamenames.cpp).
 *
 * One client code write, made only while the player has "Hide the game's nameplates" on: the relative target of
 * the client's call that draws one entity's name is pointed at a gate in this DLL, which skips the draw for the
 * actors listed with SetHidden and passes every other call on to the game's own routine. Remove() puts the
 * original call target back.
 */
#ifndef FARPLANEUI_MODULES_GAMENAMES_HPP_INCLUDED
#define FARPLANEUI_MODULES_GAMENAMES_HPP_INCLUDED
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace farplaneui::gamenames
{
    // Most actors one frame can hide; the nameplates draw no more than this.
    constexpr size_t kMaxHidden = 64;

    // Finds the call by two byte patterns that must each match once in FFXiMain.dll, checks that the call still goes
    // to the game's name routine, then retargets it. On failure nothing is written and `why` says what did not match.
    auto Install(std::string& why) -> bool;
    // Puts the original call target back if it is still ours. If another hook was laid over ours since, this DLL is
    // pinned so the gate stays valid. Clears the hidden list. Safe to call when not installed.
    void Remove(void);
    auto Installed(void) -> bool;
    // Actor pointers (host::Entity::GetActorPointer) whose game name is skipped, from the game's next draw. count 0 shows
    // every name again. At most kMaxHidden are kept.
    void SetHidden(const uintptr_t* actors, size_t count);
} // namespace farplaneui::gamenames

#endif
