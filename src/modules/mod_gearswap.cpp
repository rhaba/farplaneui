/**
 * Farplane UI - GearSwap module: hosts Windower's GearSwap (src/gearswap/runtime.*) on Ashita.
 *
 * AshitaBackend answers the runtime's questions (player, entities, party, inventory) from Ashita's
 * memory managers and carries out what GearSwap asks for (equip packets, typed commands, chat).
 *
 * Folders:
 *   <Ashita>\resources\farplaneui\gearswap\  GearSwap + Windower libs + resources (shipped)
 *   <Ashita>\config\farplaneui\gearswap\     data\<Name>_<JOB>.lua and libs\ (the player's files)
 *   <Ashita>\logs\farplaneui_gearswap.log    runtime log (errors, missing Windower calls)
 *
 * Off by default: /fpui gearswap on (or the settings page) turns it on.
 */

#include "../gearswap/command_gate.hpp"
#include "../gearswap/runtime.hpp"
#include "../gearswap/set_source.hpp"
#include "../gearswap/vanatime.hpp"
#include "../modules.hpp"
#include "../cfgui.hpp"
#include "../ember.hpp"
#include "common.hpp"
#include "invui.hpp"
#include "../chatowner.hpp"
#include "../rendered.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <io.h>
#include <objbase.h>
#include <set>
#include <shellapi.h>
#include <ctime>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kSection = "gearswap";

        auto NowSeconds(void) -> double
        {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }
        constexpr uint32_t kMaxIndex   = 0x900; // entity array size (2304)

        class AshitaBackend final : public gearswap::Backend
        {
        public:
            host::Core* core{nullptr};
            uint16_t lastSt{0}; // last subtarget picked (CommandGate), for <lastst>
            void NoteSubtarget(uint16_t index) override { lastSt = index; }
            std::string logPath;

            void StartLog(void)
            {
                FILE* f = nullptr;
                if (::fopen_s(&f, logPath.c_str(), "wb") == 0 && f != nullptr)
                    std::fclose(f);
            }

            void Chat(int color, const std::string& text) override
            {
                if (core != nullptr && core->GetChatManager() != nullptr)
                    core->GetChatManager()->Write(color, false, text.c_str());
                // Also in the log: what GearSwap and the user's files say (showswaps, debugmode,
                // "Abort: ..." lines) is the only record of why a swap did or did not happen.
                Log("chat: " + text);
            }

            void Log(const std::string& line) override
            {
                FILE* f = nullptr;
                if (::fopen_s(&f, logPath.c_str(), "ab") != 0 || f == nullptr)
                    return;
                const std::time_t t = std::time(nullptr);
                std::tm tm{};
                ::localtime_s(&tm, &t);
                char stamp[16]{};
                std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tm);
                std::fprintf(f, "[%s] %s\r\n", stamp, line.c_str());
                std::fclose(f);
            }

            void InjectOutgoing(uint16_t id, const std::string& data) override
            {
                if (core == nullptr || data.size() < 4)
                    return;
                std::vector<uint8_t> buf(data.begin(), data.end());
                core->GetPacketManager()->AddOutgoingPacket(id, static_cast<uint32_t>(buf.size()), buf.data());
                // Equip requests (0x050 one piece, 0x051 a set) and the action GearSwap sends itself.
                std::string line = "sent packet";
                char hex[8];
                ::sprintf_s(hex, " %03X:", id);
                line += hex;
                for (size_t i = 4; i < buf.size() && i < 4 + 72; ++i)
                {
                    ::sprintf_s(hex, " %02X", buf[i]);
                    line += hex;
                }
                Log(line);
            }

            void InjectIncoming(uint16_t id, const std::string& data) override
            {
                if (core == nullptr || data.size() < 4)
                    return;
                std::vector<uint8_t> buf(data.begin(), data.end());
                core->GetPacketManager()->AddIncomingPacket(id, static_cast<uint32_t>(buf.size()), buf.data());
            }

            void GameCommand(const std::string& text) override
            {
                if (core != nullptr)
                    core->GetChatManager()->QueueCommand(-1, text.c_str());
            }

            // Windower binds become Ashita key binds that run "/fpgs <console line>" (key down). Every
            // bind made here is remembered: Unbind / UnbindAll only ever touch keys GearSwap bound, so
            // the player's own Ashita binds survive a job file's unbind lines. (Ashita can't read a bind
            // back, so one GearSwap overwrites can't be restored; that is logged.)
            std::vector<gearswap::KeyBind> binds;

            ~AshitaBackend(void) override { UnbindAll(); } // last safety net if Stop never ran

            auto Keyboard(void) const -> host::Keyboard*
            {
                auto* input = core != nullptr ? core->GetInputManager() : nullptr;
                return input != nullptr ? input->GetKeyboard() : nullptr;
            }

            auto Ours(const gearswap::KeyBind& key) const -> bool
            {
                for (const auto& b : binds)
                    if (b.SameKey(key))
                        return true;
                return false;
            }

            void Bind(const gearswap::KeyBind& b) override
            {
                auto* kb = Keyboard();
                if (kb == nullptr)
                    return;
                if (Ours(b))
                    Unbind(b); // GearSwap rebinding its own key
                else
                    Log("bind: key " + std::to_string(b.dik) + " now runs '" + b.command +
                        "' (any bind you had on it is replaced and isn't restored when GearSwap stops)");
                const std::string command = "/fpgs " + b.command;
                kb->Bind(b.dik, true, b.alt, b.apps, b.ctrl, b.shift, b.win, b.inputClosed, b.inputOpen, command.c_str());
                binds.push_back(b);
            }

            void Unbind(const gearswap::KeyBind& key) override
            {
                auto* kb = Keyboard();
                if (kb == nullptr || !Ours(key))
                    return; // not GearSwap's: leave the player's own bind alone
                kb->Unbind(key.dik, true, key.alt, key.apps, key.ctrl, key.shift, key.win, key.inputClosed, key.inputOpen);
                for (auto it = binds.begin(); it != binds.end();)
                    it = it->SameKey(key) ? binds.erase(it) : it + 1;
            }

            void UnbindAll(void) override
            {
                const auto ours = binds;
                for (const auto& b : ours)
                    Unbind(b);
                binds.clear();
            }

            auto Mm(void) const -> host::Memory* { return core != nullptr ? core->GetMemoryManager() : nullptr; }

            auto SelfIndex(void) const -> uint16_t
            {
                auto* party = Mm() != nullptr ? Mm()->GetParty() : nullptr;
                return party != nullptr ? static_cast<uint16_t>(party->GetMemberTargetIndex(0)) : 0;
            }

            auto Player(gearswap::PlayerData& p) -> bool override
            {
                auto* mm = Mm();
                if (mm == nullptr)
                    return false;
                auto* party  = mm->GetParty();
                auto* player = mm->GetPlayer();
                auto* ent    = mm->GetEntity();
                if (party == nullptr || player == nullptr || ent == nullptr || party->GetMemberServerId(0) == 0)
                    return false;
                p.id           = party->GetMemberServerId(0);
                p.index        = static_cast<uint16_t>(party->GetMemberTargetIndex(0));
                p.name         = party->GetMemberName(0) != nullptr ? party->GetMemberName(0) : "";
                p.mainJob      = player->GetMainJob();
                p.mainJobLevel = player->GetMainJobLevel();
                p.subJob       = player->GetSubJob();
                p.subJobLevel  = player->GetSubJobLevel();
                p.itemLevel    = player->GetItemLevel();
                p.nation       = player->GetNation();
                p.hp           = party->GetMemberHP(0);
                p.mp           = party->GetMemberMP(0);
                p.tp           = party->GetMemberTP(0);
                p.hpp          = party->GetMemberHPPercent(0);
                p.mpp          = party->GetMemberMPPercent(0);
                p.maxHp        = player->GetHPMax();
                p.maxMp        = player->GetMPMax();
                p.status       = p.index != 0 && ent->GetRawEntity(p.index) != nullptr ? static_cast<uint8_t>(ent->GetStatus(p.index)) : 0;
                p.inCombat     = p.status == 1;
                if (const int16_t* buffs = player->GetBuffs(); buffs != nullptr)
                    for (int i = 0; i < 32; ++i)
                        if (buffs[i] >= 0 && buffs[i] != 255)
                            p.buffs.push_back(buffs[i]);
                for (uint32_t j = 1; j < 24; ++j)
                {
                    p.jobLevels[j]          = player->GetJobLevel(j);
                    p.jobPoints[j].capacity = player->GetCapacityPoints(j);
                    p.jobPoints[j].current  = player->GetJobPoints(j);
                    p.jobPoints[j].spent    = player->GetJobPointsSpent(j);
                }
                auto* tgt     = mm->GetTarget();
                p.targetIndex = tgt != nullptr ? static_cast<uint16_t>(tgt->GetTargetIndex(0)) : 0;
                return true;
            }

            auto PlayerStatus(uint8_t& status, std::string* name) -> bool override
            {
                auto* mm    = Mm();
                auto* party = mm != nullptr ? mm->GetParty() : nullptr;
                auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
                if (party == nullptr || party->GetMemberServerId(0) == 0)
                    return false;
                const auto index = static_cast<uint16_t>(party->GetMemberTargetIndex(0));
                status = index != 0 && ent != nullptr && ent->GetRawEntity(index) != nullptr ? static_cast<uint8_t>(ent->GetStatus(index)) : 0;
                if (name != nullptr)
                    *name = party->GetMemberName(0) != nullptr ? party->GetMemberName(0) : "";
                return true;
            }

            auto MobByIndex(uint16_t index, gearswap::MobData& m) -> bool override
            {
                auto* mm  = Mm();
                auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
                if (ent == nullptr || index == 0 || index >= kMaxIndex || ent->GetRawEntity(index) == nullptr || ent->GetServerId(index) == 0)
                    return false;
                m.id          = ent->GetServerId(index);
                m.index       = index;
                m.name        = ent->GetName(index) != nullptr ? ent->GetName(index) : "";
                m.x           = ent->GetLocalPositionX(index);
                m.y           = ent->GetLocalPositionY(index);
                m.z           = ent->GetLocalPositionZ(index);
                m.distance    = ent->GetDistance(index); // squared, like Windower
                m.facing      = ent->GetHeading(index);
                m.hpp         = ent->GetHPPercent(index);
                m.status      = static_cast<uint8_t>(ent->GetStatus(index));
                m.race        = ent->GetRace(index);
                const uint32_t flags = ent->GetSpawnFlags(index);
                m.spawnType   = static_cast<uint8_t>(flags & 0xFFu);
                m.isNpc       = (flags & 0x01u) == 0; // not a player character
                m.claimId     = ent->GetClaimStatus(index);
                m.petIndex    = ent->GetPetTargetIndex(index);
                m.targetIndex = ent->GetTargetedIndex(index);
                m.modelSize   = ent->GetModelSize(index);
                m.validTarget = (ent->GetRenderFlags0(index) & 0x4200u) == 0x200u;
                auto* party   = mm->GetParty();
                if (party != nullptr)
                    for (uint32_t i = 0; i < 18; ++i)
                        if (party->GetMemberIsActive(i) != 0 && party->GetMemberServerId(i) == m.id)
                        {
                            m.inParty    = i < 6;
                            m.inAlliance = true;
                        }
                return true;
            }

            auto MobById(uint32_t id, gearswap::MobData& m) -> bool override
            {
                auto* ent = Mm() != nullptr ? Mm()->GetEntity() : nullptr;
                if (ent == nullptr || id == 0)
                    return false;
                for (uint32_t i = 1; i < kMaxIndex; ++i)
                    if (ent->GetRawEntity(i) != nullptr && ent->GetServerId(i) == id)
                        return MobByIndex(static_cast<uint16_t>(i), m);
                return false;
            }

            // <bt>: the monster your party or alliance is fighting. Your current target if it is one your
            // side has claimed, otherwise the nearest claimed one. 0 = none.
            auto BattleTarget(void) const -> uint32_t
            {
                auto* mm    = Mm();
                auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
                auto* party = mm != nullptr ? mm->GetParty() : nullptr;
                if (ent == nullptr || party == nullptr)
                    return 0;
                uint32_t ids[18]{};
                for (uint32_t i = 0; i < 18; ++i)
                    ids[i] = party->GetMemberIsActive(i) != 0 ? party->GetMemberServerId(i) : 0;
                auto ours = [&](uint32_t index) {
                    if (!rendered::IsLivingEnemy(index != 0 && index < 0x400 && ent->GetRawEntity(index) != nullptr,
                            index != 0 && index < 0x400 ? ent->GetSpawnFlags(index) : 0,
                            index != 0 && index < 0x400 ? ent->GetRenderFlags0(index) : 0,
                            index != 0 && index < 0x400 ? ent->GetHPPercent(index) : 0))
                        return false;
                    const uint32_t claim = ent->GetClaimStatus(index) & 0xFFFFFFu; // claimer's server id (low bits)
                    for (const uint32_t id : ids)
                        if (id != 0 && (id & 0xFFFFFFu) == claim)
                            return true;
                    return false;
                };
                auto* tgt = mm->GetTarget();
                if (const uint32_t t = tgt != nullptr ? tgt->GetTargetIndex(0) : 0; ours(t))
                    return t;
                uint32_t best  = 0;
                float bestDist = 0;
                for (uint32_t i = 1; i < 0x400; ++i)
                    if (ours(i) && (best == 0 || ent->GetDistance(i) < bestDist))
                        best = i, bestDist = ent->GetDistance(i);
                return best;
            }

            // p0..p5 -> 0..5, a10..a15 -> 6..11, a20..a25 -> 12..17 (party member slots); -1 otherwise.
            static auto PartySlot(const std::string& key) -> int
            {
                if (key.size() == 2 && key[0] == 'p' && key[1] >= '0' && key[1] <= '5')
                    return key[1] - '0';
                if (key.size() == 3 && key[0] == 'a' && (key[1] == '1' || key[1] == '2') && key[2] >= '0' && key[2] <= '5')
                    return (key[1] - '0') * 6 + (key[2] - '0');
                return -1;
            }

            void MobArray(std::vector<gearswap::MobData>& out) override
            {
                out.clear();
                auto* ent = Mm() != nullptr ? Mm()->GetEntity() : nullptr;
                if (ent == nullptr)
                    return;
                for (uint32_t i = 1; i < kMaxIndex; ++i)
                {
                    if (ent->GetRawEntity(i) == nullptr || ent->GetServerId(i) == 0 || !rendered::IsRendered(ent->GetRenderFlags0(i)))
                        continue;
                    gearswap::MobData m;
                    if (MobByIndex(static_cast<uint16_t>(i), m))
                        out.push_back(std::move(m));
                }
            }

            auto MobByTarget(const std::string& key, gearswap::MobData& m) -> bool override
            {
                auto* mm  = Mm();
                auto* tgt = mm != nullptr ? mm->GetTarget() : nullptr;
                uint32_t index = 0;
                if (key == "me")
                    index = SelfIndex();
                else if (key == "t")
                    index = tgt != nullptr ? tgt->GetTargetIndex(0) : 0;
                else if (key == "st")
                    index = tgt != nullptr && tgt->GetIsSubTargetActive() != 0 ? tgt->GetTargetIndex(1) : 0;
                else if (key == "lastst")
                    index = lastSt;
                else if (key == "bt")
                    index = BattleTarget();
                else if (key == "pet")
                {
                    auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
                    const uint16_t self = SelfIndex();
                    index = ent != nullptr && self != 0 ? ent->GetPetTargetIndex(self) : 0;
                }
                else if (const int slot = PartySlot(key); slot >= 0)
                {
                    auto* party = mm != nullptr ? mm->GetParty() : nullptr;
                    if (party != nullptr && party->GetMemberIsActive(static_cast<uint32_t>(slot)) != 0 &&
                        party->GetMemberZone(static_cast<uint32_t>(slot)) == party->GetMemberZone(0))
                        index = party->GetMemberTargetIndex(static_cast<uint32_t>(slot));
                }
                // ft, r, scan: not tracked yet. lastst comes from CommandGate; bt is BattleTarget.
                return index != 0 && MobByIndex(static_cast<uint16_t>(index), m);
            }

            auto Info(gearswap::InfoData& i) -> bool override
            {
                auto* party = Mm() != nullptr ? Mm()->GetParty() : nullptr;
                if (party == nullptr)
                    return false;
                i.loggedIn = party->GetMemberServerId(0) != 0 && party->GetMemberIsActive(0) != 0;
                i.zone     = party->GetMemberZone(0);
                // Weather from game memory (common.cpp, the value XIUI's clock reads); day, time and moon
                // from the real clock (vanatime.hpp, the server's own arithmetic).
                i.weather          = static_cast<int16_t>(mod::CurrentWeather()); // -1 when unknown
                const double epoch = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
                const auto vt      = gearswap::VanaTimeAt(epoch);
                i.day             = vt.weekday;
                i.time            = vt.minutes;
                i.moon            = vt.moonPct;
                i.moonPhase       = vt.moonPhase;
                i.chatOpen        = chatowner::Open();
                if (auto* tgt = Mm()->GetTarget(); tgt != nullptr && tgt->GetIsArrowActive(0) != 0)
                {
                    i.arrowX = tgt->GetArrowPositionX(0);
                    i.arrowY = tgt->GetArrowPositionY(0);
                    i.arrowZ = tgt->GetArrowPositionZ(0);
                }
                return true;
            }

            auto Party(gearswap::PartyData& pd) -> bool override
            {
                auto* party = Mm() != nullptr ? Mm()->GetParty() : nullptr;
                if (party == nullptr)
                    return false;
                static const char* kKeys[18] = {"p0", "p1", "p2", "p3", "p4", "p5", "a10", "a11", "a12", "a13", "a14", "a15", "a20", "a21",
                    "a22", "a23", "a24", "a25"};
                const uint16_t zone = party->GetMemberZone(0);
                for (uint32_t i = 0; i < 18; ++i)
                {
                    if (party->GetMemberIsActive(i) == 0)
                        continue;
                    gearswap::PartyMemberData m;
                    m.key   = kKeys[i];
                    m.name  = party->GetMemberName(i) != nullptr ? party->GetMemberName(i) : "";
                    m.id    = party->GetMemberServerId(i);
                    m.zone  = party->GetMemberZone(i);
                    m.index = m.zone == zone ? static_cast<uint16_t>(party->GetMemberTargetIndex(i)) : 0;
                    m.hp    = party->GetMemberHP(i);
                    m.mp    = party->GetMemberMP(i);
                    m.tp    = party->GetMemberTP(i);
                    m.hpp   = party->GetMemberHPPercent(i);
                    m.mpp   = party->GetMemberMPPercent(i);
                    pd.members.push_back(std::move(m));
                }
                pd.partyLeader[0] = party->GetAlliancePartyLeaderServerId1();
                pd.partyLeader[1] = party->GetAlliancePartyLeaderServerId2();
                pd.partyLeader[2] = party->GetAlliancePartyLeaderServerId3();
                pd.allianceLeader = party->GetAllianceLeaderServerId();
                pd.partyCount[0]  = static_cast<uint8_t>(party->GetAlliancePartyMemberCount1());
                pd.partyCount[1]  = static_cast<uint8_t>(party->GetAlliancePartyMemberCount2());
                pd.partyCount[2]  = static_cast<uint8_t>(party->GetAlliancePartyMemberCount3());
                return true;
            }

            auto Items(gearswap::ItemsData& out) -> bool override
            {
                auto* inv = Mm() != nullptr ? Mm()->GetInventory() : nullptr;
                if (inv == nullptr)
                    return false;
                for (uint32_t b = 0; b < static_cast<uint32_t>(gearswap::kBagCount); ++b)
                {
                    auto& bag   = out.bags[b];
                    bag.max     = std::min<uint32_t>(inv->GetContainerCountMax(b), 80u);
                    bag.enabled = bag.max > 0;
                    bag.items.assign(bag.max, gearswap::ItemData{});
                    for (uint32_t i = 1; i <= bag.max; ++i)
                    {
                        const auto* it = inv->GetContainerItem(b, i);
                        if (it == nullptr || it->Id == 0 || it->Id == 0xFFFF)
                            continue;
                        auto& d  = bag.items[i - 1];
                        d.id     = it->Id;
                        d.count  = it->Count;
                        d.status = static_cast<uint8_t>(it->Flags);
                        d.bazaar = it->Price;
                        d.extdata.assign(reinterpret_cast<const char*>(it->Extra), 24);
                    }
                }
                for (uint32_t s = 0; s < static_cast<uint32_t>(gearswap::kSlotCount); ++s)
                {
                    const auto* e = inv->GetEquippedItem(s);
                    if (e == nullptr)
                        continue;
                    out.equipment[s].slot = static_cast<uint8_t>(e->Index & 0xFFu);
                    out.equipment[s].bag  = static_cast<uint8_t>((e->Index >> 8) & 0xFFu);
                }
                if (const auto* gil = inv->GetContainerItem(0, 0); gil != nullptr)
                    out.gil = gil->Count;
                return true;
            }

            void AbilityRecasts(std::vector<std::pair<int, double>>& out) override
            {
                out.clear();
                auto* rc = Mm() != nullptr ? Mm()->GetRecast() : nullptr;
                if (rc == nullptr)
                    return;
                for (uint32_t i = 0; i < 32; ++i) // same 32 slots the recast bar and Corsair tools read
                {
                    const uint32_t timer = rc->GetAbilityTimer(i);
                    const uint32_t id    = rc->GetAbilityTimerId(i);
                    if (timer != 0 || id != 0)
                        out.emplace_back(static_cast<int>(id), static_cast<double>(timer) / 60.0); // Ashita's timer is 1/60 s; Windower's get_ability_recasts is seconds
                }
            }

            void SpellRecasts(std::vector<std::pair<int, double>>& out) override
            {
                out.clear();
                auto* rc = Mm() != nullptr ? Mm()->GetRecast() : nullptr;
                if (rc == nullptr)
                    return;
                for (uint32_t id = 0; id < 1024; ++id)
                    if (const uint32_t t = rc->GetSpellTimer(id); t != 0)
                        out.emplace_back(static_cast<int>(id), static_cast<double>(t)); // 1/60 s, the unit Windower's get_spell_recasts gives (user files divide by 60 themselves)
            }

            auto HasSpell(uint32_t id) -> bool override
            {
                auto* player = Mm() != nullptr ? Mm()->GetPlayer() : nullptr;
                return player != nullptr && player->HasSpell(id);
            }

            // The game keeps one set of flags for weapon skills (0..511) and job abilities (from 512,
            // the same +0x200 Ashita's ability resources use).
            auto HasJobAbility(uint32_t id) -> bool override
            {
                auto* player = Mm() != nullptr ? Mm()->GetPlayer() : nullptr;
                return player != nullptr && player->HasAbility(id + 0x200u);
            }
            auto HasWeaponSkill(uint32_t id) -> bool override
            {
                auto* player = Mm() != nullptr ? Mm()->GetPlayer() : nullptr;
                return player != nullptr && player->HasWeaponSkill(id);
            }

            int screenW{0}, screenH{0}; // from the layout each frame (GearSwapModule::Frame)
            void ScreenSize(int& w, int& h) override
            {
                w = screenW;
                h = screenH;
            }

            auto Now(void) -> double override
            {
                using namespace std::chrono;
                return duration<double>(steady_clock::now().time_since_epoch()).count();
            }
        };
    } // namespace

    GearSwapModule::GearSwapModule(void)  = default;
    GearSwapModule::~GearSwapModule(void) { Shutdown(); }

    void GearSwapModule::Load(host::Config* cfg, const char* alias)
    {
        enabled_   = cfg->GetBool(alias, kSection, "enabled", enabled_);
        dockTexts_ = cfg->GetBool(alias, kSection, "dock_texts", dockTexts_);
        ui::LoadRect(cfg, alias, kSection, "editor_win", editorWin_);
    }
    void GearSwapModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, kSection, "enabled", enabled_);
        ui::SetB(cfg, alias, kSection, "dock_texts", dockTexts_);
        ui::SaveRect(cfg, alias, kSection, "editor_win", editorWin_);
    }

    void GearSwapModule::Shutdown(void)
    {
        gate_.reset(); // holds references to the runtime and backend
        if (runtime_ != nullptr)
            runtime_->Stop();
        runtime_.reset();
        backend_.reset();
    }

    auto GearSwapModule::EnsureStarted(Context& ctx, bool announce) -> bool
    {
        if (runtime_ != nullptr && runtime_->Running())
            return true;
        if (failed_ || ctx.core == nullptr)
            return false;
        const std::string install = ctx.core->GetInstallPath();
        auto be     = std::make_unique<AshitaBackend>();
        be->core    = ctx.core;
        be->logPath = install + "\\logs\\farplaneui_gearswap.log";
        ::CreateDirectoryA((install + "\\logs").c_str(), nullptr);
        ::CreateDirectoryA((install + "\\config\\farplaneui").c_str(), nullptr);
        if (!logStarted_) // keep every start of this session in the log
            be->StartLog();
        logStarted_ = true;
        // Files place their texts while they load (right-aligned ones add ui_x_res): the game's size
        // has to be known before Start(), not from the next Frame.
        be->screenW = static_cast<int>(ctx.layout.screenW);
        be->screenH = static_cast<int>(ctx.layout.screenH);
        addonPath_ = install + "\\config\\farplaneui\\gearswap\\";
        auto rt    = std::make_unique<gearswap::Runtime>(*be, ctx.resourceDir + "gearswap\\", addonPath_);
        backend_ = std::move(be);
        runtime_ = std::move(rt);
        gate_    = std::make_unique<gearswap::CommandGate>(*runtime_, *backend_);
        if (!runtime_->Start())
        {
            failed_ = true;
            ctx.Print("FarplaneUI GearSwap: failed to load (details in logs\\farplaneui_gearswap.log). Are the files in resources\\farplaneui\\gearswap?");
            Shutdown();
            return false;
        }
        if (announce)
            ctx.Print("FarplaneUI GearSwap: running. Your files go in config\\farplaneui\\gearswap\\data\\ (e.g. Name_WHM.lua).");
        return true;
    }

    void GearSwapModule::Frame(Context& ctx)
    {
        if (!enabled_)
        {
            if (runtime_ != nullptr)
                Shutdown();
            return;
        }
        if (runtime_ != nullptr && !runtime_->Running())
        {
            // Started, then stopped by an unrecoverable Lua error (panic): stay off until the player
            // asks again, instead of restarting into the same failure every frame.
            failed_ = true;
            ctx.Print("FarplaneUI GearSwap stopped after a Lua error it can't recover from (logs\\farplaneui_gearswap.log). "
                      "/fpui gearswap reload starts it again.");
            Shutdown();
            return;
        }
        if (runtime_ == nullptr)
        {
            // Start once the character is in game with its job loaded, and a moment later so the chat
            // log is up: GearSwap picks the job's file (Name_JOB.lua) in its 'load' event, and right
            // after login the job can still read as 0, which finds no file.
            auto* mm     = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            auto* party  = mm != nullptr ? mm->GetParty() : nullptr;
            auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
            const bool ready = party != nullptr && player != nullptr && party->GetMemberServerId(0) != 0 && !mod::Zoning(ctx) &&
                               player->GetMainJob() != 0 && player->GetMainJobLevel() != 0;
            if (!ready)
            {
                readySince_ = -1;
                return;
            }
            const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if (readySince_ < 0)
                readySince_ = now;
            if (now - readySince_ < 3.0)
                return;
            EnsureStarted(ctx, false);
            return;
        }
        if (auto* be = static_cast<AshitaBackend*>(backend_.get()); be != nullptr)
        {
            be->screenW = static_cast<int>(ctx.layout.screenW);
            be->screenH = static_cast<int>(ctx.layout.screenH);
        }
        runtime_->Tick();
    }

    void GearSwapModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        (void)ctx;
        if (Running())
            runtime_->IncomingChunk(id, data, size, false, false);
    }

    auto GearSwapModule::Running(void) const -> bool { return enabled_ && runtime_ != nullptr && runtime_->Running(); }

    // ---- Gear Sets window ------------------------------------------------------------------------

    namespace
    {
        // The equipment screen's 4 x 4 layout, in Windower slot indices.
        constexpr int kSetGrid[16] = {0, 1, 2, 3, 4, 9, 11, 12, 5, 6, 13, 14, 15, 10, 7, 8};
        constexpr const char* kSlotLabel[16] = {"Main", "Sub", "Range", "Ammo", "Head", "Body", "Hands", "Legs", "Feet", "Neck", "Waist",
            "Left ear", "Right ear", "Left ring", "Right ring", "Back"};
        // Bags gear can be equipped from: inventory and the wardrobes.
        constexpr uint32_t kEquipBags[] = {0, 8, 10, 11, 12, 13, 14, 15, 16};

        auto FindItem(host::Resources* res, const std::string& name) -> host::Item*
        {
            if (res == nullptr || name.empty())
                return nullptr;
            host::Item* item = res->GetItemByName(name.c_str(), 2); // English
            return item != nullptr ? item : res->GetItemByName(name.c_str(), 0);
        }
    } // namespace

    void GearSwapModule::RefreshSets(Context& ctx, bool force)
    {
        const double now = NowSeconds();
        if (!force && setsReadAt_ >= 0 && now - setsReadAt_ < 2.0)
            return;
        setsReadAt_ = now;
        sets_.clear();
        // What you own where you can equip it from (inventory, wardrobes).
        std::set<uint16_t> owned;
        auto* inv = ctx.core != nullptr ? ctx.core->GetMemoryManager()->GetInventory() : nullptr;
        if (inv != nullptr)
            for (const uint32_t bag : kEquipBags)
            {
                const uint32_t max = std::min<uint32_t>(inv->GetContainerCountMax(bag), 80u);
                for (uint32_t i = 1; i <= max; ++i)
                    if (const auto* it = inv->GetContainerItem(bag, i); it != nullptr && it->Id != 0 && it->Id != 0xFFFF)
                        owned.insert(it->Id);
            }
        std::vector<gearswap::Runtime::GearSet> sets;
        if (runtime_ == nullptr || !runtime_->ReadSets(sets))
            return;
        // Item lookups happen here, every 2 s at most, not per frame: each is a search of the item list.
        auto* res = ctx.core != nullptr ? ctx.core->GetResourceManager() : nullptr;
        sets_.reserve(sets.size());
        for (auto& s : sets)
        {
            SetView v;
            v.equippable = s.equippable;
            v.table      = s.table;
            v.lower      = ui::Lower(s.path.rfind("sets.", 0) == 0 ? s.path.substr(5) : s.path);
            v.path       = std::move(s.path);
            for (size_t k = 0; k < s.items.size(); ++k)
            {
                if (s.items[k].empty())
                    continue;
                auto& slot = v.slots[k];
                slot.name  = s.items[k];
                host::Item* item = nullptr;
                if (const auto hit = nameItems_.find(slot.name); hit != nameItems_.end())
                    item = hit->second;
                else
                {
                    item = FindItem(res, slot.name);
                    if (item != nullptr)
                        nameItems_.emplace(slot.name, item);
                }
                slot.item = item;
                slot.have = slot.item != nullptr && owned.count(static_cast<uint16_t>(slot.item->Id)) != 0;
                v.missing += slot.have ? 0 : 1;
            }
            sets_.push_back(std::move(v));
        }
    }

    // ---- Set editor --------------------------------------------------------------------------------

    namespace
    {
        auto ReadWholeFile(const std::string& path, std::string& out) -> bool
        {
            out.clear();
            FILE* f = nullptr;
            if (::fopen_s(&f, path.c_str(), "rb") != 0 || f == nullptr)
                return false;
            char buf[16384];
            size_t n = 0;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                out.append(buf, n);
            const bool ok = std::ferror(f) == 0;
            std::fclose(f);
            return ok;
        }

        // Writes `text` to `path` without ever leaving a half-written file: a temporary file next to it,
        // flushed, then moved over the original.
        auto WriteFileAtomic(const std::string& path, const std::string& text) -> bool
        {
            const std::string tmp = path + ".fpui-tmp";
            FILE* f               = nullptr;
            if (::fopen_s(&f, tmp.c_str(), "wb") != 0 || f == nullptr)
                return false;
            const bool written = std::fwrite(text.data(), 1, text.size(), f) == text.size() && std::fflush(f) == 0 &&
                                 ::_commit(::_fileno(f)) == 0; // on disk before it replaces the original
            const bool closed  = std::fclose(f) == 0;
            if (!written || !closed || ::MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0)
            {
                ::DeleteFileA(tmp.c_str());
                return false;
            }
            return true;
        }

        // A backup of `text` that never replaces an earlier one: <file>.<stamp>.bak, or .bak2, .bak3 ...
        // when that name exists. Returns the name used ("" on failure).
        auto WriteBackup(const std::string& file, const std::string& text) -> std::string
        {
            const std::time_t tt = std::time(nullptr);
            std::tm tm{};
            ::localtime_s(&tm, &tt);
            char stamp[32]{};
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
            for (int n = 1; n < 100; ++n)
            {
                const std::string name = file + "." + stamp + (n == 1 ? std::string(".bak") : ".bak" + std::to_string(n));
                HANDLE h = ::CreateFileA(name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    if (::GetLastError() == ERROR_FILE_EXISTS)
                        continue;
                    return std::string();
                }
                DWORD done    = 0;
                const BOOL ok = ::WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &done, nullptr);
                ::FlushFileBuffers(h);
                ::CloseHandle(h);
                if (ok == 0 || done != text.size())
                {
                    ::DeleteFileA(name.c_str());
                    return std::string();
                }
                return name;
            }
            return std::string();
        }

        // *.lua directly in `dir` (not sub folders).
        auto LuaFilesIn(const std::string& dir) -> std::vector<std::string>
        {
            std::vector<std::string> out;
            WIN32_FIND_DATAA fd{};
            HANDLE h = ::FindFirstFileA((dir + "*.lua").c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE)
                return out;
            do
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    out.push_back(dir + fd.cFileName);
            while (::FindNextFileA(h, &fd));
            ::FindClose(h);
            std::sort(out.begin(), out.end());
            return out;
        }

        auto BaseName(const std::string& path) -> std::string
        {
            const size_t slash = path.find_last_of("\\/");
            return slash == std::string::npos ? path : path.substr(slash + 1);
        }

        // The job abbreviations a file name mentions as a word: "Spongeh_Rdm_Gear.lua" -> {"rdm"}.
        auto JobsInName(const std::string& file) -> std::set<std::string>
        {
            static const char* kJobs[] = {"war", "mnk", "whm", "blm", "rdm", "thf", "pld", "drk", "bst", "brd", "rng", "sam", "nin", "drg",
                "smn", "blu", "cor", "pup", "dnc", "sch", "geo", "run"};
            std::set<std::string> out;
            std::string word;
            const std::string name = ui::Lower(BaseName(file));
            for (size_t i = 0; i <= name.size(); ++i)
            {
                const char ch = i < name.size() ? name[i] : '.';
                if (std::isalnum(static_cast<unsigned char>(ch)))
                    word.push_back(ch);
                else
                {
                    for (const char* j : kJobs)
                        if (word == j)
                            out.insert(word);
                    word.clear();
                }
            }
            return out;
        }

        constexpr const char* kJobAbbr[24] = {"", "war", "mnk", "whm", "blm", "rdm", "thf", "pld", "drk", "bst", "brd", "rng", "sam",
            "nin", "drg", "smn", "blu", "cor", "pup", "dnc", "sch", "geo", "run", ""};

        // What is worn right now, in Windower slot order. An empty string is a bare slot.
        // Names are the English item name GearSwap equips by (the default name if English is missing).
        auto EquippedNames(Context& ctx, std::string (&out)[16]) -> bool
        {
            for (auto& s : out)
                s.clear();
            auto* mm  = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
            auto* inv = mm != nullptr ? mm->GetInventory() : nullptr;
            auto* res = ctx.core != nullptr ? ctx.core->GetResourceManager() : nullptr;
            if (inv == nullptr || res == nullptr)
                return false;
            for (uint32_t slot = 0; slot < 16; ++slot)
            {
                const auto* e = inv->GetEquippedItem(slot);
                if (e == nullptr)
                    continue;
                const uint32_t container = (e->Index & 0xFF00u) >> 8;
                const uint32_t index     = e->Index & 0xFFu;
                if (index == 0)
                    continue;
                const auto* it = inv->GetContainerItem(container, index);
                if (it == nullptr || it->Id == 0 || it->Id == 0xFFFF)
                    continue;
                host::Item* item = res->GetItemById(it->Id);
                if (item == nullptr)
                    continue;
                const char* en  = item->Name[2];
                const char* def = item->Name[0];
                const char* name = (en != nullptr && en[0] != '\0') ? en : def;
                if (name != nullptr && name[0] != '\0')
                    out[slot] = name;
            }
            return true;
        }

        auto FolderNameOk(const std::string& name) -> bool
        {
            if (name.empty() || name.size() > 16)
                return false;
            for (const unsigned char c : name)
                if (!std::isalnum(c) && c != '_')
                    return false;
            return true;
        }

        auto MakeDir(const std::string& path) -> bool
        {
            const DWORD attr = ::GetFileAttributesA(path.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES)
                return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
            return ::CreateDirectoryA(path.c_str(), nullptr) != 0;
        }

        struct LuaDoc
        {
            std::string path, text;
            int rank{3};
        };

        // The player's Lua files, in GearSwap's search order, ranked the way the editor ranks them.
        auto ReadLuaDocs(const std::string& addonPath, gearswap::Backend* backend, gearswap::Runtime* runtime, bool running) -> std::vector<LuaDoc>
        {
            std::string name, job;
            gearswap::PlayerData pl;
            if (backend != nullptr && backend->Player(pl))
            {
                name = gearswap::SjisToUtf8(pl.name);
                job  = kJobAbbr[pl.mainJob < 24 ? pl.mainJob : 0];
            }
            const std::string loaded = running && runtime != nullptr ? ui::Lower(BaseName(runtime->GlobalString("current_file"))) : std::string();
            struct Dir
            {
                std::string path;
                int rank;
            };
            std::vector<Dir> dirs;
            if (!name.empty())
                dirs.push_back({addonPath + "data\\" + name + "\\", 2});
            dirs.push_back({addonPath + "data\\common\\", 3});
            dirs.push_back({addonPath + "data\\", 3});
            dirs.push_back({addonPath + "libs\\", 4});
            std::vector<LuaDoc> files;
            for (const auto& dir : dirs)
                for (const auto& file : LuaFilesIn(dir.path))
                {
                    LuaDoc f{file, std::string(), dir.rank};
                    if (!ReadWholeFile(file, f.text) || f.text.size() > 4u * 1024u * 1024u)
                        continue;
                    const auto jobs = JobsInName(file);
                    if (!loaded.empty() && ui::Lower(BaseName(file)) == loaded)
                        f.rank = 0;
                    else if (!job.empty() && jobs.count(job) != 0)
                        f.rank = 1;
                    else if (!jobs.empty())
                        f.rank = 5;
                    files.push_back(std::move(f));
                }
            return files;
        }
    } // namespace

    void GearSwapModule::OpenEditor(Context& ctx, const std::string& path)
    {
        (void)ctx;
        editor_      = SetEditor{};
        editor_.open = true;
        editor_.path = path;
        // GearSwap's own search order for a player's files: data\<Name>\, data\common\, data\, then the
        // libraries in libs\ (Selindrile defines some shared sets there).
        const std::vector<LuaDoc> files = ReadLuaDocs(addonPath_, backend_.get(), runtime_.get(), Running());
        auto search = [&](const std::string& p) {
            std::vector<std::string> keys;
            if (!gearswap::SplitSetPath(p, keys))
                return;
            for (const auto& f : files)
            {
                const auto defs = gearswap::FindSetDefinitions(f.text, keys);
                for (size_t n = 0; n < defs.size(); ++n)
                    editor_.places.push_back(SetLocation{f.path, keys, n, defs[n].line, defs[n].begin, defs[n].end, f.rank});
            }
        };
        search(path);
        std::string note;
        if (editor_.places.empty())
        {
            // Not written under this name: it may be an alias (sets.defense.X = sets.midcast.Y) or reached
            // through one. Try the other names the same set has.
            const void* table = nullptr;
            for (const auto& v : sets_)
                if (v.path == path)
                    table = v.table;
            for (const auto& v : sets_)
                if (table != nullptr && v.table == table && v.path != path && editor_.places.empty())
                {
                    search(v.path);
                    if (!editor_.places.empty())
                        note = "Written as " + v.path + " (" + path + " is another name for the same set).";
                }
        }
        if (editor_.places.empty())
        {
            editor_.message = "Couldn't find where this set is written (it may be built inside another table or in a loop). "
                              "Open your file in your editor to change it.";
            editor_.messageIsError = true;
            return;
        }
        std::stable_sort(editor_.places.begin(), editor_.places.end(), [](const SetLocation& a, const SetLocation& b) { return a.rank < b.rank; });
        LoadEditorPlace(0);
        if (editor_.message.empty())
            editor_.message = note;
        if (editor_.message.empty() && editor_.places[0].rank == 5)
            editor_.message = "Only found in another job's file.";
    }

    void GearSwapModule::LoadEditorPlace(int pick)
    {
        if (pick < 0 || pick >= static_cast<int>(editor_.places.size()))
            return;
        editor_.pick           = pick;
        editor_.loaded         = false;
        editor_.message.clear();
        editor_.messageIsError = false;
        editor_.buf.assign(1, '\0');
        auto fail = [&](const std::string& why) {
            editor_.message        = why;
            editor_.messageIsError = true;
        };
        const std::string file = editor_.places[static_cast<size_t>(pick)].file;
        if (!ReadWholeFile(file, editor_.fileText))
            return fail("Couldn't read " + BaseName(file) + " (in use by another program?). Press Revert to try again.");
        // Find this file's places again in the text as it is now: it may have been edited elsewhere since
        // the window opened (or saved here), which moves every offset after the change.
        for (auto& p : editor_.places)
        {
            if (p.file != file)
                continue;
            const auto defs = gearswap::FindSetDefinitions(editor_.fileText, p.keys);
            if (p.nth < defs.size())
                p.line = defs[p.nth].line, p.begin = defs[p.nth].begin, p.end = defs[p.nth].end;
            else
                p.begin = p.end = std::string::npos;
        }
        const auto& at = editor_.places[static_cast<size_t>(pick)];
        if (at.begin == std::string::npos)
            return fail("This set is no longer written there (" + BaseName(file) + " changed). Close and press Edit again.");
        editor_.crlf      = editor_.fileText.find("\r\n") != std::string::npos;
        std::string block = editor_.fileText.substr(at.begin, at.end - at.begin);
        std::string shown; // the text box uses \n: CRLF -> LF (Save puts the CR back before every LF)
        bool exact = true;  // a lone CR or a NUL couldn't be written back the same
        for (size_t i = 0; i < block.size(); ++i)
        {
            if (block[i] == '\r' && i + 1 < block.size() && block[i + 1] == '\n')
                continue;
            if (block[i] == '\r' || block[i] == '\0' || (!editor_.crlf && block[i] == '\n' && i > 0 && block[i - 1] == '\r'))
                exact = false;
            shown.push_back(block[i]);
        }
        editor_.utf8 = exact && gearswap::IsValidUtf8(shown);
        editor_.buf.assign(shown.begin(), shown.end());
        editor_.buf.resize(shown.size() + 32768, '\0'); // room to type (32 KB more), always null-terminated
        editor_.loaded = true;
        if (!editor_.utf8)
            fail("This text has characters the in-game editor can't keep (e.g. Shift-JIS). Use Open in editor to change it.");
    }

    void GearSwapModule::SaveEditor(Context& ctx)
    {
        if (editor_.places.empty() || !editor_.loaded || !editor_.utf8)
            return;
        auto& at  = editor_.places[static_cast<size_t>(editor_.pick)];
        auto fail = [&](const std::string& why) {
            editor_.message        = why;
            editor_.messageIsError = true;
        };
        // Refuse if the file changed on disk since it was loaded here (edited in another editor).
        std::string now;
        if (!ReadWholeFile(at.file, now))
            return fail("Couldn't read " + BaseName(at.file) + " to save (in use by another program?). Nothing was changed.");
        if (now != editor_.fileText)
            return fail(BaseName(at.file) + " changed since it was loaded here. Press Revert to load the new version (your edits here are lost).");

        std::string block(editor_.buf.data());
        if (editor_.crlf)
        {
            std::string withCr;
            for (const char ch : block)
            {
                if (ch == '\n')
                    withCr.push_back('\r');
                withCr.push_back(ch);
            }
            block.swap(withCr);
        }
        const std::string updated = gearswap::ReplaceRange(editor_.fileText, at.begin, at.end, block);
        const std::string error   = gearswap::CheckLuaSyntax(updated, BaseName(at.file));
        if (!error.empty())
            return fail("Not saved, the file wouldn't load: " + error);

        // The original is backed up once per editor session (later saves here would only back up our
        // own earlier save), under a name that never replaces an earlier backup.
        std::string backup;
        if (editor_.backedUp.count(at.file) == 0)
        {
            backup = WriteBackup(at.file, editor_.fileText);
            if (backup.empty())
                return fail("Not saved: couldn't write a backup of " + BaseName(at.file) + ".");
            editor_.backedUp.insert(at.file);
        }
        if (!WriteFileAtomic(at.file, updated))
            return fail("Couldn't write " + BaseName(at.file) + "; it is unchanged" + (backup.empty() ? "." : " (backup: " + BaseName(backup) + ")."));

        const std::string file = at.file; // LoadEditorPlace may change `places`
        const int pick         = editor_.pick;
        LoadEditorPlace(pick); // re-read and find every place in this file again (offsets, lines)
        if (Running())
            runtime_->AddonCommand({"reload"});
        RefreshSets(ctx, true);
        const std::string saved = "Saved " + BaseName(file) + (backup.empty() ? "" : " (original kept as " + BaseName(backup) + ")") +
                                  " and reloaded GearSwap.";
        if (editor_.loaded && editor_.message.empty())
        {
            editor_.message        = saved;
            editor_.messageIsError = false;
        }
        else // saved, but re-reading it failed (renamed / removed the set in the box, file locked): say both
            editor_.message = saved + " " + editor_.message;
    }

    void GearSwapModule::CreateSet(Context& ctx, bool fromEquipped)
    {
        setsNote_.clear();
        setsNoteError_ = false;
        deleteArm_.clear();
        auto fail = [&](const std::string& why) {
            setsNote_        = why;
            setsNoteError_   = true;
        };
        if (!Running())
            return fail("Turn GearSwap on first (/fpui gearswap on), and be logged in.");
        gearswap::PlayerData pl;
        if (backend_ == nullptr || !backend_->Player(pl) || pl.name.empty())
            return fail("Log in on a character first, so the set has a folder to live in.");
        const std::string who = gearswap::SjisToUtf8(pl.name);
        if (!FolderNameOk(who))
            return fail("This character's name can't be used as a folder name.");
        const char* jobAbbr = kJobAbbr[pl.mainJob < 24 ? pl.mainJob : 0];
        if (jobAbbr[0] == '\0')
            return fail("Your job isn't known yet. Wait a moment after you log in, then try again.");
        std::string path;
        if (!gearswap::CanonicalSetPath(newSetName_, path))
            return fail("Use a name like TP or precast.FC (letters, numbers and dots).");
        for (const auto& v : sets_)
            if (v.path == path)
            {
                selectedSet_ = path;
                return fail(path + " is already in the list. It's selected.");
            }
        std::string slots[16];
        if (fromEquipped && !EquippedNames(ctx, slots))
            return fail("Couldn't read what you're wearing.");
        const std::string assignment = gearswap::FormatSetAssignment(path, slots, "    ");

        const std::string loadedFile = runtime_->GlobalString("current_file");
        const std::string loaded     = ui::Lower(BaseName(loadedFile));
        const auto docs          = ReadLuaDocs(addonPath_, backend_.get(), runtime_.get(), true);
        const LuaDoc* dest       = nullptr;
        if (!loaded.empty())
        {
            for (const auto& d : docs)
                if (ui::Lower(BaseName(d.path)) == loaded)
                {
                    dest = &d;
                    break;
                }
            if (dest == nullptr)
                return fail("GearSwap loaded " + loaded + ", and that file isn't under config\\farplaneui\\gearswap\\data. Nothing was written.");
        }

        std::string file, updated, original;
        bool created = false;
        if (dest != nullptr)
        {
            file     = dest->path;
            original = dest->text;
            const int how = gearswap::InsertSetAssignment(original, assignment, updated);
            if (how < 0)
                return fail(BaseName(file) + " has a get_sets whose end couldn't be found. Nothing was written.");
            if (how == 0)
            {
                updated = original;
                if (!updated.empty() && updated.back() != '\n')
                    updated.push_back('\n');
                updated += gearswap::FormatSetAssignment(path, slots, "");
            }
        }
        else
        {
            std::string jobUp = jobAbbr;
            for (char& c : jobUp)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            const std::string data = addonPath_ + "data";
            const std::string dir  = data + "\\" + who;
            if (!MakeDir(addonPath_) || !MakeDir(data) || !MakeDir(dir))
                return fail("Couldn't create config\\farplaneui\\gearswap\\data\\" + who + ".");
            file = dir + "\\" + who + "_" + jobUp + ".lua";
            if (ReadWholeFile(file, original))
            {
                const int how = gearswap::InsertSetAssignment(original, assignment, updated);
                if (how < 0)
                    return fail(BaseName(file) + " is already there and its get_sets couldn't be updated. Nothing was written.");
                if (how == 0)
                {
                    updated = original;
                    if (!updated.empty() && updated.back() != '\n')
                        updated.push_back('\n');
                    updated += gearswap::FormatSetAssignment(path, slots, "");
                }
            }
            else
            {
                created = true;
                updated = "-- Created by FarplaneUI. GearSwap loads this file for this character and job.\n"
                          "function get_sets()\n" +
                          assignment + "end\n";
            }
        }

        const std::string error = gearswap::CheckLuaSyntax(updated, BaseName(file));
        if (!error.empty())
            return fail("Not written, the file wouldn't load: " + error);
        std::string backup;
        if (!created)
        {
            backup = WriteBackup(file, original);
            if (backup.empty())
                return fail("Not written: couldn't keep a backup of " + BaseName(file) + ".");
        }
        if (!WriteFileAtomic(file, updated))
            return fail("Couldn't write " + BaseName(file) + ".");

        const std::string base = BaseName(file);
        // Load the job file, not the include the assignment was written into. An include such as
        // Retainer_Brd_Gear.lua only defines init_gear_sets; loading it leaves GearSwap's naked set.
        runtime_->AddonCommand({"load", gearswap::UserFileToLoad(loadedFile, base)});
        RefreshSets(ctx, true);
        bool visible = false;
        for (const auto& v : sets_)
            if (v.path == path)
                visible = true;
        if (!visible)
        {
            if (created)
                ::DeleteFileA(file.c_str());
            else
                WriteFileAtomic(file, original);
            runtime_->AddonCommand({"load", gearswap::UserFileToLoad(loadedFile, base)});
            RefreshSets(ctx, true);
            return fail(path + " didn't stay loaded, so " + base + " was put back. That file rebuilds its sets in a way a new set can't be added from here.");
        }
        selectedSet_     = path;
        newSetName_[0]   = '\0';
        setsNote_        = "Created " + path + " in " + base + ". It's selected.";
        setsNoteError_   = false;
    }

    void GearSwapModule::DeleteSet(Context& ctx, const std::string& path)
    {
        setsNote_.clear();
        setsNoteError_ = false;
        auto fail = [&](const std::string& why) {
            setsNote_      = why;
            setsNoteError_ = true;
            deleteArm_.clear();
        };
        if (!Running())
            return fail("Turn GearSwap on first (/fpui gearswap on).");
        // Captured before the write. The assignment often lives in an include, and loading that
        // include replaces the job file.
        const std::string loadedFile = runtime_->GlobalString("current_file");
        std::vector<std::string> keys;
        if (!gearswap::SplitSetPath(path, keys))
            return fail("That set's name can't be removed from a file.");
        const auto docs = ReadLuaDocs(addonPath_, backend_.get(), runtime_.get(), true);
        struct Hit
        {
            std::string file;
            size_t nth{0};
            int rank{0};
        };
        std::vector<Hit> hits;
        for (const auto& d : docs)
        {
            const auto defs = gearswap::FindSetDefinitions(d.text, keys);
            for (size_t n = 0; n < defs.size(); ++n)
                hits.push_back(Hit{d.path, n, d.rank});
        }
        if (hits.empty())
            return fail(path + " isn't written in a file. sets.naked is GearSwap's own empty set.");
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.rank < b.rank; });
        const Hit& at = hits[0];
        std::string text;
        if (!ReadWholeFile(at.file, text))
            return fail("Couldn't read " + BaseName(at.file) + ". Nothing was deleted.");
        const auto defs = gearswap::FindSetDefinitions(text, keys);
        if (at.nth >= defs.size())
            return fail(BaseName(at.file) + " changed. Nothing was deleted.");
        const auto span           = gearswap::StatementSpan(text, defs[at.nth].begin, defs[at.nth].end);
        const std::string updated = gearswap::ReplaceRange(text, span.first, span.second, "");
        const std::string error   = gearswap::CheckLuaSyntax(updated, BaseName(at.file));
        if (!error.empty())
            return fail("Not deleted, the file wouldn't load: " + error);
        if (WriteBackup(at.file, text).empty())
            return fail("Not deleted: couldn't keep a backup of " + BaseName(at.file) + ".");
        if (!WriteFileAtomic(at.file, updated))
            return fail("Couldn't write " + BaseName(at.file) + ". It is unchanged.");
        const std::string base = BaseName(at.file);
        runtime_->AddonCommand({"load", gearswap::UserFileToLoad(loadedFile, base)});
        RefreshSets(ctx, true);
        bool still = false;
        for (const auto& v : sets_)
            if (v.path == path)
                still = true;
        if (selectedSet_ == path && !still)
            selectedSet_.clear();
        if (editor_.open && editor_.path == path)
            editor_.open = false;
        deleteArm_.clear();
        setsNote_ = "Deleted " + path + " from " + base + ".";
        if (hits.size() > 1)
            setsNote_ += " It is also written in " + BaseName(hits[1].file) + ".";
        else if (still)
            setsNote_ += " It is still in the list, so something else still defines it.";
        setsNoteError_ = false;
    }

    // The Gear Sets grid's click / drag build: puts `name` (empty: `empty`) in one slot of the set's
    // definition, keeps a backup, reloads GearSwap and reads the set back. If GearSwap doesn't show the
    // change (the set is rebuilt later in the file, or by code), the file is put back as it was.
    void GearSwapModule::AssignSetSlot(Context& ctx, const std::string& path, int slot, const std::string& name)
    {
        setsNote_.clear();
        setsNoteError_ = false;
        auto fail = [&](const std::string& why) {
            setsNote_      = why;
            setsNoteError_ = true;
        };
        if (slot < 0 || slot >= 16)
            return;
        if (!Running())
            return fail("Turn GearSwap on first (/fpui gearswap on).");
        const std::string loadedFile = runtime_->GlobalString("current_file");
        std::vector<std::string> keys;
        if (!gearswap::SplitSetPath(path, keys))
            return fail(path + " can't be changed from the grid. Use Edit.");
        const auto docs = ReadLuaDocs(addonPath_, backend_.get(), runtime_.get(), true);
        // The file GearSwap ranks first, and in it the last assignment (the one that wins when the file runs).
        const LuaDoc* at = nullptr;
        for (const auto& d : docs)
            if (!gearswap::FindSetDefinitions(d.text, keys).empty() && (at == nullptr || d.rank < at->rank))
                at = &d;
        if (at == nullptr)
            return fail(path + " isn't written in a file. sets.naked is GearSwap's own empty set.");
        const std::string file = at->path;
        const std::string base = BaseName(file);
        std::string text;
        if (!ReadWholeFile(file, text))
            return fail("Couldn't read " + base + ". Nothing was changed.");
        const auto defs = gearswap::FindSetDefinitions(text, keys);
        if (defs.empty())
            return fail(base + " changed. Nothing was changed.");
        const auto& def         = defs.back();
        const std::string block = text.substr(def.begin, def.end - def.begin);
        std::string edited;
        if (!gearswap::SetSlotInBlock(block, slot, name, edited))
            return fail(path + " is built with set_combine or code, so the grid can't change it. Use Edit.");
        if (edited == block)
            return; // already that piece
        const std::string updated = gearswap::ReplaceRange(text, def.begin, def.end, edited);
        const std::string error   = gearswap::CheckLuaSyntax(updated, base);
        if (!error.empty())
            return fail("Not changed, the file wouldn't load: " + error);
        if (WriteBackup(file, text).empty())
            return fail("Not changed: couldn't keep a backup of " + base + ".");
        if (!WriteFileAtomic(file, updated))
            return fail("Couldn't write " + base + ". It is unchanged.");
        runtime_->AddonCommand({"load", gearswap::UserFileToLoad(loadedFile, base)});
        RefreshSets(ctx, true);
        bool took = false;
        for (const auto& v : sets_)
            if (v.path == path)
                took = name.empty() || ui::Lower(name) == "empty" ? v.slots[static_cast<size_t>(slot)].name.empty()
                                                                  : ui::Lower(v.slots[static_cast<size_t>(slot)].name) == ui::Lower(name);
        if (!took)
        {
            WriteFileAtomic(file, text);
            runtime_->AddonCommand({"load", gearswap::UserFileToLoad(loadedFile, base)});
            RefreshSets(ctx, true);
            return fail(path + " is set again later or by code, so the change didn't show in GearSwap. " + base + " was put back. Use Edit.");
        }
        const char* label = gearswap::kSetSlotName[slot];
        setsNote_         = name.empty() ? path + ": " + label + " is now empty (" + base + ")." : path + ": " + label + " is now " + name + " (" + base + ").";
    }

    void GearSwapModule::UseEquippedInEditor(Context& ctx)
    {
        if (!editor_.loaded || !editor_.utf8)
            return;
        std::string slots[16];
        if (!EquippedNames(ctx, slots))
        {
            editor_.message        = "Couldn't read what you're wearing.";
            editor_.messageIsError = true;
            return;
        }
        bool any = false;
        for (const auto& s : slots)
            if (!s.empty())
                any = true;
        if (!any)
        {
            editor_.message        = "Nothing is equipped.";
            editor_.messageIsError = true;
            return;
        }
        const std::string block(editor_.buf.data());
        std::string merged;
        if (!gearswap::MergeEquippedBlock(block, slots, merged))
        {
            editor_.message        = "This set isn't a simple table, so equipped gear wasn't added. You can still type it in.";
            editor_.messageIsError = true;
            return;
        }
        if (merged == block)
        {
            editor_.message        = "No empty slot to fill. Pieces already named were left as they are.";
            editor_.messageIsError = false;
            return;
        }
        editor_.buf.assign(merged.begin(), merged.end());
        editor_.buf.resize(merged.size() + 32768, '\0');
        editor_.message        = "Empty slots now have what you're wearing. Save & reload to keep it.";
        editor_.messageIsError = false;
    }

    void GearSwapModule::OpenInExternalEditor(void)
    {
        if (editor_.places.empty())
            return;
        const auto& at         = editor_.places[static_cast<size_t>(editor_.pick)];
        const std::string line = std::to_string(std::max(1, at.line));
        // ShellExecute is documented to need COM on the calling thread.
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        auto launch       = [](const std::string& exe, const std::string& args, int show) {
            return reinterpret_cast<INT_PTR>(::ShellExecuteA(nullptr, "open", exe.c_str(), args.c_str(), nullptr, show)) > 32;
        };
        bool opened = false;
        // VS Code: code.cmd on the PATH (searched on PATH only, not the game folder). It runs through cmd.exe,
        // which expands %...% even in quotes, so skip it for a path containing '%'.
        char pathEnv[32767]{};
        char code[MAX_PATH]{};
        if (at.file.find('%') == std::string::npos && ::GetEnvironmentVariableA("PATH", pathEnv, sizeof(pathEnv)) > 0 &&
            ::SearchPathA(pathEnv, "code.cmd", nullptr, MAX_PATH, code, nullptr) != 0)
            opened = launch(code, "-g \"" + at.file + ":" + line + "\"", SW_HIDE);
        // Notepad++: its install folder is in the registry (64-bit view; this process is 32-bit).
        if (!opened)
        {
            char dir[MAX_PATH]{};
            DWORD size = sizeof(dir);
            if (::RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Notepad++", nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, dir, &size) ==
                    ERROR_SUCCESS ||
                (size = sizeof(dir), ::RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Notepad++", nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY,
                                         nullptr, dir, &size) == ERROR_SUCCESS))
                opened = launch(std::string(dir) + "\\notepad++.exe", "-n" + line + " \"" + at.file + "\"", SW_SHOWNORMAL);
        }
        if (!opened) // Notepad (no line jump)
            launch("notepad.exe", "\"" + at.file + "\"", SW_SHOWNORMAL);
        if (SUCCEEDED(com))
            ::CoUninitialize();
    }

    // The set editor: its own window in the settings window's Ember Glass style (cfgui.hpp WindowStyle /
    // Header): EDIT SET + the set's path, where it is written (a dropdown when there are several places),
    // the Lua text (the default monospace font, glass frame) and pill buttons.
    void GearSwapModule::RenderEditor(Context& ctx, host::Gui* gui)
    {
        cfg::WindowStyle style(gui);
        gui->SetNextWindowPos(ImVec2(editorWin_.x, editorWin_.y), ImGuiCond_FirstUseEver);
        gui->SetNextWindowSize(ImVec2(editorWin_.w, editorWin_.h), ImGuiCond_FirstUseEver);
        gui->SetNextWindowSizeConstraints(ImVec2(460, 280), ImVec2(100000, 100000));
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool shown = gui->Begin("##fpui_gearswap_editor", &editor_.open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
                                                                                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        gui->PopStyleVar();
        if (shown)
        {
            const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
            // Half-pixel deadband: a content-sized window jitters by less than that and must not save.
            if (ui::ReadBack(gui, editorWin_))
                ctx.MarkDirty();
            const float hh = 46.0f, pad = 18.0f;
            cfg::Header(gui, ctx, "Edit set", nullptr, editor_.path.c_str(), editor_.open, hh);
            gui->SetCursorScreenPos(ImVec2(wp.x + pad, wp.y + hh + 12.0f));
            if (gui->BeginChild("##ed_body", ImVec2(ws.x - 2.0f * pad, ws.y - hh - 12.0f - pad), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                const Rgba dim = ember::Hex(0x9a8f80ff);
                if (!editor_.places.empty())
                {
                    // Where it is: one place as text, several in a dropdown.
                    const auto& at   = editor_.places[static_cast<size_t>(editor_.pick)];
                    const ImVec2 rp  = gui->GetCursorScreenPos();
                    const float rowH = 28.0f;
                    cfg::PushFont(gui, cfg::Font::Body, 13.0f);
                    const float ty = rp.y + (rowH - gui->GetTextLineHeight()) * 0.5f;
                    if (editor_.places.size() > 1)
                    {
                        char head[48]{};
                        ::sprintf_s(head, "Written in %zu places", editor_.places.size());
                        ember::Text(gui, ImVec2(rp.x, ty), dim, head);
                        const float lx = rp.x + gui->CalcTextSize(head).x + 12.0f;
                        std::vector<std::string> labels;
                        for (const auto& pl : editor_.places)
                            labels.push_back(BaseName(pl.file) + ", line " + std::to_string(pl.line) + (pl.rank == 0 ? "  (loaded)" : "") +
                                             (pl.rank == 5 ? "  (other job)" : ""));
                        std::vector<const char*> items;
                        for (const auto& l : labels)
                            items.push_back(l.c_str());
                        int pick = editor_.pick;
                        gui->SetCursorScreenPos(ImVec2(lx, rp.y));
                        const float dw = std::min(420.0f, rp.x + gui->GetContentRegionAvail().x - lx);
                        if (cfg::Dropdown(gui, ctx.white, "##place", items.data(), static_cast<int>(items.size()), pick, ImVec2(std::max(120.0f, dw), rowH)))
                            LoadEditorPlace(pick);
                    }
                    else
                    {
                        const std::string where = BaseName(at.file) + ", line " + std::to_string(at.line);
                        ember::Text(gui, ImVec2(rp.x, ty), dim, where.c_str());
                    }
                    cfg::PopFont(gui);
                    gui->SetCursorScreenPos(ImVec2(rp.x, rp.y + rowH + 10.0f));

                    // The Lua text, in the default (monospace) font, in a glass frame.
                    // Room under the text: the 2 px gap and the 26 px buttons, each followed by the item spacing,
                    // plus the message (up to two lines) when there is one.
                    const float sp      = gui->GetStyle().ItemSpacing.y;
                    const float reserve = 2.0f + sp + 26.0f + sp + 2.0f + (editor_.message.empty() ? 0.0f : 2.0f * gui->GetTextLineHeightWithSpacing());
                    const bool editable = editor_.loaded && editor_.utf8;
                    gui->PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
                    gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
                    gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, 10.0f));
                    gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(ember::Hex(0x0a0c18e6)));
                    gui->PushStyleColor(ImGuiCol_Border, ToVec4(ember::Hex(0xe6b4795a)));
                    gui->InputTextMultiline("##set_source", editor_.buf.data(), editor_.buf.size(),
                        ImVec2(-1.0f, std::max(80.0f, gui->GetContentRegionAvail().y - reserve)),
                        ImGuiInputTextFlags_AllowTabInput | (editable ? 0 : ImGuiInputTextFlags_ReadOnly));
                    gui->PopStyleColor(2);
                    gui->PopStyleVar(3);
                    gui->Dummy(ImVec2(0, 2));

                    if (editable)
                    {
                        if (cfg::PillButton(gui, "Save & reload", true))
                            SaveEditor(ctx);
                        ui::Tooltip(gui, "Writes this text back into the file (the first save keeps a .bak copy of the original next to it), "
                                         "then /gs reload.");
                        gui->SameLine(0.0f, 8.0f);
                        if (cfg::PillButton(gui, "Use equipped"))
                            UseEquippedInEditor(ctx);
                        ui::Tooltip(gui, "Fills empty slots in this set with what you are wearing. Pieces already named stay. Save & reload writes it.");
                        gui->SameLine(0.0f, 8.0f);
                    }
                    if (cfg::PillButton(gui, "Revert"))
                        LoadEditorPlace(editor_.pick);
                    ui::Tooltip(gui, "Throw away your changes and load the text from the file again.");
                    gui->SameLine(0.0f, 8.0f);
                    if (cfg::PillButton(gui, "Open in editor"))
                        OpenInExternalEditor();
                    ui::Tooltip(gui, "Open the whole file in VS Code or Notepad++ at this line (Notepad if neither is installed).");
                }
                if (!editor_.message.empty())
                {
                    cfg::PushFont(gui, cfg::Font::Body, 13.0f);
                    gui->PushTextWrapPos(0.0f);
                    gui->TextColored(editor_.messageIsError ? ImVec4(0.95f, 0.45f, 0.40f, 1.0f) : ImVec4(0.55f, 0.82f, 0.62f, 1.0f), "%s",
                        editor_.message.c_str());
                    gui->PopTextWrapPos();
                    cfg::PopFont(gui);
                }
            }
            gui->EndChild();
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
    }

    // One set: the slot list on the left (slot, item name in the colour of its state) and the same 4 x 4
    // icon grid as the equipment viewer on the right (mod_equip.cpp: slot frames, inset icons). Hovering
    // a cell highlights its row and names the item; a missing item's icon is dimmed with a red edge.
    void GearSwapModule::RenderSetGrid(Context& ctx, host::Gui* gui, const SetView& view)
    {
        const bool em    = ember::On();
        const auto& t    = ember::T();
        const float gap  = em ? t.S(t.cellGap) : 2.0f;
        const float cell = em ? t.S(44.0f) : 40.0f;
        const float grid = 4.0f * cell + 3.0f * gap;
        const ImVec4 kHave(0.93f, 0.91f, 0.86f, 1.0f), kMissing(0.95f, 0.45f, 0.40f, 1.0f), kUnknown(0.6f, 0.6f, 0.6f, 1.0f);
        auto colorOf = [&](const SetSlot& s) { return s.item == nullptr ? kUnknown : s.have ? kHave : kMissing; };

        // Left: one row per slot, in the grid's reading order.
        const ImVec2 start = gui->GetCursorScreenPos();
        const float listW  = std::max(120.0f, gui->GetContentRegionAvail().x - grid - 12.0f);
        // 16 compact rows (13 px Inter, 3 px apart); the list is as tall as it needs, never cut to the grid.
        cfg::PushFont(gui, cfg::Font::Body, 13.0f);
        constexpr float kRowGap = 3.0f;
        const float listH       = 16.0f * (gui->GetTextLineHeight() + kRowGap);
        const float blockH      = std::max(grid, listH);
        gui->PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, kRowGap));
        if (gui->BeginChild("##set_names", ImVec2(listW, blockH), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
        {
            const float labelW = gui->CalcTextSize("Right ring ").x + 6.0f;
            for (const int slot : kSetGrid)
            {
                const SetSlot& s = view.slots[static_cast<size_t>(slot)];
                const bool hot   = slot == hoveredSlot_;
                gui->TextColored(hot ? ToVec4(art::gold_hi) : ImVec4(0.55f, 0.55f, 0.58f, 1.0f), "%s", kSlotLabel[slot]);
                gui->SameLine(labelW);
                if (s.name.empty())
                    gui->TextDisabled("-");
                else
                    gui->TextColored(hot ? ToVec4(art::gold_hi) : colorOf(s), "%s", s.name.c_str());
            }
        }
        gui->EndChild();
        gui->PopStyleVar();
        cfg::PopFont(gui);

        // Right: the grid, drawn at absolute positions like the equipment viewer.
        const ImVec2 o(start.x + listW + 12.0f, start.y);
        const ImVec2 mouse = gui->GetIO().MousePos;
        int hovered        = -1;
        for (int k = 0; k < 16; ++k)
        {
            const int slot   = kSetGrid[k];
            const SetSlot& s = view.slots[static_cast<size_t>(slot)];
            const ImVec2 pos(o.x + static_cast<float>(k % 4) * (cell + gap), o.y + static_cast<float>(k / 4) * (cell + gap));
            if (em)
                ember::Slot(ctx, gui, pos, cell, !s.name.empty());
            else if (ctx.white != nullptr)
                ui::ImageAt(gui, ctx.white, pos, ImVec2(cell, cell), ImVec2(0, 0), ImVec2(1, 1), art::navy, 0.9f);
            host::Item* item            = s.item;
            IDirect3DTexture8* tex = (item != nullptr && item->ImageSize > 0 && item->ImageSize <= sizeof(item->Bitmap))
                                         ? ctx.textures->Memory(item->Id, item->Bitmap, item->ImageSize)
                                         : nullptr;
            const float in = em ? t.S(4) : 3.0f;
            if (tex != nullptr)
                ui::ImageAt(gui, tex, ImVec2(pos.x + in, pos.y + in), ImVec2(cell - 2 * in, cell - 2 * in), ImVec2(0, 0), ImVec2(1, 1),
                    Rgba{1, 1, 1, 1}, s.have ? 1.0f : 0.45f);
            if (!s.name.empty() && !s.have)
                ember::RoundRect(gui, pos, ImVec2(cell, cell), Rgba{0, 0, 0, 0}, Rgba{0.95f, 0.45f, 0.40f, 0.9f}, em ? t.S(t.radius) : 2.0f, 1.5f);
            if (mouse.x >= pos.x && mouse.x < pos.x + cell && mouse.y >= pos.y && mouse.y < pos.y + cell)
            {
                hovered = slot;
                if (s.name.empty())
                    gui->SetTooltip("%s: nothing set\nClick to choose a piece, or drop one here.", kSlotLabel[slot]);
                else
                    gui->SetTooltip("%s\n%s", s.name.c_str(),
                        item == nullptr ? "Not found in the game's item list (check the spelling)."
                        : s.have        ? "In your inventory or wardrobes. Click to choose another piece."
                                        : "Not in your inventory or wardrobes.");
            }
            // Build the set: click a cell to choose what you carry for that slot, or drop an item from the Items
            // window (or a worn piece from the Equipment window) on it. Both write the set's file (AssignSetSlot).
            gui->SetCursorScreenPos(pos);
            gui->PushID(k);
            if (gui->InvisibleButton("##slot", ImVec2(cell, cell)))
                gui->OpenPopup("##setpick");
            host::Item* chosen = nullptr;
            if (invui::AcceptSetDrop(ctx, gui, static_cast<uint32_t>(slot), &chosen))
                pendingSlot_ = PendingSlot{true, view.path, slot, invui::SetName(chosen)};
            if (gui->BeginPopup("##setpick"))
            {
                if (invui::SetPiecePicker(ctx, gui, static_cast<uint32_t>(slot), s.name, &chosen))
                {
                    gui->CloseCurrentPopup();
                    pendingSlot_ = PendingSlot{true, view.path, slot, invui::SetName(chosen)};
                }
                gui->EndPopup();
            }
            gui->PopID();
        }
        hoveredSlot_ = hovered;
        gui->SetCursorScreenPos(ImVec2(start.x, start.y + blockH + 4.0f));
        gui->Dummy(ImVec2(0, 0)); // an item must follow SetCursorScreenPos (ImGui 1.92)
    }

    // The Sets section of the GearSwap settings page: the set list and the selected set's grid, inside
    // the settings window. Only Edit opens a window of its own (RenderEditor).
    void GearSwapModule::RenderSets(Context& ctx, host::Gui* gui)
    {
        // A grid pick from last frame. Applied here, before anything holds a reference into sets_:
        // AssignSetSlot reloads GearSwap and rebuilds the list.
        if (pendingSlot_.on)
        {
            const PendingSlot p = std::move(pendingSlot_);
            pendingSlot_        = PendingSlot{};
            AssignSetSlot(ctx, p.path, p.slot, p.name);
        }
        RefreshSets(ctx, false);
        const Palette& c = *ctx.palette;
        {
            gui->TextDisabled("%zu sets in the loaded file", sets_.size());

            // The page scrolls, so give the two panes a floor: the grid plus its header must fit.
            const float listW = 240.0f;
            const float paneH = std::max(340.0f, gui->GetContentRegionAvail().y);
            // Both panes look like the settings cards (cfgui.cpp): rounded glass with padding inside.
            gui->PushStyleVar(ImGuiStyleVar_ChildRounding, 9.0f);
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
            gui->PushStyleColor(ImGuiCol_ChildBg, ToVec4(ember::Hex(0x1a1f38c8)));
            gui->PushStyleColor(ImGuiCol_Border, ToVec4(ember::Hex(0xe6b47946)));
            constexpr ImGuiChildFlags kPane = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding;
            if (gui->BeginChild("##sets_list", ImVec2(listW, paneH), kPane))
            {
                gui->SetNextItemWidth(-1.0f);
                gui->InputTextWithHint("##new_set", "New set name", newSetName_, sizeof(newSetName_));
                if (cfg::PillButton(gui, "Create", true, 22.0f))
                    CreateSet(ctx, false);
                ui::Tooltip(gui, "Makes a blank set and the character folder if you don't have one yet "
                                 "(config\\farplaneui\\gearswap\\data\\<Name>\\). Then you can edit it.");
                gui->SameLine(0.0f, 6.0f);
                if (cfg::PillButton(gui, "Wearing", false, 22.0f))
                    CreateSet(ctx, true);
                ui::Tooltip(gui, "Same as Create, but the set starts as the pieces you have on. Empty slots stay empty.");
                if (!setsNote_.empty())
                {
                    gui->PushTextWrapPos(0.0f);
                    gui->TextColored(setsNoteError_ ? ImVec4(0.95f, 0.45f, 0.40f, 1.0f) : ImVec4(0.55f, 0.82f, 0.62f, 1.0f), "%s",
                        setsNote_.c_str());
                    gui->PopTextWrapPos();
                }
                gui->SetNextItemWidth(-1.0f);
                gui->InputTextWithHint("##sets_filter", "Filter (e.g. precast)", setFilter_, sizeof(setFilter_));
                const std::string filter = ui::Lower(setFilter_);
                if (sets_.empty())
                    gui->TextDisabled(Running() ? "No sets yet. Type a name above and press Create." : "GearSwap isn't running.");
                for (const auto& v : sets_)
                {
                    if (!filter.empty() && v.lower.find(filter) == std::string::npos)
                        continue;
                    const char* shown = v.path.c_str() + (v.path.rfind("sets.", 0) == 0 ? 5 : 0);
                    if (gui->Selectable(shown, v.path == selectedSet_))
                    {
                        selectedSet_ = v.path;
                        if (deleteArm_ != v.path)
                            deleteArm_.clear();
                    }
                }
            }
            gui->EndChild();
            gui->SameLine();
            if (gui->BeginChild("##sets_detail", ImVec2(0, paneH), kPane))
            {
                const SetView* view = nullptr;
                for (const auto& v : sets_)
                    if (v.path == selectedSet_)
                        view = &v;
                if (view == nullptr)
                    gui->TextDisabled("Pick a set on the left.");
                else
                {
                    // Header row: the set's name, Equip / Edit pills and the missing count, text centred on the 22 px pills.
                    const int missing = view->missing;
                    const float pillH = 22.0f;
                    const ImVec2 hp   = gui->GetCursorScreenPos();
                    const float ty    = hp.y + (pillH - gui->GetTextLineHeight()) * 0.5f;
                    float x           = hp.x;
                    auto textAt = [&](const ImVec4& col, const char* s) {
                        gui->SetCursorScreenPos(ImVec2(x, ty));
                        gui->TextColored(col, "%s", s);
                        x += gui->CalcTextSize(s).x + 10.0f;
                    };
                    textAt(ToVec4(art::amber), view->path.c_str());
                    if (!view->equippable)
                        textAt(ToVec4(ember::Hex(0x9a8f80ff)), "(its name can't be typed for /gs equip)");
                    else
                    {
                        gui->SetCursorScreenPos(ImVec2(x, hp.y));
                        if (cfg::PillButton(gui, "Equip", false, pillH) && Running()) // GearSwap may have stopped since the last refresh
                            runtime_->AddonCommand({"equip", view->path});
                        x = gui->GetItemRectMax().x + 6.0f;
                    }
                    gui->SetCursorScreenPos(ImVec2(x, hp.y));
                    if (cfg::PillButton(gui, "Edit", true, pillH))
                        OpenEditor(ctx, view->path);
                    ui::Tooltip(gui, "Open the Lua that defines this set, to change it here and save it back to your file.");
                    x = gui->GetItemRectMax().x + 6.0f;
                    gui->SetCursorScreenPos(ImVec2(x, hp.y));
                    if (deleteArm_ == view->path)
                    {
                        if (cfg::PillButton(gui, "Confirm delete", true, pillH))
                            DeleteSet(ctx, view->path);
                        ui::Tooltip(gui, "Removes this one set from the Lua that defines it, then reloads your job file. A .bak copy is kept next to the edited file.");
                    }
                    else
                    {
                        if (cfg::PillButton(gui, "Delete", false, pillH))
                            deleteArm_ = view->path;
                        ui::Tooltip(gui, "Click again to confirm. Only this set is removed. The other sets stay.");
                    }
                    x = gui->GetItemRectMax().x + 12.0f;
                    if (missing > 0)
                    {
                        char miss[64]{};
                        ::sprintf_s(miss, "%d not in your inventory / wardrobes", missing);
                        textAt(ImVec4(0.95f, 0.45f, 0.40f, 1.0f), miss);
                    }
                    gui->SetCursorScreenPos(ImVec2(hp.x, hp.y + pillH + 6.0f));
                    gui->Dummy(ImVec2(0, 0));
                    ui::Section(gui, c, "Slots");
                    RenderSetGrid(ctx, gui, *view);
                }
            }
            gui->EndChild();
            gui->PopStyleColor(2);
            gui->PopStyleVar(2);
        }
    }

    void GearSwapModule::Render(Context& ctx, host::Gui* gui)
    {
        if (gui == nullptr)
            return;
        if (editor_.open)
            RenderEditor(ctx, gui);
        if (!Running())
            return;
        // Docked into the strip needs the strip to be on screen (not during cutscenes / zoning).
        if (dockTexts_ && ctx.layout.bandVisible && ctx.layout.ticks.w > 0)
            RenderDocked(ctx, gui);
        else
            RenderFree(ctx, gui);
    }

    // Every visible text object of the file in one panel styled like the strip panels (target bar,
    // resting / auto-attack, XP), centred over the resting panel just above the strip. The panel fits
    // its text, so it widens or narrows with what the job's file shows, and rises with the resting
    // panel when that grows (ctx.ticksTop, set by mod_ticks.cpp, which renders before this module), and
    // with the target bar when it's wider than the resting panel and reaches over a taller target bar.
    void GearSwapModule::RenderDocked(Context& ctx, host::Gui* gui)
    {
        std::vector<std::vector<gearswap::TextLine>> blocks;
        for (const auto& t : runtime_->Texts())
            if (t.visible && !t.text.empty())
                blocks.push_back(gearswap::ParseColoredText(t.text, t.color));
        if (blocks.empty())
            return;

        const Layout& L   = ctx.layout;
        const float scale = L.screenH > 0 ? L.screenH / 1080.0f : 1.0f;
        float top         = std::min(L.targetbar.y, L.points.y);
        if (ctx.ticksTop > 0.0f)
            top = std::min(top, ctx.ticksTop);
        const float w  = boxW_ > 0 ? boxW_ : 300.0f * scale; // last frame's fitted size
        const float h  = boxH_ > 0 ? boxH_ : 28.0f * scale;
        const float cx = L.ticks.x + L.ticks.w * 0.5f;
        // The target bar grows upward when its icons wrap onto more lines: a wide box that reaches over
        // it rises above its drawn top too (mod_targetbar.cpp renders before this module).
        const Rect& tb = ctx.targetBarRect;
        if (tb.valid() && cx - w * 0.5f < tb.x + tb.w && cx + w * 0.5f > tb.x)
            top = std::min(top, tb.y);
        const Rect dock{cx - w * 0.5f, top - 6.0f * scale - h, w, h};

        auto vec4 = [](const gearswap::Argb& c) { return ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f); };
        auto p    = mod::BeginPanel(ctx, gui, "##fpui_gearswap_modes", nullptr, true, dock, Rect{}, true, 0.82f, false,
               ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        if (p.open)
        {
            const ImVec2 pad  = gui->GetStyle().WindowPadding;
            const float lineH = gui->GetTextLineHeightWithSpacing();
            float contentW = 0.0f, contentH = 0.0f;
            for (const auto& lines : blocks)
                for (const auto& line : lines)
                {
                    float lineW = 0.0f;
                    if (line.empty())
                        gui->TextUnformatted(" ");
                    for (size_t s = 0; s < line.size(); ++s)
                    {
                        if (s > 0)
                            gui->SameLine(0.0f, 0.0f);
                        gui->TextColored(vec4(line[s].color), "%s", line[s].text.c_str());
                        lineW += gui->CalcTextSize(line[s].text.c_str()).x;
                    }
                    contentW = std::max(contentW, lineW);
                    contentH += lineH;
                }
            // Fit next frame's panel to this text (the theme's line spacing below the last line is dropped).
            boxW_ = std::ceil(contentW + pad.x * 2.0f);
            boxH_ = std::ceil(contentH - gui->GetStyle().ItemSpacing.y + pad.y * 2.0f);
        }
        mod::EndPanel(p, nullptr, true, ctx);
    }

    // Every visible text object at the file's own position, as on Windower: click-through borderless
    // windows, FarplaneUI's font at the Windower point size, a 1 px shadow for the outline (stroke).
    void GearSwapModule::RenderFree(Context& ctx, host::Gui* gui)
    {
        (void)ctx;
        const std::vector<gearswap::TextObject> texts = runtime_->Texts(); // a copy: drawing can't change them
        constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
                                            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                            ImGuiWindowFlags_NoBringToFrontOnFocus;
        auto vec4 = [](const gearswap::Argb& c) { return ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f); };
        for (const auto& t : texts)
        {
            if (!t.visible || t.text.empty())
                continue;
            const float px = std::max(6.0f, t.size * 4.0f / 3.0f); // points -> pixels at 96 dpi
            const float x  = t.right ? t.x - t.extentW : t.x;
            const float y  = t.bottom ? t.y - t.extentH : t.y;
            gui->SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
            gui->SetNextWindowBgAlpha(t.bgVisible ? t.bg.a / 255.0f : 0.0f);
            gui->PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.bg.r / 255.0f, t.bg.g / 255.0f, t.bg.b / 255.0f, 1.0f));
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(t.padding, t.padding));
            gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
            gui->PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
            gui->PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f)); // the box fits the text
            const std::string id = "##fpgs_" + t.name;
            if (gui->Begin(id.c_str(), nullptr, kFlags))
            {
                gui->PushFont(nullptr, px);
                // Windower outlines text (stroke); ImGui can't, so a stroked object gets a 1 px shadow in
                // the stroke colour, drawn first one pixel down-right of each line.
                const bool shadow = t.strokeWidth > 0.0f && t.stroke.a > 0;
                for (const auto& line : gearswap::ParseColoredText(t.text, t.color))
                {
                    if (line.empty())
                    {
                        gui->TextUnformatted(" ");
                        continue;
                    }
                    const ImVec2 start = gui->GetCursorScreenPos();
                    if (shadow)
                    {
                        gui->SetCursorScreenPos(ImVec2(start.x + 1.0f, start.y + 1.0f));
                        for (size_t s = 0; s < line.size(); ++s)
                        {
                            if (s > 0)
                                gui->SameLine(0.0f, 0.0f);
                            gui->TextColored(vec4(t.stroke), "%s", line[s].text.c_str());
                        }
                        gui->SetCursorScreenPos(start);
                    }
                    for (size_t s = 0; s < line.size(); ++s)
                    {
                        if (s > 0)
                            gui->SameLine(0.0f, 0.0f);
                        gui->TextColored(vec4(line[s].color), "%s", line[s].text.c_str());
                    }
                }
                gui->PopFont();
                const ImVec2 size = gui->GetWindowSize();
                runtime_->SetTextExtent(t.name, size.x, size.y);
            }
            gui->End();
            gui->PopStyleVar(5);
            gui->PopStyleColor();
        }
    }

    auto GearSwapModule::BoundCommand(Context& ctx, const char* command) -> bool
    {
        (void)ctx;
        // "/fpgs <Windower console line>", from a key GearSwap bound: run the line like send_command.
        const char* rest = command != nullptr ? std::strchr(command, ' ') : nullptr;
        if (Running() && rest != nullptr)
            runtime_->Console(rest + 1);
        return true;
    }

    auto GearSwapModule::OutgoingCommand(Context& ctx, const char* command, bool injected) -> bool
    {
        (void)ctx;
        (void)injected; // Windower hands GearSwap addon-sent commands too (Selindrile's auto modes use them)
        if (!Running() || gate_ == nullptr || command == nullptr)
            return false;
        return gate_->Command(command, NowSeconds());
    }

    auto GearSwapModule::OutgoingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data, bool injected, bool blocked) -> bool
    {
        (void)ctx;
        if (!Running() || gate_ == nullptr)
            return false;
        // The game's own action for a subtarget command: replayed through GearSwap (command_gate.hpp).
        const bool replay = !blocked && gate_->Packet(id, data, size, injected, NowSeconds());
        backend_->NoteSubtarget(gate_->LastSubtarget());
        if (replay)
            return true;
        return runtime_->OutgoingChunk(id, data, size, injected, blocked);
    }

    auto GearSwapModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        // /gs ... from the host.
        if (!args.empty() && args[0] == "/gs")
        {
            if (!enabled_)
            {
                ctx.Print("FarplaneUI GearSwap is off. Turn it on with /fpui gearswap on.");
                return true;
            }
            if (!EnsureStarted(ctx, false))
            {
                if (failed_)
                    ctx.Print("FarplaneUI GearSwap failed to load (logs\\farplaneui_gearswap.log). /fpui gearswap reload tries again.");
                return true;
            }
            runtime_->AddonCommand(std::vector<std::string>(args.begin() + 1, args.end()));
            return true;
        }

        const std::string sub = args.empty() ? "status" : ui::Lower(args[0]);
        if (sub == "on" || sub == "off")
        {
            enabled_ = sub == "on";
            failed_  = false;
            ctx.MarkDirty();
            if (enabled_)
                EnsureStarted(ctx, true);
            else
            {
                Shutdown();
                ctx.Print("FarplaneUI GearSwap: off.");
            }
            return true;
        }
        if (sub == "sets") // opens the settings window at GearSwap > Sets
        {
            ctx.openSettingsFor     = this;
            ctx.openSettingsSection = kSetsSection;
            RefreshSets(ctx, true);
            return true;
        }
        if (sub == "reload")
        {
            Shutdown();
            failed_ = false;
            if (enabled_ && EnsureStarted(ctx, false))
                ctx.Print("FarplaneUI GearSwap: reloaded.");
            return true;
        }
        if (sub == "status")
        {
            if (!enabled_)
                ctx.Print("FarplaneUI GearSwap: off (/fpui gearswap on).");
            else if (runtime_ == nullptr || !runtime_->Running())
                ctx.Print(failed_ ? "FarplaneUI GearSwap: failed to load (logs\\farplaneui_gearswap.log)." : "FarplaneUI GearSwap: waiting for login.");
            else
            {
                const auto& st = runtime_->GetStats();
                char b[160]{};
                ::sprintf_s(b, "FarplaneUI GearSwap: running | %u events, %u errors, %u Windower calls not provided yet (see the log).",
                    st.events, st.errors, st.missing);
                ctx.Print(b);
            }
            return true;
        }
        return false;
    }

    void GearSwapModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        if (ctx.settingsSection == kSetsSection) // Sets: the browser lives on the settings page; only Edit opens a window
        {
            RenderSets(ctx, gui);
            return;
        }
        const Palette& c = *ctx.palette;
        ui::Section(gui, c, "GearSwap");
        bool on = enabled_;
        if (gui->Checkbox("Run GearSwap", &on))
        {
            std::vector<std::string> a{on ? "on" : "off"};
            Command(ctx, a);
        }
        ui::Tooltip(gui, "Runs Windower's GearSwap on Ashita. Use /gs as on Windower (/gs load, /gs equip sets.idle, /gs c ...).");
        if (runtime_ != nullptr && runtime_->Running())
        {
            const auto& st = runtime_->GetStats();
            gui->Text("Running: %u events, %u errors.", st.events, st.errors);
            const auto gear = runtime_->ReadGearStatus();
            gui->TextWrapped("File: %s", gear.file.empty() ? "No file loaded" : gear.file.c_str());
            std::string setLine = "No set equipped yet";
            if (gear.equipped)
                setLine = gear.set.empty() ? "Not a named set" : gear.set;
            gui->TextWrapped("Set: %s", setLine.c_str());
            ui::Section(gui, c, "Modes");
            if (gear.modes.empty())
                gui->TextDisabled("This file has no modes.");
            else
            {
                for (const auto& m : gear.modes)
                    gui->TextWrapped("%s: %s", m.label.c_str(), m.value.c_str());
            }
        }
        else if (enabled_)
            gui->TextUnformatted(failed_ ? "Failed to load: see logs\\farplaneui_gearswap.log." : "Starts when your character is in game.");
        gui->TextUnformatted("Your files: config\\farplaneui\\gearswap\\data\\<Name>\\<Name>_<JOB>.lua");
        gui->TextUnformatted("Mote-style libraries: config\\farplaneui\\gearswap\\libs\\");
        gui->TextDisabled("Under Sets you can create a set, copy what you're wearing, and delete a set.");
        bool dock = dockTexts_;
        if (gui->Checkbox("Mode display above the bars", &dock))
        {
            dockTexts_ = dock;
            ctx.MarkDirty();
        }
        ui::Tooltip(gui, "Text your GearSwap file shows on screen (e.g. Selindrile's modes) goes in one box above the target / resting / XP "
                         "bars, sized to the text. Off: where the file places it, as on Windower.");
    }
} // namespace farplaneui
