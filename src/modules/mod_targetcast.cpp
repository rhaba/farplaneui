/**
 * Farplane UI - target cast: spells and TP moves other actors are using.
 *
 * Tracked from 0x028 action packets (action.hpp):
 *   start        category 8 (spell) or 7 (TP move "readies") with header param 24931
 *   interrupted  the same categories with param 28787, or a first-action message of 16 (interrupted),
 *                84 (paralyzed) or 106 (intimidated)
 *   finished     category 4 (spell done) or 11 (monster TP move done) from the same actor
 *   zoning       packets 0x00A / 0x00B clear everything
 * Names: spells from the spell resource; TP moves below id 256 from the ability resource, others from
 * the "monsters.abilities" string table at id - 256. Length: spells use the resource cast time
 * (quarter seconds, clamped to 0.25 - 30 s); TP moves carry no cast time, so they get a fixed 3 s.
 * Both are estimates (the packet does not say about Fast Cast, Chainspell etc.).
 *
 * Your own casts are left to the cast bar module. Other modules read the result through
 * Context::actorCasts.
 *
 * Background only: draws nothing and has no settings page (ShowInSettings() is false), so the UI looks
 * the same. "/fpui targetcast log" writes every cast-related action to
 * <Ashita>\logs\farplaneui_targetcast.log for checking the packet fields in game.
 */
#include "common.hpp"
#include "../action.hpp"
#include "../actorcast.hpp"

#include <chrono>
#include <cstdio>

namespace farplaneui
{
    namespace
    {
        constexpr double kHold        = 1.2;  // seconds an interrupted / finished cast stays (as the cast bar)
        constexpr double kStaleAfter  = 2.0;  // a cast with no finish packet goes this long after its estimate
        constexpr double kTpMoveTime  = 3.0;  // TP moves: no cast time in the packet
        constexpr double kMinCastTime = 0.25;
        constexpr double kMaxCastTime = 30.0;

        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }

        auto SpellName(host::Resources* res, const uint32_t id) -> std::string
        {
            const host::Spell* s = res != nullptr ? res->GetSpellById(id) : nullptr;
            if (s != nullptr && s->Name[0] != nullptr && s->Name[0][0] != '\0')
                return s->Name[0];
            return "Spell " + std::to_string(id);
        }

        auto TpMoveName(host::Resources* res, const uint32_t id) -> std::string
        {
            const char* n = nullptr;
            if (res != nullptr)
            {
                if (id < 256)
                {
                    const host::Ability* a = res->GetAbilityById(id);
                    n = a != nullptr ? a->Name[0] : nullptr;
                }
                else
                    n = res->GetString("monsters.abilities", id - 256);
            }
            return n != nullptr && n[0] != '\0' ? std::string(n) : "Ability " + std::to_string(id);
        }

        // Display name for a server id: monsters / NPCs by entity index, players from the party list.
        auto ActorName(Context& ctx, const uint32_t serverId) -> std::string
        {
            if (serverId == 0)
                return "-";
            auto* mm = ctx.core->GetMemoryManager();
            if (mm == nullptr)
                return "?";
            if ((serverId & 0xFF000000u) == 0x01000000u) // monsters / NPCs: the low 12 bits are the index
            {
                auto* ent = mm->GetEntity();
                const uint32_t idx = serverId & 0xFFFu;
                if (ent != nullptr && ent->GetRawEntity(idx) != nullptr && ent->GetServerId(idx) == serverId && ent->GetName(idx) != nullptr)
                    return ent->GetName(idx);
                return "?";
            }
            auto* party = mm->GetParty();
            for (uint32_t s = 0; party != nullptr && s < 18; ++s)
                if (party->GetMemberIsActive(s) != 0 && party->GetMemberServerId(s) == serverId && party->GetMemberName(s) != nullptr)
                    return party->GetMemberName(s);
            return "?";
        }

        auto Hex(const uint8_t* data, const uint32_t size, const uint32_t count) -> std::string
        {
            std::string s;
            char b[4];
            for (uint32_t i = 0; i < count && i < size; ++i)
            {
                ::sprintf_s(b, "%02X", data[i]);
                s += b;
                if (i % 4 == 3)
                    s += ' ';
            }
            return s;
        }
    } // namespace

    void mod::ApplyActorCasts(Context& ctx)
    {
        if (ctx.action == nullptr)
            return;
        const action::Packet& p = *ctx.action;
        const actorcast::Event ev = actorcast::Classify(p);
        if (ev == actorcast::Event::None)
        {
            ctx.castNote.clear();
            return;
        }
        auto* mm          = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* party       = mm != nullptr ? mm->GetParty() : nullptr;
        const uint32_t me = party != nullptr ? party->GetMemberServerId(0) : 0;
        const double now  = Now();
        ++ctx.castSerial;
        std::string what;
        if (p.actor == me)
            what = "you (left to the cast bar)";
        else if (ev == actorcast::Event::Interrupted)
        {
            auto it = ctx.actorCasts.find(p.actor);
            if (it != ctx.actorCasts.end() && it->second.state == ActorCast::State::Casting)
            {
                it->second.state   = ActorCast::State::Interrupted;
                it->second.endedAt = now;
                it->second.serial  = ctx.castSerial;
                char b[96];
                ::sprintf_s(b, "INTERRUPTED %s after %.2f s", it->second.name.c_str(), now - it->second.start);
                what = b;
            }
            else
                what = "interrupt, nothing tracked";
        }
        else if (ev == actorcast::Event::SpellStart || ev == actorcast::Event::TpStart)
        {
            auto* res = ctx.core != nullptr ? ctx.core->GetResourceManager() : nullptr;
            ActorCast c;
            c.id     = p.firstAction.param;
            c.target = p.firstTargetId;
            c.start  = now;
            c.serial = ctx.castSerial;
            if (ev == actorcast::Event::SpellStart)
            {
                c.kind              = ActorCast::Kind::Spell;
                c.name              = SpellName(res, c.id);
                const host::Spell* spell = res != nullptr ? res->GetSpellById(c.id) : nullptr;
                c.length = spell != nullptr ? std::clamp(spell->CastTime / 4.0, kMinCastTime, kMaxCastTime) : kTpMoveTime;
            }
            else
            {
                c.kind   = ActorCast::Kind::TpMove;
                c.name   = TpMoveName(res, c.id);
                c.length = kTpMoveTime;
            }
            char b[160];
            ::sprintf_s(b, "START %s %s, est %.2f s", c.kind == ActorCast::Kind::Spell ? "spell" : "tp", c.name.c_str(), c.length);
            what = b;
            ctx.actorCasts[p.actor] = std::move(c);
        }
        else
        {
            auto it = ctx.actorCasts.find(p.actor);
            if (it != ctx.actorCasts.end() && it->second.state == ActorCast::State::Casting)
            {
                it->second.state   = ActorCast::State::Done;
                it->second.endedAt = now;
                it->second.serial  = ctx.castSerial;
                char b[128];
                ::sprintf_s(b, "FINISH %s after %.2f s (est %.2f s)", it->second.name.c_str(), now - it->second.start, it->second.length);
                what = b;
            }
            else
                what = "finish, nothing tracked";
        }
        char head[200];
        ::sprintf_s(head, "cat=%u param=%u actor=%08X (%s) target=%08X (%s) targets=%u msg=%u id=%u | ", p.category, p.param, p.actor,
            ActorName(ctx, p.actor).c_str(), p.firstTargetId, ActorName(ctx, p.firstTargetId).c_str(), p.targetCount, p.firstAction.message, p.firstAction.param);
        ctx.castNote = std::string(head) + what;
    }

    void TargetCastModule::Log(const std::string& line) const
    {
        log_.Write(::GetTickCount64(), line);
    }

    void TargetCastModule::IncomingPacket(Context& ctx, const uint16_t id, const uint32_t size, const uint8_t* data)
    {
        if (id == 0x00A || id == 0x00B)
        {
            if (!ctx.actorCasts.empty())
                Log("zone: cleared " + std::to_string(ctx.actorCasts.size()) + " tracked casts");
            ctx.actorCasts.clear();
            ctx.castNote.clear();
            return;
        }
        // The host already updated the cast log. This only writes the diagnostic line.
        if (id != 0x028 || data == nullptr || ctx.castNote.empty() || !log_.On())
            return;
        Log(ctx.castNote + " | " + Hex(data, size, 32));
    }

    void TargetCastModule::Frame(Context& ctx)
    {
        const double now = Now();
        for (auto it = ctx.actorCasts.begin(); it != ctx.actorCasts.end();)
        {
            const ActorCast& c = it->second;
            const bool stale   = c.state == ActorCast::State::Casting && now - c.start > c.length + kStaleAfter;
            const bool faded   = c.state != ActorCast::State::Casting && now - c.endedAt > kHold;
            if (stale)
                Log("expired (no finish packet): " + c.name);
            it = stale || faded ? ctx.actorCasts.erase(it) : std::next(it);
        }
    }

    auto TargetCastModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "log")
        {
            const bool want = ui::OnOff(args.size() > 1 ? args[1] : std::string(), log_.On());
            const bool was  = log_.On();
            if (!want && was)
                Log("target cast log stopped");
            ctx.Print(tracelog::Switch(log_, want, tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_targetcast.log"), "Target Cast log",
                "Cast actions. /fpui targetcast log again to stop."));
            if (want && !was)
                Log("target cast log started");
            return true;
        }
        if (sub.empty() || sub == "status")
        {
            ctx.Print("Target Cast: tracking " + std::to_string(ctx.actorCasts.size()) + " casts; log " + (log_.On() ? log_.Path() : std::string("off")) + ".");
            return true;
        }
        return false;
    }

} // namespace farplaneui
