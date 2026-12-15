/**
 * Farplane UI - skillchain helper (dock wiring SC1): a small movable window that follows the chain on your target.
 *
 * The chain is followed the way the server (LandSandBoat battleutils GetSkillChainEffect) keeps it:
 *   - a weapon skill that lands with no chain opens one: its properties (data/skillchains.hpp) are the resonance,
 *     and the window to continue runs from 3 s to 10 s after it;
 *   - a weapon skill in that window whose property pairs with the resonance makes a skillchain (the action's
 *     additional effect names it: proc kind 1 Light .. 14 Impaction, 15 / 16 Radiance / Umbra); the chain's own
 *     element is then the resonance and the next window is a second shorter (3 s to 9 s, then 8 s, ...);
 *   - too early, or no pair: the weapon skill opens a new chain instead.
 * Magic bursts: the chain's elements, while its window lasts. Weapon skills from your party and alliance count.
 */
#include "common.hpp"
#include "../data/skillchains.hpp"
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
        // xi::SkillchainType order.
        enum : uint8_t { None, Transfixion, Compression, Liquefaction, Scission, Reverberation, Detonation, Induration, Impaction,
            Gravitation, Distortion, Fusion, Fragmentation, Light, Darkness, LightII, DarknessII };
        constexpr const char* kName[17] = {"", "Transfixion", "Compression", "Liquefaction", "Scission", "Reverberation", "Detonation", "Induration",
            "Impaction", "Gravitation", "Distortion", "Fusion", "Fragmentation", "Light", "Darkness", "Radiance", "Umbra"};
        constexpr const char* kIcon[17] = {"", "transfixion", "compression", "liquefaction", "scission", "reverberation", "detonation", "induration",
            "impaction", "gravitation", "distortion", "fusion", "fragmentation", "light", "darkness", "radiance", "umbra"};
        constexpr int kTier[17] = {0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 4, 4};
        // Elements as the day icons number them: 0 fire, 1 earth, 2 water, 3 wind, 4 ice, 5 thunder, 6 light, 7 dark.
        struct Elems
        {
            int n;
            int e[4];
        };
        constexpr Elems kElems[17] = {{0, {}}, {1, {6}}, {1, {7}}, {1, {0}}, {1, {1}}, {1, {2}}, {1, {3}}, {1, {4}}, {1, {5}}, {2, {7, 1}}, {2, {2, 4}},
            {2, {6, 0}}, {2, {3, 5}}, {4, {6, 0, 3, 5}}, {4, {7, 1, 2, 4}}, {4, {6, 0, 3, 5}}, {4, {7, 1, 2, 4}}};
        constexpr uint32_t kElemColor[8] = {0xcf733eff, 0xc9a24aff, 0x5c9be6ff, 0x7cc98aff, 0xa8e0f0ff, 0xb48ae6ff, 0xf3e9d8ff, 0x7a6f9aff};
        constexpr const char* kDayFile[8] = {"0_firesday", "1_earthsday", "2_watersday", "3_windsday", "4_iceday", "5_lightningday", "6_lightsday", "7_darksday"};
        constexpr const char* kElemName[8] = {"Fire", "Earth", "Water", "Wind", "Ice", "Thunder", "Light", "Dark"};
        // (new weapon skill's property, resonance) -> skillchain: LandSandBoat skillchain_map.
        struct Pair
        {
            uint8_t skill, resonance, result;
        };
        constexpr Pair kPairs[] = {{Light, Light, LightII}, {Darkness, Darkness, DarknessII}, {Distortion, Gravitation, Darkness},
            {Fragmentation, Gravitation, Fragmentation}, {Gravitation, Distortion, Darkness}, {Fusion, Distortion, Fusion}, {Gravitation, Fusion, Gravitation},
            {Fragmentation, Fusion, Light}, {Distortion, Fragmentation, Distortion}, {Fusion, Fragmentation, Light}, {Scission, Transfixion, Distortion},
            {Impaction, Liquefaction, Fusion}, {Compression, Detonation, Gravitation}, {Reverberation, Induration, Fragmentation},
            {Compression, Transfixion, Compression}, {Reverberation, Transfixion, Reverberation}, {Transfixion, Compression, Transfixion},
            {Detonation, Compression, Detonation}, {Scission, Liquefaction, Scission}, {Liquefaction, Scission, Liquefaction},
            {Reverberation, Scission, Reverberation}, {Detonation, Scission, Detonation}, {Induration, Reverberation, Induration},
            {Impaction, Reverberation, Impaction}, {Scission, Detonation, Scission}, {Compression, Induration, Compression},
            {Impaction, Induration, Impaction}, {Liquefaction, Impaction, Liquefaction}, {Detonation, Impaction, Detonation}};
        // Additional effect proc kind -> skillchain (ActionProcSkillChain).
        constexpr uint8_t kProc[17] = {None, Light, Darkness, Gravitation, Fragmentation, Distortion, Fusion, Compression, Liquefaction, Induration,
            Reverberation, Transfixion, Scission, Detonation, Impaction, LightII, DarknessII};

        auto Props(uint32_t ws) -> const uint8_t*
        {
            for (const auto& w : sc::kWeaponSkills)
                if (w.id == ws)
                    return w.props;
            return nullptr;
        }
        auto Col(uint32_t hex, float a = 1.0f) -> Rgba
        {
            const Rgba c = ember::Hex(hex);
            return Rgba{c.r, c.g, c.b, c.a * a};
        }
    } // namespace

    void SkillchainModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (id == 0x00A || id == 0x00B)
        {
            chains_.clear();
            lastTarget_ = 0;
            return;
        }
        if (id != 0x028 || data == nullptr || ctx.action == nullptr || ctx.action->category != 3)
            return;
        const action::Packet& p = *ctx.action;
        const uint32_t actor = p.actor, ws = p.param;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        bool ours = false;
        for (uint32_t i = 0; i < 18 && !ours; ++i)
            ours = party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == actor;
        const uint8_t* props = Props(ws);
        if (!ours || props == nullptr || p.targetCount == 0)
            return;
        // First target, its first action (fixed offsets): the message (miss or not) and the additional effect (the skillchain).
        const uint32_t target = p.firstTargetId;
        const uint32_t msg    = p.firstAction.message;
        uint8_t made = None;
        if (p.firstAction.hasAdd)
        {
            const uint32_t kind = p.firstAction.addKind;
            const uint32_t am   = p.firstAction.addMessage;
            if (mod::IsSkillchainMessage(am) && kind < 17)
                made = kProc[kind];
        }
        if (mod::IsWsNoEffect(msg)) // missed / no effect: the chain is untouched
            return;
        const double now = NowS();
        host::Ability* ab     = ctx.core->GetResourceManager()->GetAbilityById(ws);
        const std::string wsName = ab != nullptr && ab->Name[0] != nullptr ? ab->Name[0] : "Weapon skill";
        Chain& c = chains_[target];
        const bool live = c.start > 0 && now < c.start + c.dur;
        if (made != None)
        {
            if (made == Light && live && c.result == Light)
                made = LightII;
            else if (made == Darkness && live && c.result == Darkness)
                made = DarknessII;
            c.step     = live ? c.step + 1 : 2;
            c.dur      = std::max(4.0, (live ? c.dur : 10.0) - 1.0);
            c.prevWs   = c.lastWs;
            c.result   = made;
            c.landedAt = now;
        }
        else
        {
            c.step     = 1;
            c.dur      = 10.0;
            c.result   = None;
            c.prevWs.clear();
            c.landedAt = 0;
            for (int k = 0; k < 3; ++k)
                c.props[k] = props[k];
        }
        c.lastWs   = wsName;
        c.start    = now;
        lastTarget_ = target;
    }

    void SkillchainModule::Frame(Context& ctx)
    {
        (void)ctx;
        const double now = NowS();
        for (auto it = chains_.begin(); it != chains_.end();)
            it = now > it->second.start + it->second.dur + 2.0 ? chains_.erase(it) : std::next(it);
    }

    void SkillchainModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_ || mod::Zoning(ctx))
            return;
        const double now = NowS();
        // The chain on your target, else the last one followed while it lasts.
        auto* mm  = ctx.core->GetMemoryManager();
        auto* tgt = mm->GetTarget();
        auto* ent = mm->GetEntity();
        const uint32_t ti = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
        const uint32_t tsid = ti != 0 && ti < 2304 && ent->GetRawEntity(ti) != nullptr ? ent->GetServerId(ti) : 0;
        const Chain* c = nullptr;
        if (auto it = chains_.find(tsid); tsid != 0 && it != chains_.end())
            c = &it->second;
        else if (auto it2 = chains_.find(lastTarget_); it2 != chains_.end())
            c = &it2->second;
        const double age  = c != nullptr ? now - c->start : 1e9;
        const bool active = c != nullptr && age < c->dur;
        const float fade  = active ? 1.0f : c != nullptr ? static_cast<float>(std::clamp(1.0 - (age - c->dur) / 0.5, 0.0, 1.0)) : 0.0f;
        if (fade <= 0.0f && autoHide_ && locked_ && now >= previewUntil_)
            return;

        const float k = ctx.layout.screenH / 1080.0f * scale_;
        const bool chained = c != nullptr && c->result != None && fade > 0.0f;
        // Your options (like the Chains addon): while engaged and something resonates on the target, each weapon skill you
        // have now (the game's list follows your equipped weapon) that would chain, and what it makes; best first.
        struct Opt
        {
            std::string ws;
            uint8_t result;
        };
        std::vector<Opt> opts;
        if (mine_ && c != nullptr && active)
        {
            auto* pl        = mm->GetPlayer();
            const uint32_t meIdx = mm->GetParty()->GetMemberTargetIndex(0);
            const bool engaged = meIdx != 0 && meIdx < 2304 && ent->GetRawEntity(meIdx) != nullptr && ent->GetStatus(meIdx) == 1;
            if (pl != nullptr && (engaged || now < previewUntil_))
            {
                uint8_t reso[3] = {None, None, None};
                if (c->result != None)
                    reso[0] = c->result;
                else
                    for (int q = 0; q < 3; ++q)
                        reso[q] = c->props[q];
                for (const auto& w : sc::kWeaponSkills)
                {
                    if (!pl->HasWeaponSkill(w.id))
                        continue;
                    uint8_t made = None;
                    for (int r = 0; r < 3 && made == None && reso[r] != None; ++r) // as the server: resonance outer, skill inner
                        for (int q = 0; q < 3 && made == None && w.props[q] != None; ++q)
                            for (const auto& pr : kPairs)
                                if (pr.skill == w.props[q] && pr.resonance == reso[r])
                                {
                                    made = pr.result;
                                    break;
                                }
                    if (made == None)
                        continue;
                    host::Ability* ab = ctx.core->GetResourceManager()->GetAbilityById(w.id);
                    if (ab != nullptr && ab->Name[0] != nullptr && ab->Name[0][0] != '\0')
                        opts.push_back({ab->Name[0], made});
                }
                std::sort(opts.begin(), opts.end(), [](const Opt& a, const Opt& b) { return kTier[a.result] != kTier[b.result] ? kTier[a.result] > kTier[b.result] : a.ws < b.ws; });
                if (static_cast<int>(opts.size()) > maxOpts_)
                    opts.resize(static_cast<size_t>(maxOpts_));
            }
        }
        const float baseH = (chained ? 122.0f : 96.0f) * k, optLine = std::round(16.0f * k);
        const float W = std::round(330.0f * k), H = std::round(baseH + (opts.empty() ? 0.0f : 6.0f * k + optLine * static_cast<float>(opts.size())));
        // Anchored: just above the target bar, over the target debuff row (20 px icons + their time), growing upward
        // when the burst row shows; follows the bar. Dragging it (unlocked) makes it free-standing.
        if (ctx.targetBarRect.valid())
            lastTb_ = ctx.targetBarRect;
        if ((anchored_ && locked_) || user_.x < 0)
        {
            const float sk = ctx.layout.screenH / 1080.0f;
            const float debuffRow = std::round(20.0f * sk) + std::max(10.0f, 11.0f * sk) + 2.0f + 4.0f * sk;
            user_ = lastTb_.valid() ? Rect{lastTb_.x, lastTb_.y - debuffRow - 6.0f * sk - H, W, H}
                                    : Rect{ctx.layout.screenW * 0.5f - W * 0.5f, ctx.layout.screenH * 0.18f, W, H};
        }
        gui->SetNextWindowPos(ImVec2(user_.x, user_.y), locked_ ? ImGuiCond_Always : ImGuiCond_Appearing);
        gui->SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse |
                                   (locked_ ? ImGuiWindowFlags_NoMove : 0);
        if (gui->Begin("##fpui_skillchain", nullptr, f))
        {
            const auto& t  = ember::T();
            const ImVec2 o = gui->GetWindowPos();
            if (!locked_ && (o.x != user_.x || o.y != user_.y))
            {
                user_.x = o.x, user_.y = o.y;
                anchored_ = false; // dragged: free-standing from now on
                if (!gui->IsMouseDown(ImGuiMouseButton_Left))
                    ctx.MarkDirty();
            }
            const float a   = std::max(fade, 0.6f);
            const ImVec2 m  = gui->GetIO().MousePos;
            const char* res = k > 1.25f ? "@2x" : "";
            auto tex = [&](const std::string& rel) { return ctx.textures->File(ctx.resourceDir + rel); };
            ember::RoundRect(gui, o, ImVec2(W, H), Rgba{t.glass.r, t.glass.g, t.glass.b, t.glass.a * a}, Rgba{t.edge.r, t.edge.g, t.edge.b, t.edge.a * a},
                t.S(t.radius), 1.0f);
            const float px = std::round(12.0f * k);
            // Title + lock.
            gui->PushFont(nullptr, std::max(9.0f, std::round(11.0f * k)));
            ember::Text(gui, ImVec2(o.x + px, o.y + 6.0f * k), Rgba{t.muted.r, t.muted.g, t.muted.b, a}, "Skillchain");
            gui->PopFont();
            {
                const float ls = std::round(14.0f * k);
                const ImVec2 lp(o.x + W - px - ls, o.y + 6.0f * k);
                if (IDirect3DTexture8* lk = tex("artkit\\icon_lock.png"); lk != nullptr)
                    ui::ImageAt(gui, lk, lp, ImVec2(ls, ls), ImVec2(0, 0), ImVec2(1, 1), locked_ ? t.amber : t.dim, a);
                if (m.x >= lp.x - 2 && m.y >= lp.y - 2 && m.x < lp.x + ls + 2 && m.y < lp.y + ls + 2)
                {
                    gui->SetTooltip(locked_ ? "Locked (click to unlock and drag the window)" : "Unlocked: drag the window (click to lock)");
                    if (gui->IsMouseClicked(ImGuiMouseButton_Left))
                        locked_ = !locked_, ctx.MarkDirty();
                }
            }
            if (c == nullptr || fade <= 0.0f)
            {
                gui->PushFont(nullptr, std::max(10.0f, std::round(12.0f * k)));
                ember::Text(gui, ImVec2(o.x + px, o.y + 36.0f * k), Rgba{t.dim.r, t.dim.g, t.dim.b, 1}, "No chain");
                gui->PopFont();
            }
            else
            {
                const uint8_t shownType = chained ? c->result : c->props[0];
                const float isz = std::round(26.0f * k);
                if (IDirect3DTexture8* ic = tex(std::string("ember_dock\\skillchain\\sc_") + kIcon[shownType] + "_20@2x.png"); ic != nullptr)
                    ui::ImageAt(gui, ic, ImVec2(o.x + px, o.y + 28.0f * k), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, fade);
                const float tx = o.x + px + isz + 10.0f * k;
                const Rgba elemCol = Col(kElemColor[kElems[shownType].e[0]], fade);
                // Chain just landed: a short ivory glow behind the icon.
                if (chained && now - c->landedAt < 0.4)
                    ember::RoundRect(gui, ImVec2(o.x + px - 4 * k, o.y + 24 * k), ImVec2(isz + 8 * k, isz + 8 * k), Rgba{1, 0.97f, 0.9f, 0.35f * fade},
                        Rgba{0, 0, 0, 0}, 8 * k, 0.0f);
                gui->PushFont(nullptr, std::max(10.0f, std::round(13.0f * k)));
                char head[64]{};
                if (chained)
                {
                    std::string up = kName[c->result];
                    for (auto& ch : up)
                        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    ember::Text(gui, ImVec2(tx, o.y + 26.0f * k), elemCol, up.c_str());
                }
                else
                {
                    ::sprintf_s(head, "Step %d", c->step);
                    ember::Text(gui, ImVec2(tx, o.y + 26.0f * k), Rgba{t.ivory.r, t.ivory.g, t.ivory.b, fade}, head);
                }
                gui->PopFont();
                gui->PushFont(nullptr, std::max(9.0f, std::round(11.0f * k)));
                std::string sub = c->lastWs;
                if (chained)
                {
                    ::sprintf_s(head, "Step %d  ", c->step);
                    sub = head + (c->prevWs.empty() ? std::string() : c->prevWs + " > ") + c->lastWs;
                }
                else
                {
                    std::string ps;
                    for (int q = 0; q < 3 && c->props[q] != None; ++q)
                        ps += std::string(q > 0 ? ", " : "  (") + kName[c->props[q]];
                    sub += ps.empty() ? "" : ps + ")";
                }
                ember::Text(gui, ImVec2(tx, o.y + 44.0f * k), Rgba{t.muted.r, t.muted.g, t.muted.b, fade}, sub.c_str());
                // What it can go on to (highest tier first).
                std::vector<uint8_t> next;
                for (const auto& p : kPairs)
                {
                    bool resonates = false;
                    if (chained)
                        resonates = p.resonance == c->result;
                    else
                        for (int q = 0; q < 3; ++q)
                            resonates |= c->props[q] != None && p.resonance == c->props[q];
                    if (resonates && std::find(next.begin(), next.end(), p.result) == next.end())
                        next.push_back(p.result);
                }
                std::stable_sort(next.begin(), next.end(), [](uint8_t x, uint8_t y) { return kTier[x] > kTier[y]; });
                if (!next.empty())
                {
                    std::string nx = "-> ";
                    for (size_t q = 0; q < next.size() && q < 2; ++q)
                        nx += std::string(q > 0 ? " / " : "") + kName[next[q]];
                    ember::TextRight(gui, o.x + W - px, o.y + 28.0f * k, Rgba{t.amber.r, t.amber.g, t.amber.b, fade}, nx.c_str());
                }
                // Window bar: 0 .. 10 s after the last weapon skill, the open window (3 s .. its end) shaded.
                const float bx = o.x + px, bw = W - px * 2, bh = std::round(8.0f * k), by = o.y + 76.0f * k;
                const double span = 10.0, open = 3.0;
                const float x3 = bx + bw * static_cast<float>(open / span), xe = bx + bw * static_cast<float>(std::min(c->dur, span) / span);
                ember::RoundRect(gui, ImVec2(bx, by), ImVec2(bw, bh), Rgba{0.039f, 0.047f, 0.094f, 0.78f * fade}, Rgba{t.edgeDim.r, t.edgeDim.g, t.edgeDim.b, fade},
                    bh * 0.5f, 1.0f);
                ember::RoundRect(gui, ImVec2(x3, by), ImVec2(xe - x3, bh), Rgba{t.amber.r, t.amber.g, t.amber.b, 0.16f * fade}, Rgba{0, 0, 0, 0}, bh * 0.5f, 0.0f);
                const bool waiting = age < open;
                const float fill   = static_cast<float>(std::clamp(age / span, 0.0, 1.0));
                const Rgba fc      = waiting ? t.amber : t.ember;
                if (active && !waiting)
                    ember::RoundRect(gui, ImVec2(bx - 2 * k, by - 2 * k), ImVec2(bw * fill + 4 * k, bh + 4 * k), Rgba{fc.r, fc.g, fc.b, 0.25f}, Rgba{0, 0, 0, 0},
                        (bh + 4 * k) * 0.5f, 0.0f);
                if (fill > 0)
                    ember::RoundRect(gui, ImVec2(bx, by), ImVec2(std::max(bh, bw * fill), bh), Rgba{fc.r, fc.g, fc.b, fade}, Rgba{0, 0, 0, 0}, bh * 0.5f, 0.0f);
                char lab[32]{};
                if (!active)
                    ::sprintf_s(lab, "closed");
                else if (waiting)
                    ::sprintf_s(lab, "wait %.1f", open - age);
                else
                    ::sprintf_s(lab, "GO  %.1f", c->dur - age);
                ember::TextRight(gui, o.x + W - px, o.y + 58.0f * k, waiting || !active ? Rgba{t.amber.r, t.amber.g, t.amber.b, fade} : Rgba{t.ember.r, t.ember.g, t.ember.b, fade}, lab);
                // Magic burst: the chain's elements while its window lasts.
                if (chained)
                {
                    const float my = o.y + 94.0f * k, es = std::round(16.0f * k);
                    ember::Text(gui, ImVec2(bx, my + (es - gui->GetTextLineHeight()) * 0.5f), Rgba{t.ivory.r, t.ivory.g, t.ivory.b, fade}, "MB");
                    float ex = bx + gui->CalcTextSize("MB").x + 8.0f * k;
                    std::string tip = "Magic burst:";
                    for (int q = 0; q < kElems[c->result].n; ++q)
                    {
                        const int e = kElems[c->result].e[q];
                        if (IDirect3DTexture8* ic = tex(std::string("ember_dock\\days\\day_") + kDayFile[e] + "_16" + res + ".png"); ic != nullptr)
                            ui::ImageAt(gui, ic, ImVec2(ex, my), ImVec2(es, es), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, fade);
                        tip += std::string(" ") + kElemName[e];
                        ex += es + 4.0f * k;
                    }
                    const float mx = ex + 6.0f * k, mw = bx + bw - mx, mby = my + (es - bh) * 0.5f;
                    const float left = static_cast<float>(std::clamp((c->dur - age) / c->dur, 0.0, 1.0));
                    ember::RoundRect(gui, ImVec2(mx, mby), ImVec2(mw, bh), Rgba{0.039f, 0.047f, 0.094f, 0.78f * fade}, Rgba{t.edgeDim.r, t.edgeDim.g, t.edgeDim.b, fade},
                        bh * 0.5f, 1.0f);
                    if (left > 0)
                        ember::RoundRect(gui, ImVec2(mx, mby), ImVec2(std::max(bh, mw * left), bh), Col(kElemColor[kElems[c->result].e[0]], fade), Rgba{0, 0, 0, 0},
                            bh * 0.5f, 0.0f);
                    if (m.x >= bx && m.x < bx + bw && m.y >= my && m.y < my + es)
                        gui->SetTooltip("%s", tip.c_str());
                }
                // Your weapon skills that chain from here: name, then what it makes (in its element colour, with its level).
                if (!opts.empty())
                {
                    float oy = o.y + baseH;
                    ui::ImageAt(gui, ctx.white, ImVec2(o.x + px, oy - 2.0f * k), ImVec2(W - px * 2, 1), ImVec2(0, 0), ImVec2(1, 1),
                        Rgba{t.amber.r, t.amber.g, t.amber.b, 0.2f * fade});
                    oy += 4.0f * k;
                    for (const auto& op : opts)
                    {
                        ember::Text(gui, ImVec2(o.x + px, oy), Rgba{t.ivory.r, t.ivory.g, t.ivory.b, fade}, op.ws.c_str());
                        char lv[8]{};
                        ::sprintf_s(lv, "Lv%d", kTier[op.result]);
                        const float lvW = gui->CalcTextSize(lv).x;
                        ember::TextRight(gui, o.x + W - px, oy, Rgba{t.dim.r, t.dim.g, t.dim.b, fade}, lv);
                        ember::TextRight(gui, o.x + W - px - lvW - 6.0f * k, oy, Col(kElemColor[kElems[op.result].e[0]], fade), kName[op.result]);
                        oy += optLine;
                    }
                }
                gui->PopFont();
            }
        }
        gui->Dummy(ImVec2(0, 0));
        gui->End();
        gui->PopStyleVar(2);
    }

    void SkillchainModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "skillchain";
        show_     = cfg->GetBool(alias, S, "show", show_);
        locked_   = cfg->GetBool(alias, S, "locked", locked_);
        autoHide_ = cfg->GetBool(alias, S, "autoHide", autoHide_);
        mine_     = cfg->GetBool(alias, S, "myOptions", mine_);
        maxOpts_  = std::clamp(cfg->GetInt32(alias, S, "maxOptions", maxOpts_), 1, 12);
        scale_    = std::clamp(cfg->GetFloat(alias, S, "scale", scale_), 0.6f, 2.0f);
        ui::LoadRect(cfg, alias, S, "win", user_);
        anchored_ = cfg->GetBool(alias, S, "anchored", anchored_);
    }
    void SkillchainModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "skillchain";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetB(cfg, alias, S, "locked", locked_);
        ui::SetB(cfg, alias, S, "autoHide", autoHide_);
        ui::SetB(cfg, alias, S, "myOptions", mine_);
        ui::SetI(cfg, alias, S, "maxOptions", maxOpts_);
        ui::SetF(cfg, alias, S, "scale", scale_);
        ui::SaveRect(cfg, alias, S, "win", user_);
        ui::SetB(cfg, alias, S, "anchored", anchored_);
    }
    void SkillchainModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "A small window following the skillchain on your target: step, the window to continue (wait / GO), what it "
                                      "can become, and the magic burst elements once a chain lands.", show_);
        ch |= g.Toggle("Locked", "Off: drag the window (the lock icon on it does the same).", locked_);
        ch |= g.Toggle("Hide with no chain", "Only show while a chain is going.", autoHide_);
        ch |= g.Toggle("Your options", "While you're engaged: your weapon skills (for the weapon you have on) that would continue the chain, "
                                       "and what each makes, best first.", mine_);
        if (mine_)
            ch |= g.Slider("Options shown", "Most weapon skills listed.", maxOpts_, 1, 12);
        ch |= g.Slider("Scale", "Window size.", scale_, 0.6f, 2.0f, "%.2f");
        if (g.Button("Position", "Back above the target bar, following it (dragging the window frees it).", "Reset"))
            user_.x = -1, anchored_ = true, ch = true;
        if (g.Button("Preview", "Show the window for 10 seconds to place it.", "Show"))
            previewUntil_ = NowS() + 10.0;
        g.Info("Credits", "Weapon skill properties, skillchain pairs and timing from LandSandBoat (GPL-3.0).");
        if (ch)
            ctx.MarkDirty();
    }
    auto SkillchainModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
            show_ = sub == "toggle" ? !show_ : sub == "show", ctx.MarkDirty();
        else if (sub == "lock" || sub == "unlock")
            locked_ = sub == "lock", ctx.MarkDirty();
        else if (sub == "clear")
            chains_.clear();
        else
            ctx.Print("/fpui skillchain [show|hide] | lock | unlock | clear");
        return true;
    }
} // namespace farplaneui
