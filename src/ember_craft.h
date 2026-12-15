// src/ember_craft.h
// Craft Guide pop-out for FarplaneUI (Ember Glass) + the optional "Craft All" auto-crafter.
//
//   ember_craft_data.*    generated tables (recipes, shops, ranks, fish)          <- tools/gen_craft_data.py
//   ember_craft_engine.*  Randy's cheapest-path engine, ported from Lua           <- tools/parity/run_parity.py proves it
//   ember_craft.h/.cpp    THIS: inventory counting, "can make N", packet builder, the Craft All state machine,
//                         commands, config.  No ImGui, no Ashita: everything the game provides comes in through `Env`,
//                         so it is unit-tested headlessly (tools/test/craft_sim_test.cpp).
//   ember_craft_ui.cpp    the panel (draw list + style helpers only). Registers with rail::Manager as "craft".
//   ember_craft_ashita.cpp  Env wired to the real Ashita v4 SDK (IInventory, IPlayer, IPacketManager).
//
// THIS PLUGIN DOES NOT CRAFT. FarplaneUI does not define EMBER_CRAFT_ALLOW_SEND (the header default
// is 0), so Env::send never calls AddOutgoingPacket. Recipes, can-make, the cheapest path, rank
// tests, and fishing stay. The player crafts in the game's own menu. A saved allow_send value
// cannot turn sending on. tools/test_craft still defines the flag so the state machine can be tested.
//
// Everything marked VERIFY needs checking on the live client / against the Ashita SDK before it is trusted.
#pragma once

#include "ember_craft_data.h"
#include "ember_craft_engine.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#ifndef EMBER_CRAFT_ALLOW_SEND
#define EMBER_CRAFT_ALLOW_SEND 0
#endif

namespace farplaneui::ember::craft {

using data::Recipe;

// Optional notice when Craft All finishes a normal run. The usability pack sets this. Null does nothing.
using CraftDoneFn = void (*)(int made);
void SetCraftDoneFn(CraftDoneFn fn);

// ============================================================================ inventory
constexpr int      kInvUsable    = 80;        // VERIFY: IInventory::GetContainerCountMax(0) is 81 (slot 0 = gil) or 80
constexpr uint16_t kCrystalFirst = 4096;      // Fire..Dark = 4096..4103  (data::Recipe::crystal)
constexpr int      kMaxUnits     = 8;         // the client flattens every ingredient unit into 8 slots (XiPackets 0x0096)

struct Slot { uint16_t id = 0; uint8_t index = 0; uint32_t count = 0; };    // index = item_t::Index = TableNo in the packet
struct ItemInfo { uint16_t stack = 1; bool rare = false; bool ex = false; };// from IResourceManager::GetItemById (IItem::StackSize, Flags 0x8000 rare / 0x4000 ex  VERIFY)

struct Inventory {                               // snapshot of container 0 (the bag a synth reads from)
    std::vector<Slot> slots;                     // occupied slots only
    int capacity = kInvUsable;
    int  Used() const { return (int)slots.size(); }
    int  Free() const { return capacity - Used(); }
    int  Have(uint16_t id) const;
};
using ItemLookup = std::function<ItemInfo(uint16_t)>;

// ============================================================================ "Can make: N"
enum class Limit { None, Crystal, Ingredient, Space, Rare, KeyItem, SkillTooLow, Nothing };
struct Need { uint16_t id = 0; int per = 0, have = 0, canMake = 0; bool crystal = false; };
struct MakeInfo {
    int   n = 0;                  // how many synths you can run right now
    Limit limit = Limit::Nothing; // what stops the (n+1)th
    uint16_t limitItem = 0;       // Crystal / Ingredient: which item
    int   byIngredients = 0;      // min over (have / need) including the crystal
    int   bySpace = 0;            // how many result stacks fit, simulated slot by slot (ingredients free slots as they run out)
    int   freeSlots = 0;
    std::vector<Need> needs;      // crystal first, then ingredients
};
// Max crafts = min over ingredients of floor(have / need), crystal included, then capped by free slots for the results.
// `reserve` free slots are kept back (an HQ result may not stack with the NQ one). NQ result assumed for the simulation.
MakeInfo ComputeMake(const Recipe& r, const Inventory& inv, const ItemLookup& info, int reserve);

// ============================================================================ packets (VERIFY every offset against XiPackets / the SDK)
constexpr uint16_t kPktSynthOut   = 0x0096;   // C->S GP_CLI_COMMAND_COMBINE_ASK, 0x24 bytes on the wire (XiPackets lists 0x22 unpadded)
constexpr uint16_t kPktSynthAnim  = 0x0030;   // S->C GP_SERV_COMMAND_EFFECT  (entity craft animation; Type = quality hint)
constexpr uint16_t kPktSynthDone  = 0x006F;   // S->C GP_SERV_COMMAND_COMBINE_ANS (result of YOUR synth)
constexpr uint16_t kPktZoneIn     = 0x000A;   // S->C GP_SERV_COMMAND_LOGIN
constexpr uint16_t kPktZoneOut    = 0x000B;   // S->C GP_SERV_COMMAND_LOGOUT (zone change / logout)

struct SynthPacket { std::array<uint8_t, 0x24> bytes{}; int units = 0; };
// Layout (Windower packets/fields.lua outgoing[0x096], the best public reference; VERIFY on the live client):
//   00 id|size   02 sync   04 u8 unknown (client puts a crystal code here; we send 0)   05 u8 unknown
//   06 u16 crystal item id   08 u8 crystal inventory index   09 u8 ingredient count
//   0A u16[8] ingredient item ids (one entry per UNIT: 3 x Ash Log = 3 entries)   1A u8[8] inventory index of each unit   22 u16 pad
// Chooses stacks smallest-first (so stacks empty and free slots), orders units by item id descending (the DB order the server matches on; VERIFY).
// sync (bytes 2..3) is left 0 for Ashita to fill (VERIFY that AddOutgoingPacket does it, as the debuff / blusets addons assume).
bool BuildSynthPacket(const Recipe& r, const Inventory& inv, SynthPacket* out, std::string* why);

constexpr uint16_t kPktEndSynth = 0x0059;     // C->S, 0x10 bytes, all zero (Windower fields.lua outgoing[0x059])
void BuildEndSynth(std::array<uint8_t, 0x10>* out);

struct SynthResult {                      // 0x006F
    uint8_t result = 0; int8_t grade = -1; uint8_t count = 0; uint16_t item = 0;
    uint16_t broken[8] = {}; int8_t upKind[4] = {}; int8_t upLevel[4] = {};
};
bool ParseSynthDone(const uint8_t* d, size_t n, SynthResult* out);
struct SynthAnim { uint16_t actIndex = 0; int8_t type = 0; };                // 0x0030: Type 0 NQ, 1 break, 2/3/4 HQ1/2/3 (Ashita's craftmon addon)
bool ParseSynthAnim(const uint8_t* d, size_t n, SynthAnim* out);

// ============================================================================ Craft All
enum class Phase { Idle, Ready, Sent, Animating, Cooldown, Done, Aborted };
enum class Abort {
    None, User, Zone, Combat, HpDrop, PlayerBusy, InvFull, NoCrystal, NoIngredient, RareOwned, SkillCapped, TargetReached,
    ServerRefused, SkillTooLow, Interrupted, NoResponse, Timeout, Disabled, SendFailed, LoggedOut, Finished /* ran out of stuff, normal end */
};
const char* AbortText(Abort a);          // "You zoned"
const char* AbortHint(Abort a);          // one line telling Randy what to do next
inline bool Recoverable(Abort a) { return a == Abort::User || a == Abort::Zone || a == Abort::Combat || a == Abort::HpDrop || a == Abort::PlayerBusy ||
                                          a == Abort::InvFull || a == Abort::NoCrystal || a == Abort::NoIngredient || a == Abort::NoResponse || a == Abort::Timeout; }

struct Tally {
    int synths = 0;          // finished synths (a result packet arrived)
    int nq = 0, hq[3] = {0, 0, 0}, lost = 0;     // lost = failed synth ("Synthesis failed", crystal gone, 50% of the rest)
    int items = 0;           // items created (sum of Count)
    int skillTenths = 0;     // total skill gained, in tenths
    int crystals = 0;        // crystals used (every synth uses one)
    double seconds = 0;      // wall time since Start
};

struct Options {
    bool   allowSend    = false;      // [ember_dock.craft] allow_send  - MASTER SWITCH, off by default (see top of file)
    bool   confirmAll   = true;       // Craft All needs a second click inside 3 s (UI only)
    double cooldown     = 15.5;       // seconds between SEND times. LandSandBoat rejects a synth < 15 s after the last (0x096 handler); +0.5 margin. VERIFY on Phoenix
    double jitterMin    = 0.4, jitterMax = 2.2;   // extra random wait before each send, seconds. 0/0 = none
    bool   stopAtCap    = true;       // stop when the craft is capped for its rank (no skill-ups left)
    int    stopAtLevel  = 0;          // stop when the recipe's craft reaches this level (0 = off); the panel feeds the Target level slider here
    bool   stopAtNoGain = false;      // stop when the recipe can no longer skill you up (recipe level <= your level; era rules)
    int    reserveSlots = 1;          // keep this many inventory slots free
    bool   abortOnHpDrop = true;      // any HP loss while crafting = something is hitting you
    double ackTimeout   = 6.0;        // after sending: no 0x0030 and no 0x006F within this many seconds = no response
    double doneTimeout  = 50.0;       // after 0x0030: no 0x006F within this many seconds = timeout
    int    maxRetries   = 2;          // re-sends after a "no response" before giving up
    bool   sendEndSynth = true;       // the stock client sends 0x0059 after every result (Windower: "End Synth"); we mirror it. VERIFY it is needed / harmless
};

struct PlayerState {
    bool   valid = false, zoning = false;
    uint16_t index = 0;               // your entity TargetIndex (0x0030 carries it; craftmon.lua compares it)
    int    status = 0;                // entity status: 0 idle, 1 engaged, 2/3 dead, 4 event, 33 resting ... (VERIFY the Ashita enum)
    int    hpp = 100;                 // 0..100
    int    skill[data::kCraftCount] = {};  int rank[data::kCraftCount] = {};  bool capped[data::kCraftCount] = {};   // IPlayer::GetCraftSkill(i): Skill / Rank / Capped (VERIFY)
};

struct Env {                          // everything that touches the game
    std::function<double()>                       now;        // monotonic seconds
    std::function<Inventory()>                    inventory;
    ItemLookup                                    item;
    std::function<PlayerState()>                  player;
    std::function<bool(const uint8_t*, size_t)>   send;       // AddOutgoingPacket(0x096, ...). Never called unless EMBER_CRAFT_ALLOW_SEND && Options::allowSend
    std::function<double()>                       rand01;     // [0,1)
    std::function<void(const std::string&)>       say;        // chat line ("Craft All: ...")
    std::function<const Recipe*()>                suggestNext;// the next recipe on Randy's cheapest path (for /fpui craft next); may be empty
};

struct Job { const Recipe* recipe = nullptr; int count = 0; /* 0 = everything you can make */ };

class Crafter {
public:
    explicit Crafter(Env env) : env_(std::move(env)) {}
    Options opt;

    // ---- control ---------------------------------------------------------
    bool Start(const Recipe& r, int count, std::string* why);   // count 0 = all you can make; the run ends when stuff runs out
    bool Craft1(const Recipe& r, std::string* why) { return Start(r, 1, why); }
    void Enqueue(const Recipe& r, int count) { queue_.push_back({ &r, count }); }
    bool Next(std::string* why);                                // finish the synth in flight, then continue with the next queued / suggested recipe
    void Stop(Abort why = Abort::User);                         // hard stop: nothing more is sent. A synth already in flight still finishes on the server
    void StopAfterCurrent() { stopAfter_ = true; }
    bool Resume(std::string* why);                              // after a recoverable Abort: same recipe, remaining count
    void Dismiss();                                             // clear Done / Aborted back to Idle

    // ---- pump ------------------------------------------------------------
    void Update();                                              // every frame
    void OnPacketIn(uint16_t id, const uint8_t* data, size_t size);
    void NoteSuggest(std::function<const Recipe*()> fn);       // path "next", copied in from the panel each frame
    void Rebind(Env e);                                        // keeps suggestNext when the new env leaves it empty

    // ---- state for the UI ------------------------------------------------
    Phase  phase() const { return phase_; }
    bool   Running() const { return phase_ == Phase::Ready || phase_ == Phase::Sent || phase_ == Phase::Animating || phase_ == Phase::Cooldown; }
    bool   Finished() const { return phase_ == Phase::Done || phase_ == Phase::Aborted; }
    Abort  abort() const { return abort_; }
    const Recipe* recipe() const { return job_.recipe; }
    int    done() const { return tally_.synths; }
    int    total() const { return total_; }                     // can grow when failed synths give materials back, shrink when space runs out
    const Tally& tally() const { return tally_; }
    int    skillStartTenths() const { return skillStart_; }
    double secondsToNext() const;                               // until the next synth is sent (0 while one is in flight)
    double etaSeconds() const;                                  // remaining synths x (cooldown + mean jitter)
    bool   stopAfterPending() const { return stopAfter_; }
    bool   queued() const { return !queue_.empty(); }
    const char* StatusLine(char* buf, size_t n) const;          // "Synthesizing", "Next synth in 4 s", ...
    int    qualityHint() const { return animType_; }            // last 0x0030 Type, -1 none

private:
    Env env_; Phase phase_ = Phase::Idle; Abort abort_ = Abort::None;
    Job job_; std::deque<Job> queue_; Tally tally_; int total_ = 0;
    double startedAt_ = 0, sentAt_ = 0, nextSendAt_ = 0, lastSend_ = -1e9;
    double busySince_ = 0; int retries_ = 0, animType_ = -1, hppBase_ = 100, skillStart_ = 0; bool stopAfter_ = false, nextRequested_ = false, fixedCount_ = false;

    void Finish(Abort why);
    void ScheduleNext(double fromNow);
    bool Preflight(MakeInfo* mk, Inventory* inv);
    void SendNow(const Inventory& inv);
    void OnDone(const SynthResult& r);
    void Say(const std::string& s) { if (env_.say) env_.say(s); }
};

// ============================================================================ recipe lookup (commands + the panel search box)
// "ash lumber", "#18" (recipe id), "wood:ash" (craft prefix). Best first. Ranking: exact name, prefix, substring; ties by what you can make / level.
std::vector<const Recipe*> FindRecipes(const std::string& query, int craftHint, const Inventory* inv, int maxResults = 20);
const Recipe* RecipeById(uint32_t id);
const char* CraftAlias(int craft);                                                  // "wood", "smith", ...
int  CraftFromAlias(const std::string& s);                                          // -1 if none
std::string ItemName(uint16_t id);                                                  // resource name or "Item 1234" (the plugin installs a resolver)
void SetItemNameResolver(std::function<std::string(uint16_t)> fn);

// ============================================================================ Ashita adapter (ember_craft_ashita.cpp, built with EMBER_CRAFT_ASHITA)
// In the plugin TU (which already includes Ashita.h):   Env MakeAshitaEnv(IAshitaCore* core, std::function<void(const std::string&)> say);
// It is defined in ember_craft_ashita.cpp; this header stays SDK-free so the headless tests build anywhere.

// ============================================================================ controller (what the plugin holds)
struct Config;
class Controller {
    std::unique_ptr<Config> own_;                    // declared first: `cfg` binds to it
public:
    explicit Controller(Env e);
    ~Controller();
    Env         env;
    Config&     cfg;                                 // owned
    Crafter     crafter;
    const Recipe* selected = nullptr;                // the recipe open in the panel; "/fpui craft all ." uses it
    std::function<void(bool)> setPanelOpen;          // rail::Manager::Open/Close("craft")
    void Sync();
    void Rebind(Env e);                              // copies e into env and the crafter; loaded cfg stays
    void Update();                                   // syncs cfg.opt -> crafter.opt, forwards suggestNext, pumps. Call every frame
};

// ============================================================================ config + commands
struct Config {                                                                    // [ember_dock.craft]
    Options opt;                                                                   // allow_send, confirm, cooldown, jitter_min/max, stop_at_cap, stop_at_level, reserve, abort_hp
    engine::Config plan;                                                           // crystal prices, fame, price mode, regional, sell results, key items, modern
    int    targetLevel[data::kCraftCount] = {};                                    // 0 = 100
    int    tenths[data::kCraftCount];                                              // remembered skill decimals, -1 unknown (their addon's `tenths`)
    bool   ranksDone[data::kCraftCount][10] = {};
    bool   keyBind = true;                                                         // print the /bind suggestions on load
    int    lastTab = 0; bool open = false;                                         // rail owns "open"; this is only a mirror for first run
    Config() { for (int& t : tenths) t = -1; }
};
void LoadConfig(Config& c, const std::function<const char*(const char* key)>& get);                 // VERIFY: the plugin INI reader
void SaveConfig(const Config& c, const std::function<void(const char* key, const std::string& value)>& set);
uint64_t ConfigStamp(const Config& c); // saved fields except tab and open; same value means Save would write the same keys

// `args` is everything after "/fpui craft ".  Returns the lines to print.
//   all [recipe|.] [count]   Craft All (no recipe / "." = the one selected in the panel)
//   one [recipe|.]           Craft 1
//   stop                     hard stop        stop after   stop after the current synth
//   next                     finish this synth, then the next queued recipe, else the next on your cheapest path
//   resume | dismiss | status | queue <recipe> [count] | allow on|off | open
std::vector<std::string> Command(Controller& c, const std::string& args);

// ---- Settings > Crystal prices -------------------------------------------------------------------------
constexpr int kCrystalPriceMax = 100000;
// +/- step for a crystal price: 1, Shift 5, Ctrl 10 (Ctrl wins when both are held).
inline int PriceStep(bool shift, bool ctrl) { return ctrl ? 10 : (shift ? 5 : 1); }
// Typed text -> price: digits only, clamped to 0..kCrystalPriceMax. False when the text has no digits,
// so an emptied field keeps the old price until something is typed.
inline bool ParsePrice(const char* s, int* out) {
    long long v = 0; bool any = false;
    for (; s != nullptr && *s != '\0'; ++s)
        if (*s >= '0' && *s <= '9') { any = true; if (v <= kCrystalPriceMax) v = v * 10 + (*s - '0'); }
    if (!any || out == nullptr) return false;
    *out = static_cast<int>(v > kCrystalPriceMax ? kCrystalPriceMax : v);
    return true;
}

} // namespace
