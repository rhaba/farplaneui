/**
 * Reads the game's chat palette and Chat Filter bits from the running client.
 * Our window still draws the lines. A missed scan leaves the native log in place.
 */
#ifndef FARPLANEUI_CHATCLIENT_HPP_INCLUDED
#define FARPLANEUI_CHATCLIENT_HPP_INCLUDED
#pragma once

#include "../theme.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace farplaneui
{
    class GameChat
    {
    public:
        // Scans FFXiMain. `report` is a short log of what was found.
        void Scan(std::string& report);
        auto Filters(void) const -> bool { return filters_; }
        auto Palette(void) const -> bool { return palette_; }
        // Channel color for this chat mode.
        auto Color(int mode, Rgba& out) const -> bool;
        // Palette slot this chat mode is drawn with (its Font Colors line).
        auto Slot(int mode, uint8_t& out) const -> bool;
        // Inline 0x1E index, into the 17-color table.
        auto Swatch(uint8_t index, Rgba& out) const -> bool;
        // Inline 0x1F index, into the large palette table.
        auto Index(uint8_t index, Rgba& out) const -> bool;
        // 0 show, 1 hide, 2 hold. Hold is still shown. Unknown modes are shown.
        auto Decide(int mode) const -> int;
        // True when Decide reads this mode's own Chat Filter checkbox. Otherwise its hide bit is a guess.
        auto Named(int mode) const -> bool { return hasBit_[static_cast<unsigned>(mode) & 0xFFu] != 0; }
        // True when Config, Log, Window 1 would show this mode. Unknown rows are shown.
        auto Routed(int mode) const -> bool;

    private:
        auto ReadPalette(int& modes) -> bool;
        auto ReadFilters(void) -> bool;
        auto ReadDict(int& count) -> bool;
        auto Record(uint32_t id, uint32_t& value) const -> bool;

        bool palette_{false};
        bool filters_{false};
        bool dictOk_{false};
        uintptr_t image_{0};
        uintptr_t imageBytes_{0};
        uintptr_t records_{0};
        std::array<Rgba, 256> color_{};
        std::array<uint8_t, 256> has_{};
        // Palette-slot id the client assigned to this log mode. That id is the font-color row.
        std::array<uint8_t, 256> slot_{};
        std::array<uint8_t, 256> hasSlot_{};
        std::array<Rgba, 512> index_{};
        std::array<uint8_t, 512> hasIndex_{};
        std::array<Rgba, 17> swatch_{};
        std::array<uint8_t, 17> hasSwatch_{};
        // When set, this log mode uses the dictionary kind as its hide bit. One checkbox covers
        // the outgoing mode and the incoming mode (own shout is 2, everyone else's is 10).
        std::array<uint8_t, 256> bit_{};
        std::array<uint8_t, 256> subFor_{};
        std::array<uint8_t, 256> hasBit_{};
        std::string dictLog_;
        struct Entry
        {
            uint8_t kind{0};
            uint8_t sub{0};
            uint16_t id{0};
        };
        std::vector<Entry> dict_;
    };
} // namespace farplaneui

#endif
