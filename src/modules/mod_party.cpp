/**
 * Farplane UI - party module (anchored bottom-right in the mask; buffs will flow left of it).
 */
#include "common.hpp"

#include <algorithm>
#include <cmath>
#include "../actorcast.hpp"
#include "../ember.hpp"
#include "../jobline.hpp"
#include "../hptext.hpp"

#include <unordered_map>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kJobs[] = {"---", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG",
            "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};
        auto JobName(uint8_t id) -> const char*
        {
            return id < sizeof(kJobs) / sizeof(kJobs[0]) ? kJobs[id] : "???";
        }

        // Tab keeps the locked target in slot 0. <stpt> does not: the client leaves that slot on
        // whoever you had targeted and moves a cursor inside the party menu instead.
        struct Selection
        {
            uint32_t index{0};
            uint32_t serverId{0};
        };
        // Ashita's "party" pointer, two reads in. +0x54 is set while the <stpt> menu cursor is up,
        // and +0x50 is that cursor's party member index (0-based, same index host::Party uses).
        auto StptMember(host::Core* core) -> int
        {
            if (core == nullptr || core->GetPointerManager() == nullptr)
                return -1;
            uintptr_t p = core->GetPointerManager()->Get("party");
            if (p == 0)
                return -1;
            p = host::SafeRead<uint32_t>(p, 0u);
            if (p == 0)
                return -1;
            p = host::SafeRead<uint32_t>(p, 0u);
            if (p == 0)
                return -1;
            if (host::SafeRead<uint32_t>(p + 0x54, 0u) == 0)
                return -1;
            const unsigned member = host::SafeRead<uint8_t>(p + 0x50, static_cast<uint8_t>(0xFF));
            return member < 18u ? static_cast<int>(member) : -1;
        }
        auto CurrentSelection(host::Core* core, host::Target* tgt, host::Entity* ent, host::Party* party) -> Selection
        {
            Selection s;
            const int stpt = StptMember(core);
            if (stpt >= 0 && party != nullptr && party->GetMemberIsActive(static_cast<uint32_t>(stpt)) != 0)
            {
                s.index    = party->GetMemberTargetIndex(static_cast<uint32_t>(stpt));
                s.serverId = party->GetMemberServerId(static_cast<uint32_t>(stpt));
            }
            else if (tgt != nullptr)
            {
                const bool choosing = tgt->GetActionTargetActive() != 0 || tgt->GetIsSubTargetActive() != 0 || tgt->GetWindowSub() != 0;
                if (choosing)
                {
                    s.index    = tgt->GetFocusTargetIndex();
                    s.serverId = tgt->GetFocusTargetServerId();
                    if (s.serverId == 0)
                        s.serverId = tgt->GetActionTargetServerId();
                    if (s.index == 0 && s.serverId == 0 && tgt->GetWindowSub() != 0)
                        s.serverId = tgt->GetWindowServerId();
                }
                if (s.index == 0 && s.serverId == 0)
                {
                    s.index    = tgt->GetTargetIndex(0);
                    s.serverId = tgt->GetServerId(0);
                }
            }
            if (s.serverId == 0 && ent != nullptr && s.index != 0 && s.index < 2304 && ent->GetRawEntity(s.index) != nullptr)
                s.serverId = ent->GetServerId(s.index);
            return s;
        }
        auto IsSelected(const Selection& s, uint32_t index, uint32_t serverId) -> bool
        {
            if (s.index != 0 && index == s.index)
                return true;
            return s.serverId != 0 && serverId != 0 && serverId == s.serverId;
        }

        // Bar using the art kit trough + fill tiles when present; ImGui ProgressBar otherwise.
        void ArtBar(Context& ctx, host::Gui* gui, float frac, const char* fillName, const Rgba& fallback, float h, const char* overlay,
            const Rgba& textColor = art::gold_hi)
        {
            UINT tw = 0, th = 0;
            IDirect3DTexture8* trough = ctx.Art("bar_trough_9slice", &tw, &th);
            IDirect3DTexture8* fill   = ctx.Art(fillName);
            if (trough == nullptr || fill == nullptr)
            {
                Palette palette = *ctx.palette;
                palette.text = textColor;
                ui::Bar(gui, palette, frac, fallback, h, overlay);
                return;
            }
            const ImVec2 pos = gui->GetCursorScreenPos();
            const float w    = gui->GetContentRegionAvail().x;
            frac             = std::clamp(frac, 0.0f, 1.0f);
            ui::NineSlice(gui, trough, tw, th, pos, ImVec2(w, h), 4.0f, 3.0f, Rgba{1, 1, 1, 1});
            if (frac > 0.0f)
                ui::ImageAt(gui, fill, ImVec2(pos.x + 2, pos.y + 2), ImVec2((w - 4) * frac, h - 4), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            gui->Dummy(ImVec2(w, h));
            if (overlay != nullptr && overlay[0] != '\0')
            {
                const ImVec2 ts = gui->CalcTextSize(overlay);
                const ImVec2 back = gui->GetCursorScreenPos();
                gui->SetCursorScreenPos(ImVec2(pos.x + w - ts.x - 4, pos.y + (h - ts.y) * 0.5f));
                gui->TextColored(ToVec4(textColor), "%s", overlay);
                gui->SetCursorScreenPos(back);
            }
        }
    } // namespace

    namespace
    {
        auto NowSec(void) -> double { return static_cast<double>(::GetTickCount64()) / 1000.0; }

        int gPartyBuffSlots = 8;

        // The game's TP cap: a full TP bar.
        constexpr float kTpMax = 3000.0f;

        // One modern party row's inputs (the mockup's row): the member as shown, not as read from the game.
        struct ModernRow
        {
            const char* name{""};
            std::string line; // "RDM 34 / WHM 17", the zone when elsewhere, "Pet"
            bool leader{false}, selected{false}, faded{false}, hasMp{true}, pet{false};
            uint32_t hp{0}, mp{0}, tp{0};
            float hpp{0}, mpp{0};
        };
        // Where a drawn modern row put its name and job line: the cast bar and the level sync icon go by these.
        struct ModernRowGeom
        {
            float nameX{0}, nameY{0}, nameH{0}, nameEnd{0}, jobY{0}, barsX{0};
        };

        auto Faded(Rgba c, float alpha) -> Rgba
        {
            c.a *= alpha;
            return c;
        }
        void FillRect(Context& ctx, host::Gui* gui, float x, float y, float w, float h, const Rgba& c, float alpha)
        {
            if (ctx.white != nullptr && w > 0 && h > 0)
                ui::ImageAt(gui, ctx.white, ImVec2(x, y), ImVec2(w, h), ImVec2(0, 0), ImVec2(1, 1), c, alpha);
        }

        // The supplied gold star, centred down the row's left edge.
        void DrawLeaderStar(Context& ctx, host::Gui* gui, const ImVec2& a, float rowH, float pad, float size, float alpha)
        {
            if (IDirect3DTexture8* st = ember::Tex(ctx, "party_star"); st != nullptr)
                ui::ImageAt(gui, st, ImVec2(a.x + pad, std::floor(a.y + (rowH - size) * 0.5f)), ImVec2(size, size), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, alpha);
        }

        // HP, MP and TP: a label, then a track with the fill and its value inside, the three centred in the row at its
        // right. Returns the labels' left edge.
        auto DrawResourceBars(Context& ctx, host::Gui* gui, const ImVec2& a, const ImVec2& b, float pad, const ModernRow& m, float alpha) -> float
        {
            const auto& t = ember::T();
            const float S = t.scale > 0.0f ? t.scale : 1.0f;
            const float barsW = std::floor((b.x - a.x) * 0.46f), labelW = std::floor(20 * S);
            const float bx = b.x - pad - barsW, trackX = bx + labelW, trackW = b.x - pad - trackX;
            const float bh = std::floor(8 * S), gap = std::floor(3 * S), top = std::floor(a.y + (b.y - a.y - (3 * bh + 2 * gap)) * 0.5f);
            struct Bar
            {
                const char* label;
                float frac;
                const ember::modern::BarFill& fill;
                char value[24];
                bool shown;
            };
            Bar bars[3] = {{"HP", m.hpp, ember::modern::hpFill, {}, true}, {"MP", m.mpp, ember::modern::mpFill, {}, m.hasMp},
                {"TP", std::min(1.0f, static_cast<float>(m.tp) / kTpMax), ember::modern::tpFill, {}, true}};
            // A pet's HP and MP are percents: the game sends no values for pets.
            if (m.pet)
            {
                ::sprintf_s(bars[0].value, "%.0f%%", m.hpp * 100.0f);
                ::sprintf_s(bars[1].value, "%.0f%%", m.mpp * 100.0f);
            }
            else
            {
                ::sprintf_s(bars[0].value, "%u", m.hp);
                ::sprintf_s(bars[1].value, "%u", m.mp);
            }
            ::sprintf_s(bars[2].value, "%u", m.tp);
            const float numPx = std::floor(10 * S);
            for (int i = 0; i < 3; ++i)
            {
                const Bar& r  = bars[i];
                const float y = top + static_cast<float>(i) * (bh + gap);
                cfg::PushFont(gui, cfg::Font::Medium, numPx);
                ember::Text(gui, ImVec2(bx, std::floor(y + (bh - gui->GetTextLineHeight()) * 0.5f)), Faded(t.muted, alpha), r.label);
                cfg::PopFont(gui);
                FillRect(ctx, gui, trackX, y, trackW, bh, t.track, alpha);
                if (!r.shown)
                    continue;
                const float fw = std::floor(trackW * std::clamp(r.frac, 0.0f, 1.0f));
                FillRect(ctx, gui, trackX, y, fw, bh, r.fill.lo, alpha);
                FillRect(ctx, gui, trackX, y, fw, std::floor(bh * 0.45f), r.fill.hi, alpha);
                cfg::PushFont(gui, cfg::Font::Num, numPx);
                ember::TextRight(gui, trackX + trackW - std::floor(3 * S), std::floor(y + (bh - gui->GetTextLineHeight()) * 0.5f), Faded(t.ivory, alpha), r.value);
                cfg::PopFont(gui);
            }
            return bx;
        }

        // The name over the job line, from nameX, clipped short of the bars at barsX.
        auto DrawNameBlock(host::Gui* gui, const ImVec2& a, const ImVec2& b, float nameX, float barsX, const ModernRow& m, float alpha) -> ModernRowGeom
        {
            const auto& t = ember::T();
            const float S = t.scale > 0.0f ? t.scale : 1.0f;
            ModernRowGeom g;
            g.nameX = nameX, g.barsX = barsX;
            gui->PushClipRect(ImVec2(nameX, a.y), ImVec2(barsX - std::floor(4 * S), b.y), true);
            cfg::PushFont(gui, cfg::Font::SemiBold, std::floor(13 * S));
            g.nameH = gui->GetTextLineHeight();
            const float lineH = std::floor(11 * S);
            g.nameY   = std::floor(a.y + (b.y - a.y - (g.nameH + lineH)) * 0.5f);
            g.nameEnd = nameX + gui->CalcTextSize(m.name).x;
            ember::Text(gui, ImVec2(nameX, g.nameY), Faded(t.ivory, alpha), m.name);
            cfg::PopFont(gui);
            g.jobY = g.nameY + g.nameH;
            cfg::PushFont(gui, cfg::Font::Body, lineH);
            ember::Text(gui, ImVec2(nameX, g.jobY), Faded(t.muted, alpha), m.line.c_str());
            cfg::PopFont(gui);
            gui->PopClipRect();
            return g;
        }

        // One modern party row (the mockup's): the leader's star | name over the job line | HP, MP and TP bars. A member
        // out of range draws at half strength; dividerBelow rules off the next row.
        auto DrawModernRow(Context& ctx, host::Gui* gui, const ImVec2& a, const ImVec2& b, const ModernRow& m, bool dividerBelow) -> ModernRowGeom
        {
            const auto& t     = ember::T();
            const float S     = t.scale > 0.0f ? t.scale : 1.0f;
            const float alpha = m.faded ? 0.5f : 1.0f;
            const float pad = std::floor(6 * S), star = std::floor(14 * S);
            if (m.selected)
                FillRect(ctx, gui, a.x, a.y, b.x - a.x, b.y - a.y - 1, t.ember, 0.16f);
            if (dividerBelow)
                FillRect(ctx, gui, a.x + pad, b.y - 1, b.x - a.x - 2 * pad, 1, t.amber, 0.22f);
            if (m.leader)
                DrawLeaderStar(ctx, gui, a, b.y - a.y, pad, star, alpha);
            const float barsX = DrawResourceBars(ctx, gui, a, b, pad, m, alpha);
            return DrawNameBlock(gui, a, b, a.x + pad + star + std::floor(6 * S), barsX, m, alpha);
        }
        int gPartyRows      = 1;
        bool gPartyFramed   = true; // shown and docked: Modern gives it its own frame

        // Debuffs: the standard status ids (bad states 1-31, elemental DoTs / stat downs 128-149, and
        // the common enfeebles above). Priorities per WIRING.md B3 - its ids were written from memory;
        // these are the usual FFXI status ids, still to be checked in game.
        auto IsDebuff(uint16_t id) -> bool
        {
            if ((id >= 1 && id <= 31) || (id >= 128 && id <= 149))
                return true;
            switch (id)
            {
            case 156: case 167: case 168: case 174: case 175: case 186: case 192: case 193: case 194: case 223: case 404:
                return true;
            default:
                return false;
            }
        }
    } // namespace

    void PartyModule::NoteBuffSlots(void) const
    {
        const int n = std::clamp(buffShown_, 0, 16);
        gPartyBuffSlots = (buffs_ && n > 0) ? n : 0;
    }

    auto PartyModule::BuffSlots(void) -> int
    {
        return gPartyBuffSlots;
    }

    auto PartyModule::Rows(void) -> int
    {
        return gPartyRows;
    }

    auto PartyModule::Framed(void) -> bool
    {
        return gPartyFramed;
    }

    // Buff icons flow left from the frame's left edge, one line per member row.
    void PartyModule::RenderBuffs(Context& ctx, host::Gui* gui)
    {
        if (!buffs_ || buffShown_ <= 0 || rowsY_.empty())
            return;
        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(ctx.layout.screenW, ctx.layout.screenH), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_NoBackground;
        if (gui->Begin("##fpui_party_buffs", nullptr, f))
        {
            // Ember: into the free space between the DPS column and the party (WIRING.md: party.x - 14 leftwards).
            const bool em     = ember::On();
            const auto& t     = ember::T();
            const float size  = em ? t.S(t.buffSize) : 16.0f, step = size + (em ? t.S(t.buffGap) : 2.0f);
            const float room  = em ? panelX_ - t.S(14) - (ctx.layout.dps.x + ctx.layout.dps.w + t.S(t.gap)) : 16 * step;
            const int fit = static_cast<int>(std::floor((room + (step - size)) / step));
            const int cap  = std::clamp(std::min(buffShown_, fit), 0, 16);
            for (const auto& r : rowsY_)
            {
                auto ids = mod::MemberBuffs(ctx, r.slot, r.serverId);
                std::stable_partition(ids.begin(), ids.end(), [](uint16_t id) { return IsDebuff(id); });
                float x = panelX_ - (em ? t.S(14) : 6.0f) - size;
                for (size_t i = 0; i < ids.size() && static_cast<int>(i) < cap; ++i, x -= step)
                    if (IDirect3DTexture8* ic = mod::StatusIcon(ctx, ids[i]); ic != nullptr)
                        ui::ImageAt(gui, ic, ImVec2(x, r.y + (em ? t.S(6) : 2.0f)), ImVec2(size, size), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            }
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
    }

    // ------------------------------------------------------------------------------------------
    // Ember party rows (PARTY_FIX.md): one DrawPartyRow per member. HP is a full-width bar with the
    // number and percent inside it. MP and TP are half-width bars on the next line. Icons sit in the
    // reserved lane to the left of the name. Click a row to target the member.
    // ------------------------------------------------------------------------------------------
    namespace
    {
        auto Prio(uint16_t id, bool debuff) -> uint8_t
        {
            switch (id)
            {
            case 15: case 7: case 28: case 14: case 17: return 0; // doom, petrify, terror, charm
            case 2: case 19: case 10: return 1;                    // sleep, stun
            case 6: case 29: case 16: return 2;                    // silence, mute, amnesia
            case 4: return 3;                                      // paralyze
            case 33: return 20;                                    // haste
            case 43: return 21;                                    // refresh
            case 40: return 22;                                    // protect
            case 41: return 23;                                    // shell
            case 42: return 30;                                    // regen
            case 116: return 35;                                   // phalanx
            case 37: return 36;                                    // stoneskin
            case 36: return 37;                                    // blink
            case 66: case 444: case 445: case 446: return 38;      // utsusemi
            case 251: return 90;                                   // food
            case 253: case 256: case 268: case 512: return 91;     // signet, sanction, sigil, ionis
            default:
                if (id >= 195 && id <= 222)
                    return 40; // songs
                return debuff ? 10 : 50;
            }
        }
        struct Fx
        {
            uint16_t id;
            bool debuff;
            uint8_t prio;
            double left;  // seconds, < 0 unknown
            double total; // seconds, 0 unknown
            auto Frac(void) const -> float { return total > 0 && left >= 0 ? static_cast<float>(std::clamp(left / total, 0.0, 1.0)) : 1.0f; }
        };
        struct MemberFx
        {
            std::vector<Fx> buffs, debuffs; // each sorted by priority
        };
        void SortFx(std::vector<Fx>& v)
        {
            std::stable_sort(v.begin(), v.end(), [](const Fx& a, const Fx& b) { return a.prio != b.prio ? a.prio < b.prio : a.id < b.id; });
        }
        struct LineFit
        {
            float size;
            int showDebuff; // nearest the name
            int showBuff;
            int collapsed; // effects folded into +N (buffs and debuffs)
        };
        auto FitLine(int nBuffs, int nDebuffs, float laneW, const ember::Theme& t, int cap) -> LineFit
        {
            nBuffs   = std::max(0, nBuffs);
            nDebuffs = std::max(0, nDebuffs);
            const int n     = nBuffs + nDebuffs;
            const float g   = t.S(t.iconGap);
            const int limit = std::clamp(cap, 0, 16);
            const float full = t.S(t.iconSize);
            if (limit <= 0 || n <= 0 || laneW < 1.0f)
                return {full, 0, 0, n};
            auto roomFor = [&](float sz) -> int {
                const float step = sz + g;
                if (step <= 0.0f)
                    return 0;
                return std::max(0, static_cast<int>((laneW + g) / step));
            };
            for (const float sz : {full, t.S(t.iconCompact)})
            {
                const int room = std::min(limit, roomFor(sz));
                if (n <= room)
                    return {sz, nDebuffs, nBuffs, 0};
            }
            const float sz = t.S(t.iconCompact), pillW = sz + t.S(t.overflowExtra);
            int byWidth = 0;
            if (laneW > pillW && (sz + g) > 0.0f)
                byWidth = std::max(0, static_cast<int>((laneW - pillW) / (sz + g)));
            const int show    = std::min(byWidth, std::max(0, limit - 1));
            const int showDeb = std::min(nDebuffs, show);
            const int showBuff = std::min(nBuffs, show - showDeb);
            return {sz, showDeb, showBuff, n - showDeb - showBuff};
        }
        // Demo lines (/fpui fxdemo): 4, 17, 6, 13, 35 and 4 effects, like the mockup.
        auto DemoFx(int member, double now) -> MemberFx
        {
            static const uint16_t kBuffPool[] = {33, 43, 40, 41, 42, 116, 37, 36, 66, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207,
                208, 209, 210, 211, 212, 213, 214, 215, 216, 56, 57, 58, 251, 253};
            static const uint16_t kDebuffPool[] = {15, 3, 4, 6, 13, 5, 2};
            static const int kCounts[6][2] = {{4, 0}, {14, 3}, {5, 1}, {13, 0}, {32, 3}, {3, 1}};
            MemberFx m;
            const int b = kCounts[member % 6][0], d = kCounts[member % 6][1];
            for (int i = 0; i < b; ++i)
            {
                const uint16_t id = kBuffPool[(i + member * 3) % std::size(kBuffPool)];
                const double total = 60.0 + 30.0 * (i % 5), left = total - std::fmod(now + i * 7.0, total);
                m.buffs.push_back({id, false, Prio(id, false), left, total});
            }
            for (int i = 0; i < d; ++i)
            {
                const uint16_t id = kDebuffPool[(i + member) % std::size(kDebuffPool)];
                const double total = 30.0, left = total - std::fmod(now + i * 5.0, total);
                m.debuffs.push_back({id, true, Prio(id, true), left, total});
            }
            SortFx(m.buffs);
            SortFx(m.debuffs);
            return m;
        }
    // One effect: rounded tile (red base + edge for debuffs), the status icon, a countdown line under
    // it; expiring effects (and Doom) pulse with a glow.
    void DrawFx(Context& ctx, host::Gui* gui, const ImVec2& p, float sz, const Fx& e, double now)
    {
        const auto& t = ember::T();
        const float r = std::max(t.S(3), sz * 0.28f), frac = e.Frac();
        const bool expiring = (e.left >= 0 && (frac < t.expireAt || e.left <= t.expireSec)) || e.id == 15;
        if (expiring)
        {
            Rgba glow = t.expireGlow;
            glow.a *= 0.35f * (0.55f + 0.45f * static_cast<float>(std::sin(now * 6.0)));
            ember::RoundRect(gui, ImVec2(p.x - 2, p.y - 2), ImVec2(sz + 4, sz + 4), glow, Rgba{0, 0, 0, 0}, r + 2, 0.0f);
        }
        Rgba edge = expiring ? Rgba{t.expireGlow.r, t.expireGlow.g, t.expireGlow.b, 1.0f} : e.debuff ? t.debuffEdge : t.buffEdge;
        ember::RoundRect(gui, p, ImVec2(sz, sz), e.debuff ? t.debuffFill : t.buffFill, edge, r, expiring ? 1.5f : 1.0f);
        if (IDirect3DTexture8* ic = mod::StatusIcon(ctx, e.id); ic != nullptr)
        {
            const float in = std::max(1.5f, r * 0.35f);
            ui::ImageAt(gui, ic, ImVec2(p.x + in, p.y + in), ImVec2(sz - 2 * in, sz - 2 * in), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
        }
        const float th = std::max(1.0f, t.S(t.timerH));
        const Rgba tc  = frac < t.timerLowAt ? t.bad : e.debuff ? t.bad : t.amber;
        ember::Bar(ctx, gui, ImVec2(p.x + 1, p.y + sz + t.S(t.timerGap)), ImVec2(sz - 2, th), frac, tc, ember::TrackKind::Faint);
    }
    } // namespace

    // Docked party list. Row height is the party window divided by six. Other-zone members show no bars.
    void PartyModule::RenderEmber(Context& ctx, host::Gui* gui)
    {
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm->GetParty();
        auto* ent   = mm->GetEntity();
        struct M
        {
            uint32_t slot, serverId;
            std::string name, job;
            uint32_t hp, mp, tp;
            float hpp, mpp;
            bool hasMp, otherZone, faded, target;
            bool leader{false}, sync{false}; // party leader (flag 0x04 / leader id), level sync target (flag 0x100)
            bool pet{false};                 // your pet's row (HP / MP are percents: the game sends no values for pets)
            uint16_t zone{0};                // the zone they're in
        };
        // Jobs with MP (main or sub). No-MP jobs are WAR MNK THF BST RNG SAM NIN DRG COR PUP DNC.
        // BRD is included. A subjob with MP (NIN/RDM) still shows the MP block.
        auto mpJob = [](uint8_t j) {
            switch (j)
            {
            case 3: case 4: case 5: case 7: case 8: case 10: case 15: case 16: case 20: case 21: case 22: return true;
            default: return false;
            }
        };
        // The member as a modern row shows them: spaced job line, the zone when elsewhere, "Pet".
        auto ToModern = [](const M& m, const char* zone) {
            ModernRow r;
            r.name = m.name.c_str();
            if (m.pet)
                r.line = "Pet";
            else if (m.otherZone && zone != nullptr)
                r.line = zone;
            else
                r.line = jobline::Spaced(m.job);
            r.leader   = m.leader;
            r.selected = m.target;
            r.faded    = m.faded;
            r.hasMp    = m.hasMp;
            r.pet      = m.pet;
            r.hp       = m.hp;
            r.mp       = m.mp;
            r.tp       = m.tp;
            r.hpp      = m.hpp;
            r.mpp      = m.mpp;
            return r;
        };
        std::vector<M> ms;
        const bool demo = NowSec() < testUntil_;
        const Selection sel = demo ? Selection{} : CurrentSelection(ctx.core, mm->GetTarget(), ent, party);
        if (demo)
        {
            ms = {{0, 1, "Retainer", "NIN8/BRD4", 1310, 0, 1200, 0.82f, 0.0f, true, false, false, false, true, false},
                {9, 2, "Kelz", "WHM7/BLM3", 682, 812, 600, 0.66f, 0.80f, true, false, false, true, false, true},
                {9, 3, "Eddythegreat", "WAR7/WHM3", 1328, 96, 300, 0.75f, 0.55f, true, false, false, false},
                {9, 4, "Cypher", "PLD7/WAR3", 354, 220, 2100, 0.24f, 0.95f, true, false, false, false},
                {9, 5, "Ayame", "SAM7/WAR3", 1402, 0, 2900, 0.91f, 0.0f, false, false, true, false},
                {9, 6, "Lyra", "RDM7/BLM3", 988, 512, 100, 0.55f, 0.60f, true, true, true, false}};
            ms.insert(ms.begin() + 1, M{99, 7, "Carbuncle", "pet", 76, 40, 450, 0.76f, 0.40f, true, false, false, false, false, false, true});
        }
        else
        {
            const uint16_t myZone = party->GetMemberZone(0);
            if (myZone != ghostZone_)
                ghost_.clear(), mpSeen_.clear(), ghostZone_ = myZone; // reset on zone
            // Slots 0..5 inclusive. Slot 0 is you. Stopping at 4, or starting at 1, drops someone.
            for (uint32_t i = 0; i < 6; ++i)
            {
                const char* name = party->GetMemberName(i);
                if (party->GetMemberIsActive(i) == 0 || name == nullptr || name[0] == '\0')
                    continue;
                char job[32]{};
                const uint8_t mj = party->GetMemberMainJob(i), sj = party->GetMemberSubJob(i), sjl = party->GetMemberSubJobLevel(i);
                if (mj != 0)
                {
                    if (sj != 0 && sjl != 0)
                        ::sprintf_s(job, "%s%u/%s%u", JobName(mj), party->GetMemberMainJobLevel(i), JobName(sj), sjl);
                    else
                        ::sprintf_s(job, "%s%u", JobName(mj), party->GetMemberMainJobLevel(i));
                }
                const uint32_t sid = party->GetMemberServerId(i), mp = party->GetMemberMP(i);
                const bool other = party->GetMemberZone(i) != myZone;
                // Once a member shows MP it keeps showing for the zone (no flicker when drained to 0).
                const bool hasMp = mpJob(mj) || (sj != 0 && sjl != 0 && mpJob(sj)) || mp > 0 || mpSeen_.count(sid) != 0;
                if (hasMp)
                    mpSeen_.insert(sid);
                // Out of range: not loaded / not drawn, or past 20.8 yalms (you never are).
                const uint32_t ti = party->GetMemberTargetIndex(i);
                bool faded = other;
                if (i > 0 && !other)
                    faded = ti == 0 || ti >= 2304 || ent->GetRawEntity(ti) == nullptr || (ent->GetRenderFlags0(ti) & 0x4200u) != 0x200u ||
                            std::sqrt(std::max(0.0f, ent->GetDistance(ti))) > 20.8f;
                // Leader / sync: the server's party member flags (0x04 party leader, 0x100 level sync target; as XivParty
                // reads them), the leader also by this party's leader server id.
                const uint32_t flags = party->GetMemberFlagMask(i);
                const bool leader    = (flags & 0x04u) != 0 || (sid != 0 && sid == party->GetAlliancePartyLeaderServerId1());
                ms.push_back({i, sid, name, job, party->GetMemberHP(i), mp, party->GetMemberTP(i), static_cast<float>(party->GetMemberHPPercent(i)) / 100.0f,
                    static_cast<float>(party->GetMemberMPPercent(i)) / 100.0f, hasMp, other, faded, IsSelected(sel, ti, sid), leader, (flags & 0x100u) != 0});
                ms.back().zone = static_cast<uint16_t>(party->GetMemberZone(i));
            }
        }
        // Your pet: a row right under yours (name, HP %, MP %, TP; host::Entity pet index, host::Player pet MP / TP).
        if (!demo)
        {
            const uint32_t me  = party->GetMemberTargetIndex(0);
            const uint32_t pet = me != 0 && me < 2304 && ent->GetRawEntity(me) != nullptr ? ent->GetPetTargetIndex(me) : 0;
            auto* player       = mm->GetPlayer();
            if (petLog_.On()) // /fpui party petlog: one line per change of what decides the pet row
            {
                const bool raw = pet != 0 && pet < 2304 && ent->GetRawEntity(pet) != nullptr;
                char b[360]{};
                ::sprintf_s(b, "me %u -> pet index %u%s | name \"%s\" hp %u%% type %u spawn 0x%X render 0x%X claim 0x%X | player pet mp %u%% tp %u", me, pet,
                    raw ? "" : " (no entity)", raw && ent->GetName(pet) != nullptr ? ent->GetName(pet) : "", raw ? ent->GetHPPercent(pet) : 0u,
                    raw ? static_cast<unsigned>(ent->GetType(pet)) : 0u, raw ? static_cast<unsigned>(ent->GetSpawnFlags(pet)) : 0u,
                    raw ? static_cast<unsigned>(ent->GetRenderFlags0(pet)) : 0u, raw ? static_cast<unsigned>(ent->GetClaimStatus(pet)) : 0u,
                    player != nullptr ? player->GetPetMPPercent() : 0u, player != nullptr ? player->GetPetTP() : 0u);
                std::string line = b;
                // Monsters claimed by you (a charmed pet may show up here if the pet index stays 0).
                const uint32_t myId = party->GetMemberServerId(0);
                for (uint32_t e = 0; e < 0x400; ++e)
                    if (e != pet && ent->GetRawEntity(e) != nullptr && (ent->GetSpawnFlags(e) & 0x10u) != 0 && ent->GetHPPercent(e) > 0 &&
                        (ent->GetClaimStatus(e) & 0x00FFFFFFu) == (myId & 0x00FFFFFFu) && myId != 0)
                    {
                        char c[96]{};
                        ::sprintf_s(c, " | claimed by you: %u \"%s\" claim 0x%X", e, ent->GetName(e) != nullptr ? ent->GetName(e) : "", static_cast<unsigned>(ent->GetClaimStatus(e)));
                        line += c;
                    }
                if (line != lastPetLine_)
                {
                    lastPetLine_ = line;
                    petLog_.Write(::GetTickCount64(), line);
                }
            }
            if (pet != 0 && pet < 2304 && ent->GetRawEntity(pet) != nullptr && ent->GetHPPercent(pet) > 0 && ent->GetName(pet) != nullptr && player != nullptr)
            {
                const uint32_t sid = ent->GetServerId(pet);
                const uint8_t hpp = ent->GetHPPercent(pet), mpp = player->GetPetMPPercent();
                if (mpp > 0)
                    mpSeen_.insert(sid);
                M row{99, sid, ent->GetName(pet), "pet", hpp, mpp, player->GetPetTP(), hpp / 100.0f, mpp / 100.0f, mpSeen_.count(sid) != 0, false, false,
                    IsSelected(sel, pet, sid), false, false, true};
                ms.insert(ms.empty() ? ms.end() : ms.begin() + 1, row);
            }
        }
        rowsY_.clear();
        // Row height comes from the party window divided by six. Same height with fewer
        // members; the empty space stays at the bottom. Do not stretch rows to fill it.
        const float S = ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
        const double now = NowSec();
        auto p = mod::BeginPanel(ctx, gui, "##fpui_party", nullptr, docked_, ctx.layout.party, user_, locked_, 0.0f, false, ImGuiWindowFlags_NoScrollWithMouse);
        if (p.open)
        {
            const ImVec2 o = gui->GetWindowPos();
            const float w  = gui->GetWindowSize().x > 1.0f ? gui->GetWindowSize().x : ctx.layout.party.w;
            const float h  = gui->GetWindowSize().y > 1.0f ? gui->GetWindowSize().y : ctx.layout.party.h;
            // Modern (its own frame, ember::modern): fixed rows under the "PARTY (n/6)" tab. Otherwise six rows fill the panel.
            const bool modern = docked_ && ctx.layout.partyFrame.w > 0.0f;
            auto area         = ember::style::LayoutPartyArea(o, ImVec2(o.x + w, o.y + h), S);
            if (modern)
                area.rowH = std::floor(ember::T().S(ember::modern::rowH)), area.padY = 0.0f;
            const float rowH = area.rowH;
            panelX_ = o.x;
            // Members keep a row ahead of the pet. A full party of six plus a pet would
            // otherwise push the last member past the bottom of the module.
            std::vector<size_t> draw;
            draw.reserve(ms.size());
            size_t petAt = ms.size();
            for (size_t i = 0; i < ms.size(); ++i)
            {
                if (ms[i].pet)
                    petAt = i;
                else
                    draw.push_back(i);
            }
            if (petAt < ms.size() && draw.size() < static_cast<size_t>(ember::style::partyRow::membersMax))
                draw.insert(draw.begin() + (draw.empty() ? 0 : 1), petAt);
            if (draw.size() > static_cast<size_t>(ember::style::partyRow::membersMax))
                draw.resize(static_cast<size_t>(ember::style::partyRow::membersMax));
            gPartyRows = std::max(1, static_cast<int>(draw.size()));
            if (modern)
            {
                // The frame was sized from last frame's count: a member who just joined waits a frame for their row.
                const auto fits = static_cast<size_t>(std::max(1.0f, std::floor(ctx.layout.party.h / rowH + 0.5f)));
                if (draw.size() > fits)
                    draw.resize(fits);
                const Rect& fr = ctx.layout.partyFrame;
                char tab[24]{};
                ::sprintf_s(tab, "PARTY (%d/%d)", static_cast<int>(std::count_if(ms.begin(), ms.end(), [](const M& x) { return !x.pet; })),
                    ember::style::partyRow::membersMax);
                ember::PartyTab(ctx, gui, std::floor(fr.x + fr.w * 0.5f), fr.y - std::floor(ember::T().S(ember::modern::tabRise)), tab);
            }
            for (size_t n = 0; n < draw.size(); ++n)
            {
                const M& m    = ms[draw[n]];
                const float y = area.RowTop(static_cast<int>(n));
                const Cast* cast = nullptr;
                if (castBars_ && !m.pet)
                    if (auto ci = casts_.find(m.serverId); ci != casts_.end())
                    {
                        const Cast& cs = ci->second;
                        const bool live = cs.state == 0 ? now - cs.start < cs.dur + 1.0
                                                        : now - cs.endedAt < (cs.state == 1 ? 0.55 : cs.state == 2 ? 1.0 : 0.8);
                        if (live)
                            cast = &cs;
                    }
                const int hpPct = static_cast<int>(m.hpp * 100.0f + 0.5f);
                const int mpPct = static_cast<int>(m.mpp * 100.0f + 0.5f);
                ember::style::PartyMemberDraw row;
                row.name     = m.name.c_str();
                row.job      = cast != nullptr ? "" : m.job.c_str();
                row.inZone   = !m.otherZone;
                row.zone     = m.otherZone && m.zone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", m.zone) : nullptr;
                row.selected = m.target;
                row.leader   = m.leader;
                row.kind            = ember::style::PartyRowKind::Party;
                row.reserveBuffLane = false;
                if (m.pet)
                {
                    row.res = ember::style::PartyResourceFrom(hpPct, hpPct, 0, 0, static_cast<int>(m.tp), false);
                    if (m.hasMp)
                        row.res.mpFrac = m.mpp;
                }
                else
                    row.res = ember::style::PartyResourceFrom(static_cast<int>(m.hp), hpPct, static_cast<int>(m.mp), mpPct, static_cast<int>(m.tp), m.hasMp);
                // Either row style reports where its name and job line went: the cast bar and the sync icon follow.
                float nameX = 0, nameY = 0, nameH = 0, jobY = 0, barsX = 0, syncX = 0;
                const ImVec2 ra = area.RowA(static_cast<int>(n)), rb = area.RowB(static_cast<int>(n));
                if (modern)
                {
                    const auto g = DrawModernRow(ctx, gui, ra, rb, ToModern(m, row.zone), n + 1 < draw.size());
                    nameX = g.nameX, nameY = g.nameY, nameH = g.nameH, jobY = g.jobY, barsX = g.barsX, syncX = g.nameEnd + std::floor(4 * S);
                }
                else
                {
                    const auto g = ember::style::DrawPartyRow(gui, ra, rb, row, S, n == 0);
                    nameX = g.nameX, nameY = g.nameY, nameH = g.namePx, jobY = g.jobY, barsX = g.barX, syncX = g.leaderX;
                }
                rowsY_.push_back({m.slot, m.serverId, y, rowH});
                if (cast != nullptr)
                    DrawCast(ctx, gui, *cast, nameX, jobY, std::max(20.0f, barsX - nameX - 4.0f), 1.0f, now);
                if (m.sync)
                {
                    const float isz = 14.0f * S;
                    const float ix  = syncX;
                    const float iy  = nameY + (nameH - isz) * 0.5f;
                    if (ix + isz < barsX - 2.0f)
                        if (IDirect3DTexture8* tex = ctx.textures->File(ctx.resourceDir + "ember_dock\\icons\\sync.png"); tex != nullptr)
                            ui::ImageAt(gui, tex, ImVec2(ix, iy), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                }
                gui->SetCursorScreenPos(ImVec2(o.x, y));
                gui->PushID(static_cast<int>(n));
                if (gui->InvisibleButton("##member", ImVec2(w, std::max(1.0f, rowH - 1.0f))) && !demo)
                    ctx.core->GetChatManager()->QueueCommand(-1, m.pet ? "/ta <pet>" : ("/ta " + m.name).c_str());
                if (gui->IsItemHovered())
                {
                    char tip[160]{};
                    ::sprintf_s(tip, "%s%s%s  HP %u (%.0f%%)  MP %u (%.0f%%)  TP %u", m.name.c_str(), m.leader ? "  (leader)" : "", m.sync ? "  (level sync)" : "",
                        m.hp, m.hpp * 100.0f, m.mp, m.mpp * 100.0f, m.tp);
                    gui->SetTooltip("%s", tip);
                }
                gui->PopID();
            }
            if (ms.empty())
                ember::Text(gui, o, ember::T().dim, "No party data.");
            gui->SetCursorScreenPos(o);
            gui->Dummy(ImVec2(0, 0));
        }
        mod::EndPanel(p, &user_, docked_, ctx, "party");
        if (buffs_ && buffShown_ > 0)
            RenderFxLane(ctx, gui, demo);
    }

    // One line per member through the buff lane, anchored next to the party and flowing left:
    //   [debuffs] [+N] [lowest-priority buffs ... Haste Refresh Protect Shell] | Name
    // 18 px icons, 14 px when crowded; past that the lowest buffs fold into +N (hover: full list).
    void PartyModule::RenderFxLane(Context& ctx, host::Gui* gui, bool demo)
    {
        const auto& t    = ember::T();
        const Rect& lane = ctx.layout.buffLane;
        if (lane.w < 1.0f || rowsY_.empty() || buffShown_ <= 0)
            return;
        const double now = NowSec();
        // Your own effects carry real timers; the longest time seen is taken as the full duration.
        std::unordered_map<uint16_t, double> selfLeft;
        if (!demo)
            for (const auto& b : mod::PlayerBuffs(ctx))
                if (b.seconds > 0)
                {
                    selfLeft[b.id] = std::max(selfLeft[b.id], b.seconds);
                    double& top    = fxMax_[b.id];
                    if (b.seconds > top + 1.0 || top <= 0)
                        top = b.seconds; // new (or re-cast): this is the full length
                }
        std::vector<MemberFx> lines;
        for (size_t i = 0; i < rowsY_.size(); ++i)
        {
            const auto& r = rowsY_[i];
            if (demo)
            {
                lines.push_back(DemoFx(static_cast<int>(i), now));
                continue;
            }
            MemberFx m;
            // Other members: the game shares their icons but not the time left, so take the party buff timers
            // (songs, enhancing magic seen cast). Two icons of one buff (two Minuets) take its timers longest first.
            std::unordered_map<uint16_t, std::vector<std::pair<double, double>>> known;
            if (r.slot != 0)
            {
                for (const auto& b : ctx.partyBuffTimes)
                    if (b.memberId == r.serverId)
                        known[b.buff].push_back({b.left, b.total});
                for (auto& [buff, v] : known)
                    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            }
            std::unordered_map<uint16_t, size_t> used;
            for (const uint16_t id : mod::MemberBuffs(ctx, r.slot, r.serverId))
            {
                const bool deb = IsDebuff(id);
                double left = -1, total = 0;
                if (r.slot == 0)
                {
                    if (auto it = selfLeft.find(id); it != selfLeft.end())
                        left = it->second, total = fxMax_[id];
                }
                else if (auto it = known.find(id); it != known.end() && used[id] < it->second.size())
                {
                    const auto& [l, tot] = it->second[used[id]++];
                    left = l, total = tot;
                }
                (deb ? m.debuffs : m.buffs).push_back({id, deb, Prio(id, deb), left, total});
            }
            SortFx(m.buffs);
            SortFx(m.debuffs);
            lines.push_back(std::move(m));
        }

        gui->SetNextWindowPos(ImVec2(lane.x, lane.y), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(lane.w + t.S(t.laneGapRight), lane.h), ImGuiCond_Always);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar;
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const ImVec2 mouse = gui->GetIO().MousePos;
        int hoverPill = -1;
        ImVec2 pillA, pillB;
        if (gui->Begin("##fpui_fxlane", nullptr, f))
        {
            const float g = t.S(t.iconGap), th = std::max(1.0f, t.S(t.timerH)), tg = t.S(t.timerGap);
            const std::string* tip = nullptr;
            std::string tipText;
            for (size_t i = 0; i < lines.size(); ++i)
            {
                const auto& r = rowsY_[i];
                const auto& m = lines[i];
                if (i > 0 && ctx.white != nullptr)
                    ui::ImageAt(gui, ctx.white, ImVec2(lane.x, r.y), ImVec2(lane.w + t.S(t.laneGapRight), 1), ImVec2(0, 0), ImVec2(1, 1), t.rowSep);
                const LineFit fit = FitLine(static_cast<int>(m.buffs.size()), static_cast<int>(m.debuffs.size()), lane.w, t, buffShown_);
                const float sz = fit.size;
                const float y  = r.y + (r.h - sz - tg - th) * 0.5f;
                float x        = lane.x + lane.w;
                auto icon = [&](const Fx& e) {
                    x -= sz;
                    DrawFx(ctx, gui, ImVec2(x, y), sz, e, now);
                    if (mouse.x >= x && mouse.x < x + sz && mouse.y >= y && mouse.y < y + sz + tg + th)
                    {
                        char b[96]{};
                        if (e.left >= 0)
                            ::sprintf_s(b, "%s  %d:%02d", mod::BuffName(ctx, e.id).c_str(), static_cast<int>(e.left) / 60, static_cast<int>(e.left) % 60);
                        else
                            ::sprintf_s(b, "%s", mod::BuffName(ctx, e.id).c_str());
                        tipText = b;
                        tip     = &tipText;
                    }
                    x -= g;
                };
                for (int k = 0; k < fit.showDebuff; ++k)
                    icon(m.debuffs[static_cast<size_t>(k)]);
                for (int k = 0; k < fit.showBuff; ++k)
                    icon(m.buffs[static_cast<size_t>(k)]);
                if (fit.collapsed > 0)
                {
                    const float pw = sz + t.S(t.overflowExtra);
                    x -= pw;
                    const ImVec2 a(x, y), b(x + pw, y + sz);
                    ember::RoundRect(gui, a, ImVec2(pw, sz), t.overflowFill, t.overflowEdge, sz * 0.5f, 1.0f);
                    char n[8]{};
                    ::sprintf_s(n, "+%d", fit.collapsed);
                    gui->PushFont(nullptr, std::max(9.0f, sz * 0.72f));
                    ember::TextCenter(gui, a.x + pw * 0.5f, a.y + (sz - gui->GetTextLineHeight()) * 0.5f, t.overflowText, n);
                    gui->PopFont();
                    if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y)
                        hoverPill = static_cast<int>(i), pillA = a, pillB = b;
                    x -= g;
                }
            }
            if (tip != nullptr && hoverPill < 0 && popMember_ < 0)
                gui->SetTooltip("%s", tip->c_str());
        }
        gui->Dummy(ImVec2(0, 0));
        gui->End();
        gui->PopStyleVar();

        // +N popup: opens after 150 ms on the pill, stays while the mouse is on the pill or the popup,
        // closes 200 ms after it leaves.
        if (hoverPill >= 0)
        {
            if (popHoverMember_ != hoverPill)
                popHoverMember_ = hoverPill, popHoverSince_ = now;
            if (now - popHoverSince_ >= 0.15)
                popMember_ = hoverPill, popA_ = pillA, popB_ = pillB, popLast_ = now;
        }
        else
            popHoverMember_ = -1;
        if (popMember_ < 0 || popMember_ >= static_cast<int>(lines.size()))
        {
            popMember_ = -1;
            return;
        }
        const auto& m = lines[static_cast<size_t>(popMember_)];
        std::vector<const Fx*> all;
        for (const auto& e : m.buffs)
            all.push_back(&e);
        for (const auto& e : m.debuffs)
            all.push_back(&e);
        const int cols = std::max(1, t.popupMaxCols), n = static_cast<int>(all.size()), rows = (n + cols - 1) / cols;
        const float sz = t.S(t.iconSize), g = t.S(4), pad = t.S(8), head = t.S(16), rowStep = sz + t.S(6) + g;
        const float pw = cols * (sz + g) - g + 2 * pad, ph = rows * rowStep - g + 2 * pad + head;
        const ImVec2 a(std::clamp(popA_.x, 4.0f, ctx.layout.screenW - pw - 4.0f), std::max(4.0f, popA_.y - ph - t.S(6)));
        const bool over = (mouse.x >= a.x && mouse.x < a.x + pw && mouse.y >= a.y && mouse.y < a.y + ph) ||
                          (mouse.x >= popA_.x && mouse.x < popB_.x && mouse.y >= popA_.y && mouse.y < popB_.y);
        if (over)
            popLast_ = now;
        else if (now - popLast_ > 0.2)
        {
            popMember_ = -1;
            return;
        }
        // A tooltip window: ImGui always draws tooltips above every other window.
        gui->SetNextWindowPos(a, ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(pw, ph), ImGuiCond_Always);
        gui->PushStyleColor(ImGuiCol_PopupBg, ToVec4(Rgba{t.glass.r, t.glass.g, t.glass.b, 0.96f}));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(t.edge));
        gui->PushStyleVar(ImGuiStyleVar_PopupRounding, t.S(10));
        gui->PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (gui->BeginTooltip())
        {
            const std::string who = popMember_ < static_cast<int>(rowsY_.size()) && !demo
                                        ? std::string(ctx.core->GetMemoryManager()->GetParty()->GetMemberName(rowsY_[static_cast<size_t>(popMember_)].slot))
                                        : "Effects";
            ember::Text(gui, ImVec2(a.x + pad, a.y + pad - t.S(2)), t.amber, who.c_str());
            for (int i = 0; i < n; ++i)
                DrawFx(ctx, gui, ImVec2(a.x + pad + static_cast<float>(i % cols) * (sz + g), a.y + pad + head + static_cast<float>(i / cols) * rowStep), sz,
                    *all[static_cast<size_t>(i)], now);
            gui->SetCursorScreenPos(a);
            gui->Dummy(ImVec2(pw, ph));
            gui->EndTooltip();
        }
        gui->PopStyleVar(3);
        gui->PopStyleColor(2);
    }

    namespace
    {
        // Spell colour by type (wiring P9): cure / regen / raise, damage, enfeeble, song, ninjutsu, other magic.
        auto SpellColor(const host::Spell* s) -> Rgba
        {
            if (s == nullptr)
                return ember::Hex(0xf3e9d8ff);
            switch (s->Skill)
            {
            case 33: return ember::Hex(0x7fd6c0ff);      // healing
            case 32: case 36: return ember::Hex(0xcf733eff); // divine, elemental
            case 37: return ember::Hex(0xa77be0ff);      // dark (drains, absorbs, bio)
            case 35: return ember::Hex(0xa77be0ff);      // enfeebling
            case 40: return ember::Hex(0xe6b479ff);      // singing
            case 39: return ember::Hex(0xf2c45aff);      // ninjutsu
            default: return ember::Hex(0xf3e9d8ff);
            }
        }
    } // namespace

    // Party cast bars. Ability flashes stay here: a weapon skill is both an instant flash and a cast
    // finish, and it must not land as a spell. Spell start, interrupt, and finish go through
    // actorcast::Classify. Duration and colour stay the party's own (resource cast time / 4, default
    // 2 s, SpellColor), not the shared cast log's clamped estimate.
    void PartyModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (id != 0x028 || data == nullptr || !castBars_ || ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        const uint32_t actor    = p.actor;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        bool member = false;
        for (uint32_t i = 0; i < 6 && !member; ++i)
            member = party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == actor;
        if (!member)
            return;
        const uint32_t category = p.category;
        auto* res = ctx.core->GetResourceManager();
        const double now = NowSec();
        if (category == action::kWeaponSkill || category == action::kJobAbility || category == 14 || category == 15)
        {
            host::Ability* ab = res->GetAbilityById(category == action::kWeaponSkill ? p.paramWide : p.paramWide + 0x200);
            if (ab == nullptr || ab->Name[0] == nullptr || ab->Name[0][0] == '\0')
                return;
            Cast& c = casts_[actor];
            c.name  = ab->Name[0];
            c.color = ember::Hex(0xf2c45aff);
            c.state = 3, c.start = now, c.endedAt = now, c.dur = 0.01;
            return;
        }
        const actorcast::Event ev = actorcast::Classify(p);
        if (ev == actorcast::Event::Interrupted && category == action::kSpellStart)
        {
            const auto it = casts_.find(actor);
            if (it != casts_.end() && it->second.state == 0 && it->second.dur > 0)
                it->second.state = 2, it->second.endedAt = now;
            return;
        }
        if (ev == actorcast::Event::SpellStart)
        {
            host::Spell* s = res->GetSpellById(p.firstAction.param);
            Cast& c   = casts_[actor];
            c.name    = s != nullptr && s->Name[0] != nullptr && s->Name[0][0] != '\0' ? s->Name[0] : "Casting";
            c.color   = SpellColor(s);
            c.start   = now;
            c.dur     = s != nullptr && s->CastTime > 0 ? s->CastTime / 4.0 : 2.0; // no Fast Cast: an estimate, the finish ends it
            c.state   = 0;
            c.endedAt = 0;
            return;
        }
        if (ev == actorcast::Event::Finished && category == action::kSpellFinish)
        {
            host::Spell* s = res->GetSpellById(p.paramWide);
            Cast& c   = casts_[actor];
            if (c.state != 0 || c.dur <= 0)
            {
                c.name  = s != nullptr && s->Name[0] != nullptr ? s->Name[0] : c.name;
                c.color = SpellColor(s);
            }
            c.state = 1, c.endedAt = now;
            c.dur   = std::max(c.dur, 0.01);
        }
    }

    // One member's cast in place of the job line: name in its colour, time left at the right, a progress line under it.
    void PartyModule::DrawCast(Context& ctx, host::Gui* gui, const Cast& cs, float x, float y, float w, float a, double now)
    {
        const auto& t = ember::T();
        float frac = 1.0f, alpha = a;
        Rgba line  = cs.color;
        std::string label = cs.name, right;
        const double since = now - cs.endedAt;
        switch (cs.state)
        {
        case 0:
        {
            frac = static_cast<float>(std::clamp((now - cs.start) / cs.dur, 0.0, 1.0));
            char b[16]{};
            ::sprintf_s(b, "%.1f", std::max(0.0, cs.dur - (now - cs.start)));
            right = b;
            break;
        }
        case 1: // completed: ivory line + glow 0.25 s, then fade over 0.3 s
            line = t.ivory;
            alpha *= since < 0.25 ? 1.0f : static_cast<float>(std::clamp(1.0 - (since - 0.25) / 0.3, 0.0, 1.0));
            break;
        case 2: // interrupted: red, held 0.4 s, faded over 0.6 s
            line  = ember::Hex(0xe5482fff);
            label = "Interrupted";
            alpha *= since < 0.4 ? 1.0f : static_cast<float>(std::clamp(1.0 - (since - 0.4) / 0.6, 0.0, 1.0));
            break;
        default: // ability / weapon skill: full gold line, faded over 0.8 s
            alpha *= static_cast<float>(std::clamp(1.0 - since / 0.8, 0.0, 1.0));
            break;
        }
        if (alpha <= 0.01f)
            return;
        const Rgba nameCol = cs.state == 2 ? line : cs.color;
        gui->PushFont(nullptr, std::max(9.0f, t.S(10)));
        const float textH = gui->GetTextLineHeight();
        ember::Text(gui, ImVec2(x, y), Rgba{nameCol.r, nameCol.g, nameCol.b, alpha}, label.c_str());
        if (!right.empty())
        {
            gui->PushFont(nullptr, std::max(8.0f, t.S(9)));
            ember::TextRight(gui, x + w, y + t.S(1), Rgba{t.dim.r, t.dim.g, t.dim.b, alpha}, right.c_str());
            gui->PopFont();
        }
        gui->PopFont();
        const float ly = y + textH + t.S(1), lh = std::max(2.0f, t.S(3));
        ember::RoundRect(gui, ImVec2(x, ly), ImVec2(w, lh), Rgba{0.039f, 0.047f, 0.094f, 0.78f * alpha}, Rgba{0, 0, 0, 0}, lh * 0.5f, 0.0f);
        const bool glow = cs.state == 2 || cs.state == 3 || (cs.state == 1 && since < 0.25);
        if (glow)
            ember::RoundRect(gui, ImVec2(x - t.S(1), ly - t.S(1.5f)), ImVec2(w * frac + t.S(2), lh + t.S(3)), Rgba{line.r, line.g, line.b, 0.30f * alpha},
                Rgba{0, 0, 0, 0}, (lh + t.S(3)) * 0.5f, 0.0f);
        if (frac > 0.0f)
            ember::RoundRect(gui, ImVec2(x, ly), ImVec2(std::max(lh, w * frac), lh), Rgba{line.r, line.g, line.b, alpha}, Rgba{0, 0, 0, 0}, lh * 0.5f, 0.0f);
        (void)ctx;
    }

    void PartyModule::Load(host::Config* cfg, const char* alias)
    {
        mod::LoadDock(cfg, alias, "party", show_, docked_, locked_, user_);
        buffs_  = cfg->GetBool(alias, "party", "buffs", buffs_);
        footer_ = cfg->GetBool(alias, "party", "footer", footer_);
        castBars_ = cfg->GetBool(alias, "party", "castBars", castBars_);
        buffShown_ = std::clamp(cfg->GetInt32(alias, "party", "buffShown", buffShown_), 0, 16);
        NoteBuffSlots();
    }
    void PartyModule::Save(host::Config* cfg, const char* alias) const
    {
        mod::SaveDock(cfg, alias, "party", show_, docked_, locked_, user_);
        ui::SetB(cfg, alias, "party", "buffs", buffs_);
        ui::SetB(cfg, alias, "party", "footer", footer_);
        ui::SetB(cfg, alias, "party", "castBars", castBars_);
        ui::SetI(cfg, alias, "party", "buffShown", buffShown_);
    }

    auto PartyModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        if (!args.empty() && ui::Lower(args[0]) == "fxdemo")
        {
            testUntil_ = NowSec() + 30.0; // sample party + effect lines (4, 17, 6, 13, 35, 4 effects) for 30 s
            ctx.Print("Party: effects demo for 30 seconds.");
            return true;
        }
        if (!args.empty() && ui::Lower(args[0]) == "petlog")
        {
            const bool want = ui::OnOff(args.size() > 1 ? args[1] : std::string(), petLog_.On());
            if (want && !petLog_.On())
                lastPetLine_.clear();
            ctx.Print(tracelog::Switch(petLog_, want,
                tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_pet.log"), "Party pet log", "Your pet row's inputs. /fpui party petlog again to stop."));
            return true;
        }
        if (!args.empty() && ui::Lower(args[0]) == "test")
        {
            testUntil_ = NowSec() + 20.0; // sample party for 20 seconds (Ember Dock party)
            return true;
        }
        return mod::DockCommand(ctx, "party", args, show_, docked_, locked_);
    }

    void PartyModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        mod::DockSettings(g, ctx, show_, docked_, locked_);
        bool ch = g.Toggle("Buff icons", "Show buff and debuff icons in the lane beside each name.", buffs_);
        ch |= g.Slider("Icons beside names", "How many buff and debuff icons sit beside each name. Debuffs stay nearest the name. Extra effects fold into +N. Width past this count goes back to chat. 0 hides the lane.", buffShown_, 0, 16);
        ch |= g.Toggle("Out-of-zone lines", "Members in another zone at the bottom, one line each with their zone (Ember Dock).", footer_);
        ch |= g.Toggle("Cast bars", "While a member casts, their job line shows the spell (coloured by type), the time left and a progress line; "
                                    "abilities and weapon skills flash their name. Cast times are the spell's base time (no Fast Cast).", castBars_);
        if (ch)
        {
            NoteBuffSlots();
            ctx.MarkDirty();
        }
    }

    void PartyModule::Render(Context& ctx, host::Gui* gui)
    {
        NoteBuffSlots();
        gPartyFramed = show_ && docked_;
        if (!show_)
            return;
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        if (party == nullptr)
            return;
        if (ember::On() && docked_)
        {
            RenderEmber(ctx, gui);
            return;
        }
        const Palette& c = *ctx.palette;
        rowsY_.clear();
        auto p = mod::BeginPanel(ctx, gui, "##fpui_party", nullptr, docked_, ctx.layout.party, user_, locked_, 0.85f, true);
        if (p.open)
        {
            panelX_ = gui->GetWindowPos().x; // the buff icons flow left from here
            const uint16_t myZone = party->GetMemberZone(0);
            const Selection sel   = CurrentSelection(ctx.core, mm->GetTarget(), mm->GetEntity(), party);
            int shown = 0;
            for (uint32_t i = 0; i < 6; ++i) // your party; alliance parties have their own panels
            {
                if (party->GetMemberIsActive(i) == 0)
                    continue;
                const char* name = party->GetMemberName(i);
                if (name == nullptr || name[0] == '\0')
                    continue;
                ++shown;
                const bool targeted = IsSelected(sel, party->GetMemberTargetIndex(i), party->GetMemberServerId(i));
                const ImVec2 rowTop = gui->GetCursorScreenPos();
                gui->PushID(static_cast<int>(i));
                gui->TextColored(ToVec4(targeted || i == 0 ? art::gold_hi : art::amber), "%s", name);
                gui->SameLine(std::max(110.0f, gui->GetContentRegionAvail().x * 0.55f));
                const uint8_t mj = party->GetMemberMainJob(i), sj = party->GetMemberSubJob(i);
                if (sj != 0)
                    gui->TextColored(ToVec4(c.muted), "%s%u/%s%u", JobName(mj), party->GetMemberMainJobLevel(i), JobName(sj),
                        party->GetMemberSubJobLevel(i));
                else
                    gui->TextColored(ToVec4(c.muted), "%s%u", JobName(mj), party->GetMemberMainJobLevel(i));
                if (party->GetMemberZone(i) != myZone)
                {
                    const char* zn = party->GetMemberZone(i) != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", party->GetMemberZone(i)) : nullptr;
                    gui->TextColored(ToVec4(c.faint), "(%s)", zn != nullptr && zn[0] != '\0' ? zn : "other zone");
                }
                else
                {
                    const float hp = static_cast<float>(party->GetMemberHPPercent(i)) / 100.0f;
                    const float mp = static_cast<float>(party->GetMemberMPPercent(i)) / 100.0f;
                    const uint32_t tp = party->GetMemberTP(i);
                    char ov[32]{};
                    ::sprintf_s(ov, "%u", party->GetMemberHP(i));
                    ArtBar(ctx, gui, hp, hp > 0.25f ? "fill_hp_green" : "fill_hp_red", hp > 0.5f ? c.success : c.danger, 12, ov, hex(hptext::Color(hp)));
                    ::sprintf_s(ov, "%u", party->GetMemberMP(i));
                    ArtBar(ctx, gui, mp, "fill_mp_blue", art::orb_cyan, 9, "");
                    if (gui->IsItemHovered())
                        gui->SetTooltip("%s MP", ov);
                    ArtBar(ctx, gui, static_cast<float>(tp) / 3000.0f, "fill_tp_gold", art::gold_hi, 5, "");
                    if (gui->IsItemHovered())
                        gui->SetTooltip("%u TP", tp);
                }
                const float rowH = std::max(1.0f, gui->GetCursorScreenPos().y - rowTop.y);
                rowsY_.push_back({i, party->GetMemberServerId(i), rowTop.y, rowH}); // RenderBuffs lines up with this row
                if (targeted && ctx.white != nullptr)
                    ui::ImageAt(gui, ctx.white, rowTop, ImVec2(3.0f, rowH), ImVec2(0, 0), ImVec2(1, 1), art::gold_hi, 1.0f);
                gui->PopID();
            }
            if (shown == 0)
                gui->TextDisabled("No party data.");
        }
        mod::EndPanel(p, &user_, docked_, ctx, "party");
        RenderBuffs(ctx, gui);
    }
} // namespace farplaneui
