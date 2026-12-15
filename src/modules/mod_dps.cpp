/**
 * Farplane UI - DPS meter.
 *
 * Damage dealt by party / alliance members, read from action packets (0x028):
 *   actor @40 (32), category @82 (4); targets from bit 150: id (32), action count (4); each action:
 *   reaction 5, animation 12, effect 7, knockback 3, param 17, message 10, flags 31, then an optional
 *   additional effect (1 + 10 + 17 param + 10 message) and an optional spikes effect (1 + 10 + 14 + 10).
 * A param counts as damage when its message is one of the damage messages below; additional-effect
 * damage (enspells, skillchains) counts too, spikes (damage taken by the attacker) do not.
 * A pet's hits use the pet's server id as the actor. Those are credited to the owner's row, so the
 * header total includes them. The row tooltip shows how much of that row was the pet.
 *
 * The damage message list is derived from Parse (action_messages.lua, messages coloured "D" that
 * damage the target), used under its licence:
 *   Copyright 2016-2023 Flippant. Redistribution and use in source and binary forms, with or without
 *   modification, are permitted provided that the following conditions are met: 1. Redistributions of
 *   source code must retain the above copyright notice, this list of conditions and the following
 *   disclaimer. 2. Redistributions in binary form must reproduce the above copyright notice, this list
 *   of conditions and the following disclaimer in the documentation and/or other materials provided
 *   with the distribution. 3. Neither the name of the copyright holder nor the names of its
 *   contributors may be used to endorse or promote products derived from this software without
 *   specific prior written permission. THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
 *   CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES ARE DISCLAIMED.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../ember_rail.h"

#include <chrono>
#include <cmath>
#include <string_view>

namespace farplaneui
{
    namespace
    {
        constexpr uint16_t kDamageMessages[] = {1, 2, 67, 77, 110, 157, 163, 185, 196, 197, 223, 229, 252, 264, 265, 288, 289, 290, 291, 292, 293,
            294, 295, 296, 297, 298, 299, 300, 301, 302, 317, 352, 353, 379, 413, 522, 576, 577, 648, 650, 732, 747, 767, 768, 800};
        constexpr double kGapCap = 10.0; // idle gaps longer than this don't count toward DPS time

        auto IsDamage(uint32_t msg) -> bool
        {
            for (const auto m : kDamageMessages)
                if (m == msg)
                    return true;
            return false;
        }
        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        // "12.3k" / "1.2M" — category breakdowns. Do not use this for the dock totals.
        auto Short(double v) -> std::string
        {
            char b[24]{};
            if (v >= 1e6)
                ::sprintf_s(b, "%.1fM", v / 1e6);
            else if (v >= 1e4)
                ::sprintf_s(b, "%.1fk", v / 1e3);
            else
                ::sprintf_s(b, "%.0f", v);
            return b;
        }
        // Compact damage. Not for DPS rates.
        // < 1,000 → "847"; < 100,000 → "19.8k"; < 1,000,000 → "120k"; < 10,000,000 → "1.24M"; else "12.5M".
        auto FormatDamage(uint64_t v) -> std::string
        {
            char b[24]{};
            if (v < 1000)
                ::sprintf_s(b, "%llu", static_cast<unsigned long long>(v));
            else if (v < 100000)
                ::sprintf_s(b, "%.1fk", static_cast<double>(v) / 1000.0);
            else if (v < 1000000)
                ::sprintf_s(b, "%.0fk", static_cast<double>(v) / 1000.0);
            else if (v < 10000000)
                ::sprintf_s(b, "%.2fM", static_cast<double>(v) / 1000000.0);
            else
                ::sprintf_s(b, "%.1fM", static_cast<double>(v) / 1000000.0);
            return b;
        }
        auto IsDpsMetric(const char* s) -> bool
        {
            return s != nullptr && (s[0] == 'd' || s[0] == 'D') && (s[1] == 'p' || s[1] == 'P') && (s[2] == 's' || s[2] == 'S') && s[3] == '\0';
        }
        constexpr const char* kCatNames[DpsModule::kCats] = {"Melee", "Ranged", "Weapon skill", "Magic", "Abilities", "Extra"};
        constexpr const char* kJobs[] = {"", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG", "SMN",
            "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};
        auto JobOf(Context& ctx, const std::string& name) -> uint8_t
        {
            auto* mm    = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            auto* party = mm != nullptr ? mm->GetParty() : nullptr;
            if (party == nullptr)
                return 0;
            for (uint32_t i = 0; i < 18; ++i)
                if (const char* n = party->GetMemberName(i); n != nullptr && name == n)
                    return party->GetMemberMainJob(i);
            return 0;
        }
        auto RoleColor(uint8_t job) -> Rgba
        {
            switch (job)
            {
            case 11: case 17: return ember::Hex(0xa9cf5eff);
            case 4: case 5: case 15: case 16: return ember::Hex(0x9c84e6ff);
            case 3: case 20: return ember::Hex(0x7cc9a0ff);
            case 10: case 21: return ember::Hex(0x62c3c9ff);
            case 7: case 22: return ember::Hex(0x5fa8e8ff);
            default: return ember::Hex(0xe2be4aff);
            }
        }
    } // namespace

    void DpsModule::Add(uint32_t actor, const std::string& name, int cat, uint32_t dmg, bool pet)
    {
        if (dmg == 0)
            return;
        const double now = Now();
        auto& s = stats_[actor];
        s.name = name;
        if (s.last > 0)
            s.active += std::min(now - s.last, kGapCap);
        else
            s.active += 1.0; // first hit counts as one second
        s.last = now;
        s.total += dmg;
        s.cats[cat] += dmg;
        if (pet)
            s.pet += dmg;
        if (startedAt_ == 0)
            startedAt_ = now;
        lastHitAt_ = now;
    }

    // 0x029 battle message: actor u32 +0x04, target u32 +0x08, message u16 +0x18 (as mod_loot.cpp reads it).
    void DpsModule::OnBattleMessage(Context& ctx, uint32_t size, const uint8_t* data)
    {
        if (size < 0x1A || ctx.core == nullptr)
            return;
        auto rd32 = [&](uint32_t o) { return static_cast<uint32_t>(data[o]) | (static_cast<uint32_t>(data[o + 1]) << 8) | (static_cast<uint32_t>(data[o + 2]) << 16) |
                                             (static_cast<uint32_t>(data[o + 3]) << 24); };
        const uint32_t message = (static_cast<uint32_t>(data[0x18]) | (static_cast<uint32_t>(data[0x19]) << 8)) & 0x7FFFu;
        if (message != kills::kMsgDefeats)
            return;
        const uint32_t actor = rd32(0x04);
        auto* mm             = ctx.core->GetMemoryManager();
        auto* party          = mm != nullptr ? mm->GetParty() : nullptr;
        auto* ent            = mm != nullptr ? mm->GetEntity() : nullptr;
        if (party == nullptr || actor == 0)
            return;
        // You (slot 0) and your pet; with party kills on, the other members and their pets too.
        bool ours = false;
        for (uint32_t s = 0; s < (killsParty_ ? 6u : 1u) && !ours; ++s)
        {
            if (party->GetMemberIsActive(s) == 0)
                continue;
            if (party->GetMemberServerId(s) == actor)
                ours = true;
            const uint32_t ti = party->GetMemberTargetIndex(s);
            if (!ours && ent != nullptr && ti != 0 && ti < 2304 && ent->GetRawEntity(ti) != nullptr)
            {
                const uint32_t petIndex = ent->GetPetTargetIndex(ti);
                ours = petIndex != 0 && petIndex < 2304 && ent->GetRawEntity(petIndex) != nullptr && ent->GetServerId(petIndex) == actor;
            }
        }
        if (killsOn_ && kills_.OnMessage(message, rd32(0x08), ours, Now()))
            ctx.MarkDirty(); // kept in the settings file, so a reload or log-out keeps the count
    }

    void DpsModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (id == 0x029 && data != nullptr)
        {
            OnBattleMessage(ctx, size, data); // kills count even while the damage meter is paused
            return;
        }
        if (id != 0x028 || data == nullptr || paused_ || ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
        if (party == nullptr)
            return;
        const uint32_t actor = p.actor;
        // The actor is a party or alliance member, or that member's pet. Pet damage is stored on the
        // owner's row so the header total includes it.
        uint32_t ownerId = 0;
        const char* name = nullptr;
        bool pet         = false;
        for (uint32_t s = 0; s < 18 && name == nullptr; ++s)
        {
            if (party->GetMemberIsActive(s) == 0)
                continue;
            const char* member = party->GetMemberName(s);
            if (member == nullptr || member[0] == '\0')
                continue;
            if (party->GetMemberServerId(s) == actor)
            {
                ownerId = actor;
                name    = member;
                break;
            }
            const uint32_t ti = party->GetMemberTargetIndex(s);
            if (ent == nullptr || ti == 0 || ti >= 2304 || ent->GetRawEntity(ti) == nullptr)
                continue;
            const uint32_t petIndex = ent->GetPetTargetIndex(ti);
            if (petIndex == 0 || petIndex >= 2304 || ent->GetRawEntity(petIndex) == nullptr || ent->GetServerId(petIndex) != actor)
                continue;
            ownerId = party->GetMemberServerId(s);
            name    = member;
            pet     = true;
        }
        if (name == nullptr || name[0] == '\0' || ownerId == 0)
            return;
        const uint32_t category = p.category;
        int cat = -1;
        switch (category)
        {
        case 1: cat = 0; break;            // melee round
        case 2: cat = 1; break;            // ranged finish
        case 3: case 11: cat = 2; break;   // weapon skill (11: monster-style skills, e.g. some pets/avatars)
        case 4: cat = 3; break;            // spell finish
        case 6: case 14: case 15: cat = 4; break; // job abilities, dances, rune fencer
        default: return;
        }
        for (uint32_t t = 0; t < p.targetsDecoded; ++t)
        {
            const action::Target& tg = p.targets[t];
            for (uint32_t a = 0; a < tg.count; ++a)
            {
                const action::Action& ac = p.ActionOf(tg, a);
                if (IsDamage(ac.message))
                    Add(ownerId, name, cat, ac.param, pet);
                if (ac.hasAdd && IsDamage(ac.addMessage)) // additional effect; spikes (damage to the attacker) are not counted
                    Add(ownerId, name, 5, ac.addParam, pet);
            }
        }
    }

    auto DpsModule::BuildReport(void) const -> std::string
    {
        std::vector<const Stat*> rows;
        uint64_t total = 0;
        for (const auto& [id, s] : stats_)
            rows.push_back(&s), total += s.total;
        std::sort(rows.begin(), rows.end(), [](const Stat* a, const Stat* b) { return a->total > b->total; });
        if (rows.empty())
            return {};
        const double span = startedAt_ > 0 ? std::max(1.0, lastHitAt_ - startedAt_) : 1.0;
        const int elapsed = static_cast<int>(span);
        char head[32]{};
        ::sprintf_s(head, "DMG %d:%02d", elapsed / 60, elapsed % 60);
        std::string line = head;
        for (size_t i = 0; i < rows.size() && i < 5; ++i)
        {
            const auto* s = rows[i];
            const std::string dmg = FormatDamage(s->total);
            const double share    = total > 0 ? 100.0 * static_cast<double>(s->total) / static_cast<double>(total) : 0.0;
            char b[128]{};
            if (reportDps_)
                ::sprintf_s(b, " | %s %s %.0f (%.0f%%)", s->name.c_str(), dmg.c_str(), static_cast<double>(s->total) / span, share);
            else
                ::sprintf_s(b, " | %s %s (%.0f%%)", s->name.c_str(), dmg.c_str(), share);
            line += b;
        }
        return line;
    }

    void DpsModule::Report(Context& ctx, const std::string& channel)
    {
        const std::string line = BuildReport();
        if (line.empty())
        {
            ctx.Print("DPS: no damage recorded yet.");
            return;
        }
        if (channel.empty() || channel == "echo")
            ctx.Print(line);
        else if (auto* chat = ctx.core->GetChatManager(); chat != nullptr)
            chat->QueueCommand(-1, ("/" + channel + " " + line).c_str());
    }

    void DpsModule::Clear(void)
    {
        stats_.clear();
        startedAt_ = lastHitAt_ = 0;
    }

    namespace
    {
        struct Channel
        {
            const char* id;
            const char* label;
        };
        constexpr Channel kChannels[] = {{"p", "Party"}, {"l", "Linkshell"}, {"l2", "Linkshell 2"}, {"s", "Say"}, {"echo", "Chat log only (you)"}};
        auto ChannelLabel(const std::string& id) -> const char*
        {
            for (const auto& c : kChannels)
                if (id == c.id)
                    return c.label;
            return "Party";
        }
    } // namespace

    void DpsModule::HeaderButtons(Context& ctx, host::Gui* gui, float right, float y, float h)
    {
        // Cream glyphs from the dock wiring (dps_{reset,report}_idle_*); hover adds a soft outline, a press dims them.
        const float scale = ctx.layout.screenH / 1080.0f;
        const int size    = h < 22.0f * scale ? 14 : 16;
        const float isz   = std::round(static_cast<float>(size) * std::max(0.75f, scale));
        const char* res   = scale > 1.25f ? "@2x" : "";
        const float gap = std::round(4.0f * scale), pad = 2.0f;
        const ImVec2 m  = gui->GetIO().MousePos;
        const float iy  = std::round(y + (h - isz) * 0.5f);
        struct Btn
        {
            const char* kind;
            float x;
        };
        const bool pop = ember::On();
        const Btn btn[] = {{"reset", right - isz - gap - isz}, {pop ? "popout" : "report", right - isz}};
        for (const auto& b : btn)
        {
            const bool hover = m.x >= b.x - pad && m.y >= iy - pad && m.x < b.x + isz + pad && m.y < iy + isz + pad;
            const bool down  = hover && gui->IsMouseDown(ImGuiMouseButton_Left);
            char file[128]{};
            const char* state = down ? "pressed" : hover ? "hover" : "idle";
            ::sprintf_s(file, "ember_dock\\textures\\dps\\dps_%s_%s_%d%s.png", b.kind, state, size, res);
            IDirect3DTexture8* tex = ctx.textures->File(ctx.resourceDir + file);
            if (tex == nullptr)
            {
                ::sprintf_s(file, "ember_dock\\icons\\dps_%s_idle_%d%s.png", b.kind, size, res);
                tex = ctx.textures->File(ctx.resourceDir + file);
            }
            if (hover)
                ember::RoundRect(gui, ImVec2(b.x - pad, iy - pad), ImVec2(isz + 2 * pad, isz + 2 * pad), ember::Hex(0xffb06726), ember::Hex(0xe8c27acc), 6.0f, 1.0f);
            if (tex != nullptr)
                ui::ImageAt(gui, tex, ImVec2(b.x, iy), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, 1.0f);
            if (!hover)
                continue;
            if (std::string_view(b.kind) == "reset")
            {
                ember::rail::Tip(gui, "Reset meter (Shift-click: no confirm)");
                if (gui->IsMouseClicked(ImGuiMouseButton_Left))
                {
                    if (gui->GetIO().KeyShift)
                        Clear();
                    else
                        gui->OpenPopup("##fpui_dps_clear");
                }
            }
            else if (std::string_view(b.kind) == "popout")
            {
                ember::rail::Tip(gui, "Pop out meter");
                if (gui->IsMouseClicked(ImGuiMouseButton_Left))
                {
                    ember::rail::Get().Toggle("dps");
                    popout_  = ember::rail::Get().IsOpen("dps");
                    popChip_ = false;
                }
            }
            else
            {
                ember::rail::Tip(gui, "Report to %s (right-click: choose channel)", ChannelLabel(reportCh_));
                if (gui->IsMouseClicked(ImGuiMouseButton_Left))
                {
                    const double now = Now();
                    if (now - lastReport_ >= 3.0) // one report every 3 s, so a double click doesn't spam the channel
                    {
                        lastReport_ = now;
                        Report(ctx, reportCh_);
                    }
                }
                else if (gui->IsMouseClicked(ImGuiMouseButton_Right))
                    gui->OpenPopup("##fpui_dps_channel");
            }
        }
        if (gui->BeginPopup("##fpui_dps_clear"))
        {
            gui->TextUnformatted("Clear DPS data?");
            if (gui->Button("Clear"))
            {
                Clear();
                gui->CloseCurrentPopup();
            }
            gui->SameLine();
            if (gui->Button("Cancel"))
                gui->CloseCurrentPopup();
            gui->EndPopup();
        }
        if (gui->BeginPopup("##fpui_dps_channel"))
        {
            gui->TextDisabled("Report to");
            for (const auto& c : kChannels)
                if (gui->Selectable(c.label, reportCh_ == c.id))
                {
                    reportCh_ = c.id;
                    ctx.MarkDirty();
                }
            gui->EndPopup();
        }
    }

    void DpsModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_)
            return;
        const double now = Now();
        std::vector<Stat> rows;
        if (now < testUntil_)
        {
            const char* me = ctx.core->GetMemoryManager()->GetParty()->GetMemberName(0);
            rows = {{me != nullptr ? me : "You", 48210, {30110, 0, 14200, 0, 1900, 2000}, 410, 0},
                {"Kelz", 61880, {42000, 0, 18000, 0, 880, 1000}, 400, 0},
                {"Aeris", 39500, {0, 0, 0, 39500, 0, 0}, 380, 0},
                {"Tarru", 22140, {15100, 3040, 4000, 0, 0, 0}, 395, 0}};
        }
        else
            for (const auto& [id, s] : stats_)
                rows.push_back(s);
        if (rows.empty() && hideEmpty_ && !docked_)
            return; // docked, the box stays as part of the mask
        std::sort(rows.begin(), rows.end(), [](const Stat& a, const Stat& b) { return a.total > b.total; });
        uint64_t total = 0, top = 1;
        for (const auto& s : rows)
            total += s.total, top = std::max<uint64_t>(top, s.total);
        const double elapsed = startedAt_ > 0 ? std::max(0.0, lastHitAt_ - startedAt_) : 0.0;
        const bool live      = now < testUntil_ || (lastHitAt_ > 0 && now - lastHitAt_ < 8.0);
        const bool ended     = !live && lastHitAt_ > 0 && now - lastHitAt_ < 30.0;

        if (user_.x < 0)
            user_ = Rect{18.0f, ctx.layout.screenH * 0.42f, 280.0f, 60.0f};
        auto p = mod::BeginPanel(ctx, gui, "##fpui_dps", nullptr, docked_, ctx.layout.dps, user_, locked_, 0.85f, docked_,
            docked_ ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_AlwaysAutoResize);
        if (p.open && ember::On() && docked_)
        {
            const auto& t  = ember::T();
            const ImVec2 o = gui->GetWindowPos();
            const float w  = ctx.layout.dps.w;
            const float ih = ctx.layout.dps.h;
            const double span = std::max(1.0, elapsed);
            const bool showRows = !rows.empty() && (live || ended || now < testUntil_);
            // Five or six members: the timer and the party total share the header, so the rows fit.
            const bool tight = showRows && rows.size() > 4;
            const float rowH = t.S(tight ? 14.4f : 19.0f);
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Header, std::max(10.0f, 11.5f * t.scale));
                ember::Text(gui, ImVec2(o.x + t.S(1), o.y), ember::Hex(0xe8c27ab8), "DMG");
            }
            if (tight)
            {
                char clk[16]{}, num[24]{};
                ::sprintf_s(clk, "%d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
                if (dockDamage_)
                    ::sprintf_s(num, "%s", FormatDamage(total).c_str());
                else
                    ::sprintf_s(num, "%.0f", static_cast<double>(total) / span);
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
                const float clkW = gui->CalcTextSize(clk).x;
                const float numW = gui->CalcTextSize(num).x;
                const float ph   = t.S(16);
                const float px0  = o.x + t.S(38);
                const float pw   = t.S(16) + clkW + t.S(6) + numW + t.S(8);
                ember::RoundRect(gui, ImVec2(px0, o.y), ImVec2(pw, ph), t.track, live ? t.ember : t.edgeDim, ph * 0.5f, 1.0f);
                ember::RoundRect(gui, ImVec2(px0 + t.S(6), o.y + ph * 0.5f - t.S(2)), ImVec2(t.S(4), t.S(4)), live ? ember::Hex(0xffb067ff) : t.dim,
                    Rgba{0, 0, 0, 0}, t.S(2), 0);
                const float ty = o.y + (ph - gui->GetTextLineHeight()) * 0.5f;
                ember::Text(gui, ImVec2(px0 + t.S(14), ty), t.ivory, clk);
                ember::Text(gui, ImVec2(px0 + t.S(14) + clkW + t.S(6), ty), t.amber, num);
            }
            // The kill count, small, right-aligned just left of the reset / pop-out buttons (two icons and a gap).
            if (killsOn_)
            {
                char kl[32]{};
                ::sprintf_s(kl, kills_.Count() == 1 ? "%u kill" : "%u kills", kills_.Count());
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
                const float kw    = gui->CalcTextSize(kl).x;
                const float right = o.x + w - t.S(46);
                const float left  = o.x + t.S(tight ? 150.0f : 38.0f); // past "DMG" (and the tight header's pill)
                if (right - kw >= left)
                    ember::Text(gui, ImVec2(right - kw, o.y + (t.S(18) - gui->GetTextLineHeight()) * 0.5f), t.muted, kl);
            }
            HeaderButtons(ctx, gui, o.x + w, o.y, t.S(18));
            const char* me = nullptr;
            if (auto* mm = ctx.core->GetMemoryManager(); mm != nullptr && mm->GetParty() != nullptr)
                me = mm->GetParty()->GetMemberName(0);
            float y = o.y + t.S(22);
            if (!tight)
            {
                char clk[16]{};
                if (!showRows)
                    ::sprintf_s(clk, "--:--");
                else
                    ::sprintf_s(clk, "%d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
                const float pw = t.S(58), ph = t.S(16);
                ember::Track(ctx, gui, ImVec2(o.x + t.S(1), y), ImVec2(pw, ph));
                ember::RoundRect(gui, ImVec2(o.x + t.S(4), y + ph * 0.5f - t.S(2.5f)), ImVec2(t.S(5), t.S(5)), live ? ember::Hex(0xffb067ff) : t.dim, Rgba{0, 0, 0, 0}, t.S(2.5f), 0);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
                    ember::Text(gui, ImVec2(o.x + t.S(12), y + (ph - gui->GetTextLineHeight()) * 0.5f), t.ivory, clk);
                }
                char hero[24]{};
                if (!showRows)
                    ::sprintf_s(hero, "--");
                else if (dockDamage_)
                    ::sprintf_s(hero, "%s", FormatDamage(total).c_str());
                else
                    ::sprintf_s(hero, "%.0f", static_cast<double>(total) / span);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberBold, std::max(12.0f, 16.0f * t.scale));
                    ember::TextRight(gui, o.x + w - t.S(22), y - t.S(2), t.amber, hero);
                }
                if (showRows)
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyRegular, std::max(8.0f, 9.5f * t.scale));
                    ember::TextRight(gui, o.x + w - t.S(2), y + t.S(4), t.dim, dockDamage_ ? "dmg" : "dps");
                }
                y += t.S(24);
            }
            const int maxRows = std::max(1, static_cast<int>((ih - (y - o.y) - ctx.layout.inventory.h - t.S(4)) / rowH));
            if (!showRows)
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.5f * t.scale));
                ember::Text(gui, ImVec2(o.x, o.y + t.S(71)), t.muted, "No damage yet");
                ember::style::ScopedFont sub(gui, ember::style::EmberFont::BodyRegular, std::max(8.0f, 9.5f * t.scale));
                ember::Text(gui, ImVec2(o.x, o.y + t.S(86)), t.dim, "Attack something to start the meter");
            }
            for (size_t i = 0; showRows && i < rows.size() && static_cast<int>(i) < std::min(maxRows, 6); ++i, y += rowH)
            {
                const auto& s   = rows[i];
                const bool self = me != nullptr && s.name == me;
                const uint8_t job = JobOf(ctx, s.name);
                const Rgba role   = RoleColor(job);
                const double dps  = static_cast<double>(s.total) / span;
                if (self)
                    ember::RoundRect(gui, ImVec2(o.x, y), ImVec2(w, rowH - t.S(1)), ember::Hex(0xd9773a2b), ember::Hex(0xd9773a6e), t.S(6), 1.0f);
                ember::RoundRect(gui, ImVec2(o.x + t.S(2), y + t.S(2)), ImVec2(t.S(2), rowH - t.S(6)), role, Rgba{0, 0, 0, 0}, 1.0f, 0);
                char jobt[8]{};
                ::sprintf_s(jobt, "%s", job < sizeof(kJobs) / sizeof(kJobs[0]) ? kJobs[job] : "");
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(8.0f, 8.5f * t.scale));
                    ember::Text(gui, ImVec2(o.x + t.S(8), y), role, jobt);
                }
                {
                    ember::style::ScopedFont font(gui, self ? ember::style::EmberFont::BodyBold : ember::style::EmberFont::Body, std::max(9.0f, 11.0f * t.scale));
                    ember::Text(gui, ImVec2(o.x + t.S(32), y), self ? ember::Hex(0xffb067ff) : t.ivory, s.name.c_str());
                }
                char amt[24]{}, share[16]{}, rateTxt[24]{};
                if (dockDamage_)
                    ::sprintf_s(amt, "%s", FormatDamage(s.total).c_str());
                else
                    ::sprintf_s(amt, "%.0f", dps);
                ::sprintf_s(share, "%.0f%%", total > 0 ? 100.0 * static_cast<double>(s.total) / static_cast<double>(total) : 0.0);
                ::sprintf_s(rateTxt, "%.0f dps", dps);
                float shareW = 0.0f;
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(8.0f, 9.5f * t.scale));
                    shareW = gui->CalcTextSize(share).x;
                    ember::TextRight(gui, o.x + w - t.S(2), y, t.muted, share);
                }
                {
                    ember::style::ScopedFont font(gui, self ? ember::style::EmberFont::NumberBold : ember::style::EmberFont::Number, std::max(9.0f, 11.0f * t.scale));
                    ember::TextRight(gui, o.x + w - t.S(8) - shareW, y, t.ivory, amt);
                }
                // Bar length is this member's damage against the top member. dock_metric does not change it.
                if (top > 0)
                    ember::Bar(ctx, gui, ImVec2(o.x + t.S(8), y + rowH - t.S(5)), ImVec2((w - t.S(12)) * static_cast<float>(s.total) / static_cast<float>(top), t.S(3)), 1.0f,
                        self ? t.ember : role, ember::TrackKind::Faint, self ? 1.0f : 0.85f);
                const ImVec2 mpos = gui->GetIO().MousePos;
                if (mpos.x >= o.x && mpos.y >= y && mpos.x < o.x + w && mpos.y < y + rowH)
                {
                    // Damage and share, then the rate. This tip is the only DPS on the dock.
                    std::string tip = s.name + "\n" + FormatDamage(s.total) + "  ·  " + share + "\n";
                    if (s.pet > 0)
                        tip += "Pet: " + FormatDamage(s.pet) + "\n";
                    for (int k = 0; k < kCats; ++k)
                        if (s.cats[k] > 0)
                        {
                            char bb[64]{};
                            ::sprintf_s(bb, "%s: %s (%.0f%%)\n", kCatNames[k], FormatDamage(s.cats[k]).c_str(), 100.0 * s.cats[k] / std::max<uint64_t>(1, s.total));
                            tip += bb;
                        }
                    tip += rateTxt;
                    ember::rail::Tip(gui, "%s", tip.c_str());
                    if (gui->IsMouseClicked(ImGuiMouseButton_Left))
                    {
                        ember::rail::Get().Open("dps");
                        popout_  = true;
                        popTab_  = 1;
                        popChip_ = false;
                    }
                }
            }
            gui->SetCursorScreenPos(o);
            gui->Dummy(ImVec2(0, 0));
        }
        else if (p.open)
        {
            const float lineH = gui->GetTextLineHeight();
            float w = 260.0f;
            for (const auto& s : rows)
                w = std::max(w, gui->CalcTextSize(s.name.c_str()).x + 16.0f + gui->CalcTextSize("000.0k  100%  0000/s").x);
            if (docked_)
                w = gui->GetContentRegionAvail().x; // fill the docked box
            // Header: DPS ..... total  elapsed
            gui->TextColored(ToVec4(art::gold_hi), "DPS");
            if (paused_)
            {
                gui->SameLine();
                gui->TextColored(ToVec4(art::ember), "(paused)");
            }
            char head[48]{};
            ::sprintf_s(head, "%s  %d:%02d", Short(static_cast<double>(total)).c_str(), static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
            gui->SameLine(w - gui->CalcTextSize(head).x);
            gui->TextColored(ToVec4(Rgba{art::amber.r, art::amber.g, art::amber.b, 0.8f}), "%s", head);
            HeaderButtons(ctx, gui, gui->GetItemRectMin().x - 8.0f, gui->GetItemRectMin().y - 2.0f, lineH + 4.0f);
            if (rows.empty())
                gui->TextDisabled("No damage yet.");
            for (const auto& s : rows)
            {
                const ImVec2 top0 = gui->GetCursorScreenPos();
                const double dps  = s.total / std::max(1.0, s.active);
                gui->TextColored(ToVec4(Rgba{0.96f, 0.95f, 0.9f, 1}), "%s", s.name.c_str());
                char right[64]{};
                ::sprintf_s(right, "%s  %.0f%%  %.0f/s", Short(static_cast<double>(s.total)).c_str(), total > 0 ? 100.0 * s.total / total : 0.0, dps);
                gui->SameLine(w - gui->CalcTextSize(right).x);
                gui->TextColored(ToVec4(art::gold_hi), "%s", right);
                const ImVec2 bp = gui->GetCursorScreenPos();
                mod::DrawBar(ctx, gui, bp, ImVec2(w, mod::kStripBarH), static_cast<float>(s.total) / static_cast<float>(top), art::ember, 1.0f, true);
                gui->Dummy(ImVec2(w, mod::kStripBarH + 4));
                // Breakdown on hover.
                const ImVec2 m = gui->GetIO().MousePos;
                if (m.x >= top0.x && m.y >= top0.y && m.x < top0.x + w && m.y < top0.y + lineH + mod::kStripBarH + 4)
                {
                    std::string tip = s.name + "\n";
                    if (s.pet > 0)
                        tip += "Pet: " + Short(static_cast<double>(s.pet)) + "\n";
                    for (int c = 0; c < kCats; ++c)
                        if (s.cats[c] > 0)
                        {
                            char b[64]{};
                            ::sprintf_s(b, "%s: %s (%.0f%%)\n", kCatNames[c], Short(static_cast<double>(s.cats[c])).c_str(), 100.0 * s.cats[c] / std::max<uint64_t>(1, s.total));
                            tip += b;
                        }
                    ember::rail::Tip(gui, "%s", tip.c_str());
                }
            }
            gui->Dummy(ImVec2(w, 0));
        }
        mod::EndPanel(p, &user_, docked_, ctx, "dps");
        if (ember::On() && (ember::rail::Get().IsOpen("dps") || ember::rail::Get().Openness("dps") > 0.0f))
            RenderPopout(ctx, gui, rows, total, elapsed, live, ended);
    }

    void DpsModule::Frame(Context& ctx)
    {
        (void)ctx;
        auto& rail = ember::rail::Get();
        const bool slot = show_ && ember::On();
        rail.SetShown("dps", slot);
        rail.SetWidth("dps", 456.0f);
        if (!slot && rail.IsOpen("dps"))
            rail.Close("dps");
        const double now = Now();
        const bool live  = now < testUntil_ || (lastHitAt_ > 0 && now - lastHitAt_ < 8.0);
        if (live && !dpsLive_)
            rail.Attention("dps");
        dpsLive_ = live;
        rail.SetBadge("dps", live ? ember::rail::Badge{ember::rail::BadgeKind::Dot, 0} : ember::rail::Badge{});
        const bool railOpen = rail.IsOpen("dps");
        if (popout_ != railOpen)
        {
            popout_  = railOpen;
            popChip_ = false;
        }
    }

    void DpsModule::RenderPopout(Context& ctx, host::Gui* gui, const std::vector<Stat>& rows, uint64_t total, double elapsed, bool live, bool ended)
    {
        const auto& t = ember::T();
        auto S        = [&](float v) { return std::floor(v * t.scale + 0.5f); };
        ember::rail::Get().SetWidth("dps", 456.0f);
        const ember::rail::PanelSlide slide = ember::rail::SlideOf("dps", S(640));
        if (!slide.visible)
            return;
        const float W = slide.w;
        const float H = slide.h;
        const ImVec2 origin(slide.x, slide.y);
        gui->SetNextWindowPos(ImVec2(slide.winX, slide.winY), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(std::max(1.0f, slide.winW), std::max(1.0f, slide.winH)), ImGuiCond_Always);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove;
        if (slide.e < 1.0f)
            flags |= ImGuiWindowFlags_NoInputs;
        if (!gui->Begin("##fpui_dps_pop", nullptr, flags))
        {
            gui->End();
            gui->PopStyleVar();
            return;
        }
        ember::RoundRect(gui, origin, ImVec2(W, H), t.glass, t.edge, S(10), 1.0f);
        const float pad = S(12);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Header, std::max(12.0f, 15.5f * t.scale));
            ember::Text(gui, ImVec2(origin.x + S(14), origin.y + S(10)), ember::Hex(0xe8c27ab8), "DPS METER");
        }
        char pill[40]{};
        if (rows.empty())
            ::sprintf_s(pill, "Idle");
        else if (live)
            ::sprintf_s(pill, "In combat  %d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
        else if (ended)
            ::sprintf_s(pill, "Ended  %d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
        else
            ::sprintf_s(pill, "Idle");
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.0f * t.scale));
            const float pw = gui->CalcTextSize(pill).x + S(16);
            ember::RoundRect(gui, ImVec2(origin.x + S(150), origin.y + S(10)), ImVec2(pw, S(20)), live ? ember::Hex(0xd9773ab0) : t.track, live ? t.ember : t.edgeDim, S(10), 1.0f);
            ember::Text(gui, ImVec2(origin.x + S(158), origin.y + S(12)), t.ivory, pill);
        }
        auto Corner = [&](const char* id, const char* word, float bx) -> bool {
            ember::RoundRect(gui, ImVec2(bx, origin.y + S(9)), ImVec2(S(22), S(22)), t.track, t.edgeDim, S(6), 1.0f);
            ember::TextCenter(gui, bx + S(11), origin.y + S(12), t.amber, word);
            gui->SetCursorScreenPos(ImVec2(bx, origin.y + S(9)));
            return gui->InvisibleButton(id, ImVec2(S(22), S(22)));
        };
        if (Corner("##dpsclose", "x", origin.x + W - S(34)))
        {
            ember::rail::Get().Close("dps");
            popout_  = false;
            popChip_ = false;
        }
        if (Corner("##dpsmin", "-", origin.x + W - S(62)))
        {
            ember::rail::Get().Close("dps");
            popout_  = false;
            popChip_ = false;
        }
        float y = origin.y + S(48);
        const char* tabs[] = {"Overview", "Damage", "Healing", "Taken", "Chains", "Log"};
        float tx            = origin.x + pad;
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 11.5f * t.scale));
            for (int i = 0; i < 6; ++i)
            {
                const float tw = gui->CalcTextSize(tabs[i]).x + S(16);
                const bool on  = popTab_ == i;
                ember::RoundRect(gui, ImVec2(tx, y), ImVec2(tw, S(24)), on ? ember::Hex(0xcf733e66) : t.track, on ? t.amber : t.edgeDim, S(8), 1.0f);
                ember::TextCenter(gui, tx + tw * 0.5f, y + (S(24) - gui->GetTextLineHeight()) * 0.5f, on ? t.ivory : t.muted, tabs[i]);
                gui->SetCursorScreenPos(ImVec2(tx, y));
                gui->PushID(i);
                if (gui->InvisibleButton("##dpstab", ImVec2(tw, S(24))) && !on)
                {
                    popTab_ = i;
                    char tab[16]{};
                    ::sprintf_s(tab, "%.3f", static_cast<float>(popTab_));
                    ember::rail::WriteKey(ctx.core, ctx.alias.c_str(), "dps", "popTab", tab);
                }
                gui->PopID();
                tx += tw + S(4);
            }
        }
        y += S(32);
        const double span = std::max(1.0, elapsed);
        const char* me    = nullptr;
        if (auto* mm = ctx.core->GetMemoryManager(); mm != nullptr && mm->GetParty() != nullptr)
            me = mm->GetParty()->GetMemberName(0);
        int youRank = 0;
        double youDps = 0.0;
        if (me != nullptr)
        {
            int place = 1;
            for (const auto& who : rows)
            {
                if (who.name == me)
                {
                    youRank = place;
                    youDps  = static_cast<double>(who.total) / span;
                    break;
                }
                ++place;
            }
        }
        std::string preview = BuildReport();
        float previewH      = S(14);
        {
            ember::style::ScopedFont measure(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
            const float wrapW = std::max(S(40.0f), W - pad * 2.0f - S(16));
            const char* shown = preview.empty() ? "No damage recorded yet." : preview.c_str();
            previewH = std::max(previewH, gui->CalcTextSize(shown, nullptr, false, wrapW).y + S(2));
        }
        const float reportH = S(118) + previewH;
        const float killsH  = S(40); // the Kills row, above the report (with the counter off: just its switch)
        auto DrawTiles = [&](const char* cap0, const char* cap1, const char* cap2, const char* v0, const char* v1, const char* v2, bool hotFirst) {
            const char* caps[] = {cap0, cap1, cap2};
            const char* vals[] = {v0, v1, v2};
            const float tileW  = std::floor((W - pad * 2 - S(12)) / 3.0f);
            for (int i = 0; i < 3; ++i)
            {
                const float x = origin.x + pad + static_cast<float>(i) * (tileW + S(6));
                ember::RoundRect(gui, ImVec2(x, y), ImVec2(tileW, S(48)), t.glassDeep, ember::Hex(0xe8c27a59), S(8), 1.0f);
                {
                    ember::style::ScopedFont num(gui, ember::style::EmberFont::NumberBold, std::max(12.0f, 16.0f * t.scale));
                    ember::Text(gui, ImVec2(x + S(8), y + S(4)), i == 0 && hotFirst ? ember::Hex(0xffb067ff) : t.ivory, vals[i]);
                }
                {
                    ember::style::ScopedFont cap(gui, ember::style::EmberFont::BodyRegular, std::max(9.0f, 11.0f * t.scale));
                    ember::Text(gui, ImVec2(x + S(8), y + S(26)), t.muted, caps[i]);
                }
            }
            y += S(56);
        };
        if (popTab_ == 0)
        {
            char tile0[24]{}, tile1[24]{}, tile2[24]{}, cap2[32]{};
            if (rows.empty())
            {
                ::sprintf_s(tile0, "--");
                ::sprintf_s(tile1, "0:00");
                ::sprintf_s(tile2, "--");
                ::sprintf_s(cap2, "Your DPS");
            }
            else
            {
                ::sprintf_s(tile0, "%s", FormatDamage(total).c_str());
                ::sprintf_s(tile1, "%d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
                if (youRank > 0)
                {
                    ::sprintf_s(tile2, "%.0f", youDps);
                    ::sprintf_s(cap2, "DPS · #%d", youRank);
                }
                else
                {
                    ::sprintf_s(tile2, "%.0f", static_cast<double>(total) / span);
                    ::sprintf_s(cap2, "DPS");
                }
            }
            DrawTiles("Party damage", "Duration", cap2, tile0, tile1, tile2, true);
            if (rows.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * t.scale));
                ember::Text(gui, ImVec2(origin.x + pad, y), t.muted, "No damage recorded yet");
                y += S(24);
            }
            uint64_t topRow = 1;
            for (const auto& srow : rows)
                topRow = std::max(topRow, srow.total);
            int rank = 1;
            const float rh = S(52);
            const float listTop = y;
            const float listBot = origin.y + H - reportH - killsH - S(8);
            const float stride  = rh + S(4);
            const float content = stride * static_cast<float>(rows.size());
            const float viewH   = std::max(0.0f, listBot - listTop);
            const float maxScroll = std::max(0.0f, content - viewH);
            if (popScroll_ < 0.0f)
                popScroll_ = 0.0f;
            if (popScroll_ > maxScroll)
                popScroll_ = maxScroll;
            const ImVec2 mouse = gui->GetIO().MousePos;
            const bool overList = maxScroll > 0.0f && mouse.x >= origin.x && mouse.x < origin.x + W && mouse.y >= listTop && mouse.y < listBot;
            if (overList && gui->GetIO().MouseWheel != 0.0f)
            {
                popScroll_ -= gui->GetIO().MouseWheel * stride;
                if (popScroll_ < 0.0f)
                    popScroll_ = 0.0f;
                if (popScroll_ > maxScroll)
                    popScroll_ = maxScroll;
                gui->SetNextFrameWantCaptureMouse(true);
            }
            if (viewH > 1.0f)
                gui->PushClipRect(ImVec2(origin.x, listTop), ImVec2(origin.x + W, listBot), true);
            for (const auto& srow : rows)
            {
                const float rowY = listTop + static_cast<float>(rank - 1) * stride - popScroll_;
                if (rowY + rh <= listTop || rowY >= listBot)
                {
                    ++rank;
                    continue;
                }
                const bool self   = me != nullptr && srow.name == me;
                const uint8_t job = JobOf(ctx, srow.name);
                const Rgba role   = RoleColor(job);
                ember::RoundRect(gui, ImVec2(origin.x + pad, rowY), ImVec2(W - pad * 2, rh), self ? ember::Hex(0xd9773a2b) : t.glassDeep, self ? t.ember : t.edgeDim, S(8), 1.0f);
                char jobt[8]{}, tot[24]{}, share[16]{}, rateTxt[24]{}, rk[8]{};
                ::sprintf_s(jobt, "%s", job < sizeof(kJobs) / sizeof(kJobs[0]) ? kJobs[job] : "");
                ::sprintf_s(tot, "%s", FormatDamage(srow.total).c_str());
                ::sprintf_s(share, "%.0f%%", total > 0 ? 100.0 * static_cast<double>(srow.total) / static_cast<double>(total) : 0.0);
                ::sprintf_s(rateTxt, "%.0f dps", static_cast<double>(srow.total) / span);
                ::sprintf_s(rk, "#%d", rank);
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberBold, std::max(10.0f, 11.5f * t.scale));
                    ember::Text(gui, ImVec2(origin.x + pad + S(8), rowY + S(8)), role, jobt);
                }
                {
                    ember::style::ScopedFont font(gui, self ? ember::style::EmberFont::BodyBold : ember::style::EmberFont::Body, std::max(11.0f, 13.0f * t.scale));
                    ember::Text(gui, ImVec2(origin.x + pad + S(48), rowY + S(2)), self ? ember::Hex(0xffb067ff) : t.ivory, srow.name.c_str());
                }
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
                    ember::Text(gui, ImVec2(origin.x + pad + S(48), rowY + S(16)), t.dim, rk);
                    ember::TextRight(gui, origin.x + W - pad - S(8), rowY + S(20), t.muted, share);
                    ember::TextRight(gui, origin.x + W - pad - S(8), rowY + S(34), t.ivory, rateTxt);
                }
                {
                    ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberBold, std::max(12.0f, 16.0f * t.scale));
                    ember::TextRight(gui, origin.x + W - pad - S(8), rowY + S(1), self ? ember::Hex(0xffb067ff) : t.ivory, tot);
                }
                const float barLeft = origin.x + pad + S(48);
                const float barMax  = std::max(S(8), origin.x + W - pad - S(56) - barLeft);
                ember::Bar(ctx, gui, ImVec2(barLeft, rowY + S(26)), ImVec2(barMax, S(4)), static_cast<float>(srow.total) / static_cast<float>(topRow), self ? t.ember : role,
                    ember::TrackKind::Faint, self ? 1.0f : 0.85f);
                ++rank;
            }
            if (viewH > 1.0f)
                gui->PopClipRect();
            if (maxScroll > 0.0f && viewH > S(8))
            {
                const float th     = std::max(S(18.0f), viewH * viewH / content);
                const float travel = std::max(1.0f, viewH - th);
                const float tp     = (popScroll_ / maxScroll) * travel;
                ember::RoundRect(gui, ImVec2(origin.x + W - S(7), listTop + tp), ImVec2(S(3), th), t.edge, Rgba{0, 0, 0, 0}, S(1.5f), 0.0f);
            }
            y = listBot - S(8);
        }
        else if (popTab_ == 1)
        {
            char a[24]{}, b[24]{}, c[24]{};
            ::sprintf_s(a, "%.0f", rows.empty() ? 0.0 : static_cast<double>(total) / span);
            ::sprintf_s(b, "%d:%02d", static_cast<int>(elapsed) / 60, static_cast<int>(elapsed) % 60);
            ::sprintf_s(c, "%s", Short(static_cast<double>(total)).c_str());
            DrawTiles("Total", "DPS", "Top share", c, a, c, false);
            uint64_t cats[kCats]{};
            for (const auto& srow : rows)
                for (int cat = 0; cat < kCats; ++cat)
                    cats[cat] += srow.cats[cat];
            for (int cat = 0; cat < kCats; ++cat)
            {
                char line[64]{};
                ::sprintf_s(line, "%s   %s   %.0f%%", kCatNames[cat], Short(static_cast<double>(cats[cat])).c_str(), total > 0 ? 100.0 * cats[cat] / total : 0.0);
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * t.scale));
                ember::Text(gui, ImVec2(origin.x + pad, y), cats[cat] > 0 ? t.ivory : t.dim, line);
                y += S(18);
                if (total > 0 && cats[cat] > 0)
                    ember::Bar(ctx, gui, ImVec2(origin.x + pad, y), ImVec2((W - pad * 2) * static_cast<float>(cats[cat]) / static_cast<float>(total), S(6)), 1.0f, t.ember, ember::TrackKind::Faint, 1.0f);
                y += S(12);
            }
        }
        else
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(10.0f, 12.0f * t.scale));
            const char* note = "This meter records damage dealt. Healing, damage taken, and skillchains are not gathered yet.";
            if (popTab_ == 5)
                note = "The fight log is not gathered yet. Copy and Export use the damage report.";
            ember::Text(gui, ImVec2(origin.x + pad, y), t.muted, note);
            y += S(36);
        }
        y = std::max(y + S(8), origin.y + H - reportH - killsH - S(8));
        RenderKills(ctx, gui, origin.x + pad, y, W - pad * 2, killsH - S(6));
        y += killsH;
        ember::RoundRect(gui, ImVec2(origin.x + pad, y), ImVec2(W - pad * 2, reportH), t.glassDeep, ember::Hex(0xe8c27a6b), S(8), 1.0f);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Section, std::max(9.0f, 11.0f * t.scale));
            ember::Text(gui, ImVec2(origin.x + pad + S(8), y + S(6)), t.amber, "REPORT");
        }
        const char* ids[] = {"p", "l", "l2", "s", "echo"};
        const char* names[] = {"Party", "Linkshell", "Linkshell 2", "Say", "Echo"};
        float cx = origin.x + pad + S(8);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(9.0f, 11.0f * t.scale));
            for (int i = 0; i < 5; ++i)
            {
                const float tw = gui->CalcTextSize(names[i]).x + S(12);
                const bool on  = reportCh_ == ids[i];
                ember::RoundRect(gui, ImVec2(cx, y + S(24)), ImVec2(tw, S(20)), on ? ember::Hex(0xcf733e66) : t.track, on ? t.amber : t.edgeDim, S(10), 1.0f);
                ember::TextCenter(gui, cx + tw * 0.5f, y + S(26), on ? t.ivory : t.muted, names[i]);
                gui->SetCursorScreenPos(ImVec2(cx, y + S(24)));
                gui->PushID(20 + i);
                if (gui->InvisibleButton("##dpsch", ImVec2(tw, S(20))))
                    reportCh_ = ids[i], ctx.MarkDirty();
                gui->PopID();
                cx += tw + S(4);
            }
        }
        const float formatY  = y + S(50);
        const float previewY = y + S(76);
        const float actY     = previewY + previewH + S(8);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(9.0f, 11.0f * t.scale));
            ember::Text(gui, ImVec2(origin.x + pad + S(8), formatY), t.muted, "One line · name, damage, share");
            const char* st  = reportDps_ ? "ON" : "OFF";
            const float sw  = gui->CalcTextSize(st).x + S(16);
            const float bh  = S(18);
            const float bx  = origin.x + W - pad - S(8) - sw;
            const char* lab = "Include DPS";
            const float lw  = gui->CalcTextSize(lab).x;
            ember::Text(gui, ImVec2(bx - S(8) - lw, formatY), t.ivory, lab);
            ember::RoundRect(gui, ImVec2(bx, formatY - S(1)), ImVec2(sw, bh), reportDps_ ? ember::Hex(0xcf733e66) : t.track, reportDps_ ? t.amber : t.edgeDim, bh * 0.5f, 1.0f);
            ember::TextCenter(gui, bx + sw * 0.5f, formatY, reportDps_ ? t.ivory : t.muted, st);
            gui->SetCursorScreenPos(ImVec2(bx - S(8) - lw, formatY - S(1)));
            if (gui->InvisibleButton("##dpsinc", ImVec2(lw + S(8) + sw, bh)))
            {
                reportDps_ = !reportDps_;
                preview    = BuildReport();
                ctx.MarkDirty();
            }
        }
        {
            const char* shown = preview.empty() ? "No damage recorded yet." : preview.c_str();
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(9.0f, 10.5f * t.scale));
            gui->PushTextWrapPos(W - pad - S(8));
            gui->SetCursorScreenPos(ImVec2(origin.x + pad + S(8), previewY));
            gui->PushStyleColor(ImGuiCol_Text, ToVec4(preview.empty() ? t.dim : t.ivory));
            gui->TextWrapped("%s", shown);
            gui->PopStyleColor();
            gui->PopTextWrapPos();
        }
        auto Act = [&](const char* id, const char* word, float bx, bool primary) -> bool {
            const ImVec2 bp(bx, actY);
            ember::RoundRect(gui, bp, ImVec2(S(88), S(26)), primary ? ember::Hex(0xd9773acc) : t.track, primary ? t.amber : t.edgeDim, S(8), 1.0f);
            ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(10.0f, 11.0f * t.scale));
            ember::TextCenter(gui, bx + S(44), actY + S(4), t.ivory, word);
            gui->SetCursorScreenPos(bp);
            return gui->InvisibleButton(id, ImVec2(S(88), S(26)));
        };
        if (Act("##dpssend", "Send", origin.x + pad + S(8), true))
        {
            const double sendAt = Now();
            if (sendAt - lastReport_ >= 3.0)
            {
                lastReport_ = sendAt;
                Report(ctx, reportCh_);
            }
        }
        if (Act("##dpscopy", "Copy", origin.x + pad + S(104), false) && !preview.empty())
            gui->SetClipboardText(preview.c_str());
        if (Act("##dpsexport", "Export", origin.x + pad + S(200), false) && ctx.core != nullptr)
        {
            const std::string dir = std::string(ctx.core->GetInstallPath()) + "\\config\\farplaneui\\dps";
            ::CreateDirectoryA((std::string(ctx.core->GetInstallPath()) + "\\config\\farplaneui").c_str(), nullptr);
            ::CreateDirectoryA(dir.c_str(), nullptr);
            SYSTEMTIME st{};
            ::GetLocalTime(&st);
            char name[64]{};
            ::sprintf_s(name, "\\%04u-%02u-%02u_%02u%02u%02u.csv", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            FILE* f = nullptr;
            if (::fopen_s(&f, (dir + name).c_str(), "wb") == 0 && f != nullptr)
            {
                std::fputs("member,total,melee,ranged,weaponskill,magic,abilities,extra,pet\n", f);
                for (const auto& srow : rows)
                    std::fprintf(f, "%s,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n", srow.name.c_str(), static_cast<unsigned long long>(srow.total),
                        static_cast<unsigned long long>(srow.cats[0]), static_cast<unsigned long long>(srow.cats[1]), static_cast<unsigned long long>(srow.cats[2]),
                        static_cast<unsigned long long>(srow.cats[3]), static_cast<unsigned long long>(srow.cats[4]), static_cast<unsigned long long>(srow.cats[5]),
                        static_cast<unsigned long long>(srow.pet));
                std::fclose(f);
                ctx.Print(std::string("DPS: saved ") + dir + name);
            }
        }
        gui->SetCursorScreenPos(origin);
        gui->Dummy(ImVec2(0, 0));
        gui->End();
        gui->PopStyleVar();
    }

    // KILLS  [ 1234 ]                      Party kills  OFF
    // The number is a text field: type where to start from. Each defeat adds one.
    void DpsModule::RenderKills(Context& ctx, host::Gui* gui, float x, float y, float w, float h)
    {
        const auto& t = ember::T();
        auto S        = [&](float v) { return std::floor(v * t.scale + 0.5f); };
        ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, h), t.glassDeep, ember::Hex(0xe8c27a6b), S(8), 1.0f);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::Section, std::max(9.0f, 11.0f * t.scale));
            ember::Text(gui, ImVec2(x + S(8), y + (h - gui->GetTextLineHeight()) * 0.5f), t.amber, "KILLS");
        }
        // A "Label  ON/OFF" switch ending at right; returns whether it was clicked and leaves its left edge in left.
        ember::style::ScopedFont body(gui, ember::style::EmberFont::Body, std::max(9.0f, 11.0f * t.scale));
        const float bh = S(18);
        const float by = y + std::floor((h - bh) * 0.5f);
        const float ty = by + (bh - gui->GetTextLineHeight()) * 0.5f;
        auto pill = [&](const char* id, const char* lab, bool on, float right, float& left, const char* tip) -> bool {
            const char* st = on ? "ON" : "OFF";
            const float sw = gui->CalcTextSize(st).x + S(16);
            const float bx = right - sw;
            const float lw = gui->CalcTextSize(lab).x;
            left           = bx - S(8) - lw;
            ember::Text(gui, ImVec2(left, ty), t.ivory, lab);
            ember::RoundRect(gui, ImVec2(bx, by), ImVec2(sw, bh), on ? ember::Hex(0xcf733e66) : t.track, on ? t.amber : t.edgeDim, bh * 0.5f, 1.0f);
            ember::TextCenter(gui, bx + sw * 0.5f, ty, on ? t.ivory : t.muted, st);
            gui->SetCursorScreenPos(ImVec2(left, by));
            const bool hit = gui->InvisibleButton(id, ImVec2(lw + S(8) + sw, bh));
            if (gui->IsItemHovered())
                gui->SetTooltip("%s", tip);
            return hit;
        };
        float left = x + w - S(8);
        if (killsOn_ && pill("##dpskillsparty", "Party kills", killsParty_, left, left, "Off: only your kills (and your pet's). On: your party's kills count too."))
        {
            killsParty_ = !killsParty_;
            ctx.MarkDirty();
        }
        if (pill("##dpskillson", "Count", killsOn_, killsOn_ ? left - S(16) : left, left,
                 "Off: kills aren't counted and the count leaves the meter's header. Your count is kept for when you turn it back on."))
        {
            killsOn_ = !killsOn_;
            ctx.MarkDirty();
        }
        if (!killsOn_)
            return;
        // The field. While it is being typed in, it keeps what is typed; otherwise it shows the count.
        const float fieldX = x + S(64), fieldW = S(110), fieldH = S(24), fieldY = y + std::floor((h - fieldH) * 0.5f);
        ember::RoundRect(gui, ImVec2(fieldX, fieldY), ImVec2(fieldW, fieldH), t.track, t.edgeDim, S(6), 1.0f);
        {
            ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberBold, std::max(11.0f, 14.0f * t.scale));
            const float lineH = gui->GetTextLineHeight();
            gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(8), std::max(0.0f, (fieldH - lineH) * 0.5f)));
            gui->PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(1, 1, 1, 0.04f));
            gui->PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(1, 1, 1, 0.06f));
            gui->PushStyleColor(ImGuiCol_Text, ToVec4(ember::Hex(0xffb067ff)));
            gui->SetCursorScreenPos(ImVec2(fieldX, fieldY));
            gui->SetNextItemWidth(fieldW);
            if (!killEditing_)
                ::sprintf_s(killBuf_, "%u", kills_.Count());
            if (gui->InputText("##dpskills", killBuf_, sizeof(killBuf_), ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll))
            {
                kills_.Set(kills::Parse(killBuf_));
                ctx.MarkDirty();
            }
            killEditing_ = gui->IsItemActive();
            gui->PopStyleColor(4);
            gui->PopStyleVar();
        }
        if (gui->IsItemHovered())
            gui->SetTooltip("Type a number to start counting from. Each monster %s defeat adds one.", killsParty_ ? "you, your pet or your party" : "you or your pet");
    }

    void DpsModule::Load(host::Config* cfg, const char* alias)
    {
        show_      = cfg->GetBool(alias, "dps", "show", show_);
        docked_    = cfg->GetBool(alias, "dps", "docked", docked_);
        locked_    = cfg->GetBool(alias, "dps", "locked", locked_);
        hideEmpty_ = cfg->GetBool(alias, "dps", "hideEmpty", hideEmpty_);
        if (const char* ch = cfg->GetString(alias, "dps", "reportChannel"); ch != nullptr && ch[0] != 0)
            reportCh_ = ch;
        if (const char* metric = cfg->GetString(alias, "dps", "dock_metric"); metric != nullptr && metric[0] != 0)
            dockDamage_ = !IsDpsMetric(metric);
        reportDps_ = cfg->GetBool(alias, "dps", "report_include_dps", reportDps_);
        popout_ = cfg->GetBool(alias, "dps", "popout", popout_);
        popChip_ = false;
        popX_   = cfg->GetFloat(alias, "dps", "popX", popX_);
        popY_   = cfg->GetFloat(alias, "dps", "popY", popY_);
        ember::rail::Install();
        if (popout_ && show_)
            ember::rail::Get().Open("dps");
        popTab_ = std::clamp(static_cast<int>(cfg->GetFloat(alias, "dps", "popTab", static_cast<float>(popTab_))), 0, 5);
        if (const char* k = cfg->GetString(alias, "dps", "kills"); k != nullptr)
            kills_.Set(kills::Parse(k));
        killsParty_ = cfg->GetBool(alias, "dps", "kills_party", killsParty_);
        killsOn_    = cfg->GetBool(alias, "dps", "kills_on", killsOn_);
        ui::LoadRect(cfg, alias, "dps", "win", user_);
    }
    void DpsModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "dps", "show", show_);
        ui::SetB(cfg, alias, "dps", "docked", docked_);
        ui::SetB(cfg, alias, "dps", "locked", locked_);
        ui::SetB(cfg, alias, "dps", "hideEmpty", hideEmpty_);
        cfg->SetValue(alias, "dps", "reportChannel", reportCh_.c_str());
        cfg->SetValue(alias, "dps", "dock_metric", dockDamage_ ? "damage" : "dps");
        ui::SetB(cfg, alias, "dps", "report_include_dps", reportDps_);
        ui::SetB(cfg, alias, "dps", "popout", popout_);
        ui::SetF(cfg, alias, "dps", "popX", popX_);
        ui::SetF(cfg, alias, "dps", "popY", popY_);
        ui::SetF(cfg, alias, "dps", "popTab", static_cast<float>(popTab_));
        cfg->SetValue(alias, "dps", "kills", std::to_string(kills_.Count()).c_str());
        ui::SetB(cfg, alias, "dps", "kills_party", killsParty_);
        ui::SetB(cfg, alias, "dps", "kills_on", killsOn_);
        ui::SaveRect(cfg, alias, "dps", "win", user_);
    }
    auto DpsModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
            show_ = sub == "toggle" ? !show_ : sub == "show";
        else if (sub == "lock" || sub == "unlock")
            locked_ = sub == "lock";
        else if (sub == "dock" || sub == "undock")
            docked_ = sub == "dock";
        else if (sub == "reset")
        {
            Clear();
            ctx.Print("DPS: reset.");
            return true;
        }
        else if (sub == "pause")
        {
            paused_ = !paused_;
            ctx.Print(paused_ ? "DPS: paused." : "DPS: resumed.");
            return true;
        }
        else if (sub == "open" || sub == "close" || sub == "chip")
        {
            popChip_ = false;
            if (sub == "close" || sub == "chip")
                ember::rail::Get().Close("dps");
            else
                ember::rail::Get().Open("dps");
            popout_ = ember::rail::Get().IsOpen("dps");
            return true;
        }
        else if (sub == "report")
        {
            const std::string ch = args.size() > 1 ? ui::Lower(args[1]) : std::string();
            Report(ctx, ch == "p" || ch == "party" ? "p" : ch == "l" || ch == "ls" ? "l" : ch == "l2" ? "l2" : ch == "s" || ch == "say" ? "s" : "");
            return true;
        }
        else if (sub == "test")
        {
            testUntil_ = Now() + 15.0;
            return true;
        }
        else if (sub == "kills")
        {
            // /fpui dps kills: show. kills <n>: start at n. kills on|off. kills party on|off.
            const std::string a1 = args.size() > 1 ? ui::Lower(args[1]) : std::string();
            if (a1 == "on" || a1 == "off")
            {
                killsOn_ = a1 == "on";
                ctx.Print(killsOn_ ? "DPS: kill counter on." : "DPS: kill counter off (not counting, hidden from the meter).");
                ctx.MarkDirty();
                return true;
            }
            if (!killsOn_ && a1 != "party")
            {
                // The count is kept while the counter is off; changing it from here would go unseen.
                ctx.Print("DPS: the kill counter is off. /fpui dps kills on turns it back on (your count, " + std::to_string(kills_.Count()) + ", was kept).");
                return true;
            }
            if (a1 == "party")
            {
                const std::string a2 = args.size() > 2 ? ui::Lower(args[2]) : std::string();
                killsParty_          = ui::OnOff(a2, killsParty_);
            }
            else if (a1 == "reset")
                kills_.Set(0);
            else if (!a1.empty())
                kills_.Set(kills::Parse(a1));
            ctx.Print("DPS: kills " + std::to_string(kills_.Count()) + (killsParty_ ? " (party kills count)" : " (yours and your pet's)") + ".");
            ctx.MarkDirty();
            return true;
        }
        else
        {
            ctx.Print("/fpui dps [show|hide|lock|unlock] | open | close | chip | reset | pause | report [p|l|l2|s] | test | kills [n|reset|on|off|party on|off]");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }
    void DpsModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Damage meter for your party and alliance.", show_);
        ch |= g.Toggle("Docked", "In its box in the mask, beside the minimap. Off: free-floating (drag to move).", docked_);
        if (!docked_)
            ch |= g.Toggle("Locked", "Stop the meter being dragged.", locked_);
        ch |= g.Toggle("Hide when empty", "Only show once damage has been recorded.", hideEmpty_);
        ch |= g.Toggle("Totals on the dock", "The dock shows damage dealt and each member's share. Off puts the DPS rate back on the dock. The pop-out always shows both.", dockDamage_);
        ch |= g.Toggle("Include DPS in reports", "Party lines add the DPS rate after each member's damage.", reportDps_);
        ch |= g.Toggle("Kill counter", "Counts the monsters you defeat, shown in the meter's header and side window. Off stops counting "
                                       "and hides the number (the side window keeps the switch); the count is kept for when you turn it "
                                       "back on.", killsOn_);
        if (g.Button("Reset", "Clear all recorded damage.", "Reset"))
        {
            stats_.clear();
            startedAt_ = lastHitAt_ = 0;
        }
        if (g.Button("Preview", "Show sample rows for 15 seconds.", "Test"))
            testUntil_ = Now() + 15.0;
        g.Info("Credits", "Damage message list from Parse (Flippant, BSD licence).");
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
