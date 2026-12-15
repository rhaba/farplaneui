/**
 * Farplane UI - floating combat text (dock wiring FT1): damage, crits, weapon skills, magic bursts, skillchains, heals
 * and misses rising from above the head of whoever took them. Off by default; the game's own numbers stay (they can't
 * be turned off from a plugin), so this is an addition.
 *
 * Source: the action packet (0x028), per target and action: the param (amount) and message decide the kind:
 *   melee 1 hit / 67 crit / 15 miss, ranged 352 hit / 353 crit / 354 miss / 576-577 squarely / true, weapon skill
 *   185 / 188 miss, magic 2 damage / 252 burst / 7, 24, 102, 238, 263, 306, 367 heal / 85, 284 resist, abilities 110,
 *   monster moves 185 / 187 (drain); a skillchain is the additional effect (proc 1-16, its param the damage).
 * Placement: the entity's position (game world X, height, Y; up is -Y) plus a head height, through the captured
 * camera's view and projection each frame, so numbers follow their target.
 */
#include "common.hpp"
#include "../ember.hpp"

#include <chrono>
#include <cmath>
#include <random>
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
        template <size_t N>
        auto In(uint32_t m, const uint16_t (&set)[N]) -> bool
        {
            for (const uint16_t s : set)
                if (s == m)
                    return true;
            return false;
        }
        constexpr uint16_t kHit[]   = {1, 110, 185, 187, 197, 2, 227, 252, 264, 265, 274, 352, 353, 576, 577, 317, 522, 802};
        constexpr uint16_t kCrit[]  = {67, 353};
        constexpr uint16_t kMiss[]  = {15, 63, 158, 188, 245, 282, 324, 354};
        constexpr uint16_t kResist[] = {85, 284, 653, 654, 655, 656};
        constexpr uint16_t kHeal[]  = {7, 24, 102, 238, 263, 306, 318, 367};
        constexpr uint16_t kBurst[] = {252, 265, 274, 379, 747, 748};
        // Skillchain proc kind (ActionProcSkillChain) -> name and element colour.
        constexpr const char* kScName[17] = {"", "Light", "Darkness", "Gravitation", "Fragmentation", "Distortion", "Fusion", "Compression",
            "Liquefaction", "Induration", "Reverberation", "Transfixion", "Scission", "Detonation", "Impaction", "Radiance", "Umbra"};
        constexpr uint32_t kScColor[17] = {0xf3e9d8ff, 0xf3e9d8ff, 0x7a6f9aff, 0x7a6f9aff, 0xb48ae6ff, 0x5c9be6ff, 0xcf733eff, 0x7a6f9aff,
            0xcf733eff, 0xa8e0f0ff, 0x5c9be6ff, 0xf3e9d8ff, 0xc9a24aff, 0x7cc98aff, 0xb48ae6ff, 0xf3e9d8ff, 0x7a6f9aff};
        // Spell element (resource Element: 0 fire .. 7 dark) -> burst glow colour.
        constexpr uint32_t kElemColor[8] = {0xcf733eff, 0xa8e0f0ff, 0x7cc98aff, 0xc9a24aff, 0xb48ae6ff, 0x5c9be6ff, 0xf3e9d8ff, 0x7a6f9aff};
        auto Rand(float lo, float hi) -> float
        {
            static std::mt19937 rng{12345u};
            return std::uniform_real_distribution<float>(lo, hi)(rng);
        }
    } // namespace

    // Who an action involves: you, party / alliance, or anyone else.
    auto CombatTextModule::Who(Context& ctx, uint32_t serverId) -> int
    {
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        if (serverId == party->GetMemberServerId(0))
            return 0;
        for (uint32_t i = 1; i < 18; ++i)
            if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == serverId)
                return 1;
        return 2;
    }

    auto CombatTextModule::IndexOf(Context& ctx, uint32_t serverId) -> uint16_t
    {
        auto* mm  = ctx.core->GetMemoryManager();
        auto* ent = mm->GetEntity();
        auto* party = mm->GetParty();
        for (uint32_t i = 0; i < 18; ++i)
            if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == serverId)
                return static_cast<uint16_t>(party->GetMemberTargetIndex(i));
        if ((serverId & 0xFF000000u) == 0x01000000u) // monsters / NPCs: the low 12 bits are the index
        {
            const uint16_t idx = static_cast<uint16_t>(serverId & 0xFFF);
            if (ent->GetRawEntity(idx) != nullptr && ent->GetServerId(idx) == serverId)
                return idx;
        }
        const uint32_t now = ::GetTickCount();
        if (const auto it = indexCache_.find(serverId); it != indexCache_.end())
        {
            const uint16_t idx = it->second.index;
            if (idx != 0 && ent->GetRawEntity(idx) != nullptr && ent->GetServerId(idx) == serverId)
                return idx;
            if (idx == 0 && now - it->second.at < 2000)
                return 0; // looked for recently and not there
        }
        if (indexCache_.size() > 512)
            indexCache_.clear(); // bounded: a busy city only refills what is still acting
        uint16_t found = 0;
        for (uint32_t i = 0; i < 0x900; ++i)
            if (ent->GetRawEntity(i) != nullptr && ent->GetServerId(i) == serverId)
            {
                found = static_cast<uint16_t>(i);
                break;
            }
        indexCache_[serverId] = IndexHit{found, now};
        return found;
    }

    void CombatTextModule::Push(Context& ctx, uint16_t idx, Item it)
    {
        (void)ctx;
        if (idx == 0)
            return;
        it.index = idx;
        it.born  = NowS();
        it.jitter = Rand(-12.0f, 12.0f);
        // Lane: the one whose newest number has drifted furthest (or is empty).
        double newest[3] = {-1, -1, -1};
        int count = 0;
        for (const auto& x : items_)
            if (x.index == idx)
            {
                newest[x.lane + 1] = std::max(newest[x.lane + 1], x.born);
                ++count;
            }
        int lane = 0;
        double best = 1e18;
        for (int l : {0, -1, 1})
            if (newest[l + 1] < best)
                best = newest[l + 1], lane = l;
        it.lane = lane;
        // At most 12 per head: auto-attacks go first, then the oldest.
        if (count >= 12)
        {
            auto victim = items_.end();
            for (auto x = items_.begin(); x != items_.end(); ++x)
                if (x->index == idx && (victim == items_.end() || (x->kind == Kind::Hit && victim->kind != Kind::Hit) ||
                                           (x->kind == victim->kind && x->born < victim->born)))
                    victim = x;
            if (victim != items_.end())
                items_.erase(victim);
        }
        items_.push_back(std::move(it));
    }

    void CombatTextModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)size;
        if (!show_ || id != 0x028 || data == nullptr || ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        const uint32_t actor = p.actor, category = p.category, action = p.param;
        const int from = Who(ctx, actor);
        auto* res = ctx.core->GetResourceManager();
        std::string wsName;
        Rgba elem = ember::Hex(0xf3e9d8ff);
        if (category == 3 || category == 11 || category == 13)
        {
            host::Ability* ab = res->GetAbilityById(category == 3 ? action : action + 0x200);
            if (category == 3 && ab != nullptr && ab->Name[0] != nullptr)
                wsName = ab->Name[0];
        }
        else if (category == 4)
            if (host::Spell* sp = res->GetSpellById(action); sp != nullptr && sp->Element < 8)
                elem = ember::Hex(kElemColor[sp->Element]);
        for (uint32_t t = 0; t < p.targetsDecoded; ++t)
        {
            const action::Target& tg = p.targets[t];
            const uint32_t target    = tg.id;
            const int to = Who(ctx, target);
            uint16_t idx = 0;
            bool looked = false;
            auto where = [&]() {
                if (!looked)
                    idx = IndexOf(ctx, target), looked = true;
                return idx;
            };
            for (uint32_t a = 0; a < tg.count; ++a)
            {
                const action::Action& ac = p.ActionOf(tg, a);
                const uint32_t param = ac.param, msg = ac.message;
                uint32_t scKind = 0, scDmg = 0;
                if (ac.hasAdd)
                {
                    const uint32_t kind = ac.addKind, ap = ac.addParam, am = ac.addMessage;
                    if (mod::IsSkillchainMessage(am) && kind < 17)
                        scKind = kind, scDmg = ap;
                }

                // Filters: whose action, and incoming (a monster hitting you).
                const bool incoming = to == 0 && from == 2;
                const bool heal     = In(msg, kHeal);
                if (incoming ? !incoming_ : heal ? !heals_ : from == 0 ? !mine_ : from == 1 ? !party_ : !others_)
                    continue;
                Item it;
                const bool miss = In(msg, kMiss), resist = In(msg, kResist);
                if (miss || resist)
                {
                    if (!misses_)
                        continue;
                    it.kind = Kind::Miss, it.text = miss ? "Miss" : "Resist";
                }
                else if (heal)
                {
                    if (param == 0)
                        continue;
                    it.kind = Kind::Heal, it.text = "+" + std::to_string(param);
                    if (category == 4)
                        if (host::Spell* sp = res->GetSpellById(action); sp != nullptr && sp->Name[0] != nullptr)
                            it.label = sp->Name[0];
                }
                else if (In(msg, kHit) || In(msg, kCrit))
                {
                    if (param < static_cast<uint32_t>(minDamage_))
                        continue;
                    it.text = (incoming ? "-" : "") + std::to_string(param);
                    if (incoming)
                        it.kind = Kind::Incoming;
                    else if (In(msg, kBurst))
                        it.kind = Kind::Burst, it.color = elem;
                    else if (category == 3)
                        it.kind = Kind::WeaponSkill, it.label = wsName;
                    else if (In(msg, kCrit))
                        it.kind = Kind::Crit;
                    else
                        it.kind = Kind::Hit;
                }
                else
                    it.kind = Kind::None;
                if (it.kind != Kind::None && where() != 0)
                    Push(ctx, idx, it);
                if (scKind != 0 && !incoming && where() != 0)
                {
                    Item sc;
                    sc.kind  = Kind::Skillchain;
                    sc.label = kScName[scKind];
                    sc.text  = std::to_string(scDmg);
                    sc.color = ember::Hex(kScColor[scKind]);
                    Push(ctx, idx, sc);
                }
            }
        }
    }

    void CombatTextModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_ || items_.empty() || !ctx.camera.Fresh())
        {
            if (!ctx.camera.Fresh())
                items_.clear();
            return;
        }
        const double now = NowS();
        auto* ent = ctx.core->GetMemoryManager()->GetEntity();
        const auto& v = ctx.camera.view;
        const auto& p = ctx.camera.proj;
        const float W = ctx.layout.screenW, H = ctx.layout.screenH, k = H / 1080.0f * scale_;
        auto project = [&](float x, float y, float z, ImVec2& out) -> bool {
            const float vx = x * v._11 + y * v._21 + z * v._31 + v._41;
            const float vy = x * v._12 + y * v._22 + z * v._32 + v._42;
            const float vz = x * v._13 + y * v._23 + z * v._33 + v._43;
            const float vw = x * v._14 + y * v._24 + z * v._34 + v._44;
            const float cx = vx * p._11 + vy * p._21 + vz * p._31 + vw * p._41;
            const float cy = vx * p._12 + vy * p._22 + vz * p._32 + vw * p._42;
            const float cw = vx * p._14 + vy * p._24 + vz * p._34 + vw * p._44;
            if (cw <= 0.01f)
                return false;
            const float nx = cx / cw, ny = cy / cw;
            if (std::abs(nx) > 1.3f || std::abs(ny) > 1.3f)
                return false;
            out = ImVec2((nx + 1.0f) * 0.5f * W, (1.0f - ny) * 0.5f * H);
            return true;
        };
        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(W, H), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;
        if (gui->Begin("##fpui_combattext", nullptr, f))
        {
            const Rgba outline = ember::Hex(0x101324dc);
            // Numbers in Oxanium Bold, labels (CRIT, MB, weapon skills) in Cinzel caps with tracking: the dock's faces.
            // ImGui can't blur, so the outline and the aura are faint copies of the text around it:
            //   outline: 12 directions, radius ~5.5% of the size (round, no square corners);
            //   aura (crits, weapon skills, bursts, skillchains): 4 rings out to 42% of the size, fainter outward.
            // Tuned against a frame-by-frame simulation of these draws (dist/sct/sct_sim.py).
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
            enum class Face
            {
                Number,
                Label
            };
            auto text = [&](float cx, float y, float px, const Rgba& col, const char* s, float a, const Rgba* glow, Face face = Face::Number) {
                px = std::max(8.0f, px);
                const bool label = face == Face::Label;
                cfg::PushFont(gui, label ? cfg::Font::Title : cfg::Font::NumBold, px);
                const float track = label ? px * 0.12f : 0.0f;
                const float w     = label ? cfg::TrackedWidth(gui, s, track) : gui->CalcTextSize(s).x;
                const float h     = gui->GetTextLineHeight();
                const float x     = cx - w * 0.5f;
                auto draw = [&](float dx, float dy, const Rgba& c) {
                    if (label)
                        cfg::TrackedText(gui, ImVec2(x + dx, y + dy), c, s, track);
                    else
                        ember::Text(gui, ImVec2(x + dx, y + dy), c, s);
                };
                if (glow != nullptr && !label)
                {
                    const Rgba g{glow->r + (1.0f - glow->r) * 0.12f, glow->g + (1.0f - glow->g) * 0.12f, glow->b + (1.0f - glow->b) * 0.12f, 1.0f};
                    for (const auto& r : kGlow)
                        for (const auto& d : *r.dirs)
                            draw(d.x * r.radius * px, d.y * r.radius * px, Rgba{g.r, g.g, g.b, r.alpha * a});
                }
                const float ro = std::min(3.5f * k, std::max(1.5f, px * 0.055f));
                for (const auto& d : d12)
                    draw(d.x * ro, d.y * ro, Rgba{outline.r, outline.g, outline.b, outline.a * a});
                draw(0.0f, 0.0f, Rgba{col.r, col.g, col.b, col.a * a});
                cfg::PopFont(gui);
                return h;
            };
            const Rgba ivory = ember::Hex(0xf3e9d8ff), gold = ember::Hex(0xf2c45aff), emberC = ember::Hex(0xcf733eff), heal = ember::Hex(0x7fd6c0ff),
                       muted = ember::Hex(0xb9ad9cff), hurt = ember::Hex(0xe56048ff);
            for (auto it = items_.begin(); it != items_.end();)
            {
                const Item& x = *it;
                const bool big  = x.kind == Kind::WeaponSkill || x.kind == Kind::Burst || x.kind == Kind::Skillchain;
                const double life = big ? 1.6 : 1.3, age = now - x.born;
                if (age > life || x.index == 0 || ent->GetRawEntity(x.index) == nullptr)
                {
                    it = items_.erase(it);
                    continue;
                }
                // Head: position plus a height (up is -Y); monsters by their model size.
                const bool mob = (ent->GetSpawnFlags(x.index) & 0x10u) != 0;
                const float head = mob ? std::clamp(ent->GetModelSize(x.index) * 1.1f, 1.6f, 7.0f) : 2.0f;
                ImVec2 at;
                if (!project(ent->GetLocalPositionX(x.index), ent->GetLocalPositionZ(x.index) - head, ent->GetLocalPositionY(x.index), at))
                {
                    ++it;
                    continue;
                }
                // Pop (crits 1.25, big ones 1.35; plain hits none), drift up ~40 px/s eased out, fade 0.8 s -> end.
                const float pop  = x.kind == Kind::Crit ? 1.25f : big ? 1.35f : 1.0f;
                float sc = 1.0f;
                if (pop > 1.0f)
                    sc = age < 0.06 ? 0.6f + (pop - 0.6f) * static_cast<float>(age / 0.06) : age < 0.15 ? pop + (1.0f - pop) * static_cast<float>((age - 0.06) / 0.09) : 1.0f;
                const float u     = static_cast<float>(age / life);
                const float rise  = 40.0f * k * static_cast<float>(life) * (1.0f - (1.0f - u) * (1.0f - u));
                const float alpha = age < 0.8 ? 1.0f : static_cast<float>(std::clamp(1.0 - (age - 0.8) / (life - 0.8), 0.0, 1.0));
                const float cx = at.x + (static_cast<float>(x.lane) * 40.0f + x.jitter) * k;
                float y = at.y - rise;
                switch (x.kind)
                {
                case Kind::Hit: text(cx, y, 20 * k * sc, ivory, x.text.c_str(), alpha, nullptr); break;
                case Kind::Crit:
                    text(cx, y - 13 * k, 11 * k, gold, "CRIT", alpha, nullptr, Face::Label);
                    text(cx, y, 30 * k * sc, gold, x.text.c_str(), alpha, &gold);
                    break;
                case Kind::WeaponSkill:
                {
                    std::string up = x.label;
                    for (auto& ch : up)
                        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    text(cx, y - 18 * k, 13 * k, emberC, up.c_str(), alpha, nullptr, Face::Label);
                    text(cx, y, 38 * k * sc, emberC, x.text.c_str(), alpha, &emberC);
                    break;
                }
                case Kind::Burst:
                    text(cx, y - 14 * k, 12 * k, x.color, "MB", alpha, nullptr, Face::Label);
                    text(cx, y, 34 * k * sc, ivory, x.text.c_str(), alpha, &x.color);
                    break;
                case Kind::Skillchain:
                    text(cx, y - 24 * k, 22 * k * sc, x.color, x.label.c_str(), alpha, nullptr, Face::Label);
                    text(cx, y, 28 * k * sc, ivory, x.text.c_str(), alpha, &x.color);
                    break;
                case Kind::Heal:
                    if (!x.label.empty())
                        text(cx, y - 12 * k, 10 * k, heal, x.label.c_str(), alpha, nullptr, Face::Label);
                    text(cx, y, 22 * k, heal, x.text.c_str(), alpha, nullptr);
                    break;
                case Kind::Miss: text(cx, y, 14 * k, muted, x.text.c_str(), alpha, nullptr); break;
                case Kind::Incoming: text(cx, y, 22 * k, hurt, x.text.c_str(), alpha, nullptr); break;
                default: break;
                }
                ++it;
            }
        }
        gui->Dummy(ImVec2(0, 0));
        gui->End();
    }

    void CombatTextModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "combatText";
        show_      = cfg->GetBool(alias, S, "enabled", show_);
        mine_      = cfg->GetBool(alias, S, "mine", mine_);
        party_     = cfg->GetBool(alias, S, "party", party_);
        others_    = cfg->GetBool(alias, S, "others", others_);
        incoming_  = cfg->GetBool(alias, S, "incoming", incoming_);
        heals_     = cfg->GetBool(alias, S, "heals", heals_);
        misses_    = cfg->GetBool(alias, S, "misses", misses_);
        minDamage_ = std::max(0, cfg->GetInt32(alias, S, "minDamage", minDamage_));
        scale_     = std::clamp(cfg->GetFloat(alias, S, "scale", scale_), 0.5f, 2.5f);
    }
    void CombatTextModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "combatText";
        ui::SetB(cfg, alias, S, "enabled", show_);
        ui::SetB(cfg, alias, S, "mine", mine_);
        ui::SetB(cfg, alias, S, "party", party_);
        ui::SetB(cfg, alias, S, "others", others_);
        ui::SetB(cfg, alias, S, "incoming", incoming_);
        ui::SetB(cfg, alias, S, "heals", heals_);
        ui::SetB(cfg, alias, S, "misses", misses_);
        ui::SetI(cfg, alias, S, "minDamage", minDamage_);
        ui::SetF(cfg, alias, S, "scale", scale_);
    }
    void CombatTextModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Damage, crits, weapon skills, magic bursts, skillchains, heals and misses rising from above heads. "
                                      "The game's own numbers can't be turned off, so this shows alongside them.", show_);
        ch |= g.Slider("Scale", "Size of the numbers.", scale_, 0.5f, 2.5f, "%.2f");
        g.Section("Show");
        ch |= g.Toggle("Yours", "What you do.", mine_);
        ch |= g.Toggle("Party", "What your party and alliance do.", party_);
        ch |= g.Toggle("Others", "Everyone else (other players, monsters on each other).", others_);
        ch |= g.Toggle("Damage to you", "Monsters hitting you, as red \"-N\" over your head.", incoming_);
        ch |= g.Toggle("Heals", "\"+N\" with the spell's name.", heals_);
        ch |= g.Toggle("Misses and resists", "Small muted \"Miss\" / \"Resist\".", misses_);
        ch |= g.Slider("Minimum damage", "Hide hits below this.", minDamage_, 0, 500);
        if (g.Button("Preview", "A few sample numbers over your head.", "Show"))
        {
            const uint16_t me = static_cast<uint16_t>(ctx.core->GetMemoryManager()->GetParty()->GetMemberTargetIndex(0));
            Item a; a.kind = Kind::Hit; a.text = "248"; Push(ctx, me, a);
            Item b; b.kind = Kind::Crit; b.text = "612"; Push(ctx, me, b);
            Item c; c.kind = Kind::WeaponSkill; c.text = "1840"; c.label = "Savage Blade"; Push(ctx, me, c);
            Item d; d.kind = Kind::Heal; d.text = "+356"; d.label = "Cure III"; Push(ctx, me, d);
        }
        if (ch)
            ctx.MarkDirty();
    }
    auto CombatTextModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "on" || sub == "off" || sub == "toggle")
        {
            show_ = sub == "toggle" ? !show_ : sub == "on";
            ctx.MarkDirty();
            ctx.Print(std::string("Combat text: ") + (show_ ? "on." : "off."));
        }
        else if (sub == "clear")
            items_.clear();
        else
            ctx.Print("/fpui combattext on | off | toggle | clear");
        return true;
    }
} // namespace farplaneui
