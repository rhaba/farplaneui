/**
 * Farplane UI - COR roll tracker (dock wiring COR1): your two Phantom Rolls, above the equipment grid.
 *
 * Each slot: the roll's die, name and effect for its number (data/cor_rolls.hpp, from LandSandBoat), the number itself
 * (gold when lucky, dim red when unlucky, red on a bust), pips 1-11 with the lucky / unlucky ones outlined, and the
 * Double-Up window on the roll you can still double up. Below: Phantom Roll, Double-Up, Crooked Cards, Snake Eye and
 * Fold, with their recasts.
 * Sources: your own action packets (category 6, the roll's ability id; a Double-Up carries the roll's id too, the
 * param is the new total, 12 = bust), your buffs (roll, Double-Up chance 308, Bust 309, Crooked Cards 601, Snake Eye
 * 357: exact times, and a roll that wore off or was folded leaves its slot) and the game's recast timers.
 */
#include "common.hpp"
#include "../corroll.hpp"
#include "../ember.hpp"

#include <chrono>
#include <cmath>

namespace farplaneui
{
    namespace
    {
        auto NowS(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        auto FindRoll(uint32_t ability) -> const cor::Roll*
        {
            for (const auto& r : cor::kRolls)
                if (r.ability == ability)
                    return &r;
            return nullptr;
        }
        constexpr uint16_t kCrookedBuff = 601, kSnakeBuff = 357;
        // Text cut to a width with "..." (cached per text + width).
        auto Ellipsize(host::Gui* gui, const char* s, float maxW) -> std::string
        {
            static std::unordered_map<std::string, std::string> cache;
            const std::string key = std::string(s) + "|" + std::to_string(static_cast<int>(maxW)) + "|" + std::to_string(static_cast<int>(gui->GetFontSize()));
            if (auto it = cache.find(key); it != cache.end())
                return it->second;
            std::string t = s;
            if (gui->CalcTextSize(s).x > maxW)
            {
                while (!t.empty() && gui->CalcTextSize((t + "...").c_str()).x > maxW)
                    t.pop_back();
                t += "...";
            }
            if (cache.size() > 256)
                cache.clear();
            return cache[key] = t;
        }
        auto Clock(double s) -> std::string
        {
            char b[16]{};
            const int t = static_cast<int>(std::ceil(std::max(0.0, s)));
            ::sprintf_s(b, "%d:%02d", t / 60, t % 60);
            return b;
        }
    } // namespace

    void CorModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (id != 0x028 || data == nullptr || ctx.action == nullptr || ctx.action->category != 6)
            return;
        const action::Packet& p = *ctx.action;
        // Any corsair's roll (or Double-Up) that lands on you: your own entry among the targets carries the total.
        const cor::Roll* r = FindRoll(p.param);
        if (r == nullptr)
            return;
        auto* mm = ctx.core->GetMemoryManager();
        const uint32_t me = mm->GetParty()->GetMemberServerId(0), actor = p.actor;
        uint32_t total = 0;
        bool onMe = false;
        for (uint32_t t = 0; t < p.targetsDecoded && !onMe; ++t)
        {
            const action::Target& tg = p.targets[t];
            for (uint32_t a = 0; a < tg.count; ++a)
                if (a == 0 && tg.id == me)
                    onMe = true, total = p.ActionOf(tg, a).param;
        }
        if (!onMe || total == 0 || total > 12)
            return; // not on you, or "no effect" (param 0)
        const double now = NowS();
        // Same roll (Double-Up, or rolled again): its slot; else a free slot, else the oldest goes.
        Slot* s = nullptr;
        for (auto& x : slots_)
            if (x.roll == r)
                s = &x;
        if (s == nullptr)
            for (auto& x : slots_)
                if (x.roll == nullptr && s == nullptr)
                    s = &x;
        if (s == nullptr)
        {
            s = &slots_[0];
            for (auto& x : slots_)
                if (x.at < s->at)
                    s = &x;
        }
        if (s->roll != r || s->total != static_cast<int>(total))
            s->tumbleAt = now; // dice tumble (Double-Up / new roll)
        s->roll     = r;
        s->total    = static_cast<int>(total);
        s->at       = now;
        s->mine     = actor == me;
        s->jobBonus = mod::PartyHasMainJob(ctx, r->bonusJob); // checked again on every roll and Double-Up, as the server does
        s->from.clear();
        auto* ent = mm->GetEntity();
        for (uint32_t i = 0; i < 0x900 && s->from.empty(); ++i)
            if (ent->GetRawEntity(i) != nullptr && ent->GetServerId(i) == actor && ent->GetName(i) != nullptr)
                s->from = ent->GetName(i);
        if (s->mine)
            latest_ = r;
    }

    void CorModule::Frame(Context& ctx)
    {
        const double now = NowS();
        if (now - sweptAt_ < 0.5)
            return;
        sweptAt_ = now;
        const auto buffs = mod::PlayerBuffs(ctx);
        auto has = [&](uint16_t st, double* left = nullptr) {
            for (const auto& b : buffs)
                if (b.id == st)
                {
                    if (left != nullptr)
                        *left = b.seconds;
                    return true;
                }
            return false;
        };
        duLeft_ = -1;
        has(cor::kDoubleUpChance, &duLeft_);
        if (!has(cor::kDoubleUpChance))
            duLeft_ = -1;
        crooked_ = has(kCrookedBuff);
        snake_   = has(kSnakeBuff);
        for (auto& s : slots_)
        {
            if (s.roll == nullptr || now - s.at < 3.0)
                continue; // the buff arrives a moment after the packet
            double left = -1;
            const bool bust = s.total >= 12;
            if (bust ? has(cor::kBust, &left) : has(s.roll->status, &left))
                s.left = left;
            else
                s = Slot{}; // wore off, folded, or replaced
        }
    }

    void CorModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_ || showWhen_ == 3)
            return;
        auto* player = ctx.core->GetMemoryManager()->GetPlayer();
        const bool cor = player != nullptr && (player->GetMainJob() == 17 || player->GetSubJob() == 17);
        std::vector<const Slot*> shown;
        for (const auto& s : slots_)
            if (s.roll != nullptr)
                shown.push_back(&s);
        const bool preview = NowS() < previewUntil_;
        if (shown.empty() && !preview && showWhen_ != 2 && !(showWhen_ == 0 && cor))
            return;
        const auto& t = ember::T();
        const float k = t.scale;
        const Rect& eq = ctx.layout.equip;
        // Rows: the rolls on you (two at least on COR); the ability row only on COR.
        const int rows = std::max(static_cast<int>(shown.size()), cor || preview ? 2 : 1);
        const float W = eq.valid() ? eq.w : std::round(196.0f * k), H = std::round((26.0f + 66.0f * rows + (cor || preview ? 26.0f : 0.0f)) * k);
        // Docked: on top of the equipment grid; in the Modern layout, standing on the party frame's top edge at its right
        // (clear of the "PARTY (n/6)" tab in the middle), rising with the frame as the party grows.
        const Rect& party = ctx.layout.partyFrame;
        const float lift  = std::round(6.0f * k);
        const Rect dock   = party.w > 0.0f ? Rect{party.x + party.w - W, party.y - H - lift, W, H} : Rect{eq.x, eq.y - H - lift, W, H};
        if (user_.x < 0)
            user_ = dock;
        auto p = mod::BeginPanel(ctx, gui, "##fpui_cor", nullptr, docked_ && eq.valid(), dock, Rect{user_.x, user_.y, W, H}, locked_, 0.85f, false,
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoResize); // size follows the roll count: never saved
                                                                              // (a save on every new roll count hitched combat)
        if (p.open)
        {
            const ImVec2 o = gui->GetWindowPos();
            const ImVec2 m = gui->GetIO().MousePos;
            const char* res = k > 1.25f ? "@2x" : "";
            auto tex = [&](const char* name, int size) {
                char f[128]{};
                ::sprintf_s(f, "ember_dock\\cor\\%s_%d%s.png", name, size, res);
                return ctx.textures->File(ctx.resourceDir + f);
            };
            const Rgba gold = ember::Hex(0xf2c45aff), red = ember::Hex(0xe5482fff), dimRed = ember::Hex(0xc86e64ff), track = ember::Hex(0x0a0c18c8);
            auto S = [&](float v) { return std::round(v * k); };
            gui->PushFont(nullptr, std::max(9.0f, S(11)));
            ember::Text(gui, ImVec2(o.x + S(10), o.y + S(6)), t.muted, "Rolls");
            gui->PopFont();
            if (shown.empty())
            {
                gui->PushFont(nullptr, std::max(9.0f, S(10)));
                ember::Text(gui, ImVec2(o.x + S(10), o.y + S(44)), t.dim, "No roll");
                gui->PopFont();
            }
            // Slot layout (dock wiring 10, dice v3): two dice showing the roll at the left, then the corsair's name (line 1) and
            // the effect (line 2); the roll's name is in the tooltip.
            const float pad = S(10), ds = S(20), dgap = S(3);
            const float textX = o.x + pad + ds * 2 + dgap + S(6), textW = o.x + W - pad - textX;
            const double now = NowS();
            for (size_t i = 0; i < shown.size(); ++i)
            {
                const Slot& s = *shown[i];
                const float y = o.y + S(26) + S(66) * static_cast<float>(i);
                const cor::Roll& r = *s.roll;
                const bool bust = s.total >= 12, lucky = !bust && s.total == r.lucky, unlucky = !bust && s.total == r.unlucky;
                if (lucky || bust)
                {
                    const Rgba g = bust ? red : gold;
                    ember::RoundRect(gui, ImVec2(o.x + S(6), y - S(2)), ImVec2(W - S(12), S(60)), Rgba{g.r, g.g, g.b, 0.12f}, Rgba{g.r, g.g, g.b, 0.35f}, S(6), 1.0f);
                }
                // Dice: value -> faces (1 = 1 + blank, 2 = 1+1, 3 = 1+2 ... 11 = 5+6, 12 = 6+6 bust). A Double-Up (or a new
                // roll) tumbles them for 8 frames x 50 ms: random faces, bobbing, then the real ones.
                int fa = 0, fb = 0;
                if (s.total == 1)
                    fa = 1, fb = 0;
                else
                    fa = s.total / 2, fb = s.total - s.total / 2;
                if (bust)
                    fa = fb = 6;
                const char* state = bust ? "bust" : lucky ? "lucky" : unlucky ? "unlucky" : "idle";
                const double ta = now - s.tumbleAt;
                const bool tumbling = s.tumbleAt > 0 && ta < 0.4;
                for (int d = 0; d < 2; ++d)
                {
                    int face = d == 0 ? fa : fb;
                    float bob = 0.0f;
                    if (tumbling)
                    {
                        const int frame = static_cast<int>(ta / 0.05);
                        face = 1 + static_cast<int>((static_cast<unsigned>(frame * 7 + d * 3 + static_cast<int>(i) * 5) * 2654435761u >> 16) % 6u);
                        bob  = -std::abs(std::sin(static_cast<float>(ta) * 24.0f + d * 1.3f)) * S(6);
                    }
                    char f[96]{};
                    ::sprintf_s(f, "ember_dock\\cor\\dice\\die_face_%d_%s_20@2x.png", face, tumbling ? "idle" : state);
                    if (IDirect3DTexture8* dt = ctx.textures->File(ctx.resourceDir + f); dt != nullptr)
                        ui::ImageAt(gui, dt, ImVec2(o.x + pad + (ds + dgap) * static_cast<float>(d), y + S(3) + bob), ImVec2(ds, ds), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                }
                gui->PushClipRect(ImVec2(textX, y - S(2)), ImVec2(textX + textW, y + S(30)), true);
                // Line 1: who rolled it.
                gui->PushFont(nullptr, std::max(9.0f, S(10)));
                const std::string who = !s.from.empty() ? s.from : std::string(r.name);
                ember::Text(gui, ImVec2(textX, y + S(1)), ember::Hex(0xf3e9d8ff), Ellipsize(gui, who.c_str(), textW).c_str());
                gui->PopFont();
                // Line 2: the effect.
                char eff[48]{};
                if (bust)
                    ::sprintf_s(eff, "BUST");
                else if (s.jobBonus && r.bonus != 0)
                    ::sprintf_s(eff, "%+d%s  %s%+d", cor::PowerAt(r, s.total) + r.bonus, r.unit, mod::JobAbbrev(r.bonusJob), r.bonus);
                else
                    ::sprintf_s(eff, "%+d%s", cor::PowerAt(r, s.total), r.unit);
                gui->PushFont(nullptr, std::max(8.0f, S(9)));
                ember::Text(gui, ImVec2(textX, y + S(15)), bust ? red : ember::Hex(0xdcd4c6ff), Ellipsize(gui, eff, textW).c_str());
                gui->PopFont();
                gui->PopClipRect();
                // Pips 1..11 across the slot, 3 px apart: filled up to the roll; lucky outlined gold, unlucky red.
                const float pgap = S(3), pw = (W - 2 * pad - 10 * pgap) / 11.0f, ph = S(9);
                for (int n = 1; n <= 11; ++n)
                {
                    const float x = o.x + pad + (pw + pgap) * static_cast<float>(n - 1);
                    Rgba fill = track, edge = Rgba{t.amber.r, t.amber.g, t.amber.b, 0.24f};
                    if (n == r.lucky)
                        edge = gold;
                    if (n == r.unlucky)
                        edge = red;
                    const Rgba big = bust ? red : lucky ? gold : unlucky ? dimRed : t.ivory;
                    if (bust)
                        fill = Rgba{red.r, red.g, red.b, 0.35f};
                    else if (n < s.total)
                        fill = Rgba{big.r, big.g, big.b, 0.43f};
                    else if (n == s.total)
                        fill = big;
                    ember::RoundRect(gui, ImVec2(x, y + S(32)), ImVec2(pw, ph), fill, edge, S(3), 1.0f);
                }
                gui->PushFont(nullptr, std::max(8.0f, S(8)));
                char lu[16]{};
                ::sprintf_s(lu, "L%d", r.lucky);
                ember::Text(gui, ImVec2(o.x + pad, y + S(45)), gold, lu);
                ::sprintf_s(lu, "U%d", r.unlucky);
                ember::Text(gui, ImVec2(o.x + pad + S(20), y + S(45)), dimRed, lu);
                // Double-Up window (on the roll you can double up) or the roll's time left.
                if (s.mine && &r == latest_ && duLeft_ > 0 && !bust)
                {
                    const float bx = o.x + S(52), bw = W - S(100);
                    ember::RoundRect(gui, ImVec2(bx, y + S(48)), ImVec2(bw, S(4)), track, Rgba{0, 0, 0, 0}, S(2), 0.0f);
                    ember::RoundRect(gui, ImVec2(bx, y + S(48)), ImVec2(std::max(S(4), bw * static_cast<float>(std::clamp(duLeft_ / 45.0, 0.0, 1.0))), S(4)), t.amber,
                        Rgba{0, 0, 0, 0}, S(2), 0.0f);
                    if (IDirect3DTexture8* du = tex("cor_doubleup", 14); du != nullptr)
                        ui::ImageAt(gui, du, ImVec2(o.x + W - S(44), y + S(44)), ImVec2(S(12), S(12)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                    ember::TextRight(gui, o.x + W - pad, y + S(45), t.muted, Clock(duLeft_).c_str());
                }
                else if (s.left > 0)
                    ember::TextRight(gui, o.x + W - S(10), y + S(44), t.dim, Clock(s.left).c_str());
                gui->PopFont();
                if (m.x >= o.x && m.x < o.x + W && m.y >= y && m.y < y + S(58))
                {
                    std::string tip = std::string(r.name) + " \xE2\x80\x94 Roll " + std::to_string(s.total) +
                                      (bust ? "  Bust" : lucky ? "  Lucky!" : unlucky ? "  Unlucky" : "") +
                                      (s.from.empty() ? std::string() : "\nfrom " + s.from) + "\n";
                    const int add = s.jobBonus ? r.bonus : 0;
                    if (r.bonus != 0 && r.bonusJob != 0)
                    {
                        char b[96]{};
                        if (s.jobBonus)
                            ::sprintf_s(b, "%s in the party: %+d on every number (included below)\n", mod::JobAbbrev(r.bonusJob), r.bonus);
                        else
                            ::sprintf_s(b, "No %s in the party: one would add %+d\n", mod::JobAbbrev(r.bonusJob), r.bonus);
                        tip += b;
                    }
                    for (int n = 1; n <= 11; ++n)
                    {
                        char b[48]{};
                        ::sprintf_s(b, "%2d: %+d%s%s\n", n, r.powers[n - 1] + add, r.unit, n == r.lucky ? "  lucky" : n == r.unlucky ? "  unlucky" : "");
                        tip += b;
                    }
                    gui->SetTooltip("%s", tip.c_str());
                }
            }
            // Tool row (COR only): Phantom Roll, Double-Up, Crooked Cards, Snake Eye, Fold (+ recasts).
            if (cor || preview)
            {
                auto* rc  = ctx.core->GetMemoryManager()->GetRecast();
                auto* rm  = ctx.core->GetResourceManager();
                auto recast = [&](uint16_t ability) -> double {
                    host::Ability* ab = rm->GetAbilityById(ability + 0x200u);
                    if (ab == nullptr || rc == nullptr)
                        return 0;
                    for (uint32_t x = 1; x < 32; ++x)
                        if (rc->GetAbilityTimerId(x) == ab->RecastTimerId && rc->GetAbilityTimer(x) != 0)
                            return rc->GetAbilityTimer(x) / 60.0;
                    return 0;
                };
                const float y = o.y + H - S(24);
                ui::ImageAt(gui, ctx.white, ImVec2(o.x + S(10), y - S(4)), ImVec2(W - S(20), 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.2f});
                struct Tool
                {
                    const char* icon;
                    uint16_t ability;
                    const char* label;
                };
                const Tool tools[] = {{"cor_phantom", cor::kPhantomRoll, "Phantom Roll"}, {"cor_doubleup", cor::kDoubleUp, "Double-Up"},
                    {"cor_crooked", cor::kCrookedCards, "Crooked Cards"}, {"cor_snake", cor::kSnakeEye, "Snake Eye"}, {"cor_fold", cor::kFold, "Fold"}};
                float x = o.x + S(10);
                gui->PushFont(nullptr, std::max(8.0f, S(9)));
                for (const auto& tl : tools)
                {
                    const double rcs  = recast(tl.ability);
                    const bool active = (tl.ability == cor::kCrookedCards && crooked_) || (tl.ability == cor::kSnakeEye && snake_);
                    const bool ready  = tl.ability == cor::kDoubleUp ? duLeft_ > 0 : rcs <= 0;
                    const float is = S(14);
                    if (active)
                        ember::RoundRect(gui, ImVec2(x - S(2), y - S(2)), ImVec2(is + S(4), is + S(4)), Rgba{gold.r, gold.g, gold.b, 0.35f}, Rgba{0, 0, 0, 0}, S(4), 0.0f);
                    if (IDirect3DTexture8* ic = tex(tl.icon, 14); ic != nullptr)
                        ui::ImageAt(gui, ic, ImVec2(x, y), ImVec2(is, is), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, ready || active ? 1.0f : 0.4f);
                    const float x0 = x;
                    x += is + S(3);
                    std::string txt;
                    Rgba col = t.muted;
                    if (tl.ability == cor::kDoubleUp)
                    {
                        if (duLeft_ > 0)
                            txt = "rdy", col = gold;
                    }
                    else if (rcs > 0)
                        txt = Clock(rcs);
                    if (!txt.empty())
                    {
                        ember::Text(gui, ImVec2(x, y + (is - gui->GetTextLineHeight()) * 0.5f), col, txt.c_str());
                        x += gui->CalcTextSize(txt.c_str()).x;
                    }
                    if (m.x >= x0 && m.x < x && m.y >= y && m.y < y + is)
                        gui->SetTooltip("%s%s", tl.label, active ? " (active)" : rcs > 0 ? (" - " + Clock(rcs)).c_str() : " - ready");
                    x += S(7);
                }
                gui->PopFont();
            }
            gui->SetCursorScreenPos(o);
            gui->Dummy(ImVec2(W, H));
        }
        mod::EndPanel(p, &user_, docked_ && eq.valid(), ctx, "cor");
    }

    void CorModule::Load(host::Config* cfg, const char* alias)
    {
        mod::LoadDock(cfg, alias, "cor", show_, docked_, locked_, user_);
        showWhen_ = std::clamp(cfg->GetInt32(alias, "cor", "showWhen", showWhen_), 0, 3);
        showSelf_ = cfg->GetBool(alias, "cor", "showSelf", showSelf_);
    }
    void CorModule::Save(host::Config* cfg, const char* alias) const
    {
        mod::SaveDock(cfg, alias, "cor", show_, docked_, locked_, user_);
        ui::SetI(cfg, alias, "cor", "showWhen", showWhen_);
        ui::SetB(cfg, alias, "cor", "showSelf", showSelf_);
    }
    void CorModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        mod::DockSettings(g, ctx, show_, docked_, locked_);
        static const char* const kWhen[] = {"On COR, or a roll on you", "Only with a roll on you", "Always", "Never"};
        bool ch = g.Choice("Show", "When the roll tracker is on screen. Any corsair's rolls on you are tracked, whatever your job; the "
                                   "ability row and Double-Up only show for your own rolls on COR.", showWhen_, kWhen, 4);
        ch |= g.Toggle("Your name on your rolls", "Who rolled it is shown after each roll's effect; off: not for your own rolls.", showSelf_);
        if (g.Button("Preview", "Show it for 15 seconds on any job.", "Show"))
            previewUntil_ = NowS() + 15.0;
        g.Info("Credits", "Roll effects, lucky / unlucky numbers and ids from LandSandBoat (GPL-3.0).");
        if (ch)
            ctx.MarkDirty();
    }
    auto CorModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        if (!args.empty() && ui::Lower(args[0]) == "clear")
        {
            for (auto& s : slots_)
                s = Slot{};
            return true;
        }
        if (!args.empty() && ui::Lower(args[0]) == "preview")
        {
            previewUntil_ = NowS() + 15.0;
            return true;
        }
        return mod::DockCommand(ctx, "cor", args, show_, docked_, locked_);
    }
} // namespace farplaneui
