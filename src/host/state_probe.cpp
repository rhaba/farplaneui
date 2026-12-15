/**
 * Game-state probe (comparison builds): do Tsunagi's signatures lead to the same structures
 * Ashita reads?
 *
 * It resolves Tsunagi's signature table against the loaded FFXiMain.dll, asks Ashita for the raw
 * structure pointers it uses, and writes to the host comparison log how each of Ashita's pointers
 * is reached from one of our signatures (directly, or through one or two pointer reads, plus an
 * offset). That relation is what Tsunagi's own readers will be built on.
 *
 * Read-only: nothing in the game is written.
 */
#include "host.hpp"

#if FARPLANEUI_HOST_DIFF

#include "core/resolve.hpp" // Tsunagi
#include "core/sigfile.hpp" // Tsunagi

#include "ffximain_sigs.generated.hpp" // kFfximainSigs: Tsunagi's sigs/ffximain.tsv, embedded at build time

#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace host
{
    namespace
    {
        struct Known
        {
            const char* name;
            std::uintptr_t address;
        };

        auto Hex(const std::uintptr_t v) -> std::string
        {
            char text[16]{};
            ::sprintf_s(text, "0x%08X", static_cast<unsigned>(v));
            return text;
        }

        // How Ashita's pointer `want` is reached from a signature: at most two pointer reads and a
        // small non-negative offset. Returns an empty string if no signature leads there.
        auto Relate(const std::uintptr_t want, const std::vector<tsunagi::core::Resolved>& sigs) -> std::string
        {
            constexpr std::uintptr_t kMaxOffset = 0x20000;
            std::string best;
            std::uintptr_t bestOffset = kMaxOffset + 1;
            for (const auto& s : sigs)
            {
                if (s.status != tsunagi::core::ResolveStatus::Ok || s.kind != tsunagi::core::SigKind::Ptr32)
                    continue;
                std::uintptr_t level[3] = {s.address, 0, 0};
                level[1]                = SafeRead<std::uint32_t>(level[0], 0u);
                level[2]                = level[1] != 0 ? SafeRead<std::uint32_t>(level[1], 0u) : 0u;
                static const char* const how[3] = {"the address itself", "one read", "two reads"};
                for (int n = 0; n < 3; ++n)
                {
                    if (level[n] == 0 || want < level[n] || want - level[n] >= bestOffset)
                        continue;
                    bestOffset = want - level[n];
                    best       = std::string("'") + s.name + "', " + how[n] + ", +" + Hex(bestOffset);
                }
            }
            return best;
        }

        // Where, near `anchor`, is there an array whose elements equal `want` (Ashita's live values)?
        // Tries element widths of 2 and 4 bytes and strides of 2, 4 and 8, over +/- 0x2000 bytes.
        // Every element must match, zeros included, so even one value on cooldown pins the array down:
        // the other slots have to be zero in the right places too. Reports every layout that fits.
        template<typename Line>
        void FindArray(const char* what, const std::uintptr_t anchor, const std::vector<std::uint32_t>& want, const Line& line)
        {
            unsigned nonZero = 0;
            for (const std::uint32_t v : want)
                nonZero += v != 0 ? 1u : 0u;
            if (anchor == 0 || nonZero < 1)
            {
                line(std::string("  ") + what + ": not searched (" + (anchor == 0 ? "no anchor" : "nothing is on cooldown right now") + ")");
                return;
            }
            unsigned found = 0;
            for (const unsigned width : {4u, 2u})
            {
                for (const unsigned stride : {2u, 4u, 8u})
                {
                    if (stride < width)
                        continue;
                    for (int off = -0x2000; off <= 0x2000 && found < 6; ++off)
                    {
                        bool all = true;
                        for (std::size_t i = 0; i < want.size() && all; ++i)
                        {
                            const std::uintptr_t at = anchor + off + i * stride;
                            const std::uint32_t got = width == 4 ? SafeRead<std::uint32_t>(at, 0xFFFFFFFFu) : SafeRead<std::uint16_t>(at, static_cast<std::uint16_t>(0xFFFF));
                            all = got == want[i];
                        }
                        if (all)
                        {
                            ++found;
                            char text[160]{};
                            ::sprintf_s(text, "  %s: array at anchor %+d (0x%X), %u-byte values, %u bytes apart, %u non-zero of %u matched", what, off, static_cast<unsigned>(off),
                                        width, stride, nonZero, static_cast<unsigned>(want.size()));
                            line(text);
                        }
                    }
                }
            }
            if (found == 0)
                line(std::string("  ") + what + ": NO array near the anchor holds Ashita's values");
        }
    } // namespace

    auto ProbeGameState(Core* core) -> std::string
    {
        if (core == nullptr || core->GetMemoryManager() == nullptr)
            return "no memory manager yet.";
        const std::string path = std::string(core->GetInstallPath()) + "\\logs\\farplaneui_hostdiff.log";
        FILE* f                = nullptr;
        if (::fopen_s(&f, path.c_str(), "a") != 0 || f == nullptr)
            return "cannot open the log.";
        const auto line = [&](const std::string& text) { std::fputs(("state: " + text + "\n").c_str(), f); };

        std::string result;
        try // the present and command callbacks turn access violations into C++ exceptions
        {
            const HMODULE module = ::GetModuleHandleA("FFXiMain.dll");
            const auto parsed    = tsunagi::core::ParseSigFile(kFfximainSigs);
            if (module == nullptr || !parsed)
            {
                line(module == nullptr ? "FFXiMain.dll is not loaded" : "the embedded signature table does not parse: " + parsed.error().message);
                std::fclose(f);
                return "probe could not start; see logs\\farplaneui_hostdiff.log";
            }
            const auto base  = reinterpret_cast<std::uintptr_t>(module);
            const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
            const auto image = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(base), nt->OptionalHeader.SizeOfImage);

            const auto sigs = tsunagi::core::ResolveAll(image, static_cast<std::uint32_t>(base), *parsed);
            unsigned ok     = 0;
            line("probe: FFXiMain.dll at " + Hex(base) + ", " + std::to_string(image.size()) + " bytes, " + std::to_string(sigs.size()) + " signatures");
            for (const auto& s : sigs)
            {
                if (s.status != tsunagi::core::ResolveStatus::Ok)
                {
                    line(std::string("  FAIL ") + s.name + ": " + tsunagi::core::StatusText(s.status));
                    continue;
                }
                ++ok;
                if (s.kind == tsunagi::core::SigKind::Ptr32)
                    line("  ok   " + s.name + ": global at rva " + Hex(s.address - base) + ", holds " + Hex(SafeRead<std::uint32_t>(s.address, 0u)));
                else
                    line("  ok   " + s.name + ": code at rva " + Hex(s.address - base));
            }

            // What Ashita reads from.
            auto* mm      = core->GetMemoryManager();
            auto* party   = mm->GetParty();
            auto* entity  = mm->GetEntity();
            const auto at = [](const void* p) { return reinterpret_cast<std::uintptr_t>(p); };
            std::vector<Known> known;
            if (party != nullptr)
            {
                known.push_back({"party structure", at(party->GetRawStructure())});
                known.push_back({"party status icons", at(party->GetRawStructureStatusIcons())});
            }
            if (mm->GetPlayer() != nullptr)
                known.push_back({"player structure", at(mm->GetPlayer()->GetRawStructure())});
            if (mm->GetTarget() != nullptr)
            {
                known.push_back({"target structure", at(mm->GetTarget()->GetRawStructure())});
                known.push_back({"target window", at(mm->GetTarget()->GetRawStructureWindow())});
            }
            if (mm->GetInventory() != nullptr)
                known.push_back({"inventory structure", at(mm->GetInventory()->GetRawStructure())});
            if (mm->GetCastBar() != nullptr)
                known.push_back({"cast bar structure", at(mm->GetCastBar()->GetRawStructure())});
            if (mm->GetAutoFollow() != nullptr)
                known.push_back({"auto-follow structure", at(mm->GetAutoFollow()->GetRawStructure())});

            unsigned related = 0;
            line("how Ashita's structures are reached from our signatures:");
            for (const Known& k : known)
            {
                if (k.address == 0)
                {
                    line(std::string("  ") + k.name + ": Ashita has no pointer right now");
                    continue;
                }
                const std::string how = Relate(k.address, sigs);
                related += how.empty() ? 0u : 1u;
                line(std::string("  ") + k.name + " at " + Hex(k.address) + ": " + (how.empty() ? "NOT reached from any signature" : how));
            }

            // Entities: the array our signature finds, indexed like Ashita's, must give the same pointers.
            const auto* map = tsunagi::core::Find(sigs, "entity_map");
            if (entity != nullptr && party != nullptr && map != nullptr && map->status == tsunagi::core::ResolveStatus::Ok)
            {
                unsigned same = 0, different = 0, present = 0;
                for (std::uint32_t i = 0; i < 0x900; ++i)
                {
                    const std::uintptr_t theirs = at(entity->GetRawEntity(i));
                    const std::uintptr_t ours   = SafeRead<std::uint32_t>(map->address + i * 4u, 0u);
                    present += theirs != 0 ? 1u : 0u;
                    (theirs == ours ? same : different) += 1u;
                }
                const std::uint32_t me = party->GetMemberTargetIndex(0);
                line("entities: " + std::to_string(same) + " of 2304 array slots identical, " + std::to_string(different) + " different, " +
                     std::to_string(present) + " in use; own entity (index " + std::to_string(me) + ") ashita " + Hex(at(entity->GetRawEntity(me))) + ", ours " +
                     Hex(SafeRead<std::uint32_t>(map->address + me * 4u, 0u)));
                result = std::to_string(ok) + " of " + std::to_string(sigs.size()) + " signatures resolved, " + std::to_string(related) + " of " +
                         std::to_string(known.size()) + " Ashita structures reached, entity array " + (different == 0 ? "identical" : "DIFFERENT");
            }
            else
            {
                line("entities: not compared (no entity_map signature, or Ashita has no entity manager)");
                result = std::to_string(ok) + " of " + std::to_string(sigs.size()) + " signatures resolved; entities not compared";
            }

            // Container sizes. The structure has two capacity arrays (bytes, then 16-bit "duplicates"),
            // and Ashita's maximum for the main inventory came out one lower than the byte array's.
            // Print all three for every container, plus Ashita's item count against a plain count of
            // occupied slots, so the rule can be read off instead of guessed.
            if (auto* inv = mm->GetInventory(); inv != nullptr && inv->GetRawStructure() != nullptr)
            {
                const std::uintptr_t raw = at(inv->GetRawStructure());
                line("containers (ashita max / byte array / word array ; ashita count / occupied slots 1..80 / occupied slots 0..80):");
                for (std::uint32_t c = 0; c < 18; ++c)
                {
                    unsigned from1 = 0, from0 = 0;
                    for (std::uint32_t i = 0; i < 81; ++i)
                    {
                        const auto* item = inv->GetContainerItem(c, i);
                        if (item != nullptr && item->Id != 0)
                        {
                            from0 += 1;
                            from1 += i > 0 ? 1u : 0u;
                        }
                    }
                    line("  container " + std::to_string(c) + ": " + std::to_string(inv->GetContainerCountMax(c)) + " / " +
                         std::to_string(SafeRead<std::uint8_t>(raw + 0x10029 + c, std::uint8_t{0})) + " / " +
                         std::to_string(SafeRead<std::uint16_t>(raw + 0x1003C + c * 2, std::uint16_t{0})) + " ; " + std::to_string(inv->GetContainerCount(c)) + " / " +
                         std::to_string(from1) + " / " + std::to_string(from0));
                }
            }

            // Learned spells and abilities. The game's getters return a place inside the main data object,
            // but what is stored there (flags, in what order, or pointers to them) is not known. Write
            // out the memory and the ids Ashita says the player has, so the mapping can be worked out.
            if (auto* player = mm->GetPlayer())
            {
                const auto value = [&](const char* name) -> std::uintptr_t {
                    const auto* r = tsunagi::core::Find(sigs, name);
                    return r != nullptr && r->status == tsunagi::core::ResolveStatus::Ok ? r->address : 0;
                };
                const std::uintptr_t global = value("inventory");
                const std::uintptr_t object = global != 0 ? SafeRead<std::uint32_t>(global, 0u) : 0u;
                const std::uintptr_t spellOff = value("spell_data_offset"), abilityOff = value("ability_data_offset");
                line("learned data: object " + Hex(object) + ", spell data +" + Hex(spellOff) + ", ability data +" + Hex(abilityOff) + ", spell loaded +" +
                     Hex(value("spell_loaded_offset")) + ", ability loaded +" + Hex(value("ability_loaded_offset")));
                line("  ashita: HasSpellData " + std::to_string(player->HasSpellData()) + ", HasAbilityData " + std::to_string(player->HasAbilityData()) +
                     ", login status " + std::to_string(player->GetLoginStatus()) + ", pet TP " + std::to_string(player->GetPetTP()) + ", pet MP% " +
                     std::to_string(player->GetPetMPPercent()) + ", job master flags " + std::to_string(player->GetJobMasterFlags()));
                const auto dump = [&](const char* what, const std::uintptr_t from, const unsigned bytes) {
                    for (unsigned row = 0; row < bytes; row += 32)
                    {
                        std::string text = std::string("  ") + what + " +" + Hex(row) + ":";
                        for (unsigned i = 0; i < 32 && row + i < bytes; ++i)
                        {
                            char hex[4]{};
                            ::sprintf_s(hex, " %02X", SafeRead<std::uint8_t>(from + row + i, std::uint8_t{0}));
                            text += hex;
                        }
                        line(text);
                    }
                };
                // Login status: Ashita reports it, our first reading (one pointer read, then +0x94) was wrong.
                // Show the bytes at that offset at each level of the pointer chain.
                {
                    const std::uintptr_t g  = value("login_status");
                    const std::uintptr_t l1 = g != 0 ? SafeRead<std::uint32_t>(g, 0u) : 0u;
                    const std::uintptr_t l2 = l1 != 0 ? SafeRead<std::uint32_t>(l1, 0u) : 0u;
                    line("  login status chain: global " + Hex(g) + " -> " + Hex(l1) + " -> " + Hex(l2));
                    if (g != 0)
                        dump("login, at the global +0x80", g + 0x80, 0x20);
                    if (l1 != 0)
                        dump("login, one read +0x80", l1 + 0x80, 0x20);
                    if (l2 != 0)
                        dump("login, two reads +0x80", l2 + 0x80, 0x20);
                }
                if (object != 0 && spellOff != 0)
                {
                    dump("data", object + spellOff, 0x1A0); // from the spell data through the ability data and both flags
                    // If the first words there are pointers, show what they point at too.
                    for (unsigned i = 0; i < 8; ++i)
                    {
                        const std::uintptr_t p = SafeRead<std::uint32_t>(object + spellOff + i * 4, 0u);
                        if (p > 0x10000 && SafeRead<std::uint8_t>(p, std::uint8_t{0xEE}) == SafeRead<std::uint8_t>(p, std::uint8_t{0x11}))
                        {
                            line("  word " + std::to_string(i) + " points at " + Hex(p) + ":");
                            dump("   target", p, 0x80);
                        }
                    }
                }
                const auto ids = [&](const char* what, const unsigned limit, const auto& has) {
                    std::string text;
                    unsigned count = 0;
                    for (unsigned id = 0; id < limit; ++id)
                    {
                        if (!has(id))
                            continue;
                        if (count++ < 120)
                            text += (text.empty() ? "" : ",") + std::to_string(id);
                    }
                    line(std::string("  ") + what + ": " + std::to_string(count) + " of " + std::to_string(limit) + " ids: " + text);
                };
                ids("HasSpell", 1024, [&](const unsigned id) { return player->HasSpell(id); });
                ids("HasAbility", 2048, [&](const unsigned id) { return player->HasAbility(id); });
                ids("HasWeaponSkill", 1024, [&](const unsigned id) { return player->HasWeaponSkill(id); });
                ids("HasPetCommand", 2048, [&](const unsigned id) { return player->HasPetCommand(id); });
                ids("HasTrait", 2048, [&](const unsigned id) { return player->HasTrait(id); });
                ids("HasKeyItem", 4096, [&](const unsigned id) { return player->HasKeyItem(id); });
            }

            // Recast timers. The SDK has no layout for them, so find where Ashita's values live.
            if (auto* recast = mm->GetRecast())
            {
                const auto* abilities = tsunagi::core::Find(sigs, "recast_abilities");
                const auto* spells    = tsunagi::core::Find(sigs, "recast_spells");
                const std::uintptr_t abilityAnchor = abilities != nullptr && abilities->status == tsunagi::core::ResolveStatus::Ok ? abilities->address : 0;
                const std::uintptr_t spellAnchor   = spells != nullptr && spells->status == tsunagi::core::ResolveStatus::Ok ? spells->address : 0;
                line("recast: ability anchor " + Hex(abilityAnchor) + ", spell anchor " + Hex(spellAnchor));

                // The 8-byte table entry tTimers and FarplaneUI already read (+4 = modifier): does it hold
                // what Ashita reports as recast, calc1, timer id and calc2?
                unsigned sameEntry = 0, activeAbilities = 0;
                std::vector<std::uint32_t> abilityTimers, abilityIds;
                for (std::uint32_t i = 0; i < 32; ++i)
                {
                    const std::uintptr_t e = abilityAnchor + i * 8;
                    const bool same = abilityAnchor != 0 && recast->GetAbilityRecast(i) == SafeRead<std::uint16_t>(e, std::uint16_t{0xFFFF}) &&
                                      recast->GetAbilityCalc1(i) == SafeRead<std::uint8_t>(e + 2, std::uint8_t{0xFF}) &&
                                      recast->GetAbilityTimerId(i) == SafeRead<std::uint8_t>(e + 3, std::uint8_t{0xFF}) &&
                                      recast->GetAbilityCalc2(i) == SafeRead<std::int16_t>(e + 4, std::int16_t{0x7FFF});
                    sameEntry += same ? 1u : 0u;
                    abilityTimers.push_back(recast->GetAbilityTimer(i));
                    abilityIds.push_back(recast->GetAbilityTimerId(i));
                    if (recast->GetAbilityTimer(i) != 0)
                    {
                        ++activeAbilities;
                        line("  ability slot " + std::to_string(i) + ": id " + std::to_string(recast->GetAbilityTimerId(i)) + ", timer " +
                             std::to_string(recast->GetAbilityTimer(i)) + ", recast " + std::to_string(recast->GetAbilityRecast(i)) + ", calc1 " +
                             std::to_string(recast->GetAbilityCalc1(i)) + ", calc2 " + std::to_string(recast->GetAbilityCalc2(i)));
                    }
                }
                line("  table entry guess {u16 recast, u8 calc1, u8 timer id, i16 calc2} at anchor + slot*8: " + std::to_string(sameEntry) + " of 32 slots agree with Ashita; " +
                     std::to_string(activeAbilities) + " abilities on cooldown");
                FindArray("ability timers", abilityAnchor, abilityTimers, line);
                FindArray("ability timer ids", abilityAnchor, abilityIds, line);

                std::vector<std::uint32_t> spellTimers;
                unsigned activeSpells = 0;
                for (std::uint32_t i = 0; i < 1024; ++i)
                {
                    spellTimers.push_back(recast->GetSpellTimer(i));
                    if (recast->GetSpellTimer(i) != 0 && activeSpells++ < 6)
                        line("  spell " + std::to_string(i) + ": timer " + std::to_string(recast->GetSpellTimer(i)));
                }
                line("  " + std::to_string(activeSpells) + " spells on cooldown");
                FindArray("spell timers", spellAnchor, spellTimers, line);
            }
        }
        catch (...)
        {
            line("probe stopped by a fault while reading memory");
            result = "probe stopped by a fault";
        }
        std::fclose(f);
        return "game-state probe: " + result + ". Details: logs\\farplaneui_hostdiff.log";
    }
} // namespace host

#else

namespace host
{
    auto ProbeGameState(Core*) -> std::string { return "this is not a host comparison build."; }
} // namespace host

#endif
