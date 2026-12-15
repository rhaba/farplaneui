/**
 * Farplane UI - cast bar under the character, and the cast ring on the ground.
 *
 * The fill is the game's cast percent (host::CastBar::GetPercent). Remaining time prefers
 * GetCount()/80. That unit is a reading of the SDK comment (bar max = CastTime * 20,
 * seconds = CastTime / 4, so 80 units per second). It is not confirmed in game.
 * If Count is unusable, a spell falls back to (1 - percent) * (CastTime / 4), which
 * ignores Fast Cast and can finish early. Item cast-time units are not documented,
 * so an item shows a time only when Count is usable.
 *
 * The name comes from action packets: category 8 / 9 carry the spell or item id.
 * Header param 24931 starts, 28787 is interrupted (16-bit read). Category 4 finishes
 * a spell and category 5 finishes an item. Weapon skills and job abilities are not
 * drawn here. A percent that stops before the end, with no interrupt packet, is a
 * cancel (moved or stopped), not a completed cast.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../usability/usab_host.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>

namespace farplaneui
{
    namespace
    {
        constexpr uint32_t kCastStart       = 24931;
        constexpr uint32_t kCastInterrupted = 28787;
        constexpr double kStall             = 0.5; // seconds the game's cast percent may stand still mid-cast

        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        auto ScreenScale(const Context& ctx) -> float
        {
            return ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
        }
        auto Fade(double since, double hold, double fade) -> float
        {
            if (since < hold)
                return 1.0f;
            if (fade <= 0.0)
                return 0.0f;
            return static_cast<float>(std::clamp(1.0 - (since - hold) / fade, 0.0, 1.0));
        }
        // 0 casting, 1 complete, 2 interrupted, 3 cancelled.
        auto TypeColor(bool item, uint16_t skill, int phase) -> Rgba
        {
            if (phase == 1)
                return ember::Hex(0xf3e9d8ff);
            if (phase == 2)
                return ember::Hex(0xe5482fff);
            if (phase == 3)
                return ember::Hex(0x8c8270ff);
            if (item)
                return ember::Hex(0xb5a994ff);
            switch (skill)
            {
            case 33: return ember::Hex(0x7fd6c0ff);           // healing
            case 32: case 36: return ember::Hex(0xcf733eff);  // divine, elemental
            case 37: case 35: return ember::Hex(0xa77be0ff);  // dark, enfeebling
            case 40: return ember::Hex(0xe6b479ff);           // singing
            case 39: return ember::Hex(0xf2c45aff);           // ninjutsu
            default: return ember::Hex(0xf3e9d8ff);
            }
        }
        auto TypeIcon(bool item, uint16_t skill, int phase) -> const char*
        {
            if (phase == 1)
                return "type_complete";
            if (phase == 2)
                return "type_interrupt";
            if (phase == 3)
                return "type_cancelled";
            if (item)
                return "type_item";
            switch (skill)
            {
            case 33: return "type_cure";
            case 32: case 36: return "type_nuke";
            case 37: case 35: return "type_enfeeble";
            case 40: return "type_song";
            case 39: return "type_ninjutsu";
            default: return "type_magic";
            }
        }
        auto TypeTex(Context& ctx, const char* stem, bool x2) -> IDirect3DTexture8*
        {
            if (x2 && stem != nullptr)
            {
                const std::string hi = std::string(stem) + "@2x";
                if (IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, "castbar\\", hi))
                    return tex;
            }
            return ctx.textures->Under(ctx.resourceDir, "castbar\\", stem != nullptr ? stem : "type_magic");
        }
        auto FormatRemain(double s) -> std::string
        {
            if (s < 0.0)
                s = 0.0;
            char b[16]{};
            if (s >= 10.0)
                ::sprintf_s(b, "%ds", static_cast<int>(std::lround(s)));
            else
                ::sprintf_s(b, "%.1fs", s);
            return b;
        }
        auto Ellipsize(host::Gui* gui, const std::string& s, float maxW) -> std::string
        {
            if (s.empty() || maxW < 8.0f)
                return maxW < 8.0f ? std::string("...") : s;
            if (gui->CalcTextSize(s.c_str()).x <= maxW)
                return s;
            std::string t = s;
            while (!t.empty() && gui->CalcTextSize((t + "...").c_str()).x > maxW)
            {
                t.pop_back();
                while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0u) == 0x80u)
                    t.pop_back();
            }
            t += "...";
            return t;
        }
        auto LogicalWidth(const std::string& text) -> float
        {
            if (text.empty())
                return 320.0f;
            const float v = static_cast<float>(std::atof(text.c_str()));
            // 260 was the old bar. A custom width is kept; anything else becomes 320.
            if (std::fabs(v - 260.0f) <= 0.5f)
                return 320.0f;
            return std::clamp(v, 160.0f, 640.0f);
        }
    } // namespace

    void CastBarModule::ClearVisual(void)
    {
        name_.clear();
        item_     = false;
        skill_    = 0;
        durSec_   = 0;
        phase_    = Phase::Idle;
        phaseAt_  = 0;
        startedAt_ = 0;
        lastPct_  = 0;
        // pctPrev_ stays. A cast percent the game left behind must not start another bar.
    }

    void CastBarModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (id == 0x00A || id == 0x00B)
        {
            ClearVisual();
            primed_ = false;
            return;
        }
        if (id != 0x028 || data == nullptr || ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        if (party == nullptr || p.actor != party->GetMemberServerId(0))
            return;
        // Weapon skills (3) and job abilities (6) are instant. They stay in the action feed.
        const uint32_t category = p.category;
        const uint32_t action = p.param;
        const uint32_t param = p.firstAction.param;
        auto* res = ctx.core->GetResourceManager();
        const double now = Now();
        if (category == action::kSpellFinish && !item_ && phase_ == Phase::Casting)
        {
            phase_   = Phase::Complete;
            phaseAt_ = now;
            lastPct_ = 1.0f;
            return;
        }
        if (category == action::kItemFinish && item_ && phase_ == Phase::Casting)
        {
            phase_   = Phase::Complete;
            phaseAt_ = now;
            lastPct_ = 1.0f;
            return;
        }
        const bool spell = category == action::kSpellStart;
        const bool itemUse = category == action::kItemStart && items_;
        if (!spell && !itemUse)
            return;
        if (action == kCastInterrupted)
        {
            if (phase_ == Phase::Casting)
            {
                phase_   = Phase::Interrupted;
                phaseAt_ = now;
            }
            return;
        }
        if (action != kCastStart || res == nullptr)
            return;
        if (spell)
        {
            host::Spell* s = res->GetSpellById(param);
            name_ = s != nullptr && s->Name[0] != nullptr && s->Name[0][0] != '\0' ? s->Name[0] : "Casting";
            item_ = false;
            skill_ = s != nullptr ? s->Skill : 0;
            durSec_ = s != nullptr && s->CastTime > 0 ? static_cast<double>(s->CastTime) / 4.0 : 0.0;
        }
        else
        {
            host::Item* it = res->GetItemById(param);
            name_ = it != nullptr && it->Name[0] != nullptr && it->Name[0][0] != '\0' ? it->Name[0] : "Item";
            item_ = true;
            skill_ = 0;
            durSec_ = 0;
        }
        phase_     = Phase::Casting;
        phaseAt_   = 0;
        startedAt_ = now;
        primed_    = true;
        pctPrev_   = -1.0f;
        pctMovedAt_ = now;
        lastPct_   = 0;
    }

    void CastBarModule::Render(Context& ctx, host::Gui* gui)
    {
        ctx.castStrip.want = false;
        if (!show_ || mod::Zoning(ctx))
            return;
        auto* mm  = ctx.core->GetMemoryManager();
        auto* bar = mm != nullptr ? mm->GetCastBar() : nullptr;
        if (bar == nullptr)
            return;
        const double now = Now();
        float pct = bar->GetPercent();
        if (pct > 1.0f)
            pct /= 100.0f;
        pct = std::clamp(pct, 0.0f, 1.0f);

        if (phase_ == Phase::Casting)
        {
            if (pct != pctPrev_)
            {
                pctPrev_    = pct;
                pctMovedAt_ = now;
                lastPct_    = pct;
            }
            // A start packet whose percent never leaves 0 was not a cast (the finish packet was missed).
            if (pct <= 0.0f && now - startedAt_ >= 1.0 && now - pctMovedAt_ >= 1.0)
            {
                ClearVisual();
                return;
            }
            if (pct > 0.0f && now - pctMovedAt_ >= kStall)
            {
                // Stopping at the end is the cast finishing. Stopping earlier is the player moving.
                if (pct >= 0.97f)
                {
                    phase_   = Phase::Complete;
                    phaseAt_ = now;
                    lastPct_ = 1.0f;
                }
                else
                {
                    phase_   = Phase::Cancelled;
                    phaseAt_ = now;
                }
            }
        }
        else if (phase_ == Phase::Idle)
        {
            // The game can leave a percent sitting where the last cast stopped. Remember that sample
            // and only start a bar when it then moves.
            if (!primed_)
            {
                pctPrev_    = pct;
                pctMovedAt_ = now;
                primed_     = true;
            }
            else if (pct != pctPrev_)
            {
                pctPrev_    = pct;
                pctMovedAt_ = now;
                if (pct > 0.0f && pct < 1.0f)
                {
                    phase_     = Phase::Casting;
                    startedAt_ = now;
                    if (name_.empty())
                        name_ = "Casting";
                    lastPct_ = pct;
                }
            }
        }
        if (phase_ == Phase::Idle)
            return;

        const int code = phase_ == Phase::Complete ? 1 : phase_ == Phase::Interrupted ? 2 : phase_ == Phase::Cancelled ? 3 : 0;
        const double since = now - phaseAt_;
        float alpha = 1.0f;
        if (code == 1)
            alpha = Fade(since, 0.25, 0.30);
        else if (code == 2)
            alpha = Fade(since, 0.40, 0.60);
        else if (code == 3)
            alpha = Fade(since, 0.30, 0.50);
        if (code != 0 && alpha <= 0.01f)
        {
            ClearVisual();
            return;
        }
        const float shown = code == 1 ? 1.0f : code == 0 ? pct : std::clamp(lastPct_, 0.0f, 1.0f);
        const Rgba fill = TypeColor(item_, skill_, code);

        double remain = -1.0;
        if (code == 0)
        {
            const float maxv = bar->GetMax();
            const float count = bar->GetCount();
            // Unverified in game: Count counts down in the cast bar's own units, 80 per second.
            if (maxv > 1.0f && count >= 0.0f && count <= maxv + 1.0f)
            {
                const double guess = static_cast<double>(count) / 80.0;
                if (durSec_ <= 0.0 || guess <= durSec_ * 1.25 + 0.25)
                    remain = std::max(0.0, guess);
            }
            if (remain < 0.0 && durSec_ > 0.0)
                remain = std::max(0.0, (1.0 - static_cast<double>(pct)) * durSec_);
        }
        const std::string timeText = remain >= 0.0 ? FormatRemain(remain) : std::string();
        char pctText[16]{};
        if (showPercent_)
            ::sprintf_s(pctText, "%d%%", static_cast<int>(std::lround(shown * 100.0f)));
        const std::string label = code == 2 ? std::string("Interrupted") : code == 3 ? std::string("Cancelled") : name_.empty() ? std::string("Casting") : name_;

        if (style_ != 1 && ctx.camera.Fresh())
        {
            auto* party = mm->GetParty();
            auto* ent   = mm->GetEntity();
            const uint32_t me = party != nullptr ? party->GetMemberTargetIndex(0) : 0;
            if (ent != nullptr && me != 0 && me < 2304 && ent->GetRawEntity(me) != nullptr && (ent->GetRenderFlags0(me) & 0x4200u) == 0x200u)
            {
                auto& c    = ctx.cast;
                c.want     = true;
                c.x        = ent->GetLocalPositionX(me);
                c.y        = ent->GetLocalPositionZ(me);
                c.z        = ent->GetLocalPositionY(me);
                c.radius   = 0.9f * ringSize_;
                c.yaw      = ent->GetLocalPositionYaw(me);
                c.progress = shown;
                c.color    = fill;
                c.flash    = code == 1 && since < 0.25;
                c.alpha    = alpha;
                c.grow     = c.flash ? static_cast<float>(std::clamp(since / 0.25, 0.0, 1.0)) : 0.0f;
            }
        }
        if (style_ == 0 && !ringLabel_)
            return;
        if (style_ != 0 && ctx.ticksPanel)
        {
            auto& s = ctx.castStrip;
            s.want  = true;
            s.label = label;
            s.right = timeText;
            if (pctText[0] != '\0')
            {
                if (!s.right.empty())
                    s.right += "  ";
                s.right += pctText;
            }
            s.frac  = shown;
            s.color = Rgba{fill.r, fill.g, fill.b, alpha};
            return;
        }

        const float screen = ScreenScale(ctx);
        // PlaceTopPills owns this rect (same scale as the pill row). Do not scale (800, 653) on its own.
        float x = ctx.layout.castBar.x, y = ctx.layout.castBar.y, w = ctx.layout.castBar.w, h = ctx.layout.castBar.h;
        if (w < 1.0f || h < 1.0f)
        {
            const float lw = std::clamp(width_, 160.0f, 640.0f);
            w = std::floor(lw * screen);
            h = std::floor(40.0f * screen);
            x = std::floor((ctx.layout.screenW - w) * 0.5f);
            const float row = ctx.layout.targetbar.h > 1.0f ? ctx.layout.targetbar.y : std::floor(823.0f * screen);
            y = row - std::floor(130.0f * screen) - h;
        }
        // A saved pixel offset still applies until the player places the bar. It is screen pixels, not 1080p px.
        if (ember::usab::host::PanelAtDefault("castbar"))
        {
            x += offsetX_;
            y += offsetY_;
        }
        const float u = h > 1.0f ? h / 40.0f : screen;
        auto fl = [&](float logical) { return std::floor(logical * u); };
        const auto& t = ember::T();
        const float rad = std::max(1.0f, fl(8.0f));
        const Rgba glass{t.glass.r, t.glass.g, t.glass.b, t.glass.a * alpha};
        const Rgba edge{t.edge.r, t.edge.g, t.edge.b, t.edge.a * alpha};

        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(ctx.layout.screenW, ctx.layout.screenH), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                       ImGuiWindowFlags_NoBackground;
        if (gui->Begin("##fpui_castbar", nullptr, flags))
        {
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, h), glass, edge, rad, 1.0f);
            const float inset = std::max(1.0f, fl(10.0f));
            const float trackH = std::max(1.0f, fl(8.0f));
            const float tx = std::floor(x + inset);
            const float ty = std::floor(y + h - inset - trackH);
            const float tw = std::max(1.0f, std::floor(w - inset * 2.0f));
            if (code == 1 && since < 0.25)
                ember::RoundRect(gui, ImVec2(tx - fl(2.0f), ty - fl(2.0f)), ImVec2(tw + fl(4.0f), trackH + fl(4.0f)),
                    Rgba{fill.r, fill.g, fill.b, 0.35f * alpha}, Rgba{0, 0, 0, 0}, (trackH + fl(4.0f)) * 0.5f, 0.0f);
            mod::DrawBar(ctx, gui, ImVec2(tx, ty), ImVec2(tw, trackH), shown, fill, alpha, false);
            ember::RoundRect(gui, ImVec2(tx, ty), ImVec2(tw, trackH), Rgba{0, 0, 0, 0}, Rgba{t.amber.r, t.amber.g, t.amber.b, 0.9f * alpha}, trackH * 0.5f, 1.0f);

            const float bandH = std::max(1.0f, ty - y);
            const float gap = std::max(4.0f, fl(6.0f));
            float right = std::floor(x + w - inset);
            const Rgba timeCol{t.ivory.r, t.ivory.g, t.ivory.b, alpha};
            const Rgba pctCol{t.muted.r, t.muted.g, t.muted.b, alpha};
            if (pctText[0] != '\0')
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::NumberMedium, std::max(1.0f, fl(11.0f)));
                const float th = gui->GetTextLineHeight();
                ember::TextRight(gui, right, y + std::floor((bandH - th) * 0.5f), pctCol, pctText);
                right -= gui->CalcTextSize(pctText).x + gap;
            }
            if (!timeText.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, std::max(1.0f, fl(15.0f)));
                const float th = gui->GetTextLineHeight();
                ember::TextRight(gui, right, y + std::floor((bandH - th) * 0.5f), timeCol, timeText.c_str());
                right -= gui->CalcTextSize(timeText.c_str()).x + gap;
            }
            float nameX = std::floor(x + inset);
            if (showIcon_)
            {
                const float isz = std::max(1.0f, fl(16.0f));
                const bool x2 = ember::usab::host::DrawScale("castbar", screen) >= 1.5f;
                if (IDirect3DTexture8* tex = TypeTex(ctx, TypeIcon(item_, skill_, code), x2))
                    ui::ImageAt(gui, tex, ImVec2(nameX, y + std::floor((bandH - isz) * 0.5f)), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, alpha);
                nameX += isz + gap;
            }
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, std::max(1.0f, fl(13.0f)));
                const float th = gui->GetTextLineHeight();
                const Rgba nameCol = code == 2 || code == 3 ? Rgba{fill.r, fill.g, fill.b, alpha} : timeCol;
                const std::string shownName = Ellipsize(gui, label, std::max(8.0f, right - nameX));
                ember::Text(gui, ImVec2(nameX, y + std::floor((bandH - th) * 0.5f)), nameCol, shownName.c_str());
            }
        }
        gui->Dummy(ImVec2(0, 0));
        gui->End();
    }

    void CastBarModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "castbar";
        show_        = cfg->GetBool(alias, S, "show", show_);
        items_       = cfg->GetBool(alias, S, "items", items_);
        showPercent_ = cfg->GetBool(alias, S, "percent", showPercent_);
        showIcon_    = cfg->GetBool(alias, S, "icon", showIcon_);
        offsetX_     = cfg->GetFloat(alias, S, "offsetX", offsetX_);
        offsetY_     = cfg->GetFloat(alias, S, "offsetY", offsetY_);
        const std::string st = ui::Lower(ui::GetS(cfg, alias, S, "style", style_ == 0 ? "ring" : style_ == 1 ? "bar" : "both"));
        style_       = st == "bar" ? 1 : st == "both" ? 2 : 0;
        ringSize_    = std::clamp(cfg->GetFloat(alias, S, "ringSize", ringSize_), 0.4f, 3.0f);
        ringLabel_   = cfg->GetBool(alias, S, "ringLabel", ringLabel_);
        width_       = LogicalWidth(ui::GetS(cfg, alias, S, "width", ""));
        const std::string xs = ui::GetS(cfg, alias, S, "x", "");
        const std::string ys = ui::GetS(cfg, alias, S, "y", "");
        if (!xs.empty() || !ys.empty())
        {
            if (!xs.empty())
                iniX_ = static_cast<float>(std::atof(xs.c_str()));
            if (!ys.empty())
                iniY_ = static_cast<float>(std::atof(ys.c_str()));
            savePos_ = true;
        }
    }
    void CastBarModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "castbar";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetB(cfg, alias, S, "items", items_);
        ui::SetB(cfg, alias, S, "percent", showPercent_);
        ui::SetB(cfg, alias, S, "icon", showIcon_);
        ui::SetF(cfg, alias, S, "width", width_);
        ui::SetF(cfg, alias, S, "offsetX", offsetX_);
        ui::SetF(cfg, alias, S, "offsetY", offsetY_);
        cfg->SetValue(alias, S, "style", style_ == 0 ? "ring" : style_ == 1 ? "bar" : "both");
        ui::SetF(cfg, alias, S, "ringSize", ringSize_);
        ui::SetB(cfg, alias, S, "ringLabel", ringLabel_);
        // x/y are the default for a new character. A drag in edit mode stays in the session file.
        if (savePos_)
        {
            ui::SetF(cfg, alias, S, "x", iniX_);
            ui::SetF(cfg, alias, S, "y", iniY_);
        }
    }
    auto CastBarModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub.empty() || sub == "show" || sub == "hide" || sub == "toggle")
        {
            if (sub == "show")
                show_ = true;
            else if (sub == "hide")
                show_ = false;
            else
                show_ = !show_;
            ctx.MarkDirty();
            ctx.Print(show_ ? "Cast bar: shown." : "Cast bar: hidden.");
            return true;
        }
        if (sub == "pct" && args.size() > 1)
        {
            const std::string v = ui::Lower(args[1]);
            if (v != "on" && v != "off")
            {
                ctx.Print("Usage: /fpui castbar pct on|off");
                return true;
            }
            showPercent_ = v == "on";
            ctx.MarkDirty();
            ctx.Print(showPercent_ ? "Cast bar: percentage on." : "Cast bar: percentage off.");
            return true;
        }
        if (sub == "pos")
        {
            if (args.size() < 3)
            {
                ctx.Print("Usage: /fpui castbar pos <x> <y>   (1080p pixels)");
                return true;
            }
            float cx = iniX_, cy = iniY_, cw = width_, ch = 40.0f;
            ember::usab::host::PanelLogical("castbar", cx, cy, cw, ch);
            const float x = std::floor(static_cast<float>(std::atof(args[1].c_str())));
            const float y = std::floor(static_cast<float>(std::atof(args[2].c_str())));
            ember::usab::host::SetPanelLogical("castbar", x, y, cw, 40.0f, true);
            offsetX_ = 0;
            offsetY_ = 0;
            iniX_ = x;
            iniY_ = y;
            savePos_ = true;
            ctx.MarkDirty();
            ctx.Print("Cast bar: moved.");
            return true;
        }
        if (sub == "reset")
        {
            width_ = 320.0f;
            offsetX_ = 0;
            offsetY_ = 0;
            iniX_ = 800.0f;
            iniY_ = 653.0f;
            savePos_ = true;
            ember::usab::host::SetPanelLogical("castbar", 800.0f, 653.0f, 320.0f, 40.0f, true);
            ctx.MarkDirty();
            ctx.Print("Cast bar: position reset.");
            return true;
        }
        if (sub == "style" && args.size() > 1)
        {
            const std::string v = ui::Lower(args[1]);
            style_ = v == "bar" ? 1 : v == "both" ? 2 : 0;
            ctx.MarkDirty();
            return true;
        }
        ctx.Print("/fpui castbar [show|hide|toggle] | pct on|off | pos <x> <y> | reset | style ring|bar|both");
        return true;
    }
    void CastBarModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Your cast progress.", show_);
        static const char* const kStyles[] = {"Ring", "Bar", "Both"};
        ch |= g.Choice("Style", "Ring: a ring on the ground around your feet that fills clockwise as you cast. Bar: the cast bar in the strip panel with "
                                "resting / auto-attack (below your character if that panel is off). Both: ring and bar.", style_, kStyles, 3);
        if (style_ != 1)
        {
            ch |= g.Slider("Ring size", "Ring radius around your character.", ringSize_, 0.4f, 3.0f, "%.2f");
            if (style_ == 0)
                ch |= g.Toggle("Ring label", "Show the spell name and time where the bar would be.", ringLabel_);
        }
        g.Info("Colours", "The bar follows the spell type. Ninjutsu is gold, cures are teal, nukes are ember.");
        ch |= g.Toggle("Item use", "Also show item-use progress.", items_);
        ch |= g.Toggle("Percentage", "Show the cast percentage.", showPercent_);
        ch |= g.Toggle("Type icon", "Show the spell-type icon on the left of the bar.", showIcon_);
        const float scale = ScreenScale(ctx);
        const float maxX = std::max(1920.0f, scale > 0.0f ? ctx.layout.screenW / scale : ctx.layout.screenW);
        const float maxY = std::max(1080.0f, scale > 0.0f ? ctx.layout.screenH / scale : ctx.layout.screenH);
        float bx = iniX_, by = iniY_, bw = width_, bh = 40.0f;
        ember::usab::host::PanelLogical("castbar", bx, by, bw, bh);
        if (g.Slider("Bar X", "Left edge, in 1080p pixels. 800 is centred on a 1920-wide screen.", bx, 0.0f, maxX, "%.0f"))
        {
            bx = std::floor(bx);
            offsetX_ = 0;
            offsetY_ = 0;
            iniX_ = bx;
            iniY_ = std::floor(by);
            savePos_ = true;
            ember::usab::host::SetPanelLogical("castbar", bx, iniY_, bw, 40.0f, true);
            ch = true;
        }
        if (g.Slider("Bar Y", "Top edge, in 1080p pixels. 653 sits above the target pills.", by, 0.0f, maxY, "%.0f"))
        {
            by = std::floor(by);
            offsetX_ = 0;
            offsetY_ = 0;
            iniX_ = std::floor(bx);
            iniY_ = by;
            savePos_ = true;
            ember::usab::host::SetPanelLogical("castbar", iniX_, by, bw, 40.0f, true);
            ch = true;
        }
        if (g.Slider("Width", "Width at 1080p. The screen scales it.", bw, 160.0f, 640.0f, "%.0f"))
        {
            bw = std::floor(bw);
            width_ = bw;
            ember::usab::host::SetPanelLogical("castbar", bx, by, bw, 40.0f, false);
            ch = true;
        }
        if (std::fabs(offsetX_) > 0.5f || std::fabs(offsetY_) > 0.5f)
            g.Info("Old offset", "A saved pixel offset is still applied. Bar X, Bar Y, or /fpui castbar reset clears it.");
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
