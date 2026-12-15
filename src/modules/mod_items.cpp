/**
 * Farplane UI - Items window (Ctrl+I) and Equipment window (Ctrl+E).
 *
 * Our own windows in place of the game's Items and Equipment menus. They read the bags from IInventory and
 * act through modules/invui.hpp: equip and take off at once (in combat too), move / sort / drop paced.
 * Drag an item onto an equipment slot to wear it, onto a bag tab to move it; drag a worn piece onto the
 * Items window to take it off.
 */
#include "invui.hpp"
#include "../ember.hpp"

namespace farplaneui
{
    namespace
    {
        // DirectInput codes (dinput.h DIK_*), as gearswap/binds.cpp names them.
        constexpr uint32_t kDikI = 0x17;
        constexpr uint32_t kDikE = 0x12;
        constexpr const char* kItemsCommand = "/fpui items toggle";
        constexpr const char* kEquipCommand = "/fpui items equipment";

        // Ashita::FFXI::Enums::ItemFlags (host::Item::Flags).
        constexpr uint16_t kFlagCanUse  = 0x0200;
        constexpr uint16_t kFlagCanEquip = 0x0800;
        constexpr uint16_t kFlagNoTrade = 0x4000; // Ex
        constexpr uint16_t kFlagRare    = 0x8000;

        // Equipment menu order, as mod_equip.cpp draws it.
        constexpr uint32_t kGrid[16] = {0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8};

        auto Matches(const host::Item* item, const std::string& lowerQuery) -> bool
        {
            return lowerQuery.empty() || (item != nullptr && item->Name[0] != nullptr && ui::Lower(item->Name[0]).find(lowerQuery) != std::string::npos);
        }

        auto CellSize(void) -> float { return ember::On() ? ember::T().S(40.0f) : 38.0f; }

        // Slot frame + icon + stack count at `pos`. Same look as the equipment grid.
        void DrawCell(Context& ctx, host::Gui* gui, const ImVec2& pos, float cell, host::Item* item, uint32_t count, bool dim)
        {
            const bool em = ember::On();
            if (em)
                ember::Slot(ctx, gui, pos, cell, item != nullptr);
            else if (ctx.white != nullptr)
                ui::ImageAt(gui, ctx.white, pos, ImVec2(cell, cell), ImVec2(0, 0), ImVec2(1, 1), art::navy, 0.9f);
            if (item == nullptr)
                return;
            const float in = em ? ember::T().S(4) : 3.0f;
            if (IDirect3DTexture8* icon = invui::Icon(ctx, item); icon != nullptr)
                ui::ImageAt(gui, icon, ImVec2(pos.x + in, pos.y + in), ImVec2(cell - 2 * in, cell - 2 * in), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1},
                    dim ? 0.45f : 1.0f);
            if (item->StackSize > 1 && count > 0)
            {
                char num[12]{};
                ::sprintf_s(num, "%u", count);
                const ImVec2 ts = gui->CalcTextSize(num);
                gui->SetCursorScreenPos(ImVec2(std::round(pos.x + cell - 2 - ts.x), std::round(pos.y + cell - 1 - ts.y)));
                gui->TextColored(ImVec4(0.96f, 0.95f, 0.9f, 1.0f), "%s", num);
            }
        }

        void Header(Context& ctx, host::Gui* gui, const char* title, bool& show)
        {
            cfg::PushFont(gui, cfg::Font::Title, 15.0f);
            gui->TextColored(ToVec4(art::amber), "%s", title);
            cfg::PopFont(gui);
            gui->SameLine(std::max(0.0f, gui->GetWindowWidth() - 34.0f));
            if (gui->SmallButton("x"))
            {
                show = false;
                ctx.MarkDirty();
            }
        }
    } // namespace

    void ItemsModule::Bind(host::Core* core)
    {
        auto* input = core != nullptr ? core->GetInputManager() : nullptr;
        auto* kb    = input != nullptr ? input->GetKeyboard() : nullptr;
        if (kb == nullptr || bound_)
            return;
        // Ctrl only, and only while the chat line is closed, so typing is never taken.
        kb->Bind(kDikI, true, false, false, true, false, false, true, false, kItemsCommand);
        kb->Bind(kDikE, true, false, false, true, false, false, true, false, kEquipCommand);
        bound_ = true;
    }

    void ItemsModule::Unbind(void)
    {
        auto* input = core_ != nullptr ? core_->GetInputManager() : nullptr;
        auto* kb    = input != nullptr ? input->GetKeyboard() : nullptr;
        if (kb == nullptr || !bound_)
            return;
        kb->Unbind(kDikI, true, false, false, true, false, false, true, false);
        kb->Unbind(kDikE, true, false, false, true, false, false, true, false);
        bound_ = false;
    }

    void ItemsModule::Initialize(Context& ctx)
    {
        core_ = ctx.core;
        if (hotkeys_)
            Bind(core_);
    }
    void ItemsModule::Release(void) { Unbind(); }

    void ItemsModule::Load(host::Config* cfg, const char* alias)
    {
        show_      = cfg->GetBool(alias, "items", "show", show_);
        equipShow_ = cfg->GetBool(alias, "items", "equipShow", equipShow_);
        hotkeys_   = cfg->GetBool(alias, "items", "hotkeys", hotkeys_);
        ui::LoadRect(cfg, alias, "items", "win", user_);
        ui::LoadRect(cfg, alias, "items", "eq", equipUser_);
    }
    void ItemsModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "items", "show", show_);
        ui::SetB(cfg, alias, "items", "equipShow", equipShow_);
        ui::SetB(cfg, alias, "items", "hotkeys", hotkeys_);
        ui::SaveRect(cfg, alias, "items", "win", user_);
        ui::SaveRect(cfg, alias, "items", "eq", equipUser_);
    }

    void ItemsModule::Frame(Context& ctx) { invui::Pump(ctx); }

    auto ItemsModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string("toggle") : ui::Lower(args[0]);
        if (sub == "toggle" || sub == "show" || sub == "hide")
            show_ = sub == "toggle" ? !show_ : sub == "show";
        else if (sub == "equipment" || sub == "equip")
            equipShow_ = args.size() > 1 ? ui::Lower(args[1]) == "show" : !equipShow_;
        else if (sub == "hotkeys" && args.size() > 1)
        {
            hotkeys_ = ui::Lower(args[1]) == "on";
            if (hotkeys_)
                Bind(ctx.core);
            else
                Unbind();
            ctx.Print(hotkeys_ ? "Ctrl+I / Ctrl+E open the Items and Equipment windows." : "Ctrl+I / Ctrl+E released.");
        }
        else
        {
            ctx.Print("/fpui items [toggle|show|hide] | equipment [show|hide] | hotkeys on|off");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }

    void ItemsModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        g.Section("Windows");
        if (g.Toggle("Items window", "Your bags: use, equip, move, sort and drop. Ctrl+I.", show_))
            ctx.MarkDirty();
        if (g.Toggle("Equipment window", "What you wear, and what you could wear in each slot. Ctrl+E.", equipShow_))
            ctx.MarkDirty();
        if (g.Toggle("Ctrl+I / Ctrl+E", "Bind the two keys through Ashita. Turn off if you use them for something else.", hotkeys_))
        {
            if (hotkeys_)
                Bind(ctx.core);
            else
                Unbind();
            ctx.MarkDirty();
        }
    }

    void ItemsModule::Render(Context& ctx, host::Gui* gui)
    {
        if (ctx.core == nullptr || invui::Inventory(ctx) == nullptr)
            return;
        if (mod::Zoning(ctx))
        {
            for (auto& o : order_)
                o.Resort(); // the game lists every bag sorted after a zone
            return;
        }
        if (show_)
            RenderItems(ctx, gui);
        if (equipShow_)
            RenderEquipment(ctx, gui);
    }

    void ItemsModule::RenderItems(Context& ctx, host::Gui* gui)
    {
        auto p = mod::BeginPanel(ctx, gui, "##fpui_items", nullptr, false, Rect{}, user_, false, 0.92f, true);
        if (p.open)
        {
            Header(ctx, gui, "ITEMS", show_);
            IInventory* inv = invui::Inventory(ctx);
            if (gui->BeginTabBar("##bags"))
            {
                for (const auto& b : invact::kBags)
                {
                    const uint32_t max = inv->GetContainerCountMax(b.id);
                    if (max == 0 || b.id == 3 || b.id == 17) // Temporary and Recycle have menus of their own
                        continue;
                    char label[48]{};
                    ::sprintf_s(label, "%s %u/%u###bag%u", b.name, inv->GetContainerCount(b.id), max, b.id);
                    const bool open = gui->BeginTabItem(label);
                    // Drop an item on a bag's tab to move it there.
                    if (gui->BeginDragDropTarget())
                    {
                        if (const ImGuiPayload* pl = gui->AcceptDragDropPayload(invui::kItemPayload);
                            pl != nullptr && pl->DataSize == static_cast<int>(sizeof(invui::DragItem)))
                        {
                            invui::DragItem d{};
                            std::memcpy(&d, pl->Data, sizeof(d));
                            invui::MoveItem(ctx, d.bag, d.index, b.id);
                        }
                        gui->EndDragDropTarget();
                    }
                    if (open)
                    {
                        bag_ = b.id;
                        RenderBag(ctx, gui, b.id);
                        gui->EndTabItem();
                    }
                }
                gui->EndTabBar();
            }
            RenderDropConfirm(ctx, gui);
        }
        mod::EndPanel(p, &user_, false, ctx, "items", "win");
    }

    void ItemsModule::RenderBag(Context& ctx, host::Gui* gui, uint32_t bag)
    {
        const invact::BagInfo* info = invact::Bag(bag);
        gui->SetNextItemWidth(std::max(120.0f, gui->GetContentRegionAvail().x - 70.0f));
        gui->InputTextWithHint("##search", "Search", search_, sizeof(search_));
        gui->SameLine();
        if (info != nullptr && info->everywhere)
        {
            if (cfg::PillButton(gui, "Sort", false, 22.0f) && invui::SortBag(ctx, bag) && bag < order_.size())
                order_[bag].Resort();
            ui::Tooltip(gui, "Sorts this bag as the game's own Sort does: partial stacks of the same item are merged and the bag is\n"
                             "listed in the game's order: crystals, then by item. New items go at the end until you sort again.");
        }
        else
        {
            gui->TextDisabled("Mog House");
            ui::Tooltip(gui, "This bag opens only at your Mog House. You can look here; move and sort there.");
        }

        const std::string query = ui::Lower(search_);
        auto* res               = ctx.core->GetResourceManager();
        const float cell        = CellSize();
        const float gap         = 4.0f;
        if (gui->BeginChild("##grid", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_None))
        {
            const int perRow = std::max(1, static_cast<int>((gui->GetContentRegionAvail().x + gap) / (cell + gap)));
            const ImVec2 o   = gui->GetCursorScreenPos();
            int n            = 0;
            // The game's display order (invorder.hpp): sorted at a zone or a Sort, new arrivals at the end.
            std::vector<invorder::Slot> slots;
            for (uint32_t i = 1; i <= invact::kMaxIndex; ++i)
                if (const auto* it = invui::ItemAt(ctx, bag, i))
                {
                    const host::Item* r = res->GetItemById(it->Id);
                    slots.push_back({static_cast<uint8_t>(i), it->Id, it->Count, r != nullptr ? static_cast<uint32_t>(r->Type) : 0u});
                }
            std::vector<uint8_t> view;
            if (bag < order_.size())
                view = order_[bag].View(slots);
            else
                for (const auto& s : slots)
                    view.push_back(s.index);
            for (const uint8_t vi : view)
            {
                const uint32_t i = vi;
                const auto* it = invui::ItemAt(ctx, bag, i);
                host::Item* item    = it != nullptr ? res->GetItemById(it->Id) : nullptr;
                if (it == nullptr || !Matches(item, query))
                    continue;
                const ImVec2 pos(o.x + static_cast<float>(n % perRow) * (cell + gap), o.y + static_cast<float>(n / perRow) * (cell + gap));
                ++n;
                const bool locked = invact::Locked(it->Flags);
                DrawCell(ctx, gui, pos, cell, item, it->Count, locked);
                gui->SetCursorScreenPos(pos);
                gui->PushID(static_cast<int>(i));
                gui->InvisibleButton("##item", ImVec2(cell, cell));
                if (gui->IsItemHovered() && item != nullptr)
                    gui->SetTooltip("%s%s\n%s", item->Name[0] != nullptr ? item->Name[0] : "?", locked ? "  (equipped)" : "",
                        item->Description[0] != nullptr ? item->Description[0] : "");
                if (!locked && gui->BeginDragDropSource(ImGuiDragDropFlags_None))
                {
                    const invui::DragItem d{static_cast<uint8_t>(bag), static_cast<uint8_t>(i), it->Id, it->Count};
                    gui->SetDragDropPayload(invui::kItemPayload, &d, sizeof(d));
                    gui->Text("%s", item != nullptr && item->Name[0] != nullptr ? item->Name[0] : "item");
                    gui->EndDragDropSource();
                }
                // Double-click: use what can be used, otherwise wear it in the first slot it fits.
                if (gui->IsItemHovered() && gui->IsMouseDoubleClicked(0) && item != nullptr && !locked)
                {
                    if ((item->Flags & kFlagCanUse) != 0)
                        invui::UseItem(ctx, item);
                    else if ((item->Flags & kFlagCanEquip) != 0)
                        for (uint32_t s = 0; s < invact::kSlotCount; ++s)
                            if (invui::FitsSlot(item, s))
                            {
                                invui::EquipItem(ctx, bag, i, s);
                                break;
                            }
                }
                if (gui->BeginPopupContextItem("##menu"))
                {
                    RenderItemMenu(ctx, gui, bag, i, item);
                    gui->EndPopup();
                }
                gui->PopID();
            }
            if (n == 0)
                gui->TextDisabled(query.empty() ? "Empty." : "Nothing matches.");
            else
                gui->SetCursorScreenPos(ImVec2(o.x, o.y + static_cast<float>((n + perRow - 1) / perRow) * (cell + gap)));
            gui->Dummy(ImVec2(0, 0));
        }
        gui->EndChild();
        // Drop a worn piece anywhere on the grid to take it off.
        if (gui->BeginDragDropTarget())
        {
            if (const ImGuiPayload* pl = gui->AcceptDragDropPayload(invui::kSlotPayload);
                pl != nullptr && pl->DataSize == static_cast<int>(sizeof(invui::DragSlot)))
            {
                invui::DragSlot d{};
                std::memcpy(&d, pl->Data, sizeof(d));
                invui::UnequipSlot(ctx, d.slot);
            }
            gui->EndDragDropTarget();
        }
    }

    void ItemsModule::RenderItemMenu(Context& ctx, host::Gui* gui, uint32_t bag, uint32_t index, host::Item* item)
    {
        const auto* it = invui::ItemAt(ctx, bag, index);
        if (it == nullptr || item == nullptr)
        {
            gui->TextDisabled("Gone.");
            return;
        }
        const bool locked = invact::Locked(it->Flags);
        gui->TextDisabled("%s", item->Name[0] != nullptr ? item->Name[0] : "?");
        if ((item->Flags & kFlagCanUse) != 0 && gui->MenuItem("Use", nullptr, false, !locked))
            invui::UseItem(ctx, item);
        if ((item->Flags & kFlagCanEquip) != 0 && gui->BeginMenu("Equip", !locked))
        {
            for (uint32_t s = 0; s < invact::kSlotCount; ++s)
                if (invui::FitsSlot(item, s) && gui->MenuItem(invui::kSlotNames[s]))
                    invui::EquipItem(ctx, bag, index, s);
            gui->EndMenu();
        }
        const invact::BagInfo* from = invact::Bag(bag);
        if (gui->BeginMenu("Move to", !locked && from != nullptr && from->everywhere))
        {
            IInventory* inv = invui::Inventory(ctx);
            for (const auto& b : invact::kBags)
            {
                if (b.id == bag || !b.everywhere || inv->GetContainerCountMax(b.id) == 0)
                    continue;
                if (gui->MenuItem(b.name, nullptr, false, inv->GetContainerCount(b.id) < inv->GetContainerCountMax(b.id)))
                    invui::MoveItem(ctx, bag, index, b.id);
            }
            gui->EndMenu();
        }
        if (from != nullptr && from->everywhere && gui->MenuItem("Sort this bag") && invui::SortBag(ctx, bag) && bag < order_.size())
            order_[bag].Resort();
        if (bag == 0 && gui->MenuItem("Drop...", nullptr, false, !locked))
        {
            dropIndex_   = index;
            dropItem_    = it->Id;
            dropCount_   = it->Count;
            dropRareAck_ = false;
        }
    }

    // Drop always asks. Rare or Ex items need a second tick: they can't be bought back.
    void ItemsModule::RenderDropConfirm(Context& ctx, host::Gui* gui)
    {
        if (dropItem_ != 0 && !gui->IsPopupOpen("##fpui_drop"))
            gui->OpenPopup("##fpui_drop");
        if (!gui->BeginPopup("##fpui_drop"))
        {
            dropItem_ = 0; // closed by clicking elsewhere: cancelled
            return;
        }
        host::Item* item    = ctx.core->GetResourceManager()->GetItemById(dropItem_);
        const auto* it = invui::ItemAt(ctx, 0, dropIndex_);
        if (item == nullptr || it == nullptr || it->Id != dropItem_)
        {
            gui->TextDisabled("That item moved. Nothing was dropped.");
            if (gui->Button("Close"))
            {
                dropItem_ = 0;
                gui->CloseCurrentPopup();
            }
            gui->EndPopup();
            return;
        }
        const bool precious = (item->Flags & (kFlagRare | kFlagNoTrade)) != 0;
        gui->Text("Drop %ux %s?", dropCount_, item->Name[0] != nullptr ? item->Name[0] : "?");
        if (precious)
        {
            gui->TextColored(ToVec4(ctx.palette->danger), "Rare/Ex: you can't buy or trade for it again.");
            gui->Checkbox("I understand it's gone for good", &dropRareAck_);
        }
        const bool ready = !precious || dropRareAck_;
        if (cfg::PillButton(gui, "Drop", true, 22.0f) && ready)
        {
            invui::DropItem(ctx, dropIndex_, dropCount_);
            dropItem_ = 0;
            gui->CloseCurrentPopup();
        }
        gui->SameLine();
        if (cfg::PillButton(gui, "Cancel", false, 22.0f))
        {
            dropItem_ = 0;
            gui->CloseCurrentPopup();
        }
        gui->EndPopup();
    }

    void ItemsModule::RenderEquipment(Context& ctx, host::Gui* gui)
    {
        auto p = mod::BeginPanel(ctx, gui, "##fpui_equipwin", nullptr, false, Rect{}, equipUser_, false, 0.92f, true);
        if (p.open)
        {
            Header(ctx, gui, "EQUIPMENT", equipShow_);
            auto* res        = ctx.core->GetResourceManager();
            const float cell = ember::On() ? ember::T().S(44.0f) : 42.0f;
            const float gap  = 4.0f;
            const ImVec2 o   = gui->GetCursorScreenPos();
            for (int k = 0; k < 16; ++k)
            {
                const uint32_t slot = kGrid[k];
                const ImVec2 pos(o.x + static_cast<float>(k % 4) * (cell + gap), o.y + static_cast<float>(k / 4) * (cell + gap));
                uint32_t bag = 0, index = 0;
                const uint16_t id  = invui::Worn(ctx, slot, &bag, &index);
                host::Item* item        = id != 0 ? res->GetItemById(id) : nullptr;
                const auto* it     = id != 0 ? invui::ItemAt(ctx, bag, index) : nullptr;
                DrawCell(ctx, gui, pos, cell, item, it != nullptr ? it->Count : 0, false);
                if (static_cast<int>(slot) == pickSlot_)
                    ember::RoundRect(gui, pos, ImVec2(cell, cell), Rgba{0, 0, 0, 0}, ember::T().amber, ember::T().S(ember::T().radius), 2.0f);
                gui->SetCursorScreenPos(pos);
                gui->PushID(k);
                if (gui->InvisibleButton("##slot", ImVec2(cell, cell)))
                    pickSlot_ = static_cast<int>(slot);
                if (gui->IsItemClicked(1)) // right-click: take it off
                    invui::UnequipSlot(ctx, slot);
                if (gui->IsItemHovered())
                    gui->SetTooltip("%s: %s\nClick for choices, right-click to take off, or drag an item here.", invui::kSlotNames[slot],
                        item != nullptr && item->Name[0] != nullptr ? item->Name[0] : "(empty)");
                invui::SlotDragDrop(ctx, gui, slot, item);
                gui->PopID();
            }
            // Right of the grid: everything you carry that fits the chosen slot.
            const float gridW = 4 * (cell + gap) - gap;
            gui->SetCursorScreenPos(ImVec2(o.x + gridW + 10.0f, o.y));
            if (gui->BeginChild("##choices", ImVec2(0, 4 * (cell + gap) - gap), ImGuiChildFlags_None, ImGuiWindowFlags_None))
            {
                if (pickSlot_ < 0)
                    gui->TextDisabled("Pick a slot.");
                else
                    invui::SlotPicker(ctx, gui, static_cast<uint32_t>(pickSlot_));
            }
            gui->EndChild();
        }
        mod::EndPanel(p, &equipUser_, false, ctx, "items", "eq");
    }
} // namespace farplaneui
