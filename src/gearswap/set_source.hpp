/**
 * Farplane UI - GearSwap host: where a gear set is written in the player's Lua files, and editing it.
 *
 * The Gear Sets window's editor opens the text that assigns a set ("sets.precast.FC = {...}"), lets
 * the player change it and writes it back. This file does the text work without Ashita so the headless
 * test covers it:
 *   - FindSetDefinitions: every assignment to a set path in a Lua source. The left side may be written
 *     sets.a.b, sets['a'].b, sets["a"]['b c'], sets.a[3]; the right side is taken whole up to the end
 *     of its expression (a { } table, set_combine( ... ), or anything else on that line), skipping
 *     strings ('', "", [[ ]]) and comments (--, --[[ ]]) so braces inside them don't count.
 *   - ReplaceRange: the source with one definition's text swapped.
 *   - CheckLuaSyntax: compiles a whole file (FarplaneUI's Lua, Windower syntax) without running it.
 */

#ifndef FARPLANEUI_GEARSWAP_SET_SOURCE_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_SET_SOURCE_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace farplaneui::gearswap
{
    // The keys of a set path as the Gear Sets window lists it: "sets.midcast['Cure IV']" ->
    // {"sets", "midcast", "Cure IV"}. Numbers stay as written ("3"). False if it can't be parsed.
    auto SplitSetPath(const std::string& path, std::vector<std::string>& keys) -> bool;

    struct SetDefinition
    {
        size_t begin{0}, end{0}; // [begin, end) in the source: from the first 's' of "sets" to the end of the value
        int line{0};             // 1-based line of `begin`
    };

    // Every assignment to `keys` in `source` (in order).
    auto FindSetDefinitions(const std::string& source, const std::vector<std::string>& keys) -> std::vector<SetDefinition>;

    // `source` with [begin, end) replaced by `text`.
    auto ReplaceRange(const std::string& source, size_t begin, size_t end, const std::string& text) -> std::string;

    // "" if `source` compiles as Lua (as GearSwap would load it), else the error message.
    auto CheckLuaSyntax(const std::string& source, const std::string& chunkName) -> std::string;

    // Whether the in-game text box can hold `s` unchanged: valid UTF-8 within U+0000..U+FFFF (no 4-byte
    // characters such as emoji, no overlong forms or surrogates). Other text would be rewritten by it.
    auto IsValidUtf8(const std::string& s) -> bool;

    // Windower equipment slots, index 0..15 (the same order GearSwap and the equipment grid use).
    inline constexpr const char* kSetSlotName[16] = {"main", "sub", "range", "ammo", "head", "body", "hands", "legs", "feet", "neck",
        "waist", "ear1", "ear2", "ring1", "ring2", "back"};

    // "TP", "precast.FC" or "sets.precast.FC" -> "sets.precast.FC". False when a piece is not a Lua name.
    auto CanonicalSetPath(const std::string& typed, std::string& path) -> bool;

    // One assignment. `slots[i]` empty is written as "empty". `indent` is put in front of each line
    // (the fields inside the table get four more spaces). The result ends with a newline.
    auto FormatSetAssignment(const std::string& path, const std::string slots[16], const std::string& indent) -> std::string;

    // Puts `assignment` just before the `end` of the last get_sets function.
    // 1 = written to `out`. 0 = the file has no get_sets (`out` unchanged). -1 = a get_sets was found
    // but its `end` could not be matched (`out` unchanged).
    auto InsertSetAssignment(const std::string& source, const std::string& assignment, std::string& out) -> int;

    // `block` is one set assignment. Empty slots (missing, "" or "empty") are filled from `slots`
    // (an empty string means that slot is not worn, so it is left alone). Named pieces stay.
    // False when the value is not a single table: `out` is left unchanged.
    auto MergeEquippedBlock(const std::string& block, const std::string slots[16], std::string& out) -> bool;

    // `block` is one set assignment. Writes `name` into equipment slot `slot` (0-15, kSetSlotName order),
    // replacing whatever value that slot had (a name, an augmented { } entry, a variable or `empty`) under any of
    // GearSwap's names for it (ear1, left_ear, lear...), or adding the slot under its kSetSlotName name.
    // An empty `name` writes `empty`. False when the value is not a single table: `out` is left unchanged.
    auto SetSlotInBlock(const std::string& block, int slot, const std::string& name, std::string& out) -> bool;

    // [begin, end) widened to the whole line when that statement is the only thing on it, including
    // one semicolon and the newline. Otherwise the semicolon after the expression is included and
    // the rest of the line stays.
    auto StatementSpan(const std::string& source, size_t begin, size_t end) -> std::pair<size_t, size_t>;

    // The file `/gs load` must open after a set is written. `loaded` is GearSwap's current_file,
    // the job file (BRD.lua). `edited` is the file that held the assignment, often an include
    // (Retainer_Brd_Gear.lua). Loading that include as the user file never calls init_gear_sets,
    // so the list falls back to GearSwap's built-in naked set.
    auto UserFileToLoad(const std::string& loaded, const std::string& edited) -> std::string;
} // namespace farplaneui::gearswap

#endif
