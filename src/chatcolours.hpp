/**
 * The game's Font Colors menu lines a player can override in FarplaneUI's chat window.
 * Each line is named by a chat mode that uses it (Windower's libs/chat/colors.lua numbers, which are
 * also what an inline 0x1F escape names). A line also covers every mode the client draws with the same
 * palette entry (everyone else's yell, mode 11, shares yours, mode 3), and `other`, the incoming mode,
 * for when that palette entry is not known. An override is kept per dock theme; with none, the line
 * keeps the game's own colour (the client's default, or what the player set in the game's Config).
 */
#ifndef FARPLANEUI_CHATCOLOURS_HPP_INCLUDED
#define FARPLANEUI_CHATCOLOURS_HPP_INCLUDED
#pragma once

#include <cstdint>

namespace farplaneui::chatcolours
{
    struct Line
    {
        const char* key;   // ini key part: chat colour_<theme>_<key>
        const char* label; // as the game's Font Colors menu names it
        uint8_t mode;      // chat mode whose colour this line sets
        uint8_t other;     // the incoming mode for the same line (0: none)
    };

    inline constexpr Line kLines[] = {
        {"say", "Say", 0x01, 9},
        {"shout", "Shout", 0x02, 10},
        {"yell", "Yell", 0x03, 11},
        {"tell", "Tell", 0x04, 12},
        {"party", "Party", 0x05, 13},
        {"linkshell", "Linkshell", 0x06, 14},
        {"linkshell2", "Linkshell 2", 213, 214}, // /ls2; 217 follows when the client draws it with the same palette entry
        {"emote", "Emotes", 0x07, 15},
        {"message", "Messages", 0x11, 0},
        {"npc", "NPC conversations", 0x8E, 0},
        {"cfh", "Calls for help", 0x08, 0},
        {"battle", "Standard battle messages", 0x32, 0},
        {"system", "Basic system messages", 0x79, 0},
        {"selfheal", "HP/MP you recover", 0x1E, 0},
        {"selfhurt", "HP/MP you lose", 0x1C, 0},
        {"selfbuff", "Beneficial effects you are granted", 0x38, 0},
        {"selfdebuff", "Detrimental effects you receive", 0x39, 0},
        {"selfresist", "Effects you resist", 0x3B, 0},
        {"selfevade", "Actions you evade", 0x1D, 0},
        {"otherheal", "HP/MP others recover", 0x16, 0},
        {"otherhurt", "HP/MP others lose", 0x14, 0},
        {"otherbuff", "Beneficial effects others are granted", 0x3C, 0},
        {"otherdebuff", "Detrimental effects others receive", 0x3D, 0},
        {"otherresist", "Effects others resist", 0x3F, 0},
        {"otherevade", "Actions others evade", 0x15, 0},
    };
    inline constexpr int kCount = static_cast<int>(sizeof(kLines) / sizeof(kLines[0]));

    // The line that names this chat mode (its own or incoming mode), or -1.
    constexpr auto Find(unsigned mode) -> int
    {
        for (int i = 0; i < kCount; ++i)
            if (kLines[i].mode == mode || (kLines[i].other != 0 && kLines[i].other == mode))
                return i;
        return -1;
    }

    // Every mode names one line, so Find gives each override exactly one line.
    constexpr auto ModesUnique() -> bool
    {
        for (int i = 0; i < kCount; ++i)
            if (Find(kLines[i].mode) != i || (kLines[i].other != 0 && Find(kLines[i].other) != i))
                return false;
        return true;
    }
    static_assert(ModesUnique(), "two Font Colors lines share a chat mode");
    static_assert(Find(3) == 2 && Find(11) == 2 && Find(0) == -1, "yell is modes 3 and 11; mode 0 is no line");
} // namespace farplaneui::chatcolours

#endif // FARPLANEUI_CHATCOLOURS_HPP_INCLUDED
