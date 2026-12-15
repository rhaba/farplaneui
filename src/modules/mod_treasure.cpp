/**
 * Farplane UI - the left-edge popout and its Treasure Pool tab: what is in the treasure pool,
 * and for each item the highest lot so far and who cast it, your own lot, and the time left.
 * A second tab, Loot, is drawn by the loot module (mod_loot.cpp) inside this panel.
 * The left-hand twin of the quest tracker (mod_quests.cpp): same tab, slide and card style.
 *
 * Asked for by the user 2026-11-24, after Windower's TreasurePool addon (what it shows, not its
 * code). The ten pool slots come from IInventory::GetTreasurePoolItem. Left-click on a card lots
 * that slot (outgoing 0x041) and right-click passes it (outgoing 0x042), the same menu actions,
 * and only for a slot you have not already lotted or passed. The time left sits under the item
 * name. It is the drop's own clock when that can be read, and otherwise five minutes from the
 * moment this panel first saw the drop. A lot is drawn only once someone has cast one.
 */
#include "common.hpp"
#include "../cfgui.hpp"
#include "../ember.hpp"
#include "../ember_rail.h"
#include "../poolact.hpp"

#include <cmath>
#include <cstdlib>
#include <ctime>

namespace farplaneui
{
    namespace
    {
        constexpr uint32_t kPoolSlots = 10;
        constexpr uint16_t kPassed    = poolact::kPassed; // the lot value of a pass
        auto Now(void) -> double { return static_cast<double>(::GetTickCount64()) / 1000.0; }
        auto U32(const uint8_t* d, uint32_t size, uint32_t o) -> uint32_t
        {
            return o + 4 <= size ? static_cast<uint32_t>(d[o]) | (static_cast<uint32_t>(d[o + 1]) << 8) | (static_cast<uint32_t>(d[o + 2]) << 16) |
                                       (static_cast<uint32_t>(d[o + 3]) << 24)
                                 : 0u;
        }
        auto TrimTo(host::Gui* gui, std::string text, float maxW) -> std::string
        {
            if (maxW <= 8.0f || gui->CalcTextSize(text.c_str()).x <= maxW)
                return text;
            while (!text.empty() && gui->CalcTextSize((text + "...").c_str()).x > maxW)
                text.pop_back();
            return text + "...";
        }
        auto Listed(const std::string& csv, uint16_t id) -> bool
        {
            unsigned cur = 0;
            bool any     = false;
            for (size_t i = 0; i <= csv.size(); ++i)
            {
                const char c = i < csv.size() ? csv[i] : ',';
                if (c >= '0' && c <= '9')
                {
                    any = true;
                    cur = cur * 10u + static_cast<unsigned>(c - '0');
                }
                else if (c == ',')
                {
                    if (any && cur == id)
                        return true;
                    cur = 0;
                    any = false;
                }
            }
            return false;
        }
        auto Owns(::IInventory* inv, uint16_t id) -> bool
        {
            if (inv == nullptr || id == 0)
                return false;
            for (uint32_t c = 0; c < static_cast<uint32_t>(Ashita::FFXI::Enums::Container::Max); ++c)
            {
                if (c == static_cast<uint32_t>(Ashita::FFXI::Enums::Container::Temporary))
                    continue;
                uint32_t n = inv->GetContainerCountMax(c);
                if (n == 0 || n > 81)
                    n = 81;
                for (uint32_t i = 0; i < n; ++i)
                    if (const auto* it = inv->GetContainerItem(c, i); it != nullptr && it->Id == id && it->Count > 0)
                        return true;
            }
            return false;
        }
    } // namespace

    void TreasureModule::Read(Context& ctx)
    {
        rows_.clear();
        auto* mm  = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* inv = mm != nullptr ? mm->GetInventory() : nullptr;
        uint16_t liveId[kPoolSlots]{};
        uint16_t liveLot[kPoolSlots]{};
        std::string liveName[kPoolSlots], liveWinner[kPoolSlots];
        for (uint32_t i = 0; inv != nullptr && i < kPoolSlots; ++i)
        {
            const auto* slot = inv->GetTreasurePoolItem(i);
            if (slot == nullptr || slot->ItemId == 0 || slot->ItemId == 0xFFFF || slot->ItemId > 0xFFFF)
                continue;
            Row row;
            row.slot       = i;
            row.itemId     = static_cast<uint16_t>(slot->ItemId);
            row.count      = slot->Count;
            row.lot        = slot->Lot;
            row.winningLot = slot->WinningLot;
            row.timeToLive = slot->TimeToLive;
            row.dropTime   = slot->DropTime;
            if (i < kPoolSlots && clock_[i].itemId == row.itemId)
                row.packetExpiry = clock_[i].expiry;
            // No readable clock on the drop: keep the five minutes that started when we first showed it.
            const int64_t wall = static_cast<int64_t>(std::time(nullptr));
            if (i < kPoolSlots && poolact::SecondsLeft({row.timeToLive, row.dropTime, wall, row.packetExpiry}) < 0)
                row.packetExpiry = poolact::HoldExpiry(seen_[i], row.itemId, row.dropTime, wall);
            char name[17]{};
            std::memcpy(name, slot->WinningEntityName, 16);
            row.winner = name;
            if (host::Item* item = ctx.core->GetResourceManager()->GetItemById(row.itemId); item != nullptr && item->Name[0] != nullptr)
                row.name = item->Name[0];
            if (row.name.empty())
                row.name = "Item " + std::to_string(row.itemId);
            liveId[i]     = row.itemId;
            liveLot[i]    = row.winningLot;
            liveName[i]   = row.name;
            liveWinner[i] = row.winner;
            rows_.push_back(std::move(row));
        }
        const int64_t wallNow = static_cast<int64_t>(std::time(nullptr));
        for (uint32_t i = 0; i < kPoolSlots; ++i)
        {
            if (heldId_[i] != 0 && heldId_[i] != liveId[i])
            {
                Got g;
                g.itemId = heldId_[i];
                g.lot    = heldLot_[i];
                g.name   = heldName_[i];
                g.winner = heldWinner_[i];
                g.at     = wallNow;
                got_.insert(got_.begin(), std::move(g));
                if (got_.size() > 20)
                    got_.pop_back();
                armPass_[i] = 0;
            }
            heldId_[i]     = liveId[i];
            heldLot_[i]    = liveLot[i];
            heldName_[i]   = std::move(liveName[i]);
            heldWinner_[i] = std::move(liveWinner[i]);
        }
        const double tick = Now();
        for (const Row& row : rows_)
        {
            if (row.slot >= kPoolSlots || row.lot != 0)
                continue;
            host::Item* def = ctx.core != nullptr && ctx.core->GetResourceManager() != nullptr ? ctx.core->GetResourceManager()->GetItemById(row.itemId) : nullptr;
            const bool rare = def != nullptr && (def->Flags & 0x8000) != 0;
            const bool list = Listed(autopassIds_, row.itemId);
            const bool own  = autopassRare_ && rare && Owns(inv, row.itemId);
            if (!list && !own)
            {
                if (armPass_[row.slot] > 0)
                    armPass_[row.slot] = 0;
                continue;
            }
            if (armPass_[row.slot] == 0)
                armPass_[row.slot] = tick + 0.4;
            else if (armPass_[row.slot] > 0 && tick >= armPass_[row.slot])
            {
                armPass_[row.slot] = -1;
                Act(ctx, row.slot, row.itemId, row.lot, false, true);
            }
        }
        if (!todo_.empty() && tick >= todo_.front().at)
        {
            const Todo job = todo_.front();
            todo_.erase(todo_.begin());
            uint16_t lot = 0;
            for (const Row& row : rows_)
                if (row.slot == job.slot)
                    lot = row.lot;
            Act(ctx, job.slot, job.itemId, lot, !job.pass, job.pass);
        }
        // A click is held back until the pool shows the lot or the pass, and then forgotten so a
        // rejected send can be tried again. A slot that changed item is not the click we sent.
        const double now = Now();
        uint8_t keep[kPoolSlots]{};
        uint16_t keepItem[kPoolSlots]{};
        double keepAt[kPoolSlots]{};
        for (const Row& row : rows_)
        {
            if (row.slot >= kPoolSlots || row.lot != 0 || pending_[row.slot] == 0 || row.itemId != pendingItem_[row.slot])
                continue;
            if (now - pendingAt_[row.slot] >= 1.5)
                continue;
            keep[row.slot]     = pending_[row.slot];
            keepItem[row.slot] = pendingItem_[row.slot];
            keepAt[row.slot]   = pendingAt_[row.slot];
        }
        std::memcpy(pending_, keep, sizeof(pending_));
        std::memcpy(pendingItem_, keepItem, sizeof(pendingItem_));
        std::memcpy(pendingAt_, keepAt, sizeof(pendingAt_));
    }

    void TreasureModule::Act(Context& ctx, uint32_t slot, uint16_t itemId, uint16_t lot, bool left, bool right)
    {
        const poolact::Click want = poolact::Want(lot, left, right);
        if (want == poolact::Click::None || slot >= kPoolSlots || pending_[slot] != 0)
            return;
        auto* pm = ctx.core != nullptr ? ctx.core->GetPacketManager() : nullptr;
        if (pm == nullptr)
            return;
        // Same 8-byte shape as the other menu packets: id, size, sync, then the pool slot.
        const uint8_t id = want == poolact::Click::Lot ? 0x41 : 0x42;
        uint8_t pk[8]    = {id, 0x04, 0, 0, static_cast<uint8_t>(slot), 0, 0, 0};
        pm->AddOutgoingPacket(id, sizeof(pk), pk);
        pending_[slot]     = 1;
        pendingItem_[slot] = itemId;
        pendingAt_[slot]   = Now();
    }

    void TreasureModule::IncomingPacket(Context&, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (data == nullptr)
            return;
        if (id == 0x00A) // zone: the pool's slots are handed out anew
        {
            for (DropClock& c : clock_)
                c = {};
            for (poolact::SeenDrop& s : seen_)
                s = {};
            return;
        }
        if (id == 0x0D2 && size >= 0x1C)
        {
            const uint32_t item = data[0x10] | (static_cast<uint32_t>(data[0x11]) << 8);
            const uint32_t slot = data[0x14];
            if (slot >= kPoolSlots)
                return;
            if (item == 0 || item == 0xFFFF)
            {
                clock_[slot] = {};
                seen_[slot]  = {};
                return;
            }
            const int64_t now    = static_cast<int64_t>(std::time(nullptr));
            const uint32_t stamp = U32(data, size, 0x18);
            const bool fresh     = data[0x15] == 0; // 0: just dropped. Nonzero: already in the pool (a zone resend).
            const bool same      = clock_[slot].itemId == item && clock_[slot].expiry > 0;
            int64_t expiry       = poolact::ExpiryFromDrop(stamp, now);
            if (expiry == 0 && same)
                expiry = clock_[slot].expiry; // a repeat of this drop does not restart the countdown
            if (expiry == 0)
                expiry = poolact::ExpiryFromServerMs(stamp, now, cal_);
            if (expiry == 0)
            {
                expiry = now + poolact::kPoolSeconds;
                if (fresh)
                    poolact::NoteFresh(cal_, stamp, now); // this arrival is the drop, so later stamps can age from it
            }
            clock_[slot].itemId   = static_cast<uint16_t>(item);
            clock_[slot].expiry   = expiry;
            seen_[slot].itemId    = static_cast<uint16_t>(item);
            seen_[slot].dropTime  = 0;
            seen_[slot].expiry    = expiry;
        }
        else if (id == 0x0D3 && size > 0x15 && data[0x15] != 0) // Drop != 0: the slot left the pool
        {
            const uint32_t slot = data[0x14];
            if (slot < kPoolSlots)
            {
                clock_[slot] = {};
                seen_[slot]  = {};
            }
        }
    }

    void TreasureModule::Frame(Context& ctx)
    {
        auto& rail = ember::rail::Get();
        rail.SetShown("loot", show_);
        const bool compactPanel = ember::On() && tab_ == 0 && !full_;
        const float logicalW    = compactPanel ? 360.0f : (ember::On() ? std::max(width_, 456.0f) : width_);
        rail.SetWidth("loot", logicalW);
        if (!show_ && rail.IsOpen("loot"))
            rail.Close("loot");

        auto Publish = [&]() {
            int unlotted = 0;
            int soon     = -1;
            const int64_t wall = static_cast<int64_t>(std::time(nullptr));
            for (const Row& row : rows_)
            {
                if (row.lot == 0)
                    ++unlotted;
                int left = poolact::SecondsLeft({row.timeToLive, row.dropTime, wall, row.packetExpiry});
                if (left < 0)
                    left = poolact::kPoolSeconds;
                if (soon < 0 || left < soon)
                    soon = left;
            }
            const bool urgent = !rows_.empty() && soon >= 0 && soon < 30;
            ember::rail::Badge badge;
            if (rows_.empty())
                badge = {};
            else if (urgent)
                badge = {ember::rail::BadgeKind::CountUrgent, unlotted > 0 ? unlotted : static_cast<int>(rows_.size())};
            else if (unlotted > 0)
                badge = {ember::rail::BadgeKind::Count, unlotted};
            rail.SetBadge("loot", badge);
            char sub[80]{};
            if (!rows_.empty() && soon >= 0)
                ::sprintf_s(sub, "%d unlotted  \u00b7  next %d:%02d", unlotted, std::max(0, soon) / 60, std::max(0, soon) % 60);
            else if (!rows_.empty())
                ::sprintf_s(sub, "%d unlotted", unlotted);
            rail.SetSubtitle("loot", sub);
        };
        Publish();

        const double now = Now();
        if (now - readAt_ >= 0.25)
        {
            readAt_ = now;
            const bool had = !rows_.empty();
            Read(ctx);
            Publish();
            // A new drop opens the pool only when this side is free. Otherwise the tab pulses.
            // An empty pool closes it, unless the Loot tab is the one on screen.
            if (autoOpen_ && had != !rows_.empty())
            {
                if (!rows_.empty())
                {
                    tab_  = 0;
                    chip_ = false;
                    rail.AutoOpen("loot");
                }
                else if (tab_ == 0)
                    rail.Close("loot");
            }
        }
        const bool railOpen = rail.IsOpen("loot");
        if (open_ != railOpen)
        {
            open_ = railOpen;
            chip_ = false;
        }
    }

    void TreasureModule::Render(Context& ctx, host::Gui* gui)
    {
        if (const int density = mod::lootTab.density; density != 0)
        {
            mod::lootTab.density = 0;
            ApplyMode(ctx, density);
        }
        if (!show_)
            return;
        const auto& t = ember::T();
        const float s = ctx.layout.screenH / 1080.0f;
        // A command asked for one of the tabs: open on it, or close if it is already showing.
        const bool hasLoot = mod::lootTab.enabled && static_cast<bool>(mod::lootTab.content);
        if (const int request = mod::lootTab.request; request != 0)
        {
            const int wanted   = request == 1 && hasLoot ? 1 : 0;
            const bool showing = ember::rail::Get().IsOpen("loot") && tab_ == wanted;
            tab_               = wanted;
            chip_              = false;
            scroll_            = 0;
            mod::lootTab.request = 0;
            if (showing)
                ember::rail::Get().Close("loot");
            else
                ember::rail::Get().Open("loot");
            open_ = ember::rail::Get().IsOpen("loot");
        }
        if (!hasLoot)
            tab_ = 0;
        const bool compactPanel = ember::On() && tab_ == 0 && !full_;
        const float logicalW    = compactPanel ? 360.0f : (ember::On() ? std::max(width_, 456.0f) : width_);
        ember::rail::Get().SetWidth("loot", logicalW);
        const ember::rail::PanelSlide slide = ember::rail::SlideOf("loot", std::max(contentH_, 80.0f));
        if (!slide.visible)
            return;
        const float e   = slide.e;
        const float W   = slide.w;
        const float top = slide.y;
        const float px  = slide.x;
        const float h   = slide.h;
        const ImVec2 mouse = gui->GetIO().MousePos;
        const bool overPanel = e >= 1.0f && mouse.x >= slide.winX && mouse.x < slide.winX + slide.winW && mouse.y >= slide.winY &&
                               mouse.y < slide.winY + slide.winH;
        gui->SetNextWindowPos(ImVec2(slide.winX, slide.winY), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(std::max(1.0f, slide.winW), std::max(1.0f, slide.winH)), ImGuiCond_Always);
        ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove;
        if (e < 1.0f)
            f |= ImGuiWindowFlags_NoInputs; // the slide must not eat clicks; the rail tab owns the edge
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (gui->Begin("##fpui_treasure", nullptr, f))
        {
            if (e > 0.0f)
            {
                if (!(ember::On() && tab_ == 0 && !full_))
                    poolWheel_ = false;
                if (overPanel && gui->GetIO().MouseWheel != 0.0f)
                {
                    const float wheel = gui->GetIO().MouseWheel;
                    const bool overRows = poolWheel_ && mouse.x >= poolViewX_ && mouse.x < poolViewX_ + poolViewW_ && mouse.y >= poolViewY_ &&
                                          mouse.y < poolViewY_ + poolViewH_;
                    if (overRows)
                        poolScroll_ = std::max(0.0f, poolScroll_ - wheel * 34.0f * s);
                    else
                        scroll_ = std::max(0.0f, scroll_ - wheel * 40.0f * s);
                }
                scroll_ = std::min(scroll_, std::max(0.0f, contentH_ - h));
                ember::RoundRect(gui, ImVec2(px, top), ImVec2(W, h), t.glass, t.edge, 10.0f * s, 1.0f);
                const float pad = 16.0f * s, iw = W - 2 * pad;
                float y = top + pad - scroll_;
                // Ember's treasure view draws its own header. The pills stay for the Loot tab and the classic look.
                if (ember::On() && tab_ == 0)
                {
                    const float epad = compactPanel ? 10.0f * s : pad;
                    const float eiw  = W - 2 * epad;
                    float ey         = top + (compactPanel ? 0.0f : epad) - scroll_;
                    ey               = DrawEmber(ctx, gui, px + epad, ey, eiw, s);
                    if (compactPanel && !rows_.empty() && !logOpen_ && !filtersOpen_)
                        contentH_ = std::max(ey + scroll_ - top, std::floor(368.0f * s + 0.5f));
                    else if (compactPanel)
                        contentH_ = ey + scroll_ - top;
                    else
                        contentH_ = ey + scroll_ - top + epad - 8 * s;
                    gui->SetCursorScreenPos(ImVec2(0, top));
                    gui->Dummy(ImVec2(0, 0));
                    gui->End();
                    gui->PopStyleVar();
                    return;
                }
                // Header: the two tabs as pills (the one showing in ember), each with its count, then a divider.
                gui->PushFont(nullptr, std::max(10.0f, 12.0f * s));
                const float lh = gui->GetTextLineHeight() + 8 * s;
                float tabLeft   = px + pad;
                const auto tab  = [&](const int index, const char* label, const size_t count) {
                    char text[40]{};
                    ::sprintf_s(text, "%s  %zu", label, count);
                    const ImVec2 size(gui->CalcTextSize(text).x + 20.0f * s, lh);
                    const bool active = tab_ == index;
                    const bool over   = mouse.x >= tabLeft && mouse.x < tabLeft + size.x && mouse.y >= y && mouse.y < y + size.y;
                    ember::RoundRect(gui, ImVec2(tabLeft, y), size, active ? ember::Hex(0xcf733e66) : (over ? ember::Hex(0xcf733e22) : t.track), active ? t.amber : t.edgeDim,
                                     size.y * 0.5f, 1.0f);
                    ember::TextCenter(gui, tabLeft + size.x * 0.5f, y + (size.y - gui->GetTextLineHeight()) * 0.5f, active ? t.ivory : t.muted, text);
                    gui->SetCursorScreenPos(ImVec2(tabLeft, y));
                    gui->PushID(index);
                    if (gui->InvisibleButton("##lefttab", size) && !active)
                    {
                        tab_    = index;
                        scroll_ = 0;
                    }
                    gui->PopID();
                    tabLeft += size.x + 6 * s;
                };
                tab(0, "Treasure Pool", rows_.size());
                if (hasLoot)
                    tab(1, "Loot", mod::lootTab.count);
                gui->PopFont();
                y += lh + 8 * s;
                if (ctx.white != nullptr)
                    ui::ImageAt(gui, ctx.white, ImVec2(px + pad, y), ImVec2(iw, 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 40.0f / 255.0f});
                y += 8 * s;

                if (tab_ == 1 && hasLoot)
                    y = mod::lootTab.content(ctx, gui, px + pad, y, iw, top, top + h);
                else
                {
                if (rows_.empty())
                {
                    gui->PushFont(nullptr, std::max(9.0f, 11.0f * s));
                    ember::Text(gui, ImVec2(px + pad, y), t.dim, "The treasure pool is empty.");
                    y += gui->GetTextLineHeight();
                    gui->PopFont();
                }
                const int64_t wall = static_cast<int64_t>(std::time(nullptr));
                for (const Row& row : rows_)
                {
                    const float y0 = y;
                    gui->PushFont(nullptr, std::max(10.0f, 12.0f * s));
                    const float titleH = gui->GetTextLineHeight();
                    gui->PopFont();
                    gui->PushFont(nullptr, std::max(9.0f, 10.0f * s));
                    const float smallH = gui->GetTextLineHeight();
                    gui->PopFont();
                    const float cardH = titleH + smallH + 14 * s;
                    const float icon  = titleH + smallH;
                    const ImVec2 card(px + pad - 6 * s, y0 - 4 * s);
                    const ImVec2 cardSz(iw + 12 * s, cardH);
                    gui->SetCursorScreenPos(card);
                    gui->PushID(static_cast<int>(row.slot));
                    gui->InvisibleButton("##lotcard", cardSz);
                    const bool hovered = gui->IsItemHovered();
                    const bool left    = gui->IsItemClicked(ImGuiMouseButton_Left);
                    const bool right   = gui->IsItemClicked(ImGuiMouseButton_Right);
                    if (hovered)
                    {
                        if (row.lot == kPassed)
                            ember::rail::Tip(gui, "You passed.");
                        else if (row.lot != 0)
                            ember::rail::Tip(gui, "You lotted.");
                        else
                            ember::rail::Tip(gui, "Left-click to lot. Right-click to pass.");
                    }
                    gui->PopID();
                    if (left || right)
                        Act(ctx, row.slot, row.itemId, row.lot, left, right);
                    // A lot is in: the card glows ember; nobody has lotted: a quiet card.
                    const bool lotted = row.winningLot != 0;
                    ember::RoundRect(gui, card, cardSz, ember::Hex(lotted ? 0xcf733e22 : 0x00000000),
                                     ember::Hex(hovered ? 0xe6b479a0 : (lotted ? 0xe6b47950 : 0xe6b47928)), 8 * s, 1.0f);
                    // Item picture, then its name. The time left is the line under the name.
                    host::Item* item = ctx.core->GetResourceManager()->GetItemById(row.itemId);
                    IDirect3DTexture8* picture = (item != nullptr && item->ImageSize > 0 && item->ImageSize <= sizeof(item->Bitmap))
                                                     ? ctx.textures->Memory(row.itemId, item->Bitmap, item->ImageSize)
                                                     : nullptr;
                    if (picture != nullptr)
                        ui::ImageAt(gui, picture, ImVec2(px + pad, y + 1 * s), ImVec2(icon, icon), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, 1.0f);
                    const float tx = px + pad + icon + 8 * s;
                    gui->PushFont(nullptr, std::max(10.0f, 12.0f * s));
                    const std::string title = TrimTo(gui, row.count > 1 ? row.name + " x" + std::to_string(row.count) : row.name, px + pad + iw - tx);
                    ember::Text(gui, ImVec2(tx, y), t.ivory, title.c_str());
                    gui->PopFont();
                    y += titleH;
                    gui->PushFont(nullptr, std::max(9.0f, 10.0f * s));
                    char clock[16]{};
                    int leftSec = poolact::SecondsLeft({row.timeToLive, row.dropTime, wall, row.packetExpiry});
                    if (leftSec < 0)
                        leftSec = poolact::kPoolSeconds;
                    poolact::FormatRemaining(leftSec, clock, sizeof(clock));
                    const Rgba clockC = leftSec < 60 ? t.bad : (leftSec > 180 ? t.ok : t.timestamp);
                    ember::Text(gui, ImVec2(tx, y), clockC, clock);
                    float nextX = tx + gui->CalcTextSize(clock).x + 8.0f * s;
                    // A lot is drawn once someone has cast one. Your own lot or pass stays on the right.
                    char mine[32]{};
                    const char* mineText = nullptr;
                    Rgba mineC           = t.muted;
                    if (row.lot == kPassed)
                        mineText = "You passed", mineC = t.dim;
                    else if (row.lot != 0)
                    {
                        ::sprintf_s(mine, "You %u", static_cast<unsigned>(row.lot));
                        mineText = mine;
                        mineC    = row.lot >= row.winningLot ? t.ok : t.muted;
                    }
                    const float mineW = mineText != nullptr ? gui->CalcTextSize(mineText).x : 0.0f;
                    const float stop  = px + pad + iw - (mineW > 0.0f ? mineW + 8.0f * s : 0.0f);
                    if (lotted && nextX < stop)
                    {
                        char lot[48]{};
                        ::sprintf_s(lot, "%u", static_cast<unsigned>(row.winningLot));
                        ember::Text(gui, ImVec2(nextX, y), t.amber, lot);
                        nextX += gui->CalcTextSize(lot).x + 6.0f * s;
                        if (nextX < stop)
                        {
                            const char* who = row.winner.empty() ? "(unknown)" : row.winner.c_str();
                            ember::Text(gui, ImVec2(nextX, y), t.muted, TrimTo(gui, who, stop - nextX).c_str());
                        }
                    }
                    if (mineText != nullptr)
                        ember::TextRight(gui, px + pad + iw, y, mineC, mineText);
                    gui->PopFont();
                    y = y0 + cardH + 6 * s;
                }
                } // the Treasure Pool tab
                contentH_ = y + scroll_ - top + pad - 8 * s;
            }
            gui->SetCursorScreenPos(ImVec2(0, top));
            gui->Dummy(ImVec2(0, 0));
        }
        gui->End();
        gui->PopStyleVar();
    }

    void TreasureModule::ApplyMode(Context& ctx, int which)
    {
        if (which == 3)
        {
            chip_ = false;
            tab_  = 0;
            ember::rail::Get().Close("loot");
            open_ = false;
            return;
        }
        if (which != 1 && which != 2)
            return;
        const bool wasFull = full_;
        full_              = which == 2;
        chip_              = false;
        tab_               = 0;
        scroll_            = 0;
        poolScroll_        = 0;
        ember::rail::Get().Open("loot");
        open_ = true;
        // The rail writes its own open bit. Mode is the one treasure key this switch changes.
        if (full_ != wasFull)
            ember::rail::WriteKey(ctx.core, ctx.alias.c_str(), "treasure", "mode", full_ ? "full" : "compact");
    }

    auto TreasureModule::DrawCompact(Context& ctx, host::Gui* gui, float x, float y, float w, float scale, int soon, int leading, int openCount, bool expiring) -> float
    {
        const auto& t  = ember::T();
        const bool hi  = scale >= 1.5f;
        const int64_t wall = static_cast<int64_t>(std::time(nullptr));
        auto* inv = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetInventory() : nullptr;
        auto S = [&](float v) { return std::floor(v * scale + 0.5f); };
        auto Tex = [&](const char* folder, const char* stem) -> IDirect3DTexture8* {
            if (ctx.textures == nullptr || stem == nullptr)
                return nullptr;
            char name[96]{};
            ::sprintf_s(name, "%s%s", stem, hi ? "@2x" : "");
            return ctx.textures->Under(ctx.resourceDir, folder, name);
        };
        auto Slice = [&](const char* folder, const char* stem, const ImVec2& p, const ImVec2& sz, float border, const Rgba& tint) {
            UINT tw = 0, th = 0;
            char name[96]{};
            ::sprintf_s(name, "%s%s", stem, hi ? "@2x" : "");
            IDirect3DTexture8* tex = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, folder, name, &tw, &th) : nullptr;
            const float src = border * (hi ? 2.0f : 1.0f);
            if (tex == nullptr || !ui::NineSlice(gui, tex, tw, th, p, sz, src, std::min(S(border), std::min(sz.x, sz.y) * 0.5f), tint, tint.a))
                ember::RoundRect(gui, p, sz, t.glassDeep, t.edgeDim, std::min(sz.x, sz.y) * 0.25f, 1.0f);
        };
        // The 2 px timer frames cannot go through NineSlice: its v margin uses the same source inset as u, and a 2 px texture collapses.
        auto HSlice = [&](const char* stem, const ImVec2& p, const ImVec2& sz, const Rgba& fallback) {
            const float left   = std::floor(p.x + 0.5f);
            const float top    = std::floor(p.y + 0.5f);
            const float width  = std::max(1.0f, std::floor(sz.x + 0.5f));
            const float height = std::max(1.0f, std::floor(sz.y + 0.5f));
            UINT tw = 0, th = 0;
            char name[96]{};
            ::sprintf_s(name, "%s%s", stem, hi ? "@2x" : "");
            IDirect3DTexture8* tex = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\loot\\", name, &tw, &th) : nullptr;
            if (tex == nullptr || tw == 0 || th == 0)
            {
                if (ctx.white != nullptr)
                    ui::ImageAt(gui, ctx.white, ImVec2(left, top), ImVec2(width, height), ImVec2(0, 0), ImVec2(1, 1), fallback);
                return;
            }
            const float src = 2.0f * (hi ? 2.0f : 1.0f);
            const float u   = std::min(src / static_cast<float>(tw), 0.49f);
            const float m   = std::min(std::floor(2.0f * scale + 0.5f), std::floor(width * 0.5f));
            const Rgba white{1, 1, 1, 1};
            if (m > 0.0f)
                ui::ImageAt(gui, tex, ImVec2(left, top), ImVec2(m, height), ImVec2(0, 0), ImVec2(u, 1), white);
            ui::ImageAt(gui, tex, ImVec2(left + m, top), ImVec2(std::max(0.0f, width - 2.0f * m), height), ImVec2(u, 0), ImVec2(1.0f - u, 1), white);
            if (m > 0.0f)
                ui::ImageAt(gui, tex, ImVec2(left + width - m, top), ImVec2(m, height), ImVec2(1.0f - u, 0), ImVec2(1, 1), white);
        };
        auto LeftOf = [&](const Row& row) {
            int left = poolact::SecondsLeft({row.timeToLive, row.dropTime, wall, row.packetExpiry});
            return left < 0 ? poolact::kPoolSeconds : left;
        };
        auto RareEx = [&](uint16_t id, bool& rare, bool& ex) {
            rare = ex = false;
            if (ctx.core == nullptr || ctx.core->GetResourceManager() == nullptr)
                return;
            if (host::Item* def = ctx.core->GetResourceManager()->GetItemById(id); def != nullptr)
            {
                rare = (def->Flags & 0x8000) != 0;
                ex   = (def->Flags & 0x4000) != 0;
            }
        };

        const float headH = S(34);
        float titleW      = 0;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Header, std::max(11.0f, 13.5f * scale));
            titleW = gui->CalcTextSize("TREASURE POOL").x;
            ember::Text(gui, ImVec2(x, y + (headH - gui->GetTextLineHeight()) * 0.5f), ember::Hex(0xe8c27ab8), "TREASURE POOL");
        }
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.0f * scale));
            char pill[40]{};
            if (rows_.empty())
                ::sprintf_s(pill, "Empty");
            else if (expiring && soon >= 0)
                ::sprintf_s(pill, "Expiring \u00b7 %d:%02d", soon / 60, soon % 60);
            else
                ::sprintf_s(pill, "%zu in pool", rows_.size());
            const float pw    = gui->CalcTextSize(pill).x + S(28);
            const float pillH = S(20);
            const float pillX = x + titleW + S(8);
            const float pillY = y + (headH - pillH) * 0.5f;
            const Rgba fill = rows_.empty() ? t.track : (expiring ? ember::Hex(0xe5533ab0) : ember::Hex(0xd9773ab0));
            const Rgba edge = expiring ? ember::Hex(0xff8a72ff) : t.edge;
            ember::RoundRect(gui, ImVec2(pillX, pillY), ImVec2(pw, pillH), fill, edge, S(10), 1.0f);
            if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", expiring ? "clock_16" : "chest_16"); ic != nullptr)
                ui::ImageAt(gui, ic, ImVec2(pillX + S(4), pillY + (pillH - S(16)) * 0.5f), ImVec2(S(16), S(16)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            ember::Text(gui, ImVec2(pillX + S(22), pillY + (pillH - gui->GetTextLineHeight()) * 0.5f), t.ivory, pill);
        }
        const float btn   = S(20);
        const float btnY  = std::floor(y + (headH - btn) * 0.5f + 0.5f);
        const float right = x + w;
        auto HeadBtn = [&](const char* id, const char* stem, int index, const char* tip) -> bool {
            const float bx = right - btn - static_cast<float>(index) * (btn + S(4));
            Slice("ember_dock\\textures\\config\\buttons\\", stem, ImVec2(bx, btnY), ImVec2(btn, btn), 6.0f, Rgba{1, 1, 1, 1});
            gui->SetCursorScreenPos(ImVec2(bx, btnY));
            const bool hit = gui->InvisibleButton(id, ImVec2(btn, btn));
            if (gui->IsItemHovered())
                ember::rail::Tip(gui, "%s", tip);
            return hit;
        };
        if (HeadBtn("##poolclose", "close_normal", 0, "Hide the treasure pool"))
        {
            ember::rail::Get().Close("loot");
            open_ = false;
            chip_ = false;
        }
        if (HeadBtn("##poolchip", "minus_normal", 1, "Close the treasure pool"))
        {
            ember::rail::Get().Close("loot");
            open_ = false;
            chip_ = false;
        }
        if (HeadBtn("##poolgear", "collapse_down_normal", 2, "Filters"))
            filtersOpen_ = !filtersOpen_;
        const float lineY = y + headH;
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(x, lineY), ImVec2(w, 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.25f});
        y = lineY + S(6);

        const float statH = S(22);
        const float statY = y;
        ember::RoundRect(gui, ImVec2(x, statY), ImVec2(w, statH), t.glassDeep, ember::Hex(0xe8c27a59), S(7), 1.0f);
        char soonText[24]{};
        const char* soonLabel = "\u2014:\u2014\u2014";
        if (!rows_.empty())
        {
            ::sprintf_s(soonText, "%d:%02d", std::max(0, soon) / 60, std::max(0, soon) % 60);
            soonLabel = soonText;
        }
        char leadBuf[8]{};
        const char* leadLabel = "\u2014";
        if (leading > 0)
        {
            ::sprintf_s(leadBuf, "%d", leading);
            leadLabel = leadBuf;
        }
        char openBuf[8]{};
        ::sprintf_s(openBuf, "%d", openCount);
        const float colW = std::max(1.0f, std::floor(w / 3.0f));
        auto Cluster = [&](int index, const char* icon, const char* value, const char* cap, const Rgba& valueC) {
            float valueW = 0, capW = 0, valueH = 0, capH = 0;
            {
                ember::style::ScopedFont num(gui, ember::style::EmberFont::NumberBold, std::max(11.0f, 13.0f * scale));
                valueW = gui->CalcTextSize(value).x;
                valueH = gui->GetTextLineHeight();
            }
            {
                ember::style::ScopedFont capFont(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 10.0f * scale));
                capW = gui->CalcTextSize(cap).x;
                capH = gui->GetTextLineHeight();
            }
            const float iconS = S(16);
            const float total = iconS + S(4) + valueW + S(4) + capW;
            float tx          = x + index * colW + std::floor((colW - total) * 0.5f);
            const float iy    = statY + (statH - iconS) * 0.5f;
            if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", icon); ic != nullptr)
                ui::ImageAt(gui, ic, ImVec2(tx, iy), ImVec2(iconS, iconS), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            tx += iconS + S(4);
            {
                ember::style::ScopedFont num(gui, ember::style::EmberFont::NumberBold, std::max(11.0f, 13.0f * scale));
                ember::Text(gui, ImVec2(tx, statY + (statH - valueH) * 0.5f), valueC, value);
            }
            tx += valueW + S(4);
            {
                ember::style::ScopedFont capFont(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 10.0f * scale));
                ember::Text(gui, ImVec2(tx, statY + (statH - capH) * 0.5f), t.muted, cap);
            }
        };
        Cluster(0, "clock_16", soonLabel, "next", expiring ? ember::Hex(0xf0705aff) : t.ivory);
        Cluster(1, "crown_16", leadLabel, "leading", leading > 0 ? t.ok : t.dim);
        Cluster(2, "die_16", openBuf, "unlotted", openCount > 0 ? ember::Hex(0xffb067ff) : t.dim);
        y = statY + statH + S(6);

        std::vector<const Row*> shown;
        for (const Row& row : rows_)
            if (!(hidePassed_ && row.lot == kPassed))
                shown.push_back(&row);
        const bool poolEmpty = rows_.empty();
        const float viewH    = poolEmpty ? S(80) : S(202);
        const float viewY    = y;
        const bool scrolling = shown.size() > 6;
        const float rowGap   = S(2);
        const float rowH     = S(32);
        const float content  = shown.empty() ? 0.0f : static_cast<float>(shown.size()) * rowH + static_cast<float>(shown.size() - 1) * rowGap;
        const float maxScroll = std::max(0.0f, content - viewH);
        poolScroll_           = std::min(poolScroll_, maxScroll);
        const float rw        = std::floor((scrolling ? w - S(8) : w) + 0.5f);
        const float thumbH    = scrolling ? std::max(S(16), std::floor(viewH * 6.0f / static_cast<float>(shown.size()))) : 0.0f;
        poolViewX_            = x;
        poolViewY_            = viewY;
        poolViewW_            = w;
        poolViewH_            = viewH;
        poolWheel_            = scrolling;
        if (scrolling)
        {
            gui->SetCursorScreenPos(ImVec2(x + rw, viewY));
            gui->InvisibleButton("##poolbar", ImVec2(std::max(S(8), w - rw), viewH));
            if (gui->IsItemActive() && maxScroll > 0.0f)
            {
                const float travel = std::max(1.0f, viewH - thumbH);
                const float rel    = (gui->GetIO().MousePos.y - viewY - thumbH * 0.5f) / travel;
                poolScroll_        = std::clamp(rel, 0.0f, 1.0f) * maxScroll;
            }
        }
        gui->PushClipRect(ImVec2(x, viewY), ImVec2(x + w, viewY + viewH), true);
        if (poolEmpty)
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * scale));
            const float mid = x + w * 0.5f;
            ember::TextCenter(gui, mid, viewY + S(22), t.ivory, "No treasure in the pool");
            ember::style::ScopedFont sub(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * scale));
            ember::TextCenter(gui, mid, viewY + S(40), t.dim, "Items stay 5:00, then go to the highest lot.");
        }
        else if (shown.empty())
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * scale));
            ember::Text(gui, ImVec2(x + S(8), viewY + S(8)), t.dim, "Passed rows are hidden.");
        }
        else
        {
            for (size_t i = 0; i < shown.size(); ++i)
            {
                const Row& row = *shown[i];
                const float rowY = viewY + static_cast<float>(i) * (rowH + rowGap) - poolScroll_;
                const int left   = LeftOf(row);
                bool rare = false, ex = false;
                RareEx(row.itemId, rare, ex);
                const bool owned   = rare && Owns(inv, row.itemId);
                const bool passed  = row.lot == kPassed;
                const bool decided = row.lot != 0;
                const bool lead    = decided && !passed && row.winningLot != 0 && row.lot >= row.winningLot;
                const bool behind  = decided && !passed && row.winningLot > row.lot;
                const bool low     = left < 30;
                const char* face   = "row_open";
                const char* fill   = "timer_fill_ember_2";
                Rgba fillC         = t.ember;
                if (passed || owned)
                    face = "row_dim", fill = "timer_fill_dim_2", fillC = t.dim;
                else if (low || behind)
                    face = "row_warn", fill = low ? "timer_fill_coral_2" : "timer_fill_ember_2", fillC = low ? ember::Hex(0xf0705aff) : t.ember;
                else if (lead)
                    face = "row_lead", fill = "timer_fill_vigor_2", fillC = t.ok;
                Slice("ember_dock\\textures\\loot\\", face, ImVec2(x, rowY), ImVec2(rw, rowH), 11.0f, Rgba{1, 1, 1, 1});
                ember::Slot(ctx, gui, ImVec2(x + S(6), rowY + S(4)), S(24), true);
                if (ctx.textures != nullptr && ctx.core != nullptr && ctx.core->GetResourceManager() != nullptr)
                    if (host::Item* item = ctx.core->GetResourceManager()->GetItemById(row.itemId);
                        item != nullptr && item->ImageSize > 0 && item->ImageSize <= sizeof(item->Bitmap))
                        if (IDirect3DTexture8* picture = ctx.textures->Memory(row.itemId, item->Bitmap, item->ImageSize); picture != nullptr)
                            ui::ImageAt(gui, picture, ImVec2(x + S(8), rowY + S(6)), ImVec2(S(20), S(20)), ImVec2(0, 0), ImVec2(1, 1),
                                Rgba{1, 1, 1, (passed || owned) ? 0.55f : 1.0f});
                const float btnS  = S(22);
                const float passX = x + rw - S(6) - btnS;
                const float lotX  = passX - S(4) - btnS;
                const float lim   = lotX - S(8);
                const float nameX = x + S(34);
                const float nameLimit = lotX - S(4);
                const float line2 = rowY + S(16);
                char clock[16]{};
                poolact::FormatRemaining(left, clock, sizeof(clock));
                float clockW = 0;
                {
                    ember::style::ScopedFont num(gui, ember::style::EmberFont::Number, std::max(9.0f, 11.0f * scale));
                    clockW = gui->CalcTextSize(clock).x;
                    const Rgba clockC = (passed || owned) ? t.dim : (low ? ember::Hex(0xf0705aff) : t.ivory);
                    ember::TextRight(gui, lim, line2, clockC, clock);
                }
                const float statusStop = lim - clockW - S(6);
                {
                    float tagsW = 0;
                    int tagN    = 0;
                    {
                        ember::style::ScopedFont tagFont(gui, ember::style::EmberFont::BodyBold, std::max(8.0f, 8.6f * scale));
                        auto add = [&](const char* label) {
                            tagsW += gui->CalcTextSize(label).x + S(10) + S(3);
                            ++tagN;
                        };
                        if (rare)
                            add("RARE");
                        if (ex)
                            add("EX");
                        if (owned)
                            add("OWNED");
                        else if (lead)
                            add("LEADING");
                        else if (passed)
                            add("PASSED");
                    }
                    if (tagN > 0)
                        tagsW += S(6) - S(3);
                    const float room = nameLimit - nameX;
                    const float reserve = (tagN > 0 && room - tagsW >= S(48)) ? tagsW : 0.0f;
                    const float nameMax = std::max(S(8), room - reserve);
                    float nameW = 0;
                    {
                        ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * scale));
                        const std::string title = TrimTo(gui, row.count > 1 ? row.name + " x" + std::to_string(row.count) : row.name, nameMax);
                        nameW = gui->CalcTextSize(title.c_str()).x;
                        ember::Text(gui, ImVec2(nameX, rowY + S(4)), (passed || owned) ? t.dim : t.ivory, title.c_str());
                    }
                    {
                        ember::style::ScopedFont tagFont(gui, ember::style::EmberFont::BodyBold, std::max(8.0f, 8.6f * scale));
                        float tagX = nameX + nameW + S(6);
                        auto Tag = [&](const char* stem, const char* label) {
                            const float tw = gui->CalcTextSize(label).x + S(10);
                            if (tagX + tw > nameLimit)
                                return;
                            Slice("ember_dock\\textures\\loot\\", stem, ImVec2(tagX, rowY + S(4)), ImVec2(tw, S(14)), 7.0f, Rgba{1, 1, 1, 1});
                            ember::Text(gui, ImVec2(tagX + S(5), rowY + S(5)), t.ivory, label);
                            tagX += tw + S(3);
                        };
                        if (rare)
                            Tag("tag_rare", "RARE");
                        if (ex)
                            Tag("tag_ex", "EX");
                        if (owned)
                            Tag("tag_danger", "OWNED");
                        else if (lead)
                            Tag("tag_ok", "LEADING");
                        else if (passed)
                            Tag("tag_dim", "PASSED");
                    }
                }
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(9.0f, 10.5f * scale));
                    if (passed)
                        ember::Text(gui, ImVec2(nameX, line2), t.dim, TrimTo(gui, "You passed", statusStop - nameX).c_str());
                    else if (behind)
                    {
                        char mine[40]{};
                        ::sprintf_s(mine, "Outbid \u00b7 You %u", static_cast<unsigned>(row.lot));
                        ember::Text(gui, ImVec2(nameX, line2), ember::Hex(0xf0705aff), TrimTo(gui, mine, statusStop - nameX).c_str());
                    }
                    else if (row.winningLot == 0)
                        ember::Text(gui, ImVec2(nameX, line2), t.dim, TrimTo(gui, "No lots yet", statusStop - nameX).c_str());
                    else
                    {
                        const Rgba whoC = lead ? t.ok : t.muted;
                        if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", "crown_16"); ic != nullptr)
                            ui::ImageAt(gui, ic, ImVec2(nameX, line2), ImVec2(S(12), S(12)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                        char lot[16]{};
                        ::sprintf_s(lot, "%u", static_cast<unsigned>(row.winningLot));
                        const char* who = lead ? "You" : (row.winner.empty() ? "Someone" : row.winner.c_str());
                        float lotW = 0;
                        {
                            ember::style::ScopedFont num(gui, ember::style::EmberFont::Number, std::max(9.0f, 11.0f * scale));
                            lotW = gui->CalcTextSize(lot).x;
                        }
                        const float whoMax = statusStop - (nameX + S(16)) - lotW - S(4);
                        const std::string whoDraw = TrimTo(gui, who, std::max(S(8), whoMax));
                        const float whoW = gui->CalcTextSize(whoDraw.c_str()).x;
                        ember::Text(gui, ImVec2(nameX + S(16), line2), whoC, whoDraw.c_str());
                        ember::style::ScopedFont num(gui, ember::style::EmberFont::Number, std::max(9.0f, 11.0f * scale));
                        ember::Text(gui, ImVec2(nameX + S(16) + whoW + S(4), line2), whoC, lot);
                    }
                }
                const float barX = x + S(8);
                const float barW = std::max(S(8), lim - barX);
                const float frac = std::clamp(static_cast<float>(left) / 300.0f, 0.0f, 1.0f);
                HSlice("timer_track_2", ImVec2(barX, rowY + S(28)), ImVec2(barW, S(2)), t.track);
                HSlice(fill, ImVec2(barX, rowY + S(28)), ImVec2(std::max(S(2), barW * frac), S(2)), fillC);
                const bool lotOn  = !passed && !owned && !decided && pending_[row.slot] == 0;
                const bool passOn = !passed && !owned && pending_[row.slot] == 0;
                auto IconBtn = [&](const char* id, bool primary, float bx, bool enabled) -> bool {
                    const ImVec2 bp(bx, rowY + S(5));
                    const ImVec2 bs(btnS, btnS);
                    const bool onScreen = bp.y < viewY + viewH && bp.y + bs.y > viewY;
                    gui->SetCursorScreenPos(bp);
                    gui->InvisibleButton(id, bs);
                    const bool hot  = gui->IsItemHovered();
                    const bool held = gui->IsItemActive();
                    const bool hit  = onScreen && enabled && gui->IsItemClicked(ImGuiMouseButton_Left);
                    const char* st  = !enabled ? "disabled" : held ? "pressed" : hot ? "hover" : "normal";
                    char stem[64]{};
                    ::sprintf_s(stem, "btn_icon_%s_%s", primary ? "primary" : "outline", st);
                    if (IDirect3DTexture8* faceTex = Tex("ember_dock\\textures\\loot\\", stem); faceTex != nullptr)
                        ui::ImageAt(gui, faceTex, bp, bs, ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                    else
                        ember::RoundRect(gui, bp, bs, primary ? t.ember : t.glassDeep, t.edge, S(6), 1.0f);
                    if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", primary ? "die_16" : "pass_16"); ic != nullptr)
                        ui::ImageAt(gui, ic, ImVec2(bp.x + S(4), bp.y + S(4)), ImVec2(S(14), S(14)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, enabled ? 1.0f : 0.45f});
                    if (hot)
                        ember::rail::Tip(gui, "%s", primary ? "Lot" : "Pass");
                    return hit;
                };
                gui->PushID(static_cast<int>(row.slot));
                if (IconBtn("##lot", true, lotX, lotOn))
                    Act(ctx, row.slot, row.itemId, row.lot, true, false);
                if (IconBtn("##pass", false, passX, passOn))
                    Act(ctx, row.slot, row.itemId, row.lot, false, true);
                gui->PopID();
            }
        }
        gui->PopClipRect();
        if (scrolling && poolScroll_ < maxScroll - 0.5f && ctx.white != nullptr)
        {
            const float fadeH = S(14);
            const int bands   = 5;
            for (int band = 0; band < bands; ++band)
            {
                const float ay = viewY + viewH - fadeH + fadeH * static_cast<float>(band) / static_cast<float>(bands);
                const float ah = fadeH / static_cast<float>(bands) + 0.5f;
                Rgba c         = t.glass;
                c.a            = 0.15f + 0.85f * (static_cast<float>(band) + 1.0f) / static_cast<float>(bands);
                ui::ImageAt(gui, ctx.white, ImVec2(x, ay), ImVec2(rw, ah), ImVec2(0, 0), ImVec2(1, 1), c);
            }
        }
        if (scrolling && ctx.white != nullptr)
        {
            const float trackX = std::floor(x + w - S(3) + 0.5f);
            const float travel = std::max(1.0f, viewH - thumbH);
            const float thumbY = viewY + (maxScroll > 0.0f ? (poolScroll_ / maxScroll) * travel : 0.0f);
            ui::ImageAt(gui, ctx.white, ImVec2(trackX, viewY), ImVec2(S(3), viewH), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.28f});
            ui::ImageAt(gui, ctx.white, ImVec2(trackX, thumbY), ImVec2(S(3), thumbH), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.95f});
        }

        y = viewY + viewH + S(6);
        const double tick = Now();
        const bool armed  = tick < passAllArm_;
        char lotAll[32]{}, passAll[32]{};
        if (rows_.empty())
        {
            ::sprintf_s(lotAll, "Lot All");
            ::sprintf_s(passAll, armed ? "Pass All?" : "Pass All");
        }
        else
        {
            ::sprintf_s(lotAll, "Lot All (%d)", openCount);
            ::sprintf_s(passAll, armed ? "Pass All? (%d)" : "Pass All (%d)", openCount);
        }
        const float bw = std::floor((w - S(6)) * 0.5f);
        auto Wide = [&](const char* id, const char* word, bool primary, float bx, float buttonW, bool enabled) -> bool {
            const ImVec2 bp(bx, y);
            const ImVec2 bs(buttonW, S(26));
            const char* st = !enabled ? "disabled" : "normal";
            gui->SetCursorScreenPos(bp);
            gui->InvisibleButton(id, bs);
            const bool hit = enabled && gui->IsItemClicked(ImGuiMouseButton_Left);
            if (enabled && gui->IsItemActive())
                st = "pressed";
            else if (enabled && gui->IsItemHovered())
                st = "hover";
            char stem[48]{};
            ::sprintf_s(stem, "btn_%s_%s", primary ? "primary" : "outline", st);
            Slice("ember_dock\\textures\\loot\\", stem, bp, bs, 13.0f, Rgba{1, 1, 1, 1});
            ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(9.0f, 11.0f * scale));
            ember::TextCenter(gui, bx + buttonW * 0.5f, y + (bs.y - gui->GetTextLineHeight()) * 0.5f, enabled ? t.ivory : t.dim, word);
            return hit;
        };
        if (Wide("##lotall", lotAll, true, x, bw, openCount > 0))
        {
            double at = tick;
            for (const Row& row : rows_)
            {
                bool rare = false, ex = false;
                RareEx(row.itemId, rare, ex);
                if (row.lot != 0 || (rare && Owns(inv, row.itemId)))
                    continue;
                todo_.push_back(Todo{row.slot, row.itemId, at, false});
                at += 0.15;
            }
        }
        if (Wide("##passall", passAll, false, x + bw + S(6), bw, openCount > 0))
        {
            if (armed)
            {
                passAllArm_ = 0;
                double at    = tick;
                for (const Row& row : rows_)
                {
                    bool rare = false, ex = false;
                    RareEx(row.itemId, rare, ex);
                    if (row.lot != 0 || (rare && Owns(inv, row.itemId)))
                        continue;
                    todo_.push_back(Todo{row.slot, row.itemId, at, true});
                    at += 0.15;
                }
            }
            else
                passAllArm_ = tick + 3.0;
        }
        return y + S(26) + S(6);
    }

    auto TreasureModule::DrawEmber(Context& ctx, host::Gui* gui, float x, float y, float w, float scale) -> float
    {
        const auto& t = ember::T();
        const bool hi = scale >= 1.5f;
        const int64_t wall = static_cast<int64_t>(std::time(nullptr));
        auto* inv = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetInventory() : nullptr;
        auto S = [&](float v) { return std::floor(v * scale + 0.5f); };
        auto Tex = [&](const char* folder, const char* stem) -> IDirect3DTexture8* {
            if (ctx.textures == nullptr || stem == nullptr)
                return nullptr;
            char name[96]{};
            ::sprintf_s(name, "%s%s", stem, hi ? "@2x" : "");
            return ctx.textures->Under(ctx.resourceDir, folder, name);
        };
        auto Slice = [&](const char* folder, const char* stem, const ImVec2& p, const ImVec2& sz, float border, const Rgba& tint) {
            UINT tw = 0, th = 0;
            char name[96]{};
            ::sprintf_s(name, "%s%s", stem, hi ? "@2x" : "");
            IDirect3DTexture8* tex = ctx.textures != nullptr ? ctx.textures->Under(ctx.resourceDir, folder, name, &tw, &th) : nullptr;
            const float src = border * (hi ? 2.0f : 1.0f);
            if (tex == nullptr || !ui::NineSlice(gui, tex, tw, th, p, sz, src, std::min(S(border), std::min(sz.x, sz.y) * 0.5f), tint, tint.a))
                ember::RoundRect(gui, p, sz, t.glassDeep, t.edgeDim, std::min(sz.x, sz.y) * 0.25f, 1.0f);
        };
        auto LeftOf = [&](const Row& row) {
            int left = poolact::SecondsLeft({row.timeToLive, row.dropTime, wall, row.packetExpiry});
            return left < 0 ? poolact::kPoolSeconds : left;
        };
        auto RareEx = [&](uint16_t id, bool& rare, bool& ex) {
            rare = ex = false;
            if (ctx.core == nullptr || ctx.core->GetResourceManager() == nullptr)
                return;
            if (host::Item* def = ctx.core->GetResourceManager()->GetItemById(id); def != nullptr)
            {
                rare = (def->Flags & 0x8000) != 0;
                ex   = (def->Flags & 0x4000) != 0;
            }
        };
        int soon = -1, leading = 0, openCount = 0;
        for (const Row& row : rows_)
        {
            const int left = LeftOf(row);
            if (soon < 0 || left < soon)
                soon = left;
            const bool mine = row.lot != 0 && row.lot != kPassed && row.winningLot != 0 && row.lot >= row.winningLot;
            if (mine)
                ++leading;
            bool rare = false, ex = false;
            RareEx(row.itemId, rare, ex);
            const bool owned = rare && Owns(inv, row.itemId);
            if (row.lot == 0 && !owned)
                ++openCount;
        }
        const bool expiring = soon >= 0 && soon < (warnAt30_ ? 30 : 0);
        poolWheel_ = false;
        if (!full_)
            y = DrawCompact(ctx, gui, x, y, w, scale, soon, leading, openCount, expiring);
        else
        {
        // Full layout: 48 px tiles, the POOL card, and 66 px rows.
        const float topY    = y;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Header, std::max(12.0f, 15.5f * scale));
            ember::Text(gui, ImVec2(x, topY + (S(20) - gui->GetTextLineHeight()) * 0.5f), ember::Hex(0xe8c27ab8), "TREASURE POOL");
        }
        float pillX = x + S(150);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.0f * scale));
            char pill[40]{};
            if (rows_.empty())
                ::sprintf_s(pill, "Empty");
            else if (expiring && soon >= 0)
                ::sprintf_s(pill, "Expiring  %d:%02d", soon / 60, soon % 60);
            else
                ::sprintf_s(pill, "%zu in pool", rows_.size());
            const float pw = gui->CalcTextSize(pill).x + S(28);
            const Rgba fill = rows_.empty() ? t.track : (expiring ? ember::Hex(0xe5533ab0) : ember::Hex(0xd9773ab0));
            const Rgba edge = expiring ? ember::Hex(0xff8a72ff) : t.edge;
            ember::RoundRect(gui, ImVec2(pillX, topY), ImVec2(pw, S(20)), fill, edge, S(10), 1.0f);
            if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", expiring ? "clock_16" : "chest_16"); ic != nullptr)
                ui::ImageAt(gui, ic, ImVec2(pillX + S(4), topY + S(2)), ImVec2(S(16), S(16)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            ember::Text(gui, ImVec2(pillX + S(22), topY + (S(20) - gui->GetTextLineHeight()) * 0.5f), t.ivory, pill);
        }
        const float btn = S(22);
        auto HeadBtn = [&](const char* id, const char* stem, float bx, const char* tip) -> bool {
            Slice("ember_dock\\textures\\config\\buttons\\", stem, ImVec2(bx, topY), ImVec2(btn, btn), 6.0f, Rgba{1, 1, 1, 1});
            gui->SetCursorScreenPos(ImVec2(bx, topY));
            const bool hit = gui->InvisibleButton(id, ImVec2(btn, btn));
            if (gui->IsItemHovered())
                ember::rail::Tip(gui, "%s", tip);
            return hit;
        };
        const float right = x + w;
        if (HeadBtn("##poolclose", "close_normal", right - btn, "Hide the treasure pool"))
        {
            ember::rail::Get().Close("loot");
            open_ = false;
            chip_ = false;
        }
        if (HeadBtn("##poolchip", "minus_normal", right - btn * 2 - S(6), "Close the treasure pool"))
        {
            ember::rail::Get().Close("loot");
            open_ = false;
            chip_ = false;
        }
        if (HeadBtn("##poolgear", "collapse_down_normal", right - btn * 3 - S(12), "Filters"))
            filtersOpen_ = !filtersOpen_;
        y = topY + S(28);
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(x, y), ImVec2(w, 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.25f});
        y += S(8);
        const float gap = S(6);
        const float tileW = std::floor((w - gap * 2) / 3.0f);
        const float tileH = S(48);
        auto Tile = [&](int index, const char* icon, const char* value, const char* cap, const Rgba& valueC) {
            const float tx = x + index * (tileW + gap);
            ember::RoundRect(gui, ImVec2(tx, y), ImVec2(tileW, tileH), t.glassDeep, ember::Hex(0xe8c27a59), S(8), 1.0f);
            if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", icon); ic != nullptr)
                ui::ImageAt(gui, ic, ImVec2(tx + S(8), y + S(8)), ImVec2(S(24), S(24)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberBold, std::max(12.0f, 16.0f * scale));
                ember::Text(gui, ImVec2(tx + S(36), y + S(4)), valueC, value);
            }
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * scale));
                ember::Text(gui, ImVec2(tx + S(36), y + S(26)), t.muted, cap);
            }
        };
        char soonText[16]{};
        if (rows_.empty())
            ::sprintf_s(soonText, "--:--");
        else
            ::sprintf_s(soonText, "%d:%02d", std::max(0, soon) / 60, std::max(0, soon) % 60);
        char leadText[24]{};
        ::sprintf_s(leadText, "%d leading", leading);
        char openText[8]{};
        ::sprintf_s(openText, "%d", openCount);
        Tile(0, "clock_24", soonText, "Next expires", expiring ? ember::Hex(0xf0705aff) : t.ivory);
        Tile(1, "crown_24", leadText, "You're top lotter", leading > 0 ? t.ok : t.dim);
        Tile(2, nullptr, openText, "UNLOTTED", openCount > 0 ? ember::Hex(0xffb067ff) : t.dim);
        y += tileH + S(8);

        auto CardHead = [&](const char* id, const char* title, bool& openFlag, const char* rightText) {
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, S(28)), t.glassDeep, ember::Hex(0xe8c27a6b), S(9), 1.0f);
            ember::Text(gui, ImVec2(x + S(8), y + (S(28) - gui->GetTextLineHeight()) * 0.5f), t.amber, openFlag ? "v" : ">");
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Section, std::max(10.0f, 11.5f * scale));
                ember::Text(gui, ImVec2(x + S(28), y + (S(28) - gui->GetTextLineHeight()) * 0.5f), ember::Hex(0xe8c27ab8), title);
            }
            if (rightText != nullptr && rightText[0] != '\0')
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * scale));
                ember::TextRight(gui, x + w - S(10), y + (S(28) - gui->GetTextLineHeight()) * 0.5f, t.dim, rightText);
            }
            gui->SetCursorScreenPos(ImVec2(x, y));
            if (gui->InvisibleButton(id, ImVec2(w, S(28))))
                openFlag = !openFlag;
            y += S(28);
        };
        char poolRight[24]{};
        ::sprintf_s(poolRight, "%zu", rows_.size());
        CardHead("##poolcard", "POOL", poolOpen_, poolRight);
        if (poolOpen_)
        {
            y += S(6);
            std::vector<const Row*> show;
            for (const Row& row : rows_)
                if (!(hidePassed_ && row.lot == kPassed))
                    show.push_back(&row);
            if (show.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * scale));
                ember::Text(gui, ImVec2(x + S(8), y), t.dim, rows_.empty() ? "The treasure pool is empty." : "Passed rows are hidden.");
                y += gui->GetTextLineHeight() + S(6);
            }
            const float rowH = S(66);
            for (const Row* rp : show)
            {
                const Row& row = *rp;
                const int left = LeftOf(row);
                bool rare = false, ex = false;
                RareEx(row.itemId, rare, ex);
                const bool owned = rare && Owns(inv, row.itemId);
                const bool passed = row.lot == kPassed;
                const bool decided = row.lot != 0;
                const bool lead = decided && !passed && row.winningLot != 0 && row.lot >= row.winningLot;
                const bool behind = decided && !passed && row.winningLot > row.lot;
                const bool low = left < 30;
                const char* face = "row_open";
                Rgba barC        = t.ember;
                const char* fill = "timer_fill_ember";
                if (passed || owned)
                    face = "row_dim", barC = t.dim, fill = "timer_fill_dim";
                else if (low || behind)
                    face = "row_warn", barC = ember::Hex(0xf0705aff), fill = low ? "timer_fill_coral" : "timer_fill_ember";
                else if (lead)
                    face = "row_lead", barC = t.ok, fill = "timer_fill_vigor";
                const ImVec2 rp0(x, y);
                Slice("ember_dock\\textures\\loot\\", face, rp0, ImVec2(w, rowH), 11.0f, Rgba{1, 1, 1, 1});
                ember::Slot(ctx, gui, ImVec2(x + S(10), y + S(13)), S(40), true);
                if (ctx.core != nullptr && ctx.core->GetResourceManager() != nullptr)
                    if (host::Item* item = ctx.core->GetResourceManager()->GetItemById(row.itemId);
                        item != nullptr && item->ImageSize > 0 && item->ImageSize <= sizeof(item->Bitmap))
                        if (IDirect3DTexture8* picture = ctx.textures->Memory(row.itemId, item->Bitmap, item->ImageSize); picture != nullptr)
                            ui::ImageAt(gui, picture, ImVec2(x + S(14), y + S(17)), ImVec2(S(32), S(32)), ImVec2(0, 0), ImVec2(1, 1),
                                Rgba{1, 1, 1, (passed || owned) ? 0.55f : 1.0f});
                const float lim = x + w - S(8 + 64 + 12);
                const float nameX = x + S(60);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(11.0f, 13.0f * scale));
                    const std::string title = TrimTo(gui, row.count > 1 ? row.name + " x" + std::to_string(row.count) : row.name, lim - nameX - S(40));
                    ember::Text(gui, ImVec2(nameX, y + S(8)), (passed || owned) ? t.dim : t.ivory, title.c_str());
                    float tagX = nameX + gui->CalcTextSize(title.c_str()).x + S(8);
                    auto Tag = [&](const char* stem, const char* label) {
                        if (tagX > lim - S(8))
                            return;
                        ember::style::ScopedFont tagFont(gui, ember::style::EmberFont::BodyBold, std::max(8.0f, 8.6f * scale));
                        const float tw = gui->CalcTextSize(label).x + S(10);
                        Slice("ember_dock\\textures\\loot\\", stem, ImVec2(tagX, y + S(8)), ImVec2(tw, S(14)), 7.0f, Rgba{1, 1, 1, 1});
                        ember::Text(gui, ImVec2(tagX + S(5), y + S(9)), t.ivory, label);
                        tagX += tw + S(4);
                    };
                    if (rare)
                        Tag("tag_rare", "RARE");
                    if (ex)
                        Tag("tag_ex", "EX");
                    if (owned)
                        Tag("tag_danger", "OWNED");
                    else if (lead)
                        Tag("tag_ok", "LEADING");
                    else if (passed)
                        Tag("tag_dim", "PASSED");
                }
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.5f * scale));
                    if (row.winningLot == 0)
                        ember::Text(gui, ImVec2(nameX, y + S(26)), t.dim, "No lots yet");
                    else
                    {
                        if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", "crown_16"); ic != nullptr)
                            ui::ImageAt(gui, ic, ImVec2(nameX, y + S(26)), ImVec2(S(14), S(14)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                        const Rgba who = lead ? t.ok : t.muted;
                        ember::Text(gui, ImVec2(nameX + S(18), y + S(26)), who, row.winner.empty() ? "Someone" : row.winner.c_str());
                        char lot[16]{};
                        ::sprintf_s(lot, "%u", static_cast<unsigned>(row.winningLot));
                        ember::style::ScopedFont num(gui, ember::style::EmberFont::Number, std::max(10.0f, 12.0f * scale));
                        ember::Text(gui, ImVec2(nameX + S(18) + gui->CalcTextSize(row.winner.empty() ? "Someone" : row.winner.c_str()).x + S(7), y + S(25)), who, lot);
                    }
                    char mine[40]{};
                    Rgba mineC = t.muted;
                    if (passed)
                        ::sprintf_s(mine, "You passed"), mineC = t.dim;
                    else if (!decided)
                        ::sprintf_s(mine, "Not lotted");
                    else if (behind)
                        ::sprintf_s(mine, "Outbid  You %u", static_cast<unsigned>(row.lot)), mineC = ember::Hex(0xf0705aff);
                    else
                        ::sprintf_s(mine, "You %u", static_cast<unsigned>(row.lot)), mineC = t.ok;
                    ember::TextRight(gui, lim, y + S(26), mineC, mine);
                }
                const float barX = nameX;
                const float barW = std::max(S(24), lim - S(50) - barX);
                const float frac = std::clamp(static_cast<float>(left) / 300.0f, 0.0f, 1.0f);
                Slice("ember_dock\\textures\\loot\\", "timer_track", ImVec2(barX, y + S(46)), ImVec2(barW, S(6)), 3.0f, Rgba{1, 1, 1, 1});
                Slice("ember_dock\\textures\\loot\\", fill, ImVec2(barX, y + S(46)), ImVec2(std::max(S(6), barW * frac), S(6)), 3.0f, Rgba{1, 1, 1, 1});
                char clock[16]{};
                poolact::FormatRemaining(left, clock, sizeof(clock));
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(10.0f, 12.5f * scale));
                    const Rgba clockC = (passed || owned) ? t.dim : (low ? ember::Hex(0xf0705aff) : t.ivory);
                    if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", "clock_16"); ic != nullptr)
                        ui::ImageAt(gui, ic, ImVec2(lim - S(12) - gui->CalcTextSize(clock).x - S(4), y + S(43)), ImVec2(S(12), S(12)), ImVec2(0, 0), ImVec2(1, 1), clockC);
                    ember::TextRight(gui, lim, y + S(42), clockC, clock);
                }
                const bool lotOn = !passed && !owned && !decided && pending_[row.slot] == 0;
                const bool passOn = !passed && !owned && pending_[row.slot] == 0;
                auto Press = [&](const char* id, const char* word, bool primary, float by, bool enabled) -> bool {
                    const ImVec2 bp(x + w - S(8 + 64), y + by);
                    const ImVec2 bs(S(64), S(26));
                    const char* st = !enabled ? "disabled" : "normal";
                    gui->SetCursorScreenPos(bp);
                    gui->PushID(static_cast<int>(row.slot));
                    gui->InvisibleButton(id, bs);
                    const bool hit = enabled && gui->IsItemClicked(ImGuiMouseButton_Left);
                    if (gui->IsItemActive())
                        st = "pressed";
                    else if (gui->IsItemHovered())
                        st = enabled ? "hover" : "disabled";
                    char stem[48]{};
                    ::sprintf_s(stem, "btn_%s_%s", primary ? "primary" : "outline", st);
                    Slice("ember_dock\\textures\\loot\\", stem, bp, bs, 13.0f, Rgba{1, 1, 1, 1});
                    if (IDirect3DTexture8* ic = Tex("ember_dock\\textures\\loot\\", primary ? "die_16" : "pass_16"); ic != nullptr)
                        ui::ImageAt(gui, ic, ImVec2(bp.x + S(6), bp.y + S(5)), ImVec2(S(14), S(14)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, enabled ? 1.0f : 0.45f});
                    {
                        ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(9.0f, 11.0f * scale));
                        ember::Text(gui, ImVec2(bp.x + S(22), bp.y + (bs.y - gui->GetTextLineHeight()) * 0.5f), enabled ? t.ivory : t.dim, word);
                    }
                    gui->PopID();
                    return hit;
                };
                if (Press("##lot", "Lot", true, S(5), lotOn))
                    Act(ctx, row.slot, row.itemId, row.lot, true, false);
                if (Press("##pass", "Pass", false, S(35), passOn))
                    Act(ctx, row.slot, row.itemId, row.lot, false, true);
                (void)barC;
                y += rowH + S(4);
            }
            y += S(2);
            if (ctx.white != nullptr)
                ui::ImageAt(gui, ctx.white, ImVec2(x + S(8), y), ImVec2(w - S(16), 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.2f});
            y += S(6);
            const double tick = Now();
            const bool armed  = tick < passAllArm_;
            char lotAll[32]{}, passAll[32]{};
            ::sprintf_s(lotAll, "Lot All (%d)", openCount);
            ::sprintf_s(passAll, armed ? "Pass All? (%d)" : "Pass All (%d)", openCount);
            const float aw = std::floor((w - S(72) - S(12)) * 0.5f);
            auto Wide = [&](const char* id, const char* word, bool primary, float bx, float bw, bool enabled) -> bool {
                const ImVec2 bp(bx, y);
                const ImVec2 bs(bw, S(26));
                const char* st = !enabled ? "disabled" : "normal";
                gui->SetCursorScreenPos(bp);
                gui->InvisibleButton(id, bs);
                const bool hit = enabled && gui->IsItemClicked(ImGuiMouseButton_Left);
                if (enabled && gui->IsItemActive())
                    st = "pressed";
                else if (enabled && gui->IsItemHovered())
                    st = "hover";
                char stem[48]{};
                ::sprintf_s(stem, "btn_%s_%s", primary ? "primary" : "outline", st);
                Slice("ember_dock\\textures\\loot\\", stem, bp, bs, 13.0f, Rgba{1, 1, 1, 1});
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(9.0f, 11.0f * scale));
                ember::TextCenter(gui, bx + bw * 0.5f, y + (bs.y - gui->GetTextLineHeight()) * 0.5f, enabled ? t.ivory : t.dim, word);
                return hit;
            };
            if (Wide("##lotall", lotAll, true, x, aw, openCount > 0))
            {
                double at = tick;
                for (const Row& row : rows_)
                {
                    bool rare = false, ex = false;
                    RareEx(row.itemId, rare, ex);
                    if (row.lot != 0 || (rare && Owns(inv, row.itemId)))
                        continue;
                    todo_.push_back(Todo{row.slot, row.itemId, at, false});
                    at += 0.15;
                }
            }
            if (Wide("##passall", passAll, false, x + aw + S(6), aw, openCount > 0))
            {
                if (armed)
                {
                    passAllArm_ = 0;
                    double at    = tick;
                    for (const Row& row : rows_)
                    {
                        bool rare = false, ex = false;
                        RareEx(row.itemId, rare, ex);
                        if (row.lot != 0 || (rare && Owns(inv, row.itemId)))
                            continue;
                        todo_.push_back(Todo{row.slot, row.itemId, at, true});
                        at += 0.15;
                    }
                }
                else
                    passAllArm_ = tick + 3.0;
            }
            if (Wide("##autobtn", "Auto", false, x + w - S(72), S(72), true))
                filtersOpen_ = !filtersOpen_;
            y += S(26 + 8);
        }
        y += S(8);
        } // full layout
        const float barH  = full_ ? S(28) : S(22);
        const float secPx = full_ ? std::max(10.0f, 11.5f * scale) : std::max(9.0f, 10.5f * scale);
        auto FootHead = [&](const char* id, const char* title, bool& openFlag, const char* rightText) {
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, barH), t.glassDeep, ember::Hex(0xe8c27a6b), S(9), 1.0f);
            ember::Text(gui, ImVec2(x + S(8), y + (barH - gui->GetTextLineHeight()) * 0.5f), t.amber, openFlag ? "v" : ">");
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Section, secPx);
                ember::Text(gui, ImVec2(x + S(28), y + (barH - gui->GetTextLineHeight()) * 0.5f), ember::Hex(0xe8c27ab8), title);
            }
            if (rightText != nullptr && rightText[0] != '\0')
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * scale));
                ember::TextRight(gui, x + w - S(10), y + (barH - gui->GetTextLineHeight()) * 0.5f, t.dim, rightText);
            }
            gui->SetCursorScreenPos(ImVec2(x, y));
            if (gui->InvisibleButton(id, ImVec2(w, barH)))
                openFlag = !openFlag;
            y += barH;
        };
        char gotRight[32]{};
        ::sprintf_s(gotRight, "%zu", got_.size());
        FootHead("##gotcard", "OBTAINED", logOpen_, gotRight);
        if (logOpen_)
        {
            y += S(4);
            if (got_.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyRegular, std::max(10.0f, 12.0f * scale));
                ember::Text(gui, ImVec2(x + S(12), y), t.dim, "Nothing has left the pool yet.");
                y += gui->GetTextLineHeight() + S(6);
            }
            const int64_t nowWall = wall;
            int shown             = 0;
            for (const Got& g : got_)
            {
                if (shown++ >= 4)
                    break;
                const int age = static_cast<int>(std::max<int64_t>(0, nowWall - g.at));
                char ageText[16]{};
                if (age < 60)
                    ::sprintf_s(ageText, "%ds", age);
                else
                    ::sprintf_s(ageText, "%dm", age / 60);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.5f * scale));
                    ember::Text(gui, ImVec2(x + S(12), y), t.ivory, g.name.c_str());
                    ember::TextRight(gui, x + w - S(48), y, g.winner.empty() ? t.muted : ember::Hex(0xffb067ff), g.winner.empty() ? "left the pool" : g.winner.c_str());
                }
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 11.0f * scale));
                    ember::TextRight(gui, x + w - S(8), y, t.dim, ageText);
                }
                y += S(22);
            }
            y += S(4);
        }
        y += full_ ? S(8) : S(6);
        FootHead("##filtercard", "AUTO-PASS", filtersOpen_, nullptr);
        if (filtersOpen_)
        {
            y += S(4);
            auto Toggle = [&](const char* id, const char* label, bool& flag) {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(11.0f, 13.0f * scale));
                ember::Text(gui, ImVec2(x + S(12), y + S(4)), t.ivory, label);
                const ImVec2 bp(x + w - S(52), y);
                ember::RoundRect(gui, bp, ImVec2(S(44), S(22)), flag ? ember::Hex(0xd9773acc) : t.track, flag ? t.amber : t.edgeDim, S(11), 1.0f);
                ember::RoundRect(gui, ImVec2(bp.x + (flag ? S(24) : S(2)), bp.y + S(2)), ImVec2(S(18), S(18)), t.ivory, t.edge, S(9), 1.0f);
                gui->SetCursorScreenPos(ImVec2(x, y));
                if (gui->InvisibleButton(id, ImVec2(w, S(26))))
                    flag = !flag, ctx.MarkDirty();
                y += S(26);
            };
            Toggle("##aprare", "Auto-pass Rare items I already own", autopassRare_);
            Toggle("##apwarn", "Warn at 30 seconds left", warnAt30_);
            Toggle("##aphide", "Hide rows I passed", hidePassed_);
            Toggle("##apsound", "Sound cue when something drops", soundDrop_);
            y += S(4);
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Section, std::max(9.0f, 9.5f * scale));
            ember::Text(gui, ImVec2(x + S(12), y), t.dim, "ALWAYS PASS");
            y += S(16);
            gui->SetCursorScreenPos(ImVec2(x + S(12), y));
            gui->PushItemWidth(S(180));
            const bool add = gui->InputText("##addpass", addBox_, sizeof(addBox_), ImGuiInputTextFlags_EnterReturnsTrue);
            gui->PopItemWidth();
            gui->SameLine();
            if ((gui->Button("Add") || add) && addBox_[0] != '\0' && ctx.core != nullptr && ctx.core->GetResourceManager() != nullptr)
            {
                uint16_t id = 0;
                bool digits = true;
                for (const char* p = addBox_; *p != '\0'; ++p)
                    if (*p < '0' || *p > '9')
                        digits = false;
                if (digits)
                    id = static_cast<uint16_t>(std::atoi(addBox_));
                else if (host::Item* named = ctx.core->GetResourceManager()->GetItemByName(addBox_, 2); named != nullptr)
                    id = static_cast<uint16_t>(named->Id);
                else if (host::Item* fallback = ctx.core->GetResourceManager()->GetItemByName(addBox_, 0); fallback != nullptr)
                    id = static_cast<uint16_t>(fallback->Id);
                if (id != 0 && !Listed(autopassIds_, id))
                {
                    if (!autopassIds_.empty())
                        autopassIds_ += ",";
                    autopassIds_ += std::to_string(id);
                    addBox_[0] = '\0';
                    ctx.MarkDirty();
                }
            }
            y += S(28);
            if (!autopassIds_.empty())
            {
                ember::style::ScopedFont body(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * scale));
                ember::Text(gui, ImVec2(x + S(12), y), t.muted, autopassIds_.c_str());
                y += gui->GetTextLineHeight() + S(4);
            }
            y += S(6);
        }
        return y + (full_ ? S(8) : S(10));
    }

    void TreasureModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "The popout on the left rail, with Treasure Pool and Loot tabs (/fpui treasure, /fpui loot; Alt+T with /bind !t /fpui treasure).", show_);
        ch |= g.Toggle("Open by itself", "Slides in when something enters the pool and this side is free. Otherwise the tab pulses. Closes when the pool is empty.", autoOpen_);
        open_ = ember::rail::Get().IsOpen("loot");
        const bool wasOpen = open_;
        g.Toggle("Open", "Panel slid in. The left rail tab toggles it too. Opening it closes the DPS meter. /fpui rail top left sets how far down the rail starts.", open_);
        if (open_ != wasOpen)
        {
            chip_ = false;
            if (open_)
                ember::rail::Get().Open("loot");
            else
                ember::rail::Get().Close("loot");
        }
        ch |= g.Toggle("Full cards", "The tall rows, stat tiles, and labelled Lot and Pass. Compact is the short list (/fpui loot full, /fpui loot compact).", full_);
        ch |= g.Toggle("Auto-pass owned Rare", "Passes a Rare item you already hold, a moment after it drops.", autopassRare_);
        ch |= g.Toggle("Hide passed", "Leaves out rows you have passed.", hidePassed_);
        ch |= g.Slider("Width", "Panel width at 1080p. Full ember cards use at least 456. Compact stays 360.", width_, 220.0f, 560.0f, "%.0f");
        if (ch)
            ctx.MarkDirty();
        char count[24]{};
        ::sprintf_s(count, "%zu item%s", rows_.size(), rows_.size() == 1 ? "" : "s");
        g.Info("In the pool", count);
        g.Info("Cards", "Left-click lots. Right-click passes. The time under the name is what is left.");
    }

    void TreasureModule::Load(host::Config* cfg, const char* alias)
    {
        show_         = cfg->GetBool(alias, "treasure", "show", show_);
        open_         = cfg->GetBool(alias, "treasure", "open", open_);
        autoOpen_     = cfg->GetBool(alias, "treasure", "autoOpen", autoOpen_);
        chip_         = cfg->GetBool(alias, "treasure", "chip", chip_);
        full_         = false;
        if (const char* mode = cfg->GetString(alias, "treasure", "mode"); mode != nullptr && mode[0] != '\0')
        {
            const std::string m = ui::Lower(std::string(mode));
            if (m == "full")
                full_ = true;
            else if (m == "chip")
                chip_ = true;
        }
        autopassRare_ = cfg->GetBool(alias, "treasure", "autopassRare", autopassRare_);
        warnAt30_     = cfg->GetBool(alias, "treasure", "warn30", warnAt30_);
        hidePassed_   = cfg->GetBool(alias, "treasure", "hidePassed", hidePassed_);
        soundDrop_    = cfg->GetBool(alias, "treasure", "soundDrop", soundDrop_);
        width_        = std::clamp(cfg->GetFloat(alias, "treasure", "width", width_), 220.0f, 560.0f);
        top_          = std::clamp(cfg->GetFloat(alias, "treasure", "top", top_), 40.0f, 700.0f);
        if (const char* ids = cfg->GetString(alias, "treasure", "autopassIds"); ids != nullptr)
            autopassIds_ = ids;
        // The minimised chip is gone. A saved chip stays closed; the rail tab shows the count.
        if (chip_)
        {
            chip_ = false;
            open_ = false;
        }
        ember::rail::Install();
        if (open_ && show_)
            ember::rail::Get().Open("loot");
    }
    void TreasureModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "treasure", "show", show_);
        ui::SetB(cfg, alias, "treasure", "open", open_);
        ui::SetB(cfg, alias, "treasure", "autoOpen", autoOpen_);
        ui::SetB(cfg, alias, "treasure", "chip", false);
        cfg->SetValue(alias, "treasure", "mode", full_ ? "full" : "compact");
        ui::SetB(cfg, alias, "treasure", "autopassRare", autopassRare_);
        ui::SetB(cfg, alias, "treasure", "warn30", warnAt30_);
        ui::SetB(cfg, alias, "treasure", "hidePassed", hidePassed_);
        ui::SetB(cfg, alias, "treasure", "soundDrop", soundDrop_);
        ui::SetF(cfg, alias, "treasure", "width", width_);
        ui::SetF(cfg, alias, "treasure", "top", top_);
        cfg->SetValue(alias, "treasure", "autopassIds", autopassIds_.c_str());
    }

    auto TreasureModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub.empty() || sub == "toggle")
        {
            chip_ = false;
            mod::lootTab.request = 2; // the popout opens on the Treasure Pool tab (or closes, if showing it)
            return true;
        }
        if (sub == "compact" || sub == "full" || sub == "chip")
        {
            ApplyMode(ctx, sub == "full" ? 2 : sub == "chip" ? 3 : 1);
            return true;
        }
        else if (sub == "open" || sub == "close")
        {
            chip_ = false;
            if (sub == "open")
                ember::rail::Get().Open("loot");
            else
                ember::rail::Get().Close("loot");
            open_ = ember::rail::Get().IsOpen("loot");
            return true;
        }
        else if (sub == "show" || sub == "hide")
            show_ = sub == "show";
        else if (sub == "auto")
            autoOpen_ = !autoOpen_;
        else if (sub == "debug")
        {
            // The raw slots, including the two time fields, when a card has no clock.
            const std::string dir = std::string(ctx.core->GetInstallPath()) + "\\logs";
            ::CreateDirectoryA(dir.c_str(), nullptr);
            const std::string path = dir + "\\farplaneui_treasure.log";
            FILE* f = nullptr;
            if (::fopen_s(&f, path.c_str(), "ab") == 0 && f != nullptr)
            {
                auto* inv = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetInventory() : nullptr;
                std::fprintf(f, "tick %llu  pool status %u, count %u\r\n", ::GetTickCount64(), inv != nullptr ? inv->GetTreasurePoolStatus() : 0u,
                             inv != nullptr ? inv->GetTreasurePoolItemCount() : 0u);
                for (uint32_t i = 0; inv != nullptr && i < kPoolSlots; ++i)
                    if (const auto* slot = inv->GetTreasurePoolItem(i); slot != nullptr && slot->ItemId != 0)
                        std::fprintf(f, "  slot %u: item %u x%u use %08X flags %08X status %08X lot %u winning %u by %.16s (id %08X index %u) time %u (%08X) drop %u (%08X)\r\n", i,
                                     slot->ItemId, slot->Count, slot->Use, slot->Flags, slot->Status, slot->Lot, slot->WinningLot,
                                     reinterpret_cast<const char*>(slot->WinningEntityName), slot->WinningEntityServerId, slot->WinningEntityTargetIndex, slot->TimeToLive,
                                     slot->TimeToLive, slot->DropTime, slot->DropTime);
                std::fclose(f);
            }
            ctx.Print("Treasure pool: " + std::to_string(rows_.size()) + " items; raw slots written to " + path);
            return true;
        }
        else
        {
            ctx.Print("/fpui treasure [open|close|show|hide] | compact | full | chip | auto | debug");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }
} // namespace farplaneui
