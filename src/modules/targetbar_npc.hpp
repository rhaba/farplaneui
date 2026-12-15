/**
 * Farplane UI - NPC details on the target bar: a small "Details" button beside an NPC's name, and the
 * pop-out it opens (shop stock with icons and prices, and the items the NPC takes in trade).
 *
 * Data: resources\farplaneui\npcs.dat (npcdb.hpp), loaded on the first NPC target. Item names and icons
 * come from the game's resources, not the file. The pop-out has the mob info window's look.
 */
#ifndef FARPLANEUI_MODULES_TARGETBAR_NPC_HPP_INCLUDED
#define FARPLANEUI_MODULES_TARGETBAR_NPC_HPP_INCLUDED
#pragma once

#include "common.hpp"
#include "../npcdb.hpp"

namespace farplaneui
{
    class NpcDetails
    {
    public:
        // One per plugin: the target bar draws the button, and the pop-out follows the target.
        static auto Shared(void) -> NpcDetails&;

        // Width the button needs on the name line for target `idx`; 0 when it is not an NPC with a record
        // (then draw no button). Loads npcs.dat on first use.
        auto ButtonWidth(Context& ctx, host::Gui* gui, uint32_t idx) -> float;
        // Draws the button with its right edge at `right`, centred on the text line [top, top + lineH).
        // A click opens or closes the pop-out. Call inside the target bar window, after ButtonWidth.
        void Button(Context& ctx, host::Gui* gui, uint32_t idx, float right, float top, float lineH);
        // The pop-out, while it is open and target `idx` is an NPC with a record. It stays open across
        // targets and shows again on the next NPC that has one.
        void Window(Context& ctx, host::Gui* gui, uint32_t idx);
        auto Status(void) const -> const std::string& { return db_.Status(); }

    private:
        auto Record(Context& ctx, uint32_t idx) -> const NpcRecord*;
        NpcDb db_;
        bool open_{false};
        ImVec2 pos_{-1, -1};
    };
} // namespace farplaneui

#endif
