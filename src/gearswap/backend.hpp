/**
 * Farplane UI - GearSwap host: what the Lua runtime needs from the game.
 *
 * The runtime (runtime.cpp) turns these plain structs into the tables Windower's `windower.ffxi.*`
 * functions return, so GearSwap runs unmodified. The plugin implements Backend with Ashita
 * (mod_gearswap.cpp); the headless test (tools/test_gearswap.cpp) implements it with a fake player.
 *
 * Text fields are Shift-JIS, as the game stores them; the runtime converts to UTF-8 where Windower
 * would have.
 */

#ifndef FARPLANEUI_GEARSWAP_BACKEND_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_BACKEND_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "binds.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace farplaneui::gearswap
{
    // Bag ids are FFXI container ids (0 inventory ... 8 wardrobe ... 16 wardrobe 8, 17 recycle), the
    // same numbering as Windower's res.bags.
    constexpr int kBagCount = 18;
    // Windower slot order (res.slots): main sub range ammo head body hands legs feet neck waist
    // left_ear right_ear left_ring right_ring back.
    constexpr int kSlotCount = 16;

    struct ItemData
    {
        uint16_t id{0};
        uint32_t count{0};
        uint8_t status{0};      // 0 none, 5 equipped, 19 linkshell equipped, 25 bazaar ...
        uint32_t bazaar{0};     // bazaar price
        std::string extdata;    // raw extra data bytes (24 used by Windower's extdata lib)
    };

    struct BagData
    {
        bool enabled{false};
        uint32_t max{0};             // usable slots (1..max)
        std::vector<ItemData> items; // index 0 = slot 1 ... (size <= max)
    };

    struct ItemsData
    {
        std::array<BagData, kBagCount> bags{};
        struct Equip
        {
            uint8_t slot{0}; // index in the bag (0 = nothing equipped)
            uint8_t bag{0};
        };
        std::array<Equip, kSlotCount> equipment{};
        uint32_t gil{0};
    };

    struct MobData
    {
        uint32_t id{0};
        uint16_t index{0};
        std::string name;
        float x{0}, y{0}, z{0};
        float distance{0};   // squared distance from the player, in yalms (Windower convention)
        float facing{0};     // radians
        uint8_t hpp{0};
        uint8_t status{0};
        uint8_t race{0};
        uint8_t spawnType{0};
        bool isNpc{false};
        uint32_t claimId{0};
        uint16_t petIndex{0};
        uint16_t targetIndex{0};
        float modelSize{0};
        bool validTarget{true};
        bool inParty{false}, inAlliance{false};
        bool charmed{false};
        uint8_t mpp{0};
        uint32_t tp{0};
    };

    struct PlayerData
    {
        uint32_t id{0};
        uint16_t index{0};
        std::string name;
        uint8_t mainJob{0}, mainJobLevel{0}, subJob{0}, subJobLevel{0};
        uint8_t itemLevel{0};
        uint8_t status{0};
        uint8_t nation{0};
        uint32_t hp{0}, mp{0}, maxHp{0}, maxMp{0}, tp{0};
        uint8_t hpp{0}, mpp{0};
        std::vector<int16_t> buffs; // buff ids, 255 / -1 entries left out
        uint16_t targetIndex{0};
        bool inCombat{false};
        std::array<uint8_t, 24> jobLevels{}; // by job id
        struct JobPoints
        {
            uint16_t capacity{0}, current{0}, spent{0};
        };
        std::array<JobPoints, 24> jobPoints{}; // by job id (windower get_player().job_points)
    };

    struct InfoData
    {
        bool loggedIn{false};
        uint16_t zone{0};
        int16_t weather{-1};   // res.weather id; -1 = unknown (left out of get_info, so GearSwap keeps
                               // the weather it read from the zone-in packet)
        uint8_t day{0};        // 0 Firesday ... 7 Darksday
        uint8_t moon{0};       // percent
        uint8_t moonPhase{0};  // res.moon_phases id
        double time{0};        // Vana'diel minutes since midnight
        bool mogHouse{false};
        uint16_t server{0};
        uint8_t language{2};   // 1 Japanese, 2 English
        float arrowX{0}, arrowY{0}, arrowZ{0}; // target arrow position (all 0 = no arrow); same axes as MobData
        bool chatOpen{false};                  // the HUD chat line owns the keyboard
    };

    struct PartyMemberData
    {
        std::string key;   // Windower key: p0..p5, a10..a15, a20..a25
        std::string name;
        uint32_t id{0};
        uint16_t index{0}; // entity index (0 = not in zone)
        uint32_t hp{0}, mp{0}, tp{0};
        uint8_t hpp{0}, mpp{0};
        uint16_t zone{0};
    };

    struct PartyData
    {
        std::vector<PartyMemberData> members;
        uint32_t partyLeader[3]{};
        uint32_t allianceLeader{0};
        uint8_t partyCount[3]{};
    };

    class Backend
    {
    public:
        virtual ~Backend(void) = default;

        // Output.
        virtual void Chat(int color, const std::string& text) = 0;   // windower.add_to_chat / print
        virtual void Log(const std::string& line) = 0;               // logs\farplaneui_gearswap.log
        // Packets: data is the full packet including the 4-byte header, as Windower passes it.
        virtual void InjectOutgoing(uint16_t id, const std::string& data) = 0;
        virtual void InjectIncoming(uint16_t id, const std::string& data) = 0;
        // A game command typed into the chat line ("/ma "Cure" <me>", "/equip head ...").
        virtual void GameCommand(const std::string& text) = 0;
        // Key binds from the console's bind / unbind (binds.hpp). A bind replaces one on the same key.
        // UnbindAll removes every bind this GearSwap made (it is stopping or reloading).
        virtual void Bind(const KeyBind& bind) { (void)bind; }
        virtual void Unbind(const KeyBind& key) { (void)key; }
        virtual void UnbindAll(void) {}

        // Game state; false = not available right now (not logged in, entity not loaded, ...).
        virtual auto Player(PlayerData& out) -> bool = 0;
        // Status and, when `name` is set, the character name. Used every frame to notice login and
        // status. The default reads them from Player(); a host can override with the two fields only.
        virtual auto PlayerStatus(uint8_t& status, std::string* name) -> bool
        {
            PlayerData pl;
            if (!Player(pl))
                return false;
            status = pl.status;
            if (name != nullptr)
                *name = std::move(pl.name);
            return true;
        }
        virtual auto MobByIndex(uint16_t index, MobData& out) -> bool = 0;
        virtual auto MobById(uint32_t id, MobData& out) -> bool = 0;
        // Windower target keys: t, st, lastst, me, pet, bt, ft ... (with or without < >).
        virtual auto MobByTarget(const std::string& key, MobData& out) -> bool = 0;
        // The subtarget index CommandGate just picked, for <lastst>. Default ignores it.
        virtual void NoteSubtarget(uint16_t) {}
        // Every loaded entity (windower.ffxi.get_mob_array; GearSwap uses it for targets by name).
        virtual void MobArray(std::vector<MobData>& out) { out.clear(); }
        virtual auto Info(InfoData& out) -> bool = 0;
        virtual auto Party(PartyData& out) -> bool = 0;
        virtual auto Items(ItemsData& out) -> bool = 0;
        // Ability recasts in seconds, only ids currently in a recast slot. The Lua table leaves every
        // other id nil. Spell recasts in 1/60 s (Ashita GetSpellTimer); the Lua table reads 0 for an
        // id that is not listed.
        virtual void AbilityRecasts(std::vector<std::pair<int, double>>& out) { out.clear(); }
        virtual void SpellRecasts(std::vector<std::pair<int, double>>& out) { out.clear(); }
        // Learned spells / job abilities by id.
        virtual auto HasSpell(uint32_t id) -> bool { (void)id; return true; }
        // Job abilities and weapon skills the player can use now, by Windower's ids (the ids of
        // res.job_abilities and res.weapon_skills). GearSwap refuses any it is not told about.
        virtual auto HasJobAbility(uint32_t id) -> bool { (void)id; return false; }
        virtual auto HasWeaponSkill(uint32_t id) -> bool { (void)id; return false; }

        // The game's screen size in pixels (windower.get_windower_settings ui_x_res / ui_y_res: where
        // files place their on-screen text). 0 = unknown, the runtime falls back to the monitor.
        virtual void ScreenSize(int& w, int& h) { w = h = 0; }

        // Wall-clock seconds (any epoch) for `wait` and coroutine.schedule.
        virtual auto Now(void) -> double = 0;
    };
} // namespace farplaneui::gearswap

#endif
