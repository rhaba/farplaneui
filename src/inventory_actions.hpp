/**
 * Farplane UI - inventory actions: the outgoing packets behind the Items and Equipment windows.
 *
 * Every byte layout here is copied from Windower's packets/fields.lua, bundled in this repo at
 * assets/gearswap/addons/libs/packets/fields.lua (outgoing 0x028, 0x029, 0x03A, 0x050), and the
 * header from packets.build in packets.lua ('b9b7H': 9-bit id, 7-bit size in 4-byte words including
 * the header, 16-bit sequence the client fills in). Bag rules come from assets/gearswap/res/bags.lua.
 *
 * No Ashita here, so tools/test_inventory_actions.cpp can check the bytes headlessly. The modules send
 * what these build through IPacketManager::AddOutgoingPacket (see modules/invui.cpp).
 */
#ifndef FARPLANEUI_INVENTORY_ACTIONS_HPP_INCLUDED
#define FARPLANEUI_INVENTORY_ACTIONS_HPP_INCLUDED
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace farplaneui::invact
{
    constexpr uint16_t kDropItem  = 0x028;
    constexpr uint16_t kMoveItem  = 0x029;
    constexpr uint16_t kSortBag   = 0x03A;
    constexpr uint16_t kEquipItem = 0x050;

    // 0x029 "Target Index": 0x52 when moving between bags (fields.lua). The server picks the free slot.
    constexpr uint8_t kAnyIndex = 0x52;
    // ffxi/inventory.h items_t holds 81 entries. Index 0 of the inventory is gil, never an item.
    constexpr uint8_t kMaxIndex   = 80;
    constexpr uint32_t kSlotCount = 16; // Enums::EquipmentSlot::Max
    constexpr uint32_t kBagCount  = 18; // Enums::Container::Max

    // item_t::Flags carries Windower's item status. These lock an item in place.
    constexpr uint32_t kStatusEquipped  = 5;
    constexpr uint32_t kStatusLinkshell = 19;
    constexpr uint32_t kStatusBazaar    = 25;
    constexpr auto Locked(uint32_t status) -> bool
    {
        return status == kStatusEquipped || status == kStatusLinkshell || status == kStatusBazaar;
    }

    struct BagInfo
    {
        uint8_t id;
        const char* name;
        bool equippable; // bags.lua equippable=true: gear can be worn straight from here
        bool everywhere; // bags.lua access="Everywhere"; the rest open only in your Mog House
    };
    inline constexpr std::array<BagInfo, kBagCount> kBags{{
        {0, "Inventory", true, true},
        {1, "Mog Safe", false, false},
        {2, "Storage", false, false},
        {3, "Temporary", false, false},
        {4, "Locker", false, false},
        {5, "Satchel", false, true},
        {6, "Sack", false, true},
        {7, "Case", false, true},
        {8, "Wardrobe", true, true},
        {9, "Mog Safe 2", false, false},
        {10, "Wardrobe 2", true, true},
        {11, "Wardrobe 3", true, true},
        {12, "Wardrobe 4", true, true},
        {13, "Wardrobe 5", true, true},
        {14, "Wardrobe 6", true, true},
        {15, "Wardrobe 7", true, true},
        {16, "Wardrobe 8", true, true},
        {17, "Recycle", false, false},
    }};
    inline auto Bag(uint32_t id) -> const BagInfo* { return id < kBags.size() ? &kBags[id] : nullptr; }

    struct Packet
    {
        uint16_t id{0};
        std::vector<uint8_t> bytes; // header included, as AddOutgoingPacket takes it
    };

    inline auto Header(uint16_t id, size_t total) -> Packet
    {
        Packet p{id, std::vector<uint8_t>(total, 0)};
        const uint32_t words = static_cast<uint32_t>(total / 4u);
        const uint32_t word  = (id & 0x1FFu) | (words << 9);
        p.bytes[0] = static_cast<uint8_t>(word & 0xFFu);
        p.bytes[1] = static_cast<uint8_t>((word >> 8) & 0xFFu);
        return p;
    }
    inline void PutU32(std::vector<uint8_t>& b, size_t at, uint32_t v)
    {
        for (size_t i = 0; i < 4; ++i)
            b[at + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
    }
    constexpr auto ItemIndex(uint32_t index) -> bool { return index >= 1 && index <= kMaxIndex; }

    // 0x050 Equip: item index 04, equip slot 05, bag 06. Only bags with equippable=true.
    inline auto Equip(uint32_t bag, uint32_t index, uint32_t slot) -> std::optional<Packet>
    {
        const BagInfo* b = Bag(bag);
        if (b == nullptr || !b->equippable || !ItemIndex(index) || slot >= kSlotCount)
            return std::nullopt;
        Packet p   = Header(kEquipItem, 8);
        p.bytes[4] = static_cast<uint8_t>(index);
        p.bytes[5] = static_cast<uint8_t>(slot);
        p.bytes[6] = static_cast<uint8_t>(bag);
        return p;
    }

    // GearSwap's 'empty' (equip_processing.lua): index 0 of bag 0 takes the slot off.
    inline auto Unequip(uint32_t slot) -> std::optional<Packet>
    {
        if (slot >= kSlotCount)
            return std::nullopt;
        Packet p   = Header(kEquipItem, 8);
        p.bytes[5] = static_cast<uint8_t>(slot);
        return p;
    }

    // 0x029 Move Item: count 04, bag 08, target bag 09, current index 0A, target index 0B.
    // Both bags must open where you are; Mog House bags are left to the game's own menus for now.
    inline auto Move(uint32_t fromBag, uint32_t index, uint32_t toBag, uint32_t count) -> std::optional<Packet>
    {
        const BagInfo* from = Bag(fromBag);
        const BagInfo* to   = Bag(toBag);
        if (from == nullptr || to == nullptr || fromBag == toBag || !from->everywhere || !to->everywhere || !ItemIndex(index) || count == 0)
            return std::nullopt;
        Packet p = Header(kMoveItem, 12);
        PutU32(p.bytes, 4, count);
        p.bytes[8]  = static_cast<uint8_t>(fromBag);
        p.bytes[9]  = static_cast<uint8_t>(toBag);
        p.bytes[10] = static_cast<uint8_t>(index);
        p.bytes[11] = kAnyIndex;
        return p;
    }

    // 0x028 Drop Item: count 04, bag 08, inventory index 09. The game only drops from the inventory.
    inline auto Drop(uint32_t bag, uint32_t index, uint32_t count) -> std::optional<Packet>
    {
        if (bag != 0 || !ItemIndex(index) || count == 0)
            return std::nullopt;
        Packet p = Header(kDropItem, 12);
        PutU32(p.bytes, 4, count);
        p.bytes[8] = static_cast<uint8_t>(bag);
        p.bytes[9] = static_cast<uint8_t>(index);
        return p;
    }

    // 0x03A Sort Item: bag 04. The server sorts the bag the way the game's own Sort does.
    inline auto Sort(uint32_t bag) -> std::optional<Packet>
    {
        const BagInfo* b = Bag(bag);
        if (b == nullptr || !b->everywhere)
            return std::nullopt;
        Packet p   = Header(kSortBag, 8);
        p.bytes[4] = static_cast<uint8_t>(bag);
        return p;
    }

    // Spaces out bag work (moves, drops, sorts) so a sort or a drag of many stacks does not reach the
    // server as one burst. Equip packets never go through here: gear swaps stay instant, in combat too.
    class Pacer
    {
        std::deque<Packet> queue_;
        double lastSent_{-1.0e9};

    public:
        static constexpr double kGapSeconds = 0.25;
        static constexpr size_t kMaxQueued  = 64;

        auto Push(Packet p) -> bool
        {
            if (queue_.size() >= kMaxQueued)
                return false;
            queue_.push_back(std::move(p));
            return true;
        }
        // The next packet due at `now` (seconds, any steady clock), or nothing yet.
        auto Next(double now) -> std::optional<Packet>
        {
            if (queue_.empty() || now - lastSent_ < kGapSeconds)
                return std::nullopt;
            Packet p = std::move(queue_.front());
            queue_.pop_front();
            lastSent_ = now;
            return p;
        }
        auto Pending(void) const -> size_t { return queue_.size(); }
        void Clear(void) { queue_.clear(); }
    };
} // namespace farplaneui::invact

#endif
