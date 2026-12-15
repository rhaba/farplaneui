/**
 * Game-state comparison (comparison builds): read the game's state through Tsunagi's own readers
 * and through Ashita, getter by getter, and log any difference to the host comparison log.
 * Ashita's answers are what FarplaneUI uses; nothing here changes behaviour.
 *
 * One area (party, entities, player, target, cast bar, inventory, recast) is compared every half
 * second, in turn, so a full round takes about three and a half seconds and no single frame does all the work.
 * A getter that differs is logged once (with the index it was first seen at), so a value that is
 * wrong every time does not flood the log. A summary line per area is written at unload.
 *
 * The comparisons themselves are generated from Tsunagi's reader headers
 * (tools/gen_state_compare.py -> generated/state_compare.generated.inc).
 */
#include "host.hpp"

#if FARPLANEUI_HOST_DIFF

#include "core/resolve.hpp"   // Tsunagi
#include "core/sigfile.hpp"   // Tsunagi
#include "game/castbar.hpp"   // Tsunagi
#include "game/entity.hpp"    // Tsunagi
#include "game/inventory.hpp" // Tsunagi
#include "game/locations.hpp" // Tsunagi
#include "game/party.hpp"     // Tsunagi
#include "game/player.hpp"    // Tsunagi
#include "game/recast.hpp"    // Tsunagi
#include "game/target.hpp"    // Tsunagi

#include "ffximain_sigs.generated.hpp"

#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace host
{
    namespace
    {
        constexpr unsigned kEveryFrames = 15; // one area about every half second at the game's 30 fps
        constexpr unsigned kAreas       = 7;

        struct Tally
        {
            unsigned passes{0};
            unsigned long long checks{0};
            unsigned differing{0};
        };

        struct State
        {
            bool tried{false};
            bool ready{false};
            bool probed{false};
            std::string logPath;
            tsunagi::game::Locations locations;
            std::unique_ptr<tsunagi::game::Party> party;
            std::unique_ptr<tsunagi::game::Entity> entity;
            std::unique_ptr<tsunagi::game::Player> player;
            std::unique_ptr<tsunagi::game::Target> target;
            std::unique_ptr<tsunagi::game::CastBar> castBar;
            std::unique_ptr<tsunagi::game::Inventory> inventory;
            std::unique_ptr<tsunagi::game::Recast> recast;
            unsigned frame{0};
            unsigned turn{0};
            std::unordered_map<std::string, Tally> tallies; // by area
            std::unordered_set<std::string> reported;        // "area getter"
            std::vector<std::uint32_t> live;                 // entity slots in use, rebuilt each entity pass
        };
        State g_state;

        void Note(const std::string& text)
        {
            FILE* f = nullptr;
            if (g_state.logPath.empty() || ::fopen_s(&f, g_state.logPath.c_str(), "a") != 0 || f == nullptr)
                return;
            std::fputs(("state: " + text + "\n").c_str(), f);
            std::fclose(f);
        }

        // Resolve the signature table against the loaded game module, once.
        void Prepare(Core* core)
        {
            g_state.tried   = true;
            g_state.logPath = std::string(core->GetInstallPath()) + "\\logs\\farplaneui_hostdiff.log";
            const HMODULE module = ::GetModuleHandleA("FFXiMain.dll");
            const auto parsed    = tsunagi::core::ParseSigFile(kFfximainSigs);
            if (module == nullptr || !parsed)
            {
                Note("comparison not started: the game module or the signature table is unavailable");
                return;
            }
            const auto base  = reinterpret_cast<std::uintptr_t>(module);
            const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
            const auto image = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(base), nt->OptionalHeader.SizeOfImage);
            const auto sigs  = tsunagi::core::ResolveAll(image, static_cast<std::uint32_t>(base), *parsed);
            g_state.locations = tsunagi::game::Locate(sigs);
            if (!g_state.locations.Complete())
            {
                Note("comparison not started: not every game-state signature resolved");
                return;
            }
            g_state.party     = std::make_unique<tsunagi::game::Party>(g_state.locations);
            g_state.entity    = std::make_unique<tsunagi::game::Entity>(g_state.locations);
            g_state.player    = std::make_unique<tsunagi::game::Player>(g_state.locations);
            g_state.target    = std::make_unique<tsunagi::game::Target>(g_state.locations);
            g_state.castBar   = std::make_unique<tsunagi::game::CastBar>(g_state.locations);
            g_state.inventory = std::make_unique<tsunagi::game::Inventory>(g_state.locations);
            g_state.recast    = std::make_unique<tsunagi::game::Recast>(g_state.locations);
            g_state.ready     = true;
            Note("comparison started: party, entity, player, target, castbar, inventory, recast");
        }

        // What two results are compared by: a number as itself, a pointer by the address it points
        // at (both sides point into the same game memory), a small value struct by its raw word.
        template<typename T>
        auto Key(const T& value)
        {
            if constexpr (std::is_pointer_v<T>)
                return reinterpret_cast<std::uintptr_t>(value);
            else if constexpr (std::is_arithmetic_v<T>)
                return value;
            else
                return value.Raw;
        }

        template<typename A, typename B>
        void Compare(const char* area, const char* getter, const int index, const A ashita, const B tsunagi)
        {
            using Common = std::common_type_t<A, B>;
            ++g_state.tallies[area].checks;
            const Common theirs = static_cast<Common>(ashita), ours = static_cast<Common>(tsunagi);
            // Floats are compared bit for bit: the game leaves "not a number" in some unused fields,
            // and a not-a-number never equals itself, which would report a difference that is not one.
            const bool same = std::is_floating_point_v<Common> ? std::memcmp(&theirs, &ours, sizeof(Common)) == 0 : theirs == ours;
            if (same)
                return;
            if (!g_state.reported.insert(std::string(area) + ' ' + getter).second)
                return;
            ++g_state.tallies[area].differing;
            Note(std::string(area) + ' ' + getter + (index >= 0 ? "[" + std::to_string(index) + "]" : std::string()) + ": ashita=" +
                 std::to_string(static_cast<Common>(ashita)) + " tsunagi=" + std::to_string(static_cast<Common>(tsunagi)));
        }

#define CMP(area, getter, index, ashitaValue, tsunagiValue) Compare(area, #getter, index, Key(ashitaValue), Key(tsunagiValue))
#include "generated/state_compare.generated.inc"
#undef CMP
    } // namespace

    void CompareGameState(Core* core)
    {
        if (core == nullptr || core->GetMemoryManager() == nullptr)
            return;
        if (++g_state.frame % kEveryFrames != 0)
            return;
        try // the present callback turns access violations into C++ exceptions
        {
            if (!g_state.tried)
                Prepare(core);
            if (!g_state.ready)
                return;
            // Once per session, about twenty seconds in (the learned-spell data has arrived by then),
            // write the probe's report too, so a run never depends on someone typing the command.
            if (!g_state.probed && g_state.frame >= 600)
            {
                g_state.probed = true;
                (void)ProbeGameState(core);
            }
            auto* mm = core->GetMemoryManager();
            switch (g_state.turn++ % kAreas)
            {
                case 0:
                    if (auto* a = mm->GetParty())
                    {
                        CompareParty(a, *g_state.party);
                        ++g_state.tallies["party"].passes;
                    }
                    break;
                case 1:
                    if (auto* a = mm->GetEntity())
                    {
                        g_state.live.clear();
                        for (std::uint32_t i = 0; i < g_state.locations.entityCount; ++i)
                            if (g_state.entity->GetRawEntity(i) != 0 || a->GetRawEntity(i) != nullptr)
                                g_state.live.push_back(i); // in use on either side: a slot only one side sees is a difference
                        CompareEntity(a, *g_state.entity, g_state.live);
                        ++g_state.tallies["entity"].passes;
                    }
                    break;
                case 2:
                    if (auto* a = mm->GetPlayer())
                    {
                        ComparePlayer(a, *g_state.player);
                        ++g_state.tallies["player"].passes;
                    }
                    break;
                case 3:
                    if (auto* a = mm->GetTarget())
                    {
                        CompareTarget(a, *g_state.target);
                        ++g_state.tallies["target"].passes;
                    }
                    break;
                case 4:
                    if (auto* a = mm->GetCastBar())
                    {
                        CompareCastBar(a, *g_state.castBar);
                        ++g_state.tallies["castbar"].passes;
                    }
                    break;
                case 5:
                    if (auto* a = mm->GetRecast())
                    {
                        CompareRecast(a, *g_state.recast);
                        ++g_state.tallies["recast"].passes;
                    }
                    break;
                default:
                    if (auto* a = mm->GetInventory())
                    {
                        CompareInventory(a, *g_state.inventory);
                        ++g_state.tallies["inventory"].passes;
                    }
                    break;
            }
        }
        catch (...)
        {
            g_state.ready = false;
            Note("comparison stopped by a fault");
        }
    }

    void CompareGameStateShutdown(void)
    {
        if (g_state.tried)
        {
            for (const char* area : {"party", "entity", "player", "target", "castbar", "inventory", "recast"})
            {
                const Tally& t = g_state.tallies[area];
                Note(std::string("summary: ") + area + " " + std::to_string(t.passes) + " passes, " + std::to_string(t.checks) + " checks, " +
                     std::to_string(t.differing) + " getters differing");
            }
        }
        g_state = State{};
    }
} // namespace host

#else

namespace host
{
    void CompareGameState(Core*) {}
    void CompareGameStateShutdown(void) {}
} // namespace host

#endif
