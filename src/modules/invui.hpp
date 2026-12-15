/**
 * Farplane UI - shared pieces of the Items window, the Equipment window, the docked equipment grid and
 * the GearSwap set grid: reading bags, sending inventory actions, and item drag and drop.
 *
 * Drag payloads: kItemPayload carries a DragItem (an item in a bag), kSlotPayload a DragSlot (what is
 * worn in an equipment slot). Any equipment slot accepts an item that fits it; the Items window accepts
 * a slot (take it off) and items on its bag tabs (move).
 */
#ifndef FARPLANEUI_MODULES_INVUI_HPP_INCLUDED
#define FARPLANEUI_MODULES_INVUI_HPP_INCLUDED
#pragma once

#include "common.hpp"
#include "../inventory_actions.hpp"

namespace farplaneui::invui
{
    inline constexpr const char* kItemPayload = "FPUI_ITEM";
    inline constexpr const char* kSlotPayload = "FPUI_SLOT";

    struct DragItem
    {
        uint8_t bag{0}, index{0};
        uint16_t id{0};
        uint32_t count{0};
    };
    struct DragSlot
    {
        uint8_t slot{0};
    };

    // Equipment menu labels by slot id (Enums::EquipmentSlot order).
    extern const char* const kSlotNames[invact::kSlotCount];

    auto Inventory(const Context& ctx) -> IInventory*;
    // The item at (bag, index), or nullptr for an empty or unreadable slot.
    auto ItemAt(const Context& ctx, uint32_t bag, uint32_t index) -> const Ashita::FFXI::item_t*;
    auto Icon(Context& ctx, host::Item* item) -> IDirect3DTexture8*;
    // host::Item::Slots is a bitmask by equipment slot id.
    auto FitsSlot(const host::Item* item, uint32_t slot) -> bool;
    // The item id worn in `slot` (0 = nothing), and where it sits.
    auto Worn(const Context& ctx, uint32_t slot, uint32_t* bag = nullptr, uint32_t* index = nullptr) -> uint16_t;
    // First unlocked copy of `itemId` in a bag you can equip from.
    auto FindOwned(const Context& ctx, uint16_t itemId, uint32_t* bag, uint32_t* index) -> bool;

    // Each returns false and prints why when the action is not possible (nothing is sent then).
    // Equip and unequip go out at once, in combat too: GearSwap depends on instant swaps.
    auto EquipItem(Context& ctx, uint32_t bag, uint32_t index, uint32_t slot) -> bool;
    auto UnequipSlot(Context& ctx, uint32_t slot) -> bool;
    // Moves, drops and sorts are spaced by invact::Pacer; Pump() sends them, once per frame.
    auto MoveItem(Context& ctx, uint32_t fromBag, uint32_t index, uint32_t toBag) -> bool;
    auto DropItem(Context& ctx, uint32_t index, uint32_t count) -> bool;
    auto SortBag(Context& ctx, uint32_t bag) -> bool;
    // The game's own /item command, so the game checks the target and the recast.
    auto UseItem(Context& ctx, const host::Item* item) -> bool;
    void Pump(Context& ctx);

    // Drag and drop on an equipment slot. Call right after the slot's InvisibleButton.
    // `worn` may be null; then the slot is only a drop target.
    void SlotDragDrop(Context& ctx, host::Gui* gui, uint32_t slot, host::Item* worn);
    // Popup body: items you own that fit `slot`, click to equip. Returns true when one was picked.
    auto SlotPicker(Context& ctx, host::Gui* gui, uint32_t slot) -> bool;

    // GearSwap set building (the Gear Sets grid): these only choose a piece, they never equip it.
    // The name GearSwap matches a piece by: English, else the client's default language (as EquippedNames).
    auto SetName(const host::Item* item) -> std::string;
    // Drop target for a set slot. Takes an item from the Items window, or what's worn in a slot of the
    // Equipment window, when it fits `slot`. True with *out set when one was dropped; a misfit prints why.
    auto AcceptSetDrop(Context& ctx, host::Gui* gui, uint32_t slot, host::Item** out) -> bool;
    // Popup body for a set slot: a search box, "(empty)" and the items you own that fit, one row per item.
    // `current` is the piece the set has now. True when one was chosen: *out is it, or nullptr for empty.
    auto SetPiecePicker(Context& ctx, host::Gui* gui, uint32_t slot, const std::string& current, host::Item** out) -> bool;
} // namespace farplaneui::invui

#endif
