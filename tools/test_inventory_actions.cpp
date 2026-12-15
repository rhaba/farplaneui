// Headless check of the inventory packets against Windower's fields.lua layouts
// (assets/gearswap/addons/libs/packets/fields.lua) and packets.build's header.
#include "inventory_actions.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace farplaneui::invact;

namespace
{
    int failures = 0;

    void Expect(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }

    void ExpectBytes(const std::optional<Packet>& p, uint16_t id, const std::vector<uint8_t>& want, const char* what)
    {
        if (!p)
        {
            std::fprintf(stderr, "FAIL: %s was rejected, expected a 0x%03X packet\n", what, id);
            ++failures;
            return;
        }
        if (p->id != id || p->bytes != want)
        {
            std::fprintf(stderr, "FAIL: %s bytes differ from fields.lua\n  got: ", what);
            for (const uint8_t b : p->bytes)
                std::fprintf(stderr, "%02X ", b);
            std::fprintf(stderr, "\n want: ");
            for (const uint8_t b : want)
                std::fprintf(stderr, "%02X ", b);
            std::fprintf(stderr, "\n");
            ++failures;
        }
    }
} // namespace

int main()
{
    // Header: id 0x050, 2 words -> 0x050 | 2 << 9 = 0x0450 -> 50 04.
    ExpectBytes(Equip(8, 12, 4), kEquipItem, {0x50, 0x04, 0, 0, 12, 4, 8, 0}, "equip head from Wardrobe index 12");
    ExpectBytes(Unequip(13), kEquipItem, {0x50, 0x04, 0, 0, 0, 13, 0, 0}, "unequip ring 1");
    // 0x029, 3 words -> 0x029 | 3 << 9 = 0x0629.
    ExpectBytes(Move(0, 7, 5, 12), kMoveItem, {0x29, 0x06, 0, 0, 12, 0, 0, 0, 0, 5, 7, kAnyIndex}, "move 12 from inventory 7 to satchel");
    ExpectBytes(Drop(0, 3, 1), kDropItem, {0x28, 0x06, 0, 0, 1, 0, 0, 0, 0, 3, 0, 0}, "drop 1 from inventory 3");
    // 0x03A, 2 words -> 0x043A.
    ExpectBytes(Sort(5), kSortBag, {0x3A, 0x04, 0, 0, 5, 0, 0, 0}, "sort satchel");

    Expect(!Equip(5, 1, 4), "equip from the Satchel must be rejected (bags.lua: not equippable)");
    Expect(!Equip(0, 0, 4), "equip of inventory index 0 (gil) must be rejected");
    Expect(!Equip(0, 1, 16), "equip slot 16 must be rejected (16 slots, 0-15)");
    Expect(!Move(0, 1, 0, 1), "a move into the same bag must be rejected");
    Expect(!Move(1, 1, 0, 1), "a move out of the Mog Safe must be rejected (Mog House only)");
    Expect(!Move(0, 1, 5, 0), "a move of 0 items must be rejected");
    Expect(!Drop(5, 1, 1), "a drop from the Satchel must be rejected (inventory only)");
    Expect(!Drop(0, 81, 1), "a drop past index 80 must be rejected");
    Expect(!Sort(2), "a sort of Storage must be rejected (Mog House only)");
    Expect(Locked(kStatusEquipped) && Locked(kStatusBazaar) && !Locked(0), "equipped and bazaar items are locked, plain items are not");

    // Pacer: the first packet goes at once, the next only after kGapSeconds.
    Pacer pacer;
    Expect(pacer.Push(*Sort(0)) && pacer.Push(*Sort(5)), "the pacer takes two sorts");
    Expect(pacer.Next(10.0).has_value(), "the first queued packet is due at once");
    Expect(!pacer.Next(10.0 + Pacer::kGapSeconds / 2).has_value(), "the second packet must wait kGapSeconds");
    Expect(pacer.Next(10.0 + Pacer::kGapSeconds).has_value(), "the second packet is due after kGapSeconds");
    Expect(pacer.Pending() == 0, "the pacer is empty after both packets");

    if (failures != 0)
        return EXIT_FAILURE;
    std::puts("inventory actions: ok");
    return EXIT_SUCCESS;
}
