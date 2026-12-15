/**
 * Farplane UI - FFXI auto-translate phrases for FarplaneUI's chat line.
 *
 * The phrase dictionary is the game's own auto-translate DAT, located through Ashita's resource manager:
 * file id 55665 on an English client, 55545 on a Japanese one (the client language: "jobs.names" index 1
 * in the default language equals the Japanese one). Technique as in XIUI's chat (learned from its
 * decompiled code; this is our own implementation). Records follow each other:
 *   [0] 0x02  [1] language (1 JP, 2 EN)  [2] group  [3] index
 *   index 0:  group header, 0x4C bytes in all (skipped)
 *   else:     [4] length L (with the NUL), Shift-JIS text at [5, 5+L); on JP records one more
 *             length-prefixed blob follows (skipped)
 * A text "@<letter><hex id>" names another table: A zones, C spells, J jobs, Y abilities.
 * One phrase goes out in a chat line as the 6 bytes FD 02 <language> <group> <index> FD.
 *
 * FarplaneUI's line is a plain ImGui text box, so a phrase is shown and edited as "{Phrase}" and only turned
 * into its 6-byte token when the line is sent (Encode).
 */

#ifndef FARPLANEUI_AUTOTRANS_HPP_INCLUDED
#define FARPLANEUI_AUTOTRANS_HPP_INCLUDED

#include "module.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace farplaneui::at
{
    struct Phrase
    {
        std::string text;  // UTF-8, as shown
        std::string lower; // for matching
        std::string token; // FD 02 lang group index FD
    };

    class Dictionary
    {
    public:
        static auto Shared(void) -> Dictionary&
        {
            static Dictionary d;
            return d;
        }
        // Loads once (again if the resource manager changes). False if the DAT couldn't be read.
        auto Load(host::Core* core) -> bool;
        // Phrases whose text starts with `prefix` (case-insensitive), sorted, at most `limit`.
        auto Match(const std::string& prefix, size_t limit) const -> std::vector<const Phrase*>;
        // A typed line (UTF-8) for QueueCommand: every "{Phrase}" that is a known phrase becomes its token, the rest is
        // converted to Shift-JIS (code page 932). `ok` is false if some text can't be sent in Shift-JIS.
        auto Encode(const std::string& utf8, bool& ok) const -> std::string;
        auto Count(void) const -> size_t { return phrases_.size(); }
        auto Status(void) const -> const std::string& { return status_; }

    private:
        const host::Resources* loadedFor_{nullptr};
        std::vector<Phrase> phrases_;
        std::unordered_map<std::string, size_t> byLower_; // lower-case text -> phrase
        std::string status_{"not loaded"};
    };
} // namespace farplaneui::at

#endif // FARPLANEUI_AUTOTRANS_HPP_INCLUDED
