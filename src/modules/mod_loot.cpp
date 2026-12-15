/**
 * Farplane UI - loot feed: the Loot tab of the left-edge popout (the treasure module owns the
 * panel and its Treasure Pool tab), listing recent kills and what each dropped, and for each
 * item who ended up with it.
 *
 * Asked for by the user 2026-11-24, after the LootScope addon's live feed (what it shows, not
 * its code; none of its database, statistics or Treasure Hunter work is here). This session
 * only: nothing is remembered between runs, but the feed can be written out as a CSV file
 * (the Export link in the panel, or /fpui loot export).
 *
 * From the packets the game is sent:
 *   0x0D2 item found: dropper id (u32 +0x08), count (u32 +0x0C), item (u16 +0x10), dropper index
 *         (u16 +0x12), pool slot (u8 +0x14), "old" (u8 +0x15, set when the pool is resent after
 *         zoning: those are skipped).
 *   0x0D3 lot or result: highest lot (u16 +0x0E), pool slot (u8 +0x14), outcome (u8 +0x15:
 *         0 a lot was cast, 1 the item went to the highest lotter, other values it was lost),
 *         highest lotter's name (16 bytes +0x16).
 *   0x029 battle message 6 or 20 (a defeat) by you or a party member: target id (u32 +0x08),
 *         target index (u16 +0x16). Used only for kills that dropped nothing, when those are shown.
 * The offsets are the ones the notifications module already uses for 0x0D2 and the public
 * packet descriptions for the rest; the 0x0D3 outcome values have not been checked in play yet.
 */
#include "common.hpp"
#include "../cfgui.hpp"
#include "../ember.hpp"

#include <ctime>

namespace farplaneui
{
    namespace
    {
        constexpr size_t kMaxKills = 60;
        auto Now(void) -> double { return static_cast<double>(::GetTickCount64()) / 1000.0; }
        auto U16(const uint8_t* d, uint32_t size, uint32_t o) -> uint32_t { return o + 2 <= size ? static_cast<uint32_t>(d[o] | (d[o + 1] << 8)) : 0u; }
        auto U32(const uint8_t* d, uint32_t size, uint32_t o) -> uint32_t
        {
            return o + 4 <= size ? static_cast<uint32_t>(d[o]) | (static_cast<uint32_t>(d[o + 1]) << 8) | (static_cast<uint32_t>(d[o + 2]) << 16) | (static_cast<uint32_t>(d[o + 3]) << 24) : 0u;
        }
        auto Ago(double seconds) -> std::string
        {
            const int s = static_cast<int>(std::max(0.0, seconds));
            char text[16]{};
            if (s < 60)
                ::sprintf_s(text, "%ds", s);
            else if (s < 3600)
                ::sprintf_s(text, "%dm", s / 60);
            else
                ::sprintf_s(text, "%dh%02dm", s / 3600, (s % 3600) / 60);
            return text;
        }
        // A field for a CSV line: quoted, with quotes doubled, when it needs to be.
        auto Csv(const std::string& text) -> std::string
        {
            if (text.find_first_of(",\"\r\n") == std::string::npos)
                return text;
            std::string out = "\"";
            for (const char c : text)
                out += c == '"' ? std::string("\"\"") : std::string(1, c);
            return out + "\"";
        }
    } // namespace

    auto LootModule::KillFor(Context& ctx, uint32_t mobId, uint32_t mobIndex) -> Kill&
    {
        // The same monster within the last minute is the same kill (its items arrive one packet each).
        const double now = Now();
        for (Kill& k : kills_)
            if (k.mobId == mobId && now - k.at < 60.0)
                return k;
        Kill k;
        k.mobId = mobId;
        k.at    = now;
        k.clock = std::time(nullptr);
        auto* mm     = ctx.core->GetMemoryManager();
        auto* entity = mm != nullptr ? mm->GetEntity() : nullptr;
        if (entity != nullptr && mobIndex != 0 && mobIndex < 0x900 && entity->GetServerId(mobIndex) == mobId && entity->GetName(mobIndex) != nullptr)
            k.mob = entity->GetName(mobIndex);
        if (k.mob.empty())
            k.mob = "Unknown";
        kills_.push_front(std::move(k));
        while (kills_.size() > kMaxKills)
            kills_.pop_back();
        return kills_.front();
    }

    void LootModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (data == nullptr || !show_)
            return;
        if (id == 0x00A) // zoning: the pool's slots are handed out anew
        {
            for (Kill& k : kills_)
                for (Drop& d : k.drops)
                    d.slot = -1;
            return;
        }
        if (id == 0x0D2)
        {
            const uint32_t item = U16(data, size, 0x10);
            if (item == 0 || item == 0xFFFF || (size > 0x15 && data[0x15] != 0)) // nothing, or the pool resent after zoning
                return;
            Kill& kill = KillFor(ctx, U32(data, size, 0x08), U16(data, size, 0x12));
            Drop drop;
            drop.itemId = static_cast<uint16_t>(item);
            drop.count  = std::max<uint32_t>(1, U32(data, size, 0x0C));
            drop.slot   = size > 0x14 ? data[0x14] : -1;
            if (host::Item* it = ctx.core->GetResourceManager()->GetItemById(item); it != nullptr && it->Name[0] != nullptr)
                drop.name = it->Name[0];
            if (drop.name.empty())
                drop.name = "Item " + std::to_string(item);
            // A slot reused by a new item: whatever held it before is settled as far as we can know.
            for (Kill& k : kills_)
                for (Drop& d : k.drops)
                    if (d.slot == drop.slot)
                        d.slot = -1;
            kill.drops.push_back(std::move(drop));
        }
        else if (id == 0x0D3 && size > 0x15)
        {
            const int slot       = data[0x14];
            const uint32_t state = data[0x15];
            for (Kill& k : kills_)
                for (Drop& d : k.drops)
                {
                    if (d.slot != slot || d.outcome != 0)
                        continue;
                    d.lot = static_cast<uint16_t>(U16(data, size, 0x0E));
                    char name[17]{};
                    if (size >= 0x26)
                        std::memcpy(name, data + 0x16, 16);
                    if (name[0] != '\0')
                        d.winner = name;
                    if (state == 1)
                        d.outcome = 1; // went to the highest lotter
                    else if (state != 0)
                        d.outcome = 2, d.slot = -1; // lost
                    if (state == 1)
                        d.slot = -1;
                    return;
                }
        }
        else if (id == 0x029 && showEmpty_)
        {
            const uint32_t message = U16(data, size, 0x18) & 0x7FFF;
            if (message != 6 && message != 20)
                return;
            // Only your own party's kills: anyone's defeat nearby sends this message.
            auto* party = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
            const uint32_t actor = U32(data, size, 0x04);
            bool ours            = false;
            for (uint32_t i = 0; party != nullptr && i < 6 && !ours; ++i)
                ours = party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == actor && actor != 0;
            if (ours)
                (void)KillFor(ctx, U32(data, size, 0x08), U16(data, size, 0x16));
        }
    }

    auto LootModule::Export(Context& ctx) -> std::string
    {
        std::string dir = std::string(ctx.core->GetInstallPath());
        while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
            dir.pop_back();
        dir += "\\config\\farplaneui";
        ::CreateDirectoryA(dir.c_str(), nullptr);
        dir += "\\loot";
        ::CreateDirectoryA(dir.c_str(), nullptr);
        auto* party = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        std::string who = party != nullptr && party->GetMemberName(0) != nullptr ? party->GetMemberName(0) : "";
        for (char& c : who)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
                c = '_';
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        ::localtime_s(&local, &now);
        char stamp[32]{};
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H%M%S", &local);
        const std::string path = dir + "\\loot_" + (who.empty() ? std::string("unknown") : who) + "_" + stamp + ".csv";
        FILE* f = nullptr;
        if (::fopen_s(&f, path.c_str(), "wb") != 0 || f == nullptr)
            return {};
        std::fputs("time,monster,monster_id,item_id,item,count,outcome,winner,winning_lot\r\n", f);
        // Oldest first, as a record reads.
        for (auto k = kills_.rbegin(); k != kills_.rend(); ++k)
        {
            std::tm when{};
            ::localtime_s(&when, &k->clock);
            char at[32]{};
            std::strftime(at, sizeof(at), "%Y-%m-%d %H:%M:%S", &when);
            if (k->drops.empty())
                std::fprintf(f, "%s,%s,%u,,,,no drops,,\r\n", at, Csv(k->mob).c_str(), k->mobId);
            for (const Drop& d : k->drops)
                std::fprintf(f, "%s,%s,%u,%u,%s,%u,%s,%s,%s\r\n", at, Csv(k->mob).c_str(), k->mobId, static_cast<unsigned>(d.itemId), Csv(d.name).c_str(), d.count,
                             d.outcome == 1 ? "obtained" : d.outcome == 2 ? "lost" : "in pool", Csv(d.outcome == 2 ? std::string() : d.winner).c_str(),
                             d.lot != 0 ? std::to_string(d.lot).c_str() : "");
        }
        std::fclose(f);
        return path;
    }

    // The feed, drawn inside the left-edge popout's Loot tab (the treasure module owns the panel).
    auto LootModule::Content(Context& ctx, host::Gui* gui, float x, float y, float w, float clipTop, float clipBottom) -> float
    {
        const auto& t = ember::T();
        const float s = ctx.layout.screenH / 1080.0f;
        const double now = Now();
        const ImVec2 mouse = gui->GetIO().MousePos;
        size_t shownKills = 0;
        for (const Kill& k : kills_)
            shownKills += (showEmpty_ || !k.drops.empty()) ? 1 : 0;

        // First line: how much is recorded, and the Export pill.
        gui->PushFont(nullptr, std::max(9.0f, 10.0f * s));
        const float smallLine = gui->GetTextLineHeight();
        char recorded[48]{};
        ::sprintf_s(recorded, "%zu kill%s this session", shownKills, shownKills == 1 ? "" : "s");
        const char* exportText = "Export CSV";
        const ImVec2 es(gui->CalcTextSize(exportText).x + 16.0f * s, smallLine + 6 * s);
        const ImVec2 ep(x + w - es.x, y);
        ember::Text(gui, ImVec2(x, y + (es.y - smallLine) * 0.5f), t.muted, recorded);
        const bool overExport = mouse.x >= ep.x && mouse.x < ep.x + es.x && mouse.y >= ep.y && mouse.y < ep.y + es.y;
        ember::RoundRect(gui, ep, es, overExport ? ember::Hex(0xcf733e44) : t.track, kills_.empty() ? t.edgeDim : t.amber, es.y * 0.5f, 1.0f);
        ember::TextCenter(gui, ep.x + es.x * 0.5f, ep.y + (es.y - smallLine) * 0.5f, kills_.empty() ? t.dim : t.amber, exportText);
        gui->SetCursorScreenPos(ep);
        if (gui->InvisibleButton("##lexport", es) && !kills_.empty())
        {
            const std::string path = Export(ctx);
            ctx.Print(path.empty() ? "Loot: the file could not be written." : "Loot: written to " + path);
        }
        if (gui->IsItemHovered())
            gui->SetTooltip(kills_.empty() ? "Nothing to export yet" : "Write this session's loot to a CSV file (config\\farplaneui\\loot)");
        gui->PopFont();
        y += es.y + 10 * s;

        if (shownKills == 0)
        {
            gui->PushFont(nullptr, std::max(9.0f, 11.0f * s));
            ember::Text(gui, ImVec2(x, y), t.dim, "No drops yet this session.");
            y += gui->GetTextLineHeight();
            gui->PopFont();
        }
        auto* party      = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        const char* self = party != nullptr ? party->GetMemberName(0) : nullptr;
        for (const Kill& k : kills_)
        {
            if (!showEmpty_ && k.drops.empty())
                continue;
            gui->PushFont(nullptr, std::max(10.0f, 12.0f * s));
            const float titleH = gui->GetTextLineHeight();
            gui->PopFont();
            gui->PushFont(nullptr, std::max(9.0f, 10.0f * s));
            const float smallH = gui->GetTextLineHeight();
            gui->PopFont();
            const float rowH  = smallH + 5 * s;
            const float cardH = titleH + 4 * s + rowH * static_cast<float>(std::max<size_t>(1, k.drops.size())) + 8 * s;
            // What is scrolled out of the panel is not drawn, but keeps its room.
            if (y + cardH >= clipTop && y <= clipBottom)
            {
                ember::RoundRect(gui, ImVec2(x - 6 * s, y - 4 * s), ImVec2(w + 12 * s, cardH), ember::Hex(k.drops.empty() ? 0x00000000 : 0xcf733e1a), ember::Hex(0xe6b47938),
                                 8 * s, 1.0f);
                gui->PushFont(nullptr, std::max(10.0f, 12.0f * s));
                ember::Text(gui, ImVec2(x, y), t.ivory, k.mob.c_str());
                gui->PopFont();
                gui->PushFont(nullptr, std::max(9.0f, 10.0f * s));
                ember::TextRight(gui, x + w, y + (titleH - smallH) * 0.5f, t.muted, Ago(now - k.at).c_str());
                float ry = y + titleH + 4 * s;
                if (k.drops.empty())
                    ember::Text(gui, ImVec2(x + 4 * s, ry), t.dim, "No drops");
                for (const Drop& d : k.drops)
                {
                    host::Item* item = ctx.core->GetResourceManager()->GetItemById(d.itemId);
                    IDirect3DTexture8* picture = (item != nullptr && item->ImageSize > 0 && item->ImageSize <= sizeof(item->Bitmap))
                                                     ? ctx.textures->Memory(d.itemId, item->Bitmap, item->ImageSize)
                                                     : nullptr;
                    const float icon = smallH + 2 * s;
                    if (picture != nullptr)
                        ui::ImageAt(gui, picture, ImVec2(x, ry - 1 * s), ImVec2(icon, icon), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, 1.0f);
                    const std::string label = d.count > 1 ? d.name + " x" + std::to_string(d.count) : d.name;
                    ember::Text(gui, ImVec2(x + icon + 6 * s, ry), d.outcome == 2 ? t.dim : t.ivory, label.c_str());
                    if (d.outcome == 1)
                    {
                        const bool mine = self != nullptr && !d.winner.empty() && _stricmp(self, d.winner.c_str()) == 0;
                        ember::TextRight(gui, x + w, ry, mine ? t.ok : t.amber, mine ? "You" : (d.winner.empty() ? "Obtained" : d.winner.c_str()));
                    }
                    else if (d.outcome == 2)
                        ember::TextRight(gui, x + w, ry, t.dim, "Lost");
                    else
                        ember::TextRight(gui, x + w, ry, t.muted, "In pool");
                    ry += rowH;
                }
                gui->PopFont();
            }
            y += cardH + 6 * s;
        }
        return y;
    }

    // Each frame: tell the popout whether there is a Loot tab and what its badge says.
    void LootModule::Frame(Context&)
    {
        size_t shown = 0;
        for (const Kill& k : kills_)
            shown += (showEmpty_ || !k.drops.empty()) ? 1 : 0;
        mod::lootTab.enabled = show_;
        mod::lootTab.count   = shown;
        if (!mod::lootTab.content)
            mod::lootTab.content = [this](Context& ctx, host::Gui* gui, float x, float y, float w, float clipTop, float clipBottom) {
                return Content(ctx, gui, x, y, w, clipTop, clipBottom);
            };
    }

    void LootModule::Release(void)
    {
        mod::lootTab = {};
    }

    void LootModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "A Loot tab in the left-edge popout, beside Treasure Pool (/fpui loot). The popout itself is set up under Treasure Pool.", show_);
        ch |= g.Toggle("Show kills with no drops", "Also list your party's kills that dropped nothing.", showEmpty_);
        if (ch)
            ctx.MarkDirty();
        char count[32]{};
        ::sprintf_s(count, "%zu kills this session", kills_.size());
        g.Info("Recorded", count);
        g.Info("Export", "The Export CSV button on the Loot tab, or /fpui loot export, writes config\\farplaneui\\loot\\loot_<name>_<time>.csv");
    }

    void LootModule::Load(host::Config* cfg, const char* alias)
    {
        show_      = cfg->GetBool(alias, "loot", "show", show_);
        showEmpty_ = cfg->GetBool(alias, "loot", "showEmpty", showEmpty_);
    }
    void LootModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "loot", "show", show_);
        ui::SetB(cfg, alias, "loot", "showEmpty", showEmpty_);
    }

    auto LootModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub.empty() || sub == "toggle" || sub == "open")
        {
            mod::lootTab.request = 1; // the popout opens on the Loot tab
            return true;
        }
        else if (sub == "show" || sub == "hide")
            show_ = sub == "show";
        else if (sub == "export")
        {
            const std::string path = kills_.empty() ? std::string() : Export(ctx);
            ctx.Print(kills_.empty() ? "Loot: nothing recorded yet this session." : path.empty() ? "Loot: the file could not be written." : "Loot: written to " + path);
            return true;
        }
        else if (sub == "clear")
        {
            kills_.clear();
            return true;
        }
        else if (sub == "compact" || sub == "full" || sub == "chip")
        {
            mod::lootTab.density = sub == "full" ? 2 : sub == "chip" ? 3 : 1;
            return true;
        }
        else
        {
            ctx.Print("/fpui loot [show|hide] | compact | full | chip | export | clear   (/fpui loot alone opens the popout on the Loot tab)");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }
} // namespace farplaneui
