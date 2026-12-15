/**
 * Farplane UI - the order the Items window shows a bag in, as the game's own item menu does.
 *
 * The server keeps items in fixed slots, and its Sort (0x03A, see inventory_actions.hpp) only merges partial stacks;
 * LandSandBoat's GP_CLI_COMMAND_ITEM_STACK never moves anything. The ordering the player sees is the game client's:
 * it lists a bag by item id when it loads (log-in, zone) and when you pick Sort, and puts anything that arrives after
 * that at the end until the next sort. Order reproduces that for one bag.
 *
 * No Ashita here, so tools/test_invorder.cpp checks it headless.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace farplaneui::invorder
{
    // IItem::Type of a crystal (Windower res/items.lua type=8: the eight elemental crystals and their clusters).
    constexpr uint32_t kTypeCrystal = 8;

    struct Slot
    {
        uint8_t index{0}; // the server's slot, 1-80
        uint16_t id{0};   // item id
        uint32_t count{0};
        uint32_t type{0}; // IItem::Type
    };

    // The game's sort, as its item menu shows it (screenshot of 2026-12-07: Fire, Ice, Earth and Water Crystal, then
    // Nest Chest Key 1040, Instant Warp 4181, Honey 4370, Woozyshroom 4373, Sleepshroom 4374, Dark Bass 4428): crystals
    // first, then by item id; the same item, fuller stacks first, then by slot.
    inline void SortSlots(std::vector<Slot>& v)
    {
        std::stable_sort(v.begin(), v.end(), [](const Slot& a, const Slot& b) {
            const bool ca = a.type == kTypeCrystal, cb = b.type == kTypeCrystal;
            if (ca != cb)
                return ca;
            if (a.id != b.id)
                return a.id < b.id;
            if (a.count != b.count)
                return a.count > b.count;
            return a.index < b.index;
        });
    }

    class Order
    {
        struct Kept
        {
            uint8_t index;
            uint16_t id;
        };
        std::vector<Kept> kept_;
        bool sorted_{false};

    public:
        // Sort again on the next View (the Sort button, a zone, log-in).
        void Resort(void) { sorted_ = false; }

        // The bag's slots in display order. `now` is every occupied slot, in slot order.
        auto View(const std::vector<Slot>& now) -> std::vector<uint8_t>
        {
            std::vector<Slot> out;
            out.reserve(now.size());
            if (!sorted_)
            {
                out = now;
                SortSlots(out);
                sorted_ = true;
            }
            else
            {
                // What was there stays where it was (a slot whose item changed counts as new); the rest goes last.
                std::vector<bool> used(now.size(), false);
                for (const Kept& k : kept_)
                    for (size_t i = 0; i < now.size(); ++i)
                        if (!used[i] && now[i].index == k.index && now[i].id == k.id)
                        {
                            out.push_back(now[i]);
                            used[i] = true;
                            break;
                        }
                for (size_t i = 0; i < now.size(); ++i)
                    if (!used[i])
                        out.push_back(now[i]);
            }
            kept_.clear();
            std::vector<uint8_t> view;
            view.reserve(out.size());
            for (const Slot& s : out)
            {
                kept_.push_back({s.index, s.id});
                view.push_back(s.index);
            }
            return view;
        }
    };
} // namespace farplaneui::invorder
