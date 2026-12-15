/**
 * Farplane UI - alliance panels (right side), one per alliance party (slots 6-11 and 12-17).
 *
 * Each panel only appears while its party has members. Compact rows: name, job / levels, TP; a thin HP
 * bar with the HP value and an MP bar. Clicking a member targets them.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../hptext.hpp"

#include <chrono>
#include <cstring>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kJobs[] = {"---", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG",
            "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};
        auto Job(uint8_t id) -> const char* { return id < sizeof(kJobs) / sizeof(kJobs[0]) ? kJobs[id] : "???"; }
        // WHM BLM RDM PLD DRK BRD SMN BLU SCH GEO RUN. Everyone else has no MP pool.
        auto MpJob(uint8_t j) -> bool
        {
            switch (j)
            {
            case 3: case 4: case 5: case 7: case 8: case 10: case 15: case 16: case 20: case 21: case 22: return true;
            default: return false;
            }
        }
        auto JobTextHasMp(const char* job) -> bool
        {
            if (job == nullptr)
                return false;
            auto piece = [](const char* s) {
                char a[8]{};
                int n = 0;
                for (; *s >= 'A' && *s <= 'Z' && n < 7; ++s)
                    a[n++] = *s;
                return std::string(a);
            };
            const std::string main = piece(job);
            const char* slash = std::strchr(job, '/');
            const std::string sub = slash != nullptr ? piece(slash + 1) : std::string();
            auto named = [](const std::string& j) {
                return j == "WHM" || j == "BLM" || j == "RDM" || j == "PLD" || j == "DRK" || j == "BRD" || j == "SMN" || j == "BLU" || j == "SCH" || j == "GEO" || j == "RUN";
            };
            return named(main) || named(sub);
        }
        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        struct Member
        {
            uint32_t targetIndex; // 0 = sample
            std::string name, job;
            int hpPct, mpPct;
            uint32_t hp, mp, tp;
            bool away;
            bool hasMp;
            bool leader;
            uint16_t zone{0}; // the zone they're in
        };
        void Bar(Context& ctx, host::Gui* gui, const ImVec2& pos, float w, float h, float frac, const Rgba& fill)
        {
            mod::DrawBar(ctx, gui, pos, ImVec2(w, h), frac, fill, 1.0f, true);
        }
    } // namespace

    void AllianceModule::RenderParty(Context& ctx, host::Gui* gui, int which)
    {
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm->GetParty();
        auto* tgt   = mm->GetTarget();
        std::vector<Member> rows;
        if (Now() < testUntil_)
        {
            static const char* names[2][6] = {{"Whitemage", "Paladin", "Bard", "Corsair", "Samurai", "Ninja"},
                {"Monk", "Dragoon", "Thief", "Scholar", "Ranger", "Geomancer"}};
            static const char* jobs[2][6] = {{"WHM75/BLM37", "PLD75/WAR37", "BRD75/WHM37", "COR75/RNG37", "SAM75/WAR37", "NIN75/WAR37"},
                {"MNK75/WAR37", "DRG75/WAR37", "THF75/NIN37", "SCH75/RDM37", "RNG75/NIN37", "GEO75/RDM37"}};
            for (int i = 0; i < 6; ++i)
            {
                const bool hasMp = JobTextHasMp(jobs[which][i]);
                const int mpPct  = 90 - i * 15;
                rows.push_back({0, names[which][i], jobs[which][i], 100 - i * 13, mpPct, static_cast<uint32_t>(1500 - i * 120),
                    hasMp ? static_cast<uint32_t>(mpPct * 8) : 0u, static_cast<uint32_t>(i * 400), i == 5, hasMp, i == 0});
            }
        }
        else
        {
            const uint16_t myZone = party->GetMemberZone(0);
            for (uint32_t s = 6u + static_cast<uint32_t>(which) * 6u; s < 12u + static_cast<uint32_t>(which) * 6u; ++s)
            {
                if (party->GetMemberIsActive(s) == 0 || party->GetMemberName(s) == nullptr || party->GetMemberName(s)[0] == '\0')
                    continue;
                char job[32]{};
                const uint8_t mj = party->GetMemberMainJob(s), sj = party->GetMemberSubJob(s);
                if (mj != 0)
                {
                    if (sj != 0)
                        ::sprintf_s(job, "%s%u/%s%u", Job(mj), party->GetMemberMainJobLevel(s), Job(sj), party->GetMemberSubJobLevel(s));
                    else
                        ::sprintf_s(job, "%s%u", Job(mj), party->GetMemberMainJobLevel(s));
                }
                const uint32_t mp = party->GetMemberMP(s);
                const bool hasMp  = MpJob(mj) || (sj != 0 && MpJob(sj)) || mp > 0;
                const uint32_t leaderId = which == 0 ? party->GetAlliancePartyLeaderServerId2() : party->GetAlliancePartyLeaderServerId3();
                const bool leader = leaderId != 0 && leaderId == party->GetMemberServerId(s);
                rows.push_back({party->GetMemberTargetIndex(s), party->GetMemberName(s), job, party->GetMemberHPPercent(s), party->GetMemberMPPercent(s),
                    party->GetMemberHP(s), mp, party->GetMemberTP(s), party->GetMemberZone(s) != myZone, hasMp, leader});
                rows.back().zone = static_cast<uint16_t>(party->GetMemberZone(s));
            }
        }
        if (rows.empty())
            return; // this alliance party doesn't exist

        Rect& user = user_[which];
        if (user.x < 0)
            user = Rect{ctx.layout.screenW - 250.0f - 18.0f, ctx.layout.screenH * (which == 0 ? 0.30f : 0.52f), 250.0f, 60.0f};
        char id[32]{};
        ::sprintf_s(id, "##fpui_alliance%d", which);
        auto p = mod::BeginPanel(ctx, gui, id, nullptr, false, Rect{}, user, locked_, 0.78f, false, ImGuiWindowFlags_AlwaysAutoResize);
        if (p.open && ember::On())
        {
            const float S      = ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
            const float rowH   = ember::style::partyRow::height * S;
            const float width  = (ember::style::partyRow::pad * 2.0f + ember::style::partyRow::nameCol + 168.0f) * S;
            const float headH  = 16.0f * S;
            const ImVec2 origin = gui->GetCursorScreenPos();
            const uint32_t current = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
            char title[24]{};
            ::sprintf_s(title, "ALLIANCE %d", which + 2);
            cfg::PushFont(gui, cfg::Font::Title, std::max(10.0f, 12.0f * S));
            float tx = origin.x;
            const Rgba brass = ember::Hex(0xE8C27AFF);
            for (const char* ch = title; *ch != '\0'; ++ch)
            {
                char one[2] = {*ch, '\0'};
                ember::Text(gui, ImVec2(tx, origin.y), brass, one);
                tx += gui->CalcTextSize(one).x * 1.08f;
            }
            cfg::PopFont(gui);
            for (size_t i = 0; i < rows.size(); ++i)
            {
                const auto& m = rows[i];
                const float y = origin.y + headH + rowH * static_cast<float>(i);
                ember::style::PartyMemberDraw row;
                row.name            = m.name.c_str();
                row.job             = m.job.c_str();
                row.res             = ember::style::PartyResourceFrom(static_cast<int>(m.hp), m.hpPct, static_cast<int>(m.mp), m.mpPct, static_cast<int>(m.tp), m.hasMp);
                row.inZone          = !m.away;
                row.zone            = m.away && m.zone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", m.zone) : nullptr;
                row.selected        = m.targetIndex != 0 && m.targetIndex == current;
                row.leader          = m.leader;
                row.kind            = ember::style::PartyRowKind::Alliance;
                row.reserveBuffLane = false;
                ember::style::DrawPartyRow(gui, ImVec2(origin.x, y), ImVec2(origin.x + width, y + rowH), row, S, i == 0);
                gui->SetCursorScreenPos(ImVec2(origin.x, y));
                gui->PushID(static_cast<int>(i));
                if (gui->InvisibleButton("##member", ImVec2(width, std::max(1.0f, rowH - 1.0f))) && !m.away && m.targetIndex != 0 && tgt != nullptr)
                    tgt->SetTarget(m.targetIndex, false);
                gui->PopID();
            }
            gui->SetCursorScreenPos(origin);
            gui->Dummy(ImVec2(width, headH + rowH * static_cast<float>(rows.size())));
        }
        else if (p.open)
        {
            const float w = 230.0f, lineH = gui->GetTextLineHeight();
            const uint32_t current = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
            gui->TextColored(ToVec4(Rgba{art::amber.r, art::amber.g, art::amber.b, 0.6f}), "Alliance %d", which + 2);
            for (const auto& m : rows)
            {
                const ImVec2 top = gui->GetCursorScreenPos();
                const float rowH = lineH + 2.0f + 6.0f + 2.0f + 4.0f + 6.0f;
                if (m.targetIndex != 0 && m.targetIndex == current)
                    ui::ImageAt(gui, ctx.white, ImVec2(top.x - 4, top.y - 2), ImVec2(w + 8, rowH), ImVec2(0, 0), ImVec2(1, 1), art::gold_hi, 0.12f);
                // name .... job   TP
                gui->TextColored(ToVec4(m.away ? Rgba{0.6f, 0.6f, 0.65f, 1} : Rgba{0.96f, 0.95f, 0.9f, 1}), "%s", m.name.c_str());
                char right[48]{};
                ::sprintf_s(right, "%s  %u", m.job.c_str(), m.tp);
                gui->SameLine(w - gui->CalcTextSize(right).x);
                gui->TextColored(ToVec4(m.tp >= 1000 ? art::ember : Rgba{art::amber.r, art::amber.g, art::amber.b, 0.8f}), "%s", right);
                const ImVec2 bp(top.x, top.y + lineH + 2.0f);
                if (m.away)
                {
                    gui->SetCursorScreenPos(bp);
                    const char* zn = m.zone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", m.zone) : nullptr;
                    gui->TextDisabled("(%s)", zn != nullptr && zn[0] != '\0' ? zn : "other zone");
                }
                else
                {
                    const float hp = m.hpPct / 100.0f;
                    Bar(ctx, gui, bp, w - 44.0f, 6.0f, hp, hp > 0.5f ? Rgba{0.55f, 0.82f, 0.62f, 1} : hp > 0.25f ? art::amber : ctx.palette->danger);
                    Bar(ctx, gui, ImVec2(bp.x, bp.y + 8.0f), w - 44.0f, 4.0f, m.mpPct / 100.0f, Rgba{0.45f, 0.62f, 0.95f, 1});
                    char hpText[16]{};
                    ::sprintf_s(hpText, "%u", m.hp);
                    gui->SetCursorScreenPos(ImVec2(bp.x + w - gui->CalcTextSize(hpText).x, bp.y + 5.0f - lineH * 0.5f));
                    gui->TextColored(ToVec4(hex(hptext::Color(hp))), "%s", hpText);
                }
                gui->SetCursorScreenPos(top);
                gui->PushID(static_cast<int>(&m - rows.data()));
                // A member in another zone keeps a target index from that zone: clicking would select whatever is
                // at that index here.
                if (gui->InvisibleButton("##member", ImVec2(w, rowH - 2)) && !m.away && m.targetIndex != 0 && tgt != nullptr)
                    tgt->SetTarget(m.targetIndex, false);
                gui->PopID();
                gui->SetCursorScreenPos(ImVec2(top.x, top.y + rowH));
            }
            gui->Dummy(ImVec2(w, 0));
        }
        mod::EndPanel(p, &user, false, ctx, "alliance", which == 0 ? "win1" : "win2");
    }

    void AllianceModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_ || ctx.core->GetMemoryManager() == nullptr || ctx.core->GetMemoryManager()->GetParty() == nullptr)
            return;
        RenderParty(ctx, gui, 0);
        RenderParty(ctx, gui, 1);
    }

    void AllianceModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "alliance";
        show_   = cfg->GetBool(alias, S, "show", show_);
        locked_ = cfg->GetBool(alias, S, "locked", locked_);
        ui::LoadRect(cfg, alias, S, "win1", user_[0]);
        ui::LoadRect(cfg, alias, S, "win2", user_[1]);
    }
    void AllianceModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "alliance";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetB(cfg, alias, S, "locked", locked_);
        ui::SaveRect(cfg, alias, S, "win1", user_[0]);
        ui::SaveRect(cfg, alias, S, "win2", user_[1]);
    }
    auto AllianceModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
            show_ = sub == "toggle" ? !show_ : sub == "show";
        else if (sub == "lock" || sub == "unlock")
            locked_ = sub == "lock";
        else if (sub == "reset")
            user_[0].x = user_[1].x = -1;
        else if (sub == "test")
        {
            testUntil_ = Now() + 15.0;
            return true;
        }
        else
        {
            ctx.Print("/fpui alliance [show|hide|lock|unlock|reset] | test (sample panels for 15s)");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }
    void AllianceModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Panels for alliance parties 2 and 3 (only while an alliance is formed).", show_);
        ch |= g.Toggle("Locked", "Stop the panels being dragged.", locked_);
        if (g.Button("Preview", "Show both panels with sample members for 15 seconds.", "Test"))
            testUntil_ = Now() + 15.0;
        if (g.Button("Position", "Put both panels back at their default spots.", "Reset"))
        {
            user_[0].x = user_[1].x = -1;
            ch         = true;
        }
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
