/**
 * Farplane UI - NPC details on the target bar (see targetbar_npc.hpp).
 */
#include "targetbar_npc.hpp"
#include "invui.hpp"
#include "../ember.hpp"

#include <cmath>

namespace farplaneui
{
    namespace
    {
        // Smallest hit target at 1080p, in logical px; scaled by screenH / 1080 like the rest of the bar.
        constexpr float kHitPx    = 28.0f;
        constexpr float kIconPx   = 16.0f;
        constexpr float kListMaxH = 360.0f; // logical px of shop rows before the list scrolls
        constexpr uint32_t kSpawnPlayerOrMonster = 0x11u;

        auto ScreenScale(const Context& ctx) -> float { return ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f; }

        auto ItemName(host::Item* it, uint32_t id) -> std::string
        {
            return it != nullptr && it->Name[0] != nullptr && it->Name[0][0] != '\0' ? it->Name[0] : "Item #" + std::to_string(id);
        }

        // One item line: icon, name, then an optional faint note and a right-aligned value.
        void ItemRow(Context& ctx, host::Gui* gui, uint32_t id, const std::string& note, const std::string& tip, const char* value, bool valueDim)
        {
            const auto& t = ember::T();
            host::Item* it = ctx.core->GetResourceManager()->GetItemById(id);
            const ImVec2 p = gui->GetCursorScreenPos();
            const float lineH = gui->GetTextLineHeight();
            if (IDirect3DTexture8* ic = invui::Icon(ctx, it))
                ui::ImageAt(gui, ic, ImVec2(p.x, p.y + std::floor((lineH - kIconPx) * 0.5f)), ImVec2(kIconPx, kIconPx), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            gui->Dummy(ImVec2(kIconPx, lineH));
            gui->SameLine(0.0f, 6.0f);
            gui->TextColored(ToVec4(t.ivory), "%s", ItemName(it, id).c_str());
            if (!note.empty())
            {
                gui->SameLine(0.0f, 6.0f);
                gui->TextColored(ToVec4(t.dim), "(%s)", note.c_str());
                if (!tip.empty() && gui->IsItemHovered())
                    gui->SetTooltip("%s", tip.c_str());
            }
            if (value != nullptr)
            {
                const float w = gui->CalcTextSize(value).x;
                gui->SameLine(0.0f, 0.0f);
                const float avail = gui->GetContentRegionAvail().x;
                gui->SetCursorPosX(gui->GetCursorPosX() + std::max(8.0f, avail - w));
                gui->TextColored(ToVec4(valueDim ? t.dim : t.amber), "%s", value);
            }
        }
    } // namespace

    auto NpcDetails::Shared(void) -> NpcDetails&
    {
        static NpcDetails details;
        return details;
    }

    auto NpcDetails::Record(Context& ctx, uint32_t idx) -> const NpcRecord*
    {
        auto* mm    = ctx.core->GetMemoryManager();
        auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        if (ent == nullptr || party == nullptr || idx == 0 || idx >= 2304 || ent->GetRawEntity(idx) == nullptr)
            return nullptr;
        if ((ent->GetSpawnFlags(idx) & kSpawnPlayerOrMonster) != 0)
            return nullptr;
        db_.Load(ctx.resourceDir + "npcs.dat");
        return db_.Find(party->GetMemberZone(0), ent->GetName(idx), ent->GetServerId(idx));
    }

    auto NpcDetails::ButtonWidth(Context& ctx, host::Gui* gui, uint32_t idx) -> float
    {
        if (Record(ctx, idx) == nullptr)
            return 0.0f;
        const float scale = ScreenScale(ctx);
        ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(1.0f, ctx.layout.bodyFontPx));
        return std::max(std::floor(kHitPx * scale), gui->CalcTextSize("Details").x + std::floor(16.0f * scale));
    }

    void NpcDetails::Button(Context& ctx, host::Gui* gui, uint32_t idx, float right, float top, float lineH)
    {
        const float w = ButtonWidth(ctx, gui, idx);
        if (w <= 0.0f)
            return;
        const float scale = ScreenScale(ctx);
        const float hitH  = std::floor(kHitPx * scale);
        const ImVec2 at(right - w, top + lineH * 0.5f - hitH * 0.5f);
        const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
        gui->PushClipRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), false);
        gui->SetCursorScreenPos(at);
        if (gui->InvisibleButton("##npcdetails", ImVec2(w, hitH)))
            open_ = !open_;
        const bool hover = gui->IsItemHovered();
        const bool down  = hover && gui->IsItemActive();
        if (hover)
            gui->SetTooltip("NPC details: shop and trades");

        // The visible pill is the text line plus a little; the hit area around it is the full 28 px.
        const auto& t = ember::T();
        const float pillH = std::min(hitH, std::ceil(lineH + 4.0f * scale));
        const ImVec2 pill(at.x, at.y + (hitH - pillH) * 0.5f);
        const float fillA = down ? 0.30f : open_ ? 0.22f : hover ? 0.14f : 0.06f;
        ember::RoundRect(gui, pill, ImVec2(w, pillH), Rgba{t.amber.r, t.amber.g, t.amber.b, fillA}, Rgba{t.amber.r, t.amber.g, t.amber.b, open_ || hover ? 0.9f : 0.55f},
            std::floor(pillH * 0.5f), 1.0f);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(1.0f, ctx.layout.bodyFontPx));
            const ImVec2 ts = gui->CalcTextSize("Details");
            ember::Text(gui, ImVec2(std::floor(at.x + (w - ts.x) * 0.5f), std::floor(pill.y + (pillH - ts.y) * 0.5f)), open_ || hover ? t.ivory : t.amber, "Details");
        }
        gui->PopClipRect();
    }

    void NpcDetails::Window(Context& ctx, host::Gui* gui, uint32_t idx)
    {
        if (!open_)
            return;
        const NpcRecord* rec = Record(ctx, idx);
        if (rec == nullptr)
            return;
        const auto& t = ember::T();
        const float scale = ScreenScale(ctx);
        if (pos_.x < 0)
            pos_ = ImVec2(ctx.layout.targetbar.x, std::max(40.0f, ctx.layout.targetbar.y - 420.0f));
        gui->SetNextWindowPos(pos_, ImGuiCond_Appearing);
        gui->SetNextWindowSizeConstraints(ImVec2(340, 60), ImVec2(440, ctx.layout.screenH * 0.8f));
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(t.glass));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(t.edge));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(t.ivory));
        gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
        if (gui->Begin("##fpui_npcinfo", &open_, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing))
        {
            pos_ = gui->GetWindowPos();
            auto head = [&](const char* text) {
                gui->Dummy(ImVec2(0, 4));
                gui->TextColored(ToVec4(t.amber), "%s", text);
                const ImVec2 p = gui->GetCursorScreenPos();
                ui::ImageAt(gui, ctx.white, p, ImVec2(gui->GetContentRegionAvail().x, 1), ImVec2(0, 0), ImVec2(1, 1), t.amber, 0.18f);
                gui->Dummy(ImVec2(0, 3));
            };
            auto note = [&](const char* text) {
                gui->PushTextWrapPos(gui->GetCursorPosX() + 380.0f);
                gui->TextColored(ToVec4(t.muted), "%s", text);
                gui->PopTextWrapPos();
            };

            // Title and close.
            const float closeS = std::floor(kHitPx * scale);
            gui->TextColored(ToVec4(t.ivory), "%s", rec->name.c_str());
            gui->SameLine(std::max(gui->GetCursorPosX() + 8.0f, gui->GetWindowWidth() - 14.0f - closeS));
            if (gui->Button("x##npcinfo", ImVec2(closeS, closeS)))
                open_ = false;

            if (rec->hasShop)
            {
                const NpcShop& s = rec->shop;
                head("Shop");
                if (s.regional)
                    note(("Open only while its nation holds " + (s.region.empty() ? std::string("its region") : s.region) + ".").c_str());
                if (s.guild)
                    note("Guild merchant: prices follow the stock, so prices vary.");
                else if (s.pricesVary)
                    note("Prices vary with your fame.");
                if (s.conditional)
                    note("Some items are stocked only at times.");
                const float rowH = std::max(kIconPx, gui->GetTextLineHeight()) + 4.0f;
                const float listH = std::min(rowH * static_cast<float>(s.items.size()), std::floor(kListMaxH * scale));
                if (gui->BeginChild("##npcshop", ImVec2(400.0f, listH), 0, ImGuiWindowFlags_NoBackground))
                    for (const NpcShopItem& row : s.items)
                    {
                        const std::string price = row.price < 0 ? std::string("varies") : NpcPriceText(row.price);
                        ItemRow(ctx, gui, row.item, NpcConditionShort(row.cond), NpcConditionLong(row.cond), price.c_str(), row.price < 0);
                    }
                gui->EndChild();
            }
            if (rec->trades)
            {
                head("Trades");
                if (rec->tradeItems.empty())
                    note("Takes trades. The script doesn't name the items.");
                for (const uint32_t id : rec->tradeItems)
                    ItemRow(ctx, gui, id, {}, {}, nullptr, false);
            }
        }
        gui->End();
        gui->PopStyleVar(3);
        gui->PopStyleColor(3);
    }
} // namespace farplaneui
