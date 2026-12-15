/**
 * Farplane UI - buff timers on party members (songs, enhancing magic), in a block of its own that can be moved.
 *
 * The client shows other members' buff icons but never their time left, so the timers are worked out here:
 *   0x028 action   a spell (category 4) that gives a party member a status ("gains the effect of" and friends)
 *                  starts a timer for that spell on that member, cast by you or by anyone else
 *   duration       data/party_buffs.hpp (from tTimers, MIT, Thorny): songs 120 s, enhancing magic its base. For your
 *                  own casts the gear you have on when the spell lands counts (instrument and song gear, enhancing
 *                  duration gear), and Troubadour, Perpetuance and Composure; other people's casts use the base time.
 *   removal        once a second each member's buff icons (the party status icons the game shares) are compared with
 *                  the timers: a buff no longer there (song overwritten, dispelled, dead) loses its timer, the oldest
 *                  first. Your own timers take the game's exact time left.
 *   rolls          a Corsair's Phantom Roll or Double-Up (category 6 action, the roll's ability id; each target's param
 *                  is the total, 12 a bust) starts that roll over on every party member it lands on, so a Corsair can
 *                  see the rolls still running on members who were out of range of the newer ones. Phoenix
 *                  (job_utils/corsair.lua, commit 9785020): 300 s plus the caster's merits, gear and job points, and a
 *                  Double-Up re-applies the roll at full duration; a bust takes it off. Two rolls per Corsair per
 *                  member, the third evicting the oldest, which the icon check above notices. Your own rolls take the
 *                  game's time from your buff, and the members they landed on with you get the same.
 */
#include "common.hpp"
#include "../corroll.hpp"
#include "../data/party_buffs.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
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
        // "Gains the effect of", "receives the effect of", "is <status>" and their AoE forms.
        constexpr uint16_t kBuffOn[] = {230, 236, 237, 266, 268, 271, 272, 277, 278, 279, 280, 319, 320, 375, 645, 754, 755};
        auto IsBuffOn(uint32_t m) -> bool
        {
            for (const uint16_t s : kBuffOn)
                if (s == m)
                    return true;
            return false;
        }
        auto FindRoll(uint32_t ability) -> const cor::Roll*
        {
            for (const auto& r : cor::kRolls)
                if (r.ability == ability)
                    return &r;
            return nullptr;
        }
        constexpr double kRollSeconds = 300.0; // Phoenix's base; merits, gear and job points add to it
        auto FindSpell(uint32_t id) -> const pbuff::Spell*
        {
            for (const auto& s : pbuff::kSpells)
                if (s.spell == id)
                    return &s;
            return nullptr;
        }
        // Item ids of what you have on now.
        auto Equipped(Context& ctx) -> std::vector<uint16_t>
        {
            std::vector<uint16_t> out;
            auto* inv = ctx.core->GetMemoryManager()->GetInventory();
            for (uint32_t slot = 0; inv != nullptr && slot < 16; ++slot)
            {
                const auto* e = inv->GetEquippedItem(slot);
                if (e == nullptr || (e->Index & 0xFFu) == 0)
                    continue;
                const auto* it = inv->GetContainerItem((e->Index & 0xFF00u) >> 8, e->Index & 0xFFu);
                if (it != nullptr && it->Id != 0 && it->Id != 0xFFFF)
                    out.push_back(it->Id);
            }
            return out;
        }
    } // namespace

    // Your cast's duration: gear on now plus your active job abilities (tTimers' formulas; no job points or augments).
    auto PartyBuffModule::MyDuration(Context& ctx, const pbuff::Spell& s, bool onSelf) -> double
    {
        const auto gear = Equipped(ctx);
        bool troubadour = false, perpetuance = false, composure = false;
        for (const auto& b : mod::PlayerBuffs(ctx))
            troubadour |= b.id == 348, perpetuance |= b.id == 469, composure |= b.id == 419;
        double mult = 1.0;
        for (const auto& g : pbuff::kGear)
            for (const uint16_t id : gear)
                if (g.item == id && ((s.kind == pbuff::Song && (g.family == 0 || g.family == s.family)) || (s.kind == pbuff::Enh && g.family == 255)))
                    mult += g.bonus;
        if (s.kind == pbuff::Song)
            return 120.0 * mult * (troubadour ? 2.0 : 1.0);
        double d = s.base;
        if (s.kind == pbuff::Enh)
        {
            d *= mult;
            if (composure && onSelf && s.base < 1800)
                d *= 3.0;
        }
        if (perpetuance)
            d *= 2.0;
        return d;
    }

    void PartyBuffModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (id == 0x00A) // zoned: the members' icons come again, the timers stay (their buffs do too)
            return;
        (void)size;
        (void)data;
        if (id == 0x028 && ctx.action != nullptr && ctx.action->category == 6 && rolls_)
            RollPacket(ctx);
        if (id != 0x028 || ctx.action == nullptr || ctx.action->category != 4)
            return;
        const action::Packet& p = *ctx.action;
        const uint32_t actor = p.actor, spell = p.param;
        const auto* s = FindSpell(spell);
        if (s == nullptr)
            return;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        const uint32_t me = party->GetMemberServerId(0);
        auto inParty = [&](uint32_t sid) {
            for (uint32_t i = 0; i < 6; ++i)
                if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == sid)
                    return true;
            return false;
        };
        const double now = NowS();
        // Your duration reads your gear and buffs: work it out once per packet (for you and for others), not once
        // per target of an AoE song.
        double myDur[2]{-1.0, -1.0}; // [0] on others, [1] on you
        for (uint32_t t = 0; t < p.targetsDecoded; ++t)
        {
            const action::Target& tg = p.targets[t];
            const uint32_t target    = tg.id;
            for (uint32_t a = 0; a < tg.count; ++a)
            {
                const action::Action& ac = p.ActionOf(tg, a);
                const uint32_t param     = ac.param;
                const uint32_t msg       = ac.message;
                if (!IsBuffOn(msg) || !inParty(target))
                    continue;
                const uint16_t buff = static_cast<uint16_t>(param != 0 && param < 0x400 ? param : s->buff);
                const bool mine = actor == me;
                double secs = static_cast<double>(s->kind == pbuff::Song ? 120 : s->base);
                if (mine)
                {
                    double& d = myDur[target == me ? 1 : 0];
                    if (d < 0.0)
                        d = MyDuration(ctx, *s, target == me);
                    secs = d;
                }
                auto& list = timers_[target];
                // Recast: the same spell starts over; a stronger tier of a non-song (Protect IV over III) replaces it.
                std::erase_if(list, [&](const Timer& x) { return x.spell == spell || (s->kind != pbuff::Song && x.buff == buff); });
                list.push_back(Timer{static_cast<uint16_t>(spell), buff, now, now + secs, mine, false});
            }
        }
    }

    void PartyBuffModule::RollPacket(Context& ctx)
    {
        const action::Packet& p = *ctx.action;
        const cor::Roll* r      = FindRoll(p.param);
        if (r == nullptr)
            return;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        auto inParty = [&](uint32_t sid) {
            for (uint32_t i = 0; i < 6; ++i)
                if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == sid)
                    return true;
            return false;
        };
        const bool mine  = p.actor == party->GetMemberServerId(0);
        const double now = NowS();
        for (uint32_t t = 0; t < p.targetsDecoded; ++t)
        {
            const action::Target& tg = p.targets[t];
            if (tg.count == 0 || !inParty(tg.id))
                continue;
            const uint32_t total = p.ActionOf(tg, 0).param;
            if (total == 0)
                continue; // no effect on this one
            auto& list = timers_[tg.id];
            std::erase_if(list, [&](const Timer& x) { return x.buff == r->status; });
            if (total > 11)
                continue; // bust: the roll is gone
            Timer x{0, r->status, now, now + kRollSeconds, mine, false};
            x.roll     = r->ability;
            x.total    = static_cast<uint8_t>(total);
            x.jobBonus = mod::PartyHasMainJob(ctx, r->bonusJob);
            list.push_back(x);
        }
    }

    void PartyBuffModule::Sweep(Context& ctx)
    {
        const double now = NowS();
        if (now - sweptAt_ < 1.0 || timers_.empty())
            return;
        sweptAt_ = now;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        for (auto it = timers_.begin(); it != timers_.end();)
        {
            const uint32_t sid = it->first;
            int slot = -1;
            for (uint32_t i = 0; i < 6; ++i)
                if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == sid)
                    slot = static_cast<int>(i);
            auto& list = it->second;
            std::erase_if(list, [&](const Timer& x) { return x.ends <= now; });
            if (slot < 0)
                list.clear(); // left the party
            else
            {
                // What the member really has: yours with exact times, others' from the shared party icons.
                std::vector<std::pair<uint16_t, double>> has; // buff, exact seconds left (-1 unknown)
                bool known = false;
                if (slot == 0)
                {
                    known = true;
                    for (const auto& b : mod::PlayerBuffs(ctx))
                        has.emplace_back(b.id, b.seconds);
                }
                else
                    for (uint32_t i = 0; i < 5; ++i)
                    {
                        if (party->GetStatusIconsServerId(i) != sid)
                            continue;
                        known = true;
                        const uint8_t* icons = party->GetStatusIcons(i);
                        const uint64_t mask  = party->GetStatusIconsBitMask(i);
                        for (uint32_t j = 0; icons != nullptr && j < 32; ++j)
                            if (icons[j] != 0xFF)
                                has.emplace_back(static_cast<uint16_t>(icons[j] | (((mask >> (2 * j)) & 3u) << 8)), -1.0);
                    }
                if (known)
                {
                    std::map<uint16_t, std::vector<Timer*>> byBuff;
                    for (auto& x : list)
                        byBuff[x.buff].push_back(&x);
                    for (auto& [buff, ts] : byBuff)
                    {
                        std::vector<double> exact;
                        size_t count = 0;
                        for (const auto& [b, left] : has)
                            if (b == buff)
                                ++count, exact.push_back(left);
                        // Fewer icons than timers: the oldest went (overwritten); a timer only a few seconds old waits
                        // for the icons to catch up.
                        std::sort(ts.begin(), ts.end(), [](const Timer* a, const Timer* b) { return a->start < b->start; });
                        for (size_t k = 0; k + count < ts.size(); ++k)
                            if (now - ts[k]->start > 4.0)
                                ts[k]->ends = 0;
                        // Yours: the game's own time left, longest to the newest.
                        std::sort(exact.begin(), exact.end());
                        std::vector<Timer*> live;
                        for (auto* x : ts)
                            if (x->ends > 0)
                                live.push_back(x);
                        if (slot == 0 && !exact.empty() && exact.front() >= 0 && exact.size() >= live.size())
                            for (size_t k = 0; k < live.size(); ++k)
                            {
                                live[k]->ends  = now + exact[exact.size() - live.size() + k];
                                live[k]->exact = true;
                            }
                    }
                    std::erase_if(list, [](const Timer& x) { return x.ends <= 0; });
                }
            }
            it = list.empty() ? timers_.erase(it) : std::next(it);
        }
        // Your rolls landed on the others at the same moment as on you: they get your exact time.
        const auto mineIt = timers_.find(party->GetMemberServerId(0));
        if (mineIt == timers_.end())
            return;
        for (const Timer& own : mineIt->second)
        {
            if (own.roll == 0 || !own.mine || !own.exact)
                continue;
            for (auto& [sid, list] : timers_)
                if (sid != mineIt->first)
                    for (Timer& x : list)
                        if (x.roll == own.roll && x.mine && std::fabs(x.start - own.start) < 1.5)
                            x.ends = own.ends;
        }
    }

    // Every frame: the rows the Timers module draws as its "Party buffs" group (same bars as recasts).
    void PartyBuffModule::Frame(Context& ctx)
    {
        Sweep(ctx);
        ctx.partyBuffs.clear();
        ctx.partyBuffTimes.clear();
        const double now = NowS();
        auto* party      = ctx.core->GetMemoryManager()->GetParty();
        // The party list's buff lane counts down other members' icons from these (user, 2026-11-07: their bars stood
        // still). All timers, not only the ones the Timers panel shows.
        for (const auto& [id, list] : timers_)
            for (const auto& x : list)
                if (x.ends > now)
                    ctx.partyBuffTimes.push_back({id, x.buff, x.ends - now, std::max(x.ends - now, x.ends - x.start)});
        if (!show_)
            return;
        for (uint32_t i = 0; i < 6; ++i)
        {
            if (party->GetMemberIsActive(i) == 0 || (i == 0 && !self_))
                continue;
            const auto it = timers_.find(party->GetMemberServerId(i));
            if (it == timers_.end())
                continue;
            const char* member = party->GetMemberName(i) != nullptr ? party->GetMemberName(i) : "?";
            for (const auto& x : it->second)
            {
                if ((!x.mine && mineOnly_) || x.ends <= now)
                    continue;
                Context::PartyBuffRow r;
                r.member = member;
                r.spell  = x.spell;
                r.buff   = x.buff;
                r.left   = x.ends - now;
                r.total  = std::max(r.left, x.ends - x.start);
                r.age    = now - x.start;
                if (const cor::Roll* roll = x.roll != 0 ? FindRoll(x.roll) : nullptr; roll != nullptr)
                {
                    // "Chaos Roll (11)": the number in the name, so members on different numbers get their own rows.
                    const int n = x.total;
                    char line[96];
                    std::snprintf(line, sizeof line, "%s (%d)", roll->name, n);
                    r.spellName = line;
                    const bool bonus = x.jobBonus && roll->bonus != 0;
                    std::snprintf(line, sizeof line, "%+d%s%s%s%s", cor::PowerAt(*roll, n) + (bonus ? roll->bonus : 0), roll->unit,
                        bonus ? "  incl. " : "", bonus ? mod::JobAbbrev(roll->bonusJob) : "",
                        n == roll->lucky ? "  (lucky)" : n == roll->unlucky ? "  (unlucky)" : "");
                    r.tooltip = r.member + ": " + r.spellName + "\n" + line + "\n" +
                                (x.exact ? "Exact time from the game." : x.mine ? "Your roll: 5 minutes until your own buff gives the exact time."
                                                                                : "Another Corsair's roll: 5 minutes base, may be longer.");
                }
                else
                {
                    host::Spell* sp  = ctx.core->GetResourceManager()->GetSpellById(x.spell);
                    r.spellName = sp != nullptr && sp->Name[0] != nullptr ? sp->Name[0] : mod::BuffName(ctx, x.buff);
                    r.tooltip   = r.member + ": " + r.spellName + "\n" +
                                (x.exact ? "Exact time from the game." : x.mine ? "Your cast: your gear counted." : "Someone else's cast: base duration, may be off.");
                }
                ctx.partyBuffs.push_back(std::move(r));
            }
        }
    }

    void PartyBuffModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "pbuffs";
        show_     = cfg->GetBool(alias, S, "show", show_);
        self_     = cfg->GetBool(alias, S, "self", self_);
        mineOnly_ = cfg->GetBool(alias, S, "mineOnly", mineOnly_);
        rolls_    = cfg->GetBool(alias, S, "rolls", rolls_);
    }
    void PartyBuffModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "pbuffs";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetB(cfg, alias, S, "self", self_);
        ui::SetB(cfg, alias, S, "mineOnly", mineOnly_);
        ui::SetB(cfg, alias, S, "rolls", rolls_);
    }
    void PartyBuffModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Time left on songs and enhancing magic on each party member, shown as the \"Party buffs\" bars of "
                                      "the Timers module (position, size and look are set there).", show_);
        ch |= g.Toggle("Include yourself", "Your own buffs too (exact times from the game).", self_);
        ch |= g.Toggle("Only my casts", "Only buffs you cast (yours count your gear; others' casts use base durations).", mineOnly_);
        ch |= g.Toggle("Corsair rolls", "Phantom Rolls on each party member, with the number they are on, so a Corsair can keep track of "
                                        "rolls still running on members who were out of range of newer ones. A Double-Up starts the timer "
                                        "over and a bust removes it. Your own rolls use the game's time; others' use the 5-minute base.", rolls_);
        g.Info("Credits", "Durations and gear bonuses from tTimers (Thorny, MIT licence).");
        if (ch)
            ctx.MarkDirty();
    }
    auto PartyBuffModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
            show_ = sub == "toggle" ? !show_ : sub == "show", ctx.MarkDirty();
        else if (sub == "clear")
            timers_.clear();
        else
            ctx.Print("/fpui pbuffs [show|hide] | clear. Move them with /fpui recast unlock (drag the handle).");
        return true;
    }
} // namespace farplaneui
