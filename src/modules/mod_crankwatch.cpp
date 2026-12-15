/**
 * Farplane UI - CrankWatch: a cinematic weapon skill tracker, rebuilt from VelnerXI's CrankWatch v2.0 for Windower
 * (twitch.tv/VelnerXI). Same layout and behaviour; Ashita / FarplaneUI code, fed by action packets instead of chat lines.
 *
 *   Last WS: <name>          your last weapon skill
 *   12,345                   its damage, coloured by size (10k blue, 50k gold "BIG HIT!", 80k red "MASSIVE HIT!!",
 *                            99,999 purple "CRANKED!!!" / "CRANKED x N"); a miss is a grey shaking WHIFF ("LOL")
 *   Avg: 9,876  (arrow)      average of your weapon skills; the arrow compares the last 5 with the 20 before
 *   [bar] SC Window: Wait / GO!!   the skillchain window on your target: red while it can't be closed yet (3 s), green
 *                            while it can (7 s after an opener, a second less each step); "Chain: N" beside it
 *   Chain 2: Fusion (Fire, Light)  the last skillchain; "SC Bonus: N!!" and "MB: N!!" popups
 * Ember Glass look (2026-12-05): Cinzel caps for names and labels, Oxanium Bold for numbers, a glow in the tier colour
 * from BIG HIT up, a glass SC window bar, and a CRITICAL stamp when the weapon skill crit. The crit is bit 0x02 of the
 * action's 7-bit info field (LandSandBoat ActionInfo::CriticalHit = 2, packed first in that field; retail sets it on
 * weapon skills too, LSB PR #8715). Older servers leave it clear: /fpui crankwatch debug prints the raw field to check.
 * Sources: 0x028 category 3 (weapon skills: yours for the damage; party / alliance ones on your target for the window),
 * a weapon skill's additional effect (proc 1-16 = the skillchain, its param the bonus damage), category 4 message 252
 * (your magic bursts). The HUD appears with your first weapon skill, holds, then fades.
 */
#include "common.hpp"
#include "../ember.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace farplaneui
{
    namespace
    {
        auto NowS(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        auto Commas(uint64_t n) -> std::string
        {
            std::string s = std::to_string(n);
            for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
                s.insert(static_cast<size_t>(i), ",");
            return s;
        }
        auto C(int r, int g, int b, float a = 1.0f) -> Rgba { return Rgba{r / 255.0f, g / 255.0f, b / 255.0f, a}; }
        // Damage colour by size (CrankWatch get_damage_style), on this server's tiers: t[0] blue, t[1] gold, t[2] red,
        // t[3] purple. The original thresholds (10k / 50k / 80k / 99,999) are retail damage at level 99; at this era's
        // levels every hit stayed white and no flair ever showed (user, 2026-11-07).
        auto DamageColor(uint64_t d, const int (&t)[4]) -> Rgba
        {
            return d >= static_cast<uint64_t>(t[3]) ? C(180, 100, 255) : d >= static_cast<uint64_t>(t[2]) ? C(255, 70, 70)
                 : d >= static_cast<uint64_t>(t[1]) ? C(255, 215, 0)  : d >= static_cast<uint64_t>(t[0]) ? C(100, 170, 255) : C(255, 255, 255);
        }
        // Skillchain proc kind (ActionProcSkillChain 1-16) -> name, elements, colour (CrankWatch element colours / blends).
        struct Sc
        {
            const char* name;
            const char* elems;
            int r, g, b;
        };
        constexpr Sc kSc[17] = {{"", "", 255, 255, 255}, {"Light", "Fire, Wind, Thunder, Light", 245, 245, 220},
            {"Darkness", "Earth, Water, Ice, Darkness", 180, 100, 255}, {"Gravitation", "Earth, Darkness", 205, 155, 168},
            {"Fragmentation", "Wind, Thunder", 153, 200, 178}, {"Distortion", "Ice, Water", 83, 158, 255}, {"Fusion", "Fire, Light", 250, 158, 145},
            {"Compression", "Darkness", 180, 100, 255}, {"Liquefaction", "Fire", 255, 70, 70}, {"Induration", "Ice", 120, 220, 255},
            {"Reverberation", "Water", 45, 95, 255}, {"Transfixion", "Light", 245, 245, 220}, {"Scission", "Earth", 230, 210, 80},
            {"Detonation", "Wind", 100, 255, 100}, {"Impaction", "Thunder", 205, 145, 255}, {"Radiance", "Fire, Wind, Thunder, Light", 245, 245, 220},
            {"Umbra", "Earth, Water, Ice, Darkness", 180, 100, 255}};
        auto Shake(double start, double dur, float strength, double now) -> float
        {
            if (start <= 0)
                return 0.0f;
            const double t = (now - start) / std::max(dur, 0.01);
            return t >= 1.0 ? 0.0f : static_cast<float>(std::sin(t * 60.0) * strength * (1.0 - t));
        }
    } // namespace

    void CrankWatchModule::Commit(const std::string& ws, bool whiff, uint64_t dmg, bool mine, bool crit)
    {
        const double now = NowS();
        whiff_  = whiff;
        crit_   = crit && !whiff;
        critAt_ = crit_ ? now : 0;
        // Average, trend and the CRANKED streak are yours only; party weapon skills show their hit and flair.
        if (!whiff && mine)
        {
            total_ += dmg, ++count_;
            recent_.push_back(dmg);
            if (recent_.size() > 25)
                recent_.erase(recent_.begin());
            // Trend: after 10 hits, the last 5 against the 20 before (2 % either way).
            trend_ = 0;
            const size_t n = recent_.size();
            if (n >= 10)
            {
                const size_t rc = std::min<size_t>(5, n / 2), pc = std::min<size_t>(20, n - rc);
                double rs = 0, ps = 0;
                for (size_t i = n - rc; i < n; ++i)
                    rs += static_cast<double>(recent_[i]);
                for (size_t i = n - rc - pc; i < n - rc; ++i)
                    ps += static_cast<double>(recent_[i]);
                const double ra = rs / static_cast<double>(rc), pa = ps / static_cast<double>(std::max<size_t>(pc, 1));
                trend_ = ra > pa * 1.02 ? 1 : ra < pa * 0.98 ? -1 : 2;
            }
        }
        if (mine)
            cranked_ = !whiff && dmg >= static_cast<uint64_t>(tier_[3]) ? cranked_ + 1 : 0;
        lastWs_  = ws;
        lastDmg_ = dmg;
        shownAt_ = now;
        popAt_   = whiff ? 0 : now;
        shakeAt_ = whiff ? now : 0;
        // Flair: BIG HIT / MASSIVE HIT / CRANKED / LOL.
        flair_.clear();
        if (whiff)
            flair_ = "LOL";
        else if (dmg >= static_cast<uint64_t>(tier_[3]))
            flair_ = !mine || cranked_ <= 1 ? "CRANKED!!!" : "CRANKED x " + std::to_string(cranked_);
        else if (dmg >= static_cast<uint64_t>(tier_[2]))
            flair_ = "MASSIVE HIT!!";
        else if (dmg >= static_cast<uint64_t>(tier_[1]))
            flair_ = "BIG HIT!";
        flairAt_ = flair_.empty() ? 0 : now;
        flairColor_ = whiff ? C(180, 180, 180) : DamageColor(dmg, tier_);
    }

    void CrankWatchModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (!show_ || id != 0x028 || data == nullptr || ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        const uint32_t actor = p.actor, category = p.category, action = p.param;
        if (category != 3 && category != 4)
            return;
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm->GetParty();
        const uint32_t me = party->GetMemberServerId(0);
        bool ours = actor == me;
        for (uint32_t i = 1; i < 18 && !ours; ++i)
            ours = party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == actor;
        if (!ours || p.targetCount == 0)
            return;
        // First target, first action (fixed offsets): message, param (damage), additional effect (skillchain).
        const uint32_t target = p.firstTargetId;
        const action::Action& first = p.firstAction;
        const uint32_t param = first.param, msg = first.message;
        uint32_t scKind = 0, scDmg = 0;
        if (first.hasAdd)
        {
            const uint32_t kind = first.addKind, ap = first.addParam, am = first.addMessage;
            if (mod::IsSkillchainMessage(am) && kind < 17)
                scKind = kind, scDmg = ap;
        }
        const double now = NowS();
        if (category == 4)
        {
            if (actor == me && mbOn_ && (msg == 252 || msg == 265 || msg == 274 || msg == 379 || msg == 747 || msg == 748))
                mbValue_ = param, mbAt_ = now;
            return;
        }
        // Weapon skill: yours, and with "Party weapon skills" on anyone in your party (slots 1-5), labelled with who.
        bool inParty = actor == me;
        for (uint32_t i = 1; i < 6 && !inParty && partyWs_; ++i)
            inParty = party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == actor;
        if (inParty)
        {
            host::Ability* ab = ctx.core->GetResourceManager()->GetAbilityById(action);
            std::string name = ab != nullptr && ab->Name[0] != nullptr ? ab->Name[0] : "Weapon Skill";
            if (actor != me)
            {
                for (uint32_t i = 1; i < 6; ++i)
                    if (party->GetMemberServerId(i) == actor && party->GetMemberName(i) != nullptr)
                        name = std::string(party->GetMemberName(i)) + ": " + name;
            }
            const bool miss = mod::IsWsNoEffect(msg);
            const bool crit = (first.effect & 0x02u) != 0;
            if (debug_)
            {
                char info[96]{};
                std::snprintf(info, sizeof(info), "CrankWatch: ws %u msg %u dmg %u info 0x%02X reaction %u%s", action, msg, param,
                    static_cast<unsigned>(first.effect), static_cast<unsigned>(first.reaction), crit ? " (crit)" : "");
                ctx.Print(info);
            }
            Commit(name, miss, miss ? 0 : param, actor == me, crit);
        }
        // Skillchain window on that target (anyone in the party / alliance): a landed chain steps it on, else it opens again.
        if (scOn_ && !mod::IsWsNoEffect(msg)) // same rule as the Skillchain window
        {
            if (scKind != 0)
            {
                barStep_ = barTarget_ == target && now < barClose_ ? std::min(barStep_ + 1, 5) : 2;
                ++chain_;
                chainName_ = scKind, chainAt_ = now, chainShakeAt_ = scKind >= 15 ? now : 0;
                bonus_ = scDmg, bonusAt_ = now; // shown even at 0 (immune / resisted targets still confirm the chain)
            }
            else
                barStep_ = 1, chain_ = 0;
            barTarget_ = target;
            barStart_  = now;
            barOpen_   = now + 3.0;
            barClose_  = barOpen_ + std::max(1.0, 8.0 - barStep_);
            barWaiting_ = true;
            barShakeAt_ = 0;
        }
    }

    void CrankWatchModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_)
            return;
        const double now = NowS();
        // Visibility: fade in 0.3 s after a weapon skill, hold, fade out 5 s.
        if (shownAt_ <= 0 && now >= testUntil_)
            return;
        const double since = now - shownAt_;
        float alpha = 1.0f;
        if (since < 0.3)
            alpha = static_cast<float>(since / 0.3);
        else if (since > hold_ + 0.3)
            alpha = static_cast<float>(std::clamp(1.0 - (since - hold_ - 0.3) / 5.0, 0.0, 1.0));
        if (now < testUntil_)
            alpha = 1.0f;
        if (alpha <= 0.0f)
            return;
        // The window stops with its target: changed, gone or dead.
        auto* mm  = ctx.core->GetMemoryManager();
        auto* ent = mm->GetEntity();
        if (barClose_ > 0 && now < barClose_)
        {
            auto* tgt = mm->GetTarget();
            const uint32_t ti = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
            const uint32_t tsid = ti != 0 && ti < 2304 && ent->GetRawEntity(ti) != nullptr ? ent->GetServerId(ti) : 0;
            const uint16_t bi = static_cast<uint16_t>(barTarget_ & 0xFFF);
            const bool dead = (barTarget_ & 0xFF000000u) == 0x01000000u && (ent->GetRawEntity(bi) == nullptr || ent->GetHPPercent(bi) == 0);
            if ((tsid != 0 && tsid != barTarget_) || dead)
                barClose_ = 0, chain_ = 0;
        }
        else if (barClose_ > 0)
            barClose_ = 0, chain_ = 0;

        const float k  = ctx.layout.screenH / 1080.0f * scale_;
        const float cx = posX_ >= 0 ? posX_ * ctx.layout.screenW : ctx.layout.screenW * 0.77f;
        const float cy = posY_ >= 0 ? posY_ * ctx.layout.screenH : ctx.layout.screenH * 0.50f;
        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(ctx.layout.screenW, ctx.layout.screenH), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
        if (gui->Begin("##fpui_crankwatch", nullptr, f))
        {
            // Ember Glass faces: Cinzel for names and labels (caps, tracked), Oxanium Bold for numbers. ImGui can't blur, so
            // the outline and the glow are faint copies of the text around it (the combat text uses the same recipe).
            enum class Face
            {
                Number,
                Title,   // Cinzel SemiBold caps: weapon skill, flair, skillchain name
                Label    // Cinzel Regular caps: small muted labels
            };
            struct Dir
            {
                float x, y;
            };
            static const auto ring = [](int n) {
                std::vector<Dir> d(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i)
                    d[static_cast<size_t>(i)] = Dir{std::cos(6.2831853f * static_cast<float>(i) / static_cast<float>(n)),
                        std::sin(6.2831853f * static_cast<float>(i) / static_cast<float>(n))};
                return d;
            };
            static const std::vector<Dir> d8 = ring(8), d12 = ring(12), d16 = ring(16);
            struct GlowRing
            {
                float radius, alpha;
                const std::vector<Dir>* dirs;
            };
            static const GlowRing kGlow[] = {{0.42f, 0.07f, &d16}, {0.30f, 0.10f, &d16}, {0.19f, 0.14f, &d12}, {0.10f, 0.18f, &d8}};
            const Rgba outline = ember::Hex(0x101324dc);
            auto push = [&](Face face, float px) {
                cfg::PushFont(gui, face == Face::Number ? cfg::Font::NumBold : face == Face::Title ? cfg::Font::Title : cfg::Font::Caps, std::max(8.0f, px));
            };
            auto measure = [&](const char* s, float px, Face face) {
                push(face, px);
                const float w = face == Face::Number ? gui->CalcTextSize(s).x : cfg::TrackedWidth(gui, s, std::max(8.0f, px) * 0.12f);
                cfg::PopFont(gui);
                return w;
            };
            // Draws s at (x, y) with an outline and, when glow is set, an aura; returns its width.
            auto text = [&](float x, float y, float px, const Rgba& col, const char* s, float a, Face face, const Rgba* glow = nullptr) {
                px = std::max(8.0f, px);
                push(face, px);
                const float track = face == Face::Number ? 0.0f : px * 0.12f;
                const float w     = face == Face::Number ? gui->CalcTextSize(s).x : cfg::TrackedWidth(gui, s, track);
                auto draw = [&](float dx, float dy, const Rgba& c) {
                    if (face == Face::Number)
                        ember::Text(gui, ImVec2(x + dx, y + dy), c, s);
                    else
                        cfg::TrackedText(gui, ImVec2(x + dx, y + dy), c, s, track);
                };
                if (glow != nullptr)
                {
                    const Rgba g{glow->r + (1.0f - glow->r) * 0.12f, glow->g + (1.0f - glow->g) * 0.12f, glow->b + (1.0f - glow->b) * 0.12f, 1.0f};
                    const float reach = std::min(px, 52.0f * k); // the aura stops growing on very big numbers (it turns boxy)
                    for (const auto& r : kGlow)
                        for (const auto& d : *r.dirs)
                            draw(d.x * r.radius * reach, d.y * r.radius * reach, Rgba{g.r, g.g, g.b, r.alpha * a});
                }
                const float ro = std::min(3.5f * k, std::max(1.5f, px * 0.055f));
                for (const auto& d : d12)
                    draw(d.x * ro, d.y * ro, Rgba{outline.r, outline.g, outline.b, outline.a * a});
                draw(0.0f, 0.0f, Rgba{col.r, col.g, col.b, col.a * a});
                cfg::PopFont(gui);
                return w;
            };
            const Rgba ivory = ember::Hex(0xf3e9d8ff), muted = ember::Hex(0xb5a994ff), emberC = ember::Hex(0xd9773aff), brass = ember::Hex(0xe6b479ff),
                       gold = ember::Hex(0xf2c45aff), goGreen = C(110, 230, 150), waitRed = C(235, 80, 64), aether = ember::Hex(0x62c3c9ff),
                       mbPink = C(255, 140, 255), grey = C(180, 180, 180);
            const bool test = now < testUntil_;
            const float blockW = 300.0f * k, left = cx - blockW * 0.5f;

            // Header: who / "WEAPON SKILL", then the weapon skill's name. Party skills arrive as "Name: Skill".
            std::string who = "WEAPON SKILL", ws = lastWs_;
            if (const size_t colon = lastWs_.find(": "); colon != std::string::npos)
                who = lastWs_.substr(0, colon) + "  \xC2\xB7  WEAPON SKILL", ws = lastWs_.substr(colon + 2);
            for (auto& c : who)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            for (auto& c : ws)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            text(left, cy, 11 * k, muted, who.c_str(), alpha, Face::Label);
            text(left, cy + 15 * k, 24 * k, whiff_ ? grey : emberC, ws.c_str(), alpha, Face::Title);

            // Damage: tier colour, popping on a new hit, a glow from BIG HIT up (and on a crit); WHIFF shakes in grey.
            const bool big   = !whiff_ && lastDmg_ >= static_cast<uint64_t>(tier_[1]);
            const Rgba dmgC  = whiff_ ? grey : DamageColor(lastDmg_, tier_);
            float dmgPx      = 46 * k;
            if (popAt_ > 0 && now - popAt_ < 0.35)
                dmgPx += (crit_ ? 14 : 8) * k * static_cast<float>(1.0 - (now - popAt_) / 0.35);
            const std::string dmg = whiff_ ? "WHIFF" : Commas(lastDmg_);
            const float dmgY = cy + 46 * k - (dmgPx - 46 * k) * 0.5f;
            const float dW   = text(left + Shake(shakeAt_, 0.45, 6 * k, now), dmgY, dmgPx, dmgC, dmg.c_str(), alpha, Face::Number,
                  big || crit_ ? &dmgC : nullptr);
            const float right = left + dW + 14 * k;

            // CRITICAL stamp beside the number: punches in (1.6x -> 1x in 0.2 s), white-gold with a glow, for the whole hold.
            float flairY = cy + 82 * k;
            if (crit_)
            {
                const double ca = now - critAt_;
                const float punch = ca < 0.2 ? 1.0f + 0.6f * static_cast<float>(1.0 - ca / 0.2) : 1.0f;
                const float px    = 16 * k * punch;
                const Rgba critC  = C(255, 236, 170);
                text(right, cy + 52 * k - (px - 16 * k) * 0.5f, px, critC, "CRITICAL", alpha, Face::Title, &gold);
                flairY = cy + 74 * k;
            }
            // Flair (BIG HIT! / MASSIVE HIT!! / CRANKED!!! / LOL): beside the number, floats up 32 px and fades after 2.5 s.
            if (flairAt_ > 0)
            {
                const double fa = now - flairAt_;
                if (fa < 4.0)
                {
                    const float u  = fa < 2.5 ? 0.0f : static_cast<float>((fa - 2.5) / 1.5);
                    const float px = (20 - 4 * u) * k;
                    text(right + Shake(shakeAt_, 0.45, 6 * k, now), flairY - 32 * k * u, px, flairColor_, flair_.c_str(), alpha * (1.0f - u), Face::Title,
                        whiff_ ? nullptr : &flairColor_);
                }
            }

            // Average + trend.
            {
                const float y = cy + 104 * k;
                float x = left + text(left, y + 4 * k, 11 * k, muted, "AVG", alpha, Face::Label) + 8 * k;
                const uint64_t avg = count_ > 0 ? total_ / count_ : 0;
                const std::string av = count_ > 0 ? Commas(avg) : "-";
                x += text(x, y, 18 * k, count_ > 0 ? DamageColor(avg, tier_) : muted, av.c_str(), alpha, Face::Number) + 8 * k;
                if (trend_ != 0)
                {
                    // Arrow glyphs come from the default font (Oxanium has none).
                    const Rgba tc = trend_ == 1 ? goGreen : trend_ == -1 ? waitRed : ivory;
                    const char* arrow = trend_ == 1 ? "\xE2\x86\x91" : trend_ == -1 ? "\xE2\x86\x93" : "\xE2\x86\x92";
                    gui->PushFont(nullptr, std::max(8.0f, 18 * k));
                    for (const auto& d : d8)
                        ember::Text(gui, ImVec2(x + d.x * 1.5f, y + d.y * 1.5f), Rgba{outline.r, outline.g, outline.b, outline.a * alpha}, arrow);
                    ember::Text(gui, ImVec2(x, y), Rgba{tc.r, tc.g, tc.b, alpha}, arrow);
                    gui->PopFont();
                }
            }

            // SC Bonus popup: aether, in the flair lane, floats up and fades.
            if (scOn_ && bonusAt_ > 0 && now - bonusAt_ < 4.0)
            {
                const float u = static_cast<float>((now - bonusAt_) / 4.0);
                const std::string sb = "SC BONUS  " + Commas(bonus_);
                text(left, cy + 86 * k - 28 * k * u, 18 * k, aether, sb.c_str(), alpha * (1.0f - u), Face::Title, &aether);
            }

            // Skillchain window: one glass bar (brass edge) whose fill drains, red while you must wait, green while it's open.
            const bool barLive = scOn_ && (barClose_ > now || test);
            const float barY = cy + 136 * k, barW = 260 * k, barH = std::round(12 * k), rad = barH * 0.5f;
            if (barLive)
            {
                const bool waiting = test ? false : now < barOpen_;
                if (!waiting && barWaiting_)
                    barWaiting_ = false, barShakeAt_ = now;
                const double frac = test ? 0.6 : waiting ? (barOpen_ - now) / 3.0 : (barClose_ - now) / std::max(0.01, barClose_ - barOpen_);
                const float sx  = left + Shake(barShakeAt_, 0.35, 5 * k, now);
                const Rgba on   = waiting ? waitRed : goGreen;
                const float in  = std::max(2.0f, std::round(2 * k));
                const float fw  = std::max(barH - 2 * in, (barW - 2 * in) * static_cast<float>(std::clamp(frac, 0.0, 1.0)));
                // Glow under the fill: three widening, fainter copies.
                for (int g = 3; g >= 1; --g)
                {
                    const float e = static_cast<float>(g) * 3.0f * k;
                    ember::RoundRect(gui, ImVec2(sx + in - e, barY + in - e), ImVec2(fw + 2 * e, barH - 2 * in + 2 * e), Rgba{on.r, on.g, on.b, 0.07f * alpha},
                        Rgba{0, 0, 0, 0}, rad + e, 0.0f);
                }
                ember::RoundRect(gui, ImVec2(sx, barY), ImVec2(barW, barH), Rgba{0.08f, 0.09f, 0.16f, 0.85f * alpha}, Rgba{brass.r, brass.g, brass.b, 0.6f * alpha}, rad,
                    std::max(1.0f, k));
                ember::RoundRect(gui, ImVec2(sx + in, barY + in), ImVec2(fw, barH - 2 * in), Rgba{on.r, on.g, on.b, alpha}, Rgba{0, 0, 0, 0}, rad - in, 0.0f);
                // A lighter strip on the fill's top half reads as a bevel.
                ember::RoundRect(gui, ImVec2(sx + in, barY + in), ImVec2(fw, (barH - 2 * in) * 0.45f), Rgba{1, 1, 1, 0.18f * alpha}, Rgba{0, 0, 0, 0}, rad - in, 0.0f);
                for (int t = 1; t < 6; ++t) // ticks every sixth
                {
                    const float tx = sx + in + (barW - 2 * in) * static_cast<float>(t) / 6.0f;
                    ember::RoundRect(gui, ImVec2(tx - 0.5f * k, barY + in), ImVec2(std::max(1.0f, k), barH - 2 * in), Rgba{outline.r, outline.g, outline.b, 0.5f * alpha},
                        Rgba{0, 0, 0, 0}, 0.0f, 0.0f);
                }
                const float ly = barY + barH + 5 * k;
                text(sx, ly + 2 * k, 11 * k, muted, "SC WINDOW", alpha, Face::Label);
                const char* status = waiting ? "WAIT" : "GO!!";
                const float stW    = measure(status, 15 * k, Face::Title);
                text(sx + barW - stW, ly, 15 * k, on, status, alpha, Face::Title, waiting ? nullptr : &on);
                // Chain badge: a brass-edged pill beside the bar.
                if (chain_ > 0 || test)
                {
                    const std::string cs = "CHAIN " + std::to_string(test ? 2 : chain_);
                    const float cw = measure(cs.c_str(), 11 * k, Face::Title), bh = 20 * k, bx = sx + barW + 10 * k, by = barY + barH * 0.5f - bh * 0.5f;
                    ember::RoundRect(gui, ImVec2(bx, by), ImVec2(cw + 18 * k, bh), Rgba{0.08f, 0.09f, 0.16f, 0.88f * alpha}, Rgba{brass.r, brass.g, brass.b, 0.7f * alpha},
                        bh * 0.5f, std::max(1.0f, k));
                    text(bx + 9 * k, by + (bh - 13 * k) * 0.5f, 11 * k, gold, cs.c_str(), alpha, Face::Title);
                }
                // MB popup above the bar's right end.
                if (mbOn_ && mbAt_ > 0 && now - mbAt_ < 3.0)
                {
                    const double ma = now - mbAt_;
                    const float a2 = ma < 0.15 ? static_cast<float>(ma / 0.15) : ma > 2.65 ? static_cast<float>((3.0 - ma) / 0.35) : 1.0f;
                    const std::string ms = "MB  " + Commas(mbValue_);
                    text(sx + barW + 10 * k + Shake(mbAt_, 0.5, 5 * k, now), barY - 26 * k, 18 * k, mbPink, ms.c_str(), alpha * a2, Face::Title, &mbPink);
                }
            }
            else if (mbOn_ && mbAt_ > 0 && now - mbAt_ < 3.0)
            {
                const std::string ms = "MB  " + Commas(mbValue_);
                text(left + Shake(mbAt_, 0.5, 5 * k, now), barY, 18 * k, mbPink, ms.c_str(), alpha, Face::Title, &mbPink);
            }

            // Last skillchain: "CHAIN N ·" muted, the name glowing in its element colour, then its elements; Radiance / Umbra shake.
            if (scOn_ && chainName_ != 0 && now - chainAt_ < 5.0 + 1.0)
            {
                const double ca = now - chainAt_;
                const float a2 = ca < 5.0 ? 1.0f : static_cast<float>(1.0 - (ca - 5.0));
                const Sc& sc = kSc[chainName_];
                const float y = cy + 180 * k, sx = left + Shake(chainShakeAt_, 0.75, 8 * k, now);
                const std::string pre = "CHAIN " + std::to_string(std::max(1, chain_)) + "  \xC2\xB7";
                float x = sx + text(sx, y + 6 * k, 12 * k, muted, pre.c_str(), alpha * a2, Face::Label) + 10 * k;
                std::string nm = sc.name, el = sc.elems;
                for (auto& c : nm)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                for (auto& c : el)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                const Rgba scC = C(sc.r, sc.g, sc.b);
                x += text(x, y, 22 * k, scC, nm.c_str(), alpha * a2, Face::Title, &scC) + 10 * k;
                text(x, y + 6 * k, 12 * k, muted, el.c_str(), alpha * a2, Face::Label);
            }
        }
        gui->Dummy(ImVec2(0, 0));
        gui->End();
    }

    void CrankWatchModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "crankwatch";
        show_  = cfg->GetBool(alias, S, "enabled", show_);
        scOn_  = cfg->GetBool(alias, S, "scHud", scOn_);
        mbOn_  = cfg->GetBool(alias, S, "mb", mbOn_);
        partyWs_ = cfg->GetBool(alias, S, "partyWs", partyWs_);
        static const char* const kTierKeys[4] = {"tierBlue", "tierBig", "tierMassive", "tierCranked"};
        for (int i = 0; i < 4; ++i)
            tier_[i] = std::clamp(static_cast<int>(cfg->GetFloat(alias, S, kTierKeys[i], static_cast<float>(tier_[i]))), 1, 999999);
        scale_ = std::clamp(cfg->GetFloat(alias, S, "scale", scale_), 0.4f, 2.5f);
        posX_  = cfg->GetFloat(alias, S, "x", posX_);
        posY_  = cfg->GetFloat(alias, S, "y", posY_);
        hold_  = std::clamp(cfg->GetFloat(alias, S, "hold", hold_), 3.0f, 600.0f);
    }
    void CrankWatchModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "crankwatch";
        ui::SetB(cfg, alias, S, "enabled", show_);
        ui::SetB(cfg, alias, S, "scHud", scOn_);
        ui::SetB(cfg, alias, S, "mb", mbOn_);
        ui::SetB(cfg, alias, S, "partyWs", partyWs_);
        static const char* const kTierKeys[4] = {"tierBlue", "tierBig", "tierMassive", "tierCranked"};
        for (int i = 0; i < 4; ++i)
            ui::SetF(cfg, alias, S, kTierKeys[i], static_cast<float>(tier_[i]));
        ui::SetF(cfg, alias, S, "scale", scale_);
        ui::SetF(cfg, alias, S, "x", posX_);
        ui::SetF(cfg, alias, S, "y", posY_);
        ui::SetF(cfg, alias, S, "hold", hold_);
    }
    void CrankWatchModule::Test(const std::string& kind)
    {
        const double now = NowS();
        testUntil_ = now + 8.0;
        if (kind == "whiff")
            Commit("Savage Blade", true, 0, true);
        else if (kind == "white")
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[0]) / 2, true);
        else if (kind == "big")
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[1]) + 123, true);
        else if (kind == "red")
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[2]) + 123, true);
        else if (kind == "massive")
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[3]) + 123, true);
        else if (kind == "crit")
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[1]) + 341, true, true);
        else if (kind == "mb")
            mbValue_ = 12345, mbAt_ = now;
        else if (kind == "sc")
            chain_ = 2, chainName_ = 6, chainAt_ = now, chainShakeAt_ = 0, bonus_ = 8765, bonusAt_ = now;
        else
            Commit("Savage Blade", false, static_cast<uint64_t>(tier_[0]) + 123, true);
    }
    void CrankWatchModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Your last weapon skill and its damage, big on screen, with the average and skillchain window. "
                                      "From VelnerXI's CrankWatch (twitch.tv/VelnerXI).", show_);
        ch |= g.Toggle("Skillchain HUD", "The SC window bar (Wait / GO!!), Chain counter, last skillchain and SC Bonus popup.", scOn_);
        ch |= g.Toggle("Magic Burst popups", "\"MB: N!!\" when your spell bursts.", mbOn_);
        ch |= g.Toggle("Party weapon skills", "Show every party member's weapon skill too, with their name. The average stays yours.", partyWs_);
        static const char* const kTierNames[4] = {"Blue from", "BIG HIT from", "MASSIVE HIT from", "CRANKED from"};
        static const char* const kTierTips[4]  = {"Damage shown in blue from this much.", "Gold \"BIG HIT!\" from this much.",
            "Red \"MASSIVE HIT!!\" from this much.", "Purple \"CRANKED!!!\" from this much."};
        for (int i = 0; i < 4; ++i)
        {
            float v = static_cast<float>(tier_[i]);
            if (g.Slider(kTierNames[i], kTierTips[i], v, 100.0f, 99999.0f, "%.0f"))
            {
                tier_[i] = static_cast<int>(v);
                for (int j = 1; j < 4; ++j) // keep the tiers in order
                    tier_[j] = std::max(tier_[j], tier_[j - 1] + 1);
                ch = true;
            }
        }
        ch |= g.Slider("Size", "Overall size.", scale_, 0.4f, 2.5f, "%.2f");
        float x = posX_ >= 0 ? posX_ : 0.77f, y = posY_ >= 0 ? posY_ : 0.50f;
        if (g.Slider("Horizontal position", "Centre of the HUD, across the screen.", x, 0.0f, 1.0f, "%.2f"))
            posX_ = x, ch = true;
        if (g.Slider("Vertical position", "Top of the HUD, down the screen.", y, 0.0f, 1.0f, "%.2f"))
            posY_ = y, ch = true;
        ch |= g.Slider("Hold", "Seconds the HUD stays after a weapon skill before it fades.", hold_, 3.0f, 600.0f, "%.0f");
        if (g.Button("Average", "Start the average over.", "Reset"))
            total_ = 0, count_ = 0, recent_.clear(), trend_ = 0;
        if (g.Button("Test", "Show a sample weapon skill.", "Hit"))
            Test("");
        if (g.Button("Test big", "A CRANKED hit.", "Crank"))
            Test("massive");
        if (g.Button("Test crit", "A critical BIG HIT.", "Crit"))
            Test("crit");
        if (g.Button("Test chain", "A Fusion skillchain and an MB popup.", "Chain"))
            Test("sc"), Test("mb");
        g.Info("Credits", "CrankWatch by VelnerXI (Windower addon), rebuilt for FarplaneUI.");
        if (ch)
            ctx.MarkDirty();
    }
    auto CrankWatchModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        const std::string a1  = args.size() > 1 ? ui::Lower(args[1]) : std::string();
        if (sub == "show" || sub == "on")
            show_ = true, testUntil_ = NowS() + 8.0, ctx.MarkDirty();
        else if (sub == "hide" || sub == "off")
            show_ = false, ctx.MarkDirty();
        else if (sub == "reset")
            total_ = 0, count_ = 0, recent_.clear(), trend_ = 0, ctx.Print("CrankWatch: average reset.");
        else if (sub == "scbar")
            scOn_ = a1 != "off", ctx.MarkDirty();
        else if (sub == "mb")
            mbOn_ = a1 != "off", ctx.MarkDirty();
        else if (sub == "size" && !a1.empty())
            scale_ = std::clamp(std::strtof(a1.c_str(), nullptr), 0.4f, 2.5f), ctx.MarkDirty();
        else if (sub == "pos" && args.size() > 2)
        {
            posX_ = std::clamp(std::strtof(args[1].c_str(), nullptr) / ctx.layout.screenW, 0.0f, 1.0f);
            posY_ = std::clamp(std::strtof(args[2].c_str(), nullptr) / ctx.layout.screenH, 0.0f, 1.0f);
            testUntil_ = NowS() + 8.0;
            ctx.MarkDirty();
        }
        else if (sub == "debug")
            debug_ = !debug_, ctx.Print(std::string("CrankWatch: debug ") + (debug_ ? "on (each weapon skill prints its info field; a crit sets 0x02)." : "off."));
        else if (sub.rfind("test", 0) == 0)
            Test(sub == "test" ? a1 : sub.substr(4));
        else
            ctx.Print("/fpui crankwatch show | hide | reset | scbar on|off | mb on|off | size <n> | pos <x> <y> | test [white|whiff|big|red|massive|crit|sc|mb] | debug");
        return true;
    }
} // namespace farplaneui
