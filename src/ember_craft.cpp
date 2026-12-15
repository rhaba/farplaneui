// src/ember_craft.cpp - see ember_craft.h. No ImGui, no Ashita. Unit-tested by tools/test/craft_sim_test.cpp.
#include "ember_craft.h"

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace farplaneui::ember::craft {
using namespace data;

// ============================================================================ small helpers
static std::string Lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }
static std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
static std::vector<std::string> Split(const std::string& s) {
    std::vector<std::string> v; size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
        size_t j = i; while (j < s.size() && !std::isspace((unsigned char)s[j])) ++j;
        if (j > i) v.push_back(s.substr(i, j - i));
        i = j;
    }
    return v;
}
static std::string Fmt(const char* f, ...) {
    char b[512]; va_list ap; va_start(ap, f); std::vsnprintf(b, sizeof b, f, ap); va_end(ap); return b;
}

static std::function<std::string(uint16_t)> g_nameFn;
void SetItemNameResolver(std::function<std::string(uint16_t)> fn) { g_nameFn = std::move(fn); }
std::string ItemName(uint16_t id) { if (g_nameFn) { std::string s = g_nameFn(id); if (!s.empty()) return s; } return Fmt("Item %u", id); }

int Inventory::Have(uint16_t id) const { int n = 0; for (const Slot& s : slots) if (s.id == id) n += (int)s.count; return n; }

// ============================================================================ Can make N
namespace {
struct Stack { uint8_t index; int count; };
// stacks of one item, smallest first (this is also the order BuildSynthPacket takes units in, so the simulation matches what is sent)
std::vector<Stack> StacksOf(const Inventory& inv, uint16_t id) {
    std::vector<Stack> v;
    for (const Slot& s : inv.slots) if (s.id == id && s.count > 0) v.push_back({ s.index, (int)s.count });
    std::sort(v.begin(), v.end(), [](const Stack& a, const Stack& b) { return a.count != b.count ? a.count < b.count : a.index < b.index; });
    return v;
}
struct Want { uint16_t id; int per; bool crystal; };
std::vector<Want> Wants(const Recipe& r) {
    std::vector<Want> w; w.push_back({ r.crystal, 1, true });
    for (int i = 0; i < r.nIng; ++i) {
        bool merged = false;
        for (Want& x : w) if (!x.crystal && x.id == r.ing[i].id) { x.per += r.ing[i].n; merged = true; }
        if (!merged) w.push_back({ r.ing[i].id, (int)r.ing[i].n, false });
    }
    return w;
}
}

MakeInfo ComputeMake(const Recipe& r, const Inventory& inv, const ItemLookup& info, int reserve) {
    MakeInfo m; m.freeSlots = inv.Free();
    const std::vector<Want> wants = Wants(r);
    int byIng = INT_MAX; uint16_t limItem = 0; bool limCrystal = false;
    for (const Want& w : wants) {
        Need n; n.id = w.id; n.per = w.per; n.have = inv.Have(w.id); n.crystal = w.crystal; n.canMake = w.per > 0 ? n.have / w.per : 0;
        m.needs.push_back(n);
        if (n.canMake < byIng) { byIng = n.canMake; limItem = n.id; limCrystal = n.crystal; }
    }
    if (byIng == INT_MAX) byIng = 0;
    m.byIngredients = byIng;

    // --- space: walk the synths one by one. Each one eats its stacks (an emptied stack frees a slot) and adds `qty` of the result.
    std::map<uint16_t, std::vector<int>> stacks;                    // per ingredient id (and the crystal), smallest first
    for (const Want& w : wants) { std::vector<int> c; for (const Stack& s : StacksOf(inv, w.id)) c.push_back(s.count); stacks[w.id] = c; }
    const ItemInfo ri = info ? info(r.result) : ItemInfo{};
    const int stackSize = std::max<int>(1, ri.stack);
    std::vector<int> have;                                           // stacks of the result already in the bag: room left in each
    for (const Slot& s : inv.slots) if (s.id == r.result && (int)s.count < stackSize) have.push_back(stackSize - (int)s.count);
    int free = inv.Free();
    int rareHave = ri.rare ? inv.Have(r.result) : 0;
    int bySpace = 0;
    const int cap = byIng;
    for (int k = 0; k < cap; ++k) {
        int f = free;
        for (const Want& w : wants) {                                // consume
            int need = w.per; std::vector<int>& st = stacks[w.id];
            while (need > 0 && !st.empty()) {
                const int take = std::min(need, st.front()); st.front() -= take; need -= take;
                if (st.front() == 0) { st.erase(st.begin()); ++f; }
            }
        }
        int qty = r.qty;                                             // produce
        for (int& room : have) { const int put = std::min(room, qty); room -= put; qty -= put; }
        while (qty > 0) { --f; have.push_back(stackSize - std::min(qty, stackSize)); qty -= std::min(qty, stackSize); }
        if (f < reserve) break;
        free = f; ++bySpace;
    }
    m.bySpace = bySpace;

    m.n = std::min(byIng, bySpace);
    if (m.n == 0) {
        m.limit = byIng == 0 ? (limCrystal ? Limit::Crystal : Limit::Ingredient) : Limit::Space;
        m.limitItem = byIng == 0 ? limItem : 0;
    } else if (bySpace < byIng) m.limit = Limit::Space;
    else { m.limit = limCrystal ? Limit::Crystal : Limit::Ingredient; m.limitItem = limItem; }
    if (ri.rare && r.result) {                                       // the server cancels a synth when you already own a Rare result
        if (rareHave > 0) { m.n = 0; m.limit = Limit::Rare; m.limitItem = r.result; }
        else if (m.n > 1) { m.n = 1; m.limit = Limit::Rare; m.limitItem = r.result; }
    }
    if (m.n > 0 && byIng == m.n && bySpace > m.n) { /* ingredient-limited, fine */ }
    return m;
}

// ============================================================================ packets
bool BuildSynthPacket(const Recipe& r, const Inventory& inv, SynthPacket* out, std::string* why) {
    auto fail = [&](const std::string& s) { if (why) *why = s; return false; };
    SynthPacket p; uint8_t* b = p.bytes.data();
    std::vector<Stack> crys = StacksOf(inv, r.crystal);
    if (crys.empty()) return fail("no " + ItemName(r.crystal));
    struct Unit { uint16_t id; uint8_t idx; };
    std::vector<Unit> units;
    for (const Want& w : Wants(r)) {
        if (w.crystal) continue;
        std::vector<Stack> st = StacksOf(inv, w.id);
        int need = w.per;
        for (Stack& s : st) while (need > 0 && s.count > 0) { units.push_back({ w.id, s.index }); --s.count; --need; }
        if (need > 0) return fail("missing " + std::to_string(need) + " x " + ItemName(w.id));
    }
    if ((int)units.size() > kMaxUnits) return fail("more than 8 ingredient units");
    std::stable_sort(units.begin(), units.end(), [](const Unit& a, const Unit& c) { return a.id > c.id; });   // VERIFY ordering
    const uint16_t hdr = (uint16_t)(kPktSynthOut | ((0x24 / 4) << 9));
    b[0] = (uint8_t)(hdr & 0xFF); b[1] = (uint8_t)(hdr >> 8);                  // b[2..3] sync: Ashita fills (VERIFY)
    b[4] = 0; b[5] = 0;                                                         // unknown1/2 (Windower: "crystal id?") VERIFY
    b[6] = (uint8_t)(r.crystal & 0xFF); b[7] = (uint8_t)(r.crystal >> 8);
    b[8] = crys.front().index; b[9] = (uint8_t)units.size();
    for (size_t i = 0; i < units.size(); ++i) {
        b[0x0A + i * 2] = (uint8_t)(units[i].id & 0xFF); b[0x0B + i * 2] = (uint8_t)(units[i].id >> 8);
        b[0x1A + i] = units[i].idx;
    }
    p.units = (int)units.size();
    if (out) *out = p;
    return true;
}
void BuildEndSynth(std::array<uint8_t, 0x10>* out) {
    out->fill(0); const uint16_t hdr = (uint16_t)(kPktEndSynth | ((0x10 / 4) << 9));
    (*out)[0] = (uint8_t)(hdr & 0xFF); (*out)[1] = (uint8_t)(hdr >> 8);
}
static uint16_t U16(const uint8_t* d, size_t o) { return (uint16_t)(d[o] | (d[o + 1] << 8)); }
bool ParseSynthDone(const uint8_t* d, size_t n, SynthResult* o) {            // 0x006F  (Windower fields.lua incoming[0x06F]; craftmon.lua)
    if (!d || n < 0x20) return false;
    o->result = d[4]; o->grade = (int8_t)d[5]; o->count = d[6]; o->item = U16(d, 8);
    for (int i = 0; i < 8; ++i) o->broken[i] = U16(d, 0x0A + i * 2);
    for (int i = 0; i < 4; ++i) { o->upKind[i] = (int8_t)d[0x1A + i]; o->upLevel[i] = (int8_t)d[0x1E + i]; }   // VERIFY: tenths of a level
    return true;
}
bool ParseSynthAnim(const uint8_t* d, size_t n, SynthAnim* o) {              // 0x0030, craftmon.lua offsets 0x08 / 0x0C
    if (!d || n < 0x0D) return false;
    o->actIndex = U16(d, 8); o->type = (int8_t)d[0x0C]; return true;
}

// ============================================================================ texts
const char* AbortText(Abort a) {
    switch (a) {
        case Abort::None: return ""; case Abort::User: return "You stopped it";
        case Abort::Zone: return "You zoned"; case Abort::Combat: return "You are in combat"; case Abort::HpDrop: return "Something is hitting you";
        case Abort::PlayerBusy: return "You were not idle"; case Abort::InvFull: return "Inventory is full";
        case Abort::NoCrystal: return "Out of crystals"; case Abort::NoIngredient: return "Out of an ingredient";
        case Abort::RareOwned: return "You already own the Rare result"; case Abort::SkillCapped: return "Skill cap reached";
        case Abort::TargetReached: return "Target level reached"; case Abort::ServerRefused: return "The server cancelled the synth";
        case Abort::SkillTooLow: return "Recipe is too hard for your skill"; case Abort::Interrupted: return "Synthesis was interrupted";
        case Abort::NoResponse: return "No answer from the server"; case Abort::Timeout: return "Result never arrived";
        case Abort::Disabled: return "Craft Guide does not craft for you"; case Abort::SendFailed: return "Could not send the packet";
        case Abort::LoggedOut: return "Logged out"; case Abort::Finished: return "All done";
    }
    return "";
}
const char* AbortHint(Abort a) {
    switch (a) {
        case Abort::User: return "Resume picks up where you left off.";
        case Abort::Zone: return "Zone changes cancel a run. Stand at your crafting spot and press Resume.";
        case Abort::Combat: return "Deal with it, then Resume.";
        case Abort::HpDrop: return "Your HP dropped while crafting. Check what is attacking you, then Resume.";
        case Abort::PlayerBusy: return "Finish what you are doing (menu, event, resting) and Resume.";
        case Abort::InvFull: return "Free some inventory slots (or lower Keep free slots), then Resume.";
        case Abort::NoCrystal: return "Buy or fetch crystals, then Resume.";
        case Abort::NoIngredient: return "Restock the missing ingredient, then Resume.";
        case Abort::RareOwned: return "Drop, sell or use the Rare item first.";
        case Abort::ServerRefused: return "The server refused the packet: check the log line and report it. Nothing was used.";
        case Abort::SkillTooLow: return "Pick a recipe within 15 levels of your skill.";
        case Abort::Interrupted: return "The crystal and ingredients are gone. Resume starts a fresh synth.";
        case Abort::NoResponse: case Abort::Timeout: return "Check your connection and the synth window, then Resume.";
        case Abort::Disabled: return "Make it in the game's own menu.";
        case Abort::SendFailed: return "The game refused the packet. Nothing was sent.";
        default: return "";
    }
}

// ============================================================================ Crafter
static const double kSynthAnimSeconds = 12.0;       // rough: animation length used by the ETA only

static double Jitter(const Env& e, const Options& o) {
    const double hi = std::max(o.jitterMin, o.jitterMax), lo = std::min(o.jitterMin, o.jitterMax);
    if (hi <= 0) return 0;
    return lo + (hi - lo) * (e.rand01 ? e.rand01() : 0.5);
}

bool Crafter::Preflight(MakeInfo* mk, Inventory* invOut) {
#if !EMBER_CRAFT_ALLOW_SEND
    (void)mk;
    (void)invOut;
    Finish(Abort::Disabled);
    return false;
#else
    if (!opt.allowSend) { Finish(Abort::Disabled); return false; }
    const Recipe& r = *job_.recipe;
    const PlayerState ps = env_.player ? env_.player() : PlayerState{};
    if (!ps.valid || ps.zoning) { Finish(Abort::Zone); return false; }
    if (ps.status == 1) { Finish(Abort::Combat); return false; }
    const Inventory inv = env_.inventory();
    const MakeInfo m = ComputeMake(r, inv, env_.item, opt.reserveSlots);
    if (mk) *mk = m;
    if (invOut) *invOut = inv;
    if (m.n > 0) return true;
    switch (m.limit) {
        case Limit::Crystal:    Finish(Abort::NoCrystal); break;
        case Limit::Ingredient: Finish(Abort::NoIngredient); break;
        case Limit::Space:      Finish(Abort::InvFull); break;
        case Limit::Rare:       Finish(Abort::RareOwned); break;
        default:                Finish(Abort::NoIngredient); break;
    }
    return false;
#endif
}

bool Crafter::Start(const Recipe& r, int count, std::string* why) {
    auto fail = [&](const char* s) { if (why) *why = s; return false; };
    if (Running()) return fail("Craft All is already running. /fpui craft stop first.");
#if !EMBER_CRAFT_ALLOW_SEND
    (void)r;
    (void)count;
    return fail("Craft Guide does not craft for you. Make it in the game's own menu.");
#else
    if (!opt.allowSend) return fail("Craft All is off. Enable it in Settings (allow_send) - it sends synth packets.");
    const PlayerState ps = env_.player ? env_.player() : PlayerState{};
    if (!ps.valid || ps.zoning) return fail("Not in the world right now.");
    if (ps.status != 0) return fail("Stand still and idle first (not engaged / resting / in an event).");
    const Inventory inv = env_.inventory();
    const MakeInfo m = ComputeMake(r, inv, env_.item, opt.reserveSlots);
    if (m.n <= 0) {
        switch (m.limit) {
            case Limit::Crystal:    return fail("No crystal for that recipe.");
            case Limit::Ingredient: return fail("Missing ingredients.");
            case Limit::Space:      return fail("Not enough free inventory slots for the result.");
            case Limit::Rare:       return fail("You already own the Rare result.");
            default:                return fail("Cannot make that right now.");
        }
    }
    int lvl = 0; for (int c = 0; c < kCraftCount; ++c) if (r.skillMask & (1u << c)) lvl = std::max<int>(lvl, r.skill[c]);
    if (ps.skill[r.home] + 15 < lvl) return fail("Too hard: the server cancels recipes 15+ levels above your skill.");
    job_ = { &r, count };
    fixedCount_ = count > 0;
    total_ = fixedCount_ ? std::min(count, m.n) : m.n;
    tally_ = Tally{}; abort_ = Abort::None; stopAfter_ = false; nextRequested_ = false; retries_ = 0; animType_ = -1;
    startedAt_ = env_.now(); hppBase_ = ps.hpp; skillStart_ = ps.skill[r.home] * 10;
    phase_ = Phase::Ready;
    nextSendAt_ = std::max(env_.now() + 0.6 + Jitter(env_, opt), lastSend_ + opt.cooldown);
    Say(Fmt("Craft All: %s x%d. /fpui craft stop to stop.", r.name, total_));
    return true;
#endif
}

namespace {
CraftDoneFn gCraftDone = nullptr;
}
void SetCraftDoneFn(CraftDoneFn fn) { gCraftDone = fn; }

void Crafter::Finish(Abort why) {
    tally_.seconds = env_.now() - startedAt_;
    abort_ = why;
    const bool normal = why == Abort::Finished || why == Abort::SkillCapped || why == Abort::TargetReached;
    phase_ = normal ? Phase::Done : Phase::Aborted;
    if (normal && gCraftDone != nullptr)
        gCraftDone(tally_.synths);
    if (!(why == Abort::Finished)) Say(Fmt("Craft All: %s. %d/%d done.", AbortText(why), tally_.synths, total_));
    else Say(Fmt("Craft All: done. %d synths, %d items.", tally_.synths, tally_.items));
}
void Crafter::Stop(Abort why) { if (Running()) Finish(why); }
void Crafter::Dismiss() { if (Finished()) { phase_ = Phase::Idle; abort_ = Abort::None; } }

bool Crafter::Resume(std::string* why) {
    if (phase_ != Phase::Aborted || !job_.recipe || !Recoverable(abort_)) { if (why) *why = "Nothing to resume."; return false; }
    const int remaining = fixedCount_ ? std::max(1, total_ - tally_.synths) : 0;
    const Recipe* r = job_.recipe; const Tally keep = tally_; const int skillStart = skillStart_;
    phase_ = Phase::Idle;
    if (!Start(*r, remaining, why)) { phase_ = Phase::Aborted; return false; }
    tally_ = keep; skillStart_ = skillStart; startedAt_ = env_.now() - keep.seconds;
    total_ = keep.synths + total_;
    return true;
}

bool Crafter::Next(std::string* why) {
    const Recipe* nx = nullptr; Job nj;
    if (!queue_.empty()) { nj = queue_.front(); nx = nj.recipe; }
    else if (env_.suggestNext) { nx = env_.suggestNext(); nj = { nx, 0 }; }
    if (!nx) { if (why) *why = "No next recipe: nothing queued and no path step to suggest."; return false; }
    if (Running()) { nextRequested_ = true; return true; }
    if (!queue_.empty()) queue_.pop_front();
    if (phase_ == Phase::Done || phase_ == Phase::Aborted) phase_ = Phase::Idle;
    return Start(*nx, nj.count, why);
}

void Crafter::ScheduleNext(double) {
    nextSendAt_ = std::max(env_.now() + 0.5, lastSend_ + opt.cooldown) + Jitter(env_, opt);
    phase_ = Phase::Cooldown;
}

void Crafter::SendNow(const Inventory& inv) {
    SynthPacket p; std::string why;
    if (!BuildSynthPacket(*job_.recipe, inv, &p, &why)) { Say("Craft All: " + why); Finish(Abort::NoIngredient); return; }
#if EMBER_CRAFT_ALLOW_SEND
    const bool ok = env_.send && env_.send(p.bytes.data(), p.bytes.size());
    if (!ok) { Finish(Abort::SendFailed); return; }
    sentAt_ = lastSend_ = env_.now(); animType_ = -1; phase_ = Phase::Sent;
#else
    (void)p;
    Finish(Abort::SendFailed);
#endif
}

double Crafter::secondsToNext() const {
    if (phase_ != Phase::Ready && phase_ != Phase::Cooldown) return 0;
    return std::max(0.0, nextSendAt_ - env_.now());
}
double Crafter::etaSeconds() const {
    if (!Running()) return 0;
    const double per = opt.cooldown + (opt.jitterMin + opt.jitterMax) / 2.0;
    const int remaining = std::max(0, total_ - tally_.synths);
    if (remaining == 0) return 0;
    if (phase_ == Phase::Sent || phase_ == Phase::Animating)
        return std::max(0.0, kSynthAnimSeconds - (env_.now() - sentAt_)) + (remaining - 1) * per;
    return secondsToNext() + (remaining - 1) * per + kSynthAnimSeconds;
}
const char* Crafter::StatusLine(char* buf, size_t n) const {
    switch (phase_) {
        case Phase::Sent:      std::snprintf(buf, n, "Sent. Waiting for the server"); break;
        case Phase::Animating: std::snprintf(buf, n, "Synthesizing"); break;
        case Phase::Ready: case Phase::Cooldown: std::snprintf(buf, n, "Next synth in %d s", (int)std::ceil(secondsToNext())); break;
        case Phase::Done:      std::snprintf(buf, n, "%s", AbortText(abort_)); break;
        case Phase::Aborted:   std::snprintf(buf, n, "%s", AbortText(abort_)); break;
        default: buf[0] = 0;
    }
    return buf;
}

void Crafter::OnDone(const SynthResult& r) {
    const Recipe& rec = *job_.recipe;
    ++tally_.synths; if (r.result != 4) retries_ = 0;
    int skillGain = 0;
    for (int i = 0; i < 4; ++i)                                              // VERIFY: UpKind = skill id (49 + craft), UpLevel = tenths
        if (r.upKind[i] == 49 + rec.home) skillGain += r.upLevel[i];
    tally_.skillTenths += skillGain;
    bool abortAfter = false; Abort why = Abort::None;
    switch (r.result) {
        case 0: {                                                           // success
            ++tally_.crystals; tally_.items += std::max<int>(1, r.count);
            int tier = animType_ >= 2 ? animType_ - 1 : (r.grade >= 1 ? r.grade : 0);   // 0x0030 Type 2/3/4 = HQ1/2/3 (craftmon) beats the 0x006F grade
            if (tier <= 0) ++tally_.nq; else ++tally_.hq[std::min(tier, 3) - 1];
            break; }
        case 1: case 5: ++tally_.crystals; ++tally_.lost; break;             // failed synth
        case 2: ++tally_.crystals; ++tally_.lost; abortAfter = true; why = Abort::Interrupted; break;
        case 3: --tally_.synths; abortAfter = true; why = Abort::ServerRefused; break;
        case 4:                                                              // plain cancel: almost always "too soon after the last synth"
            --tally_.synths;
            if (retries_++ < opt.maxRetries) { nextSendAt_ = env_.now() + (retries_ == 1 ? 6.0 : opt.cooldown); phase_ = Phase::Cooldown; return; }   // 6 s, then a full cooldown
            abortAfter = true; why = Abort::ServerRefused; break;
        case 6: --tally_.synths; abortAfter = true; why = Abort::SkillTooLow; break;
        case 7: --tally_.synths; abortAfter = true; why = Abort::RareOwned; break;
        default: --tally_.synths; abortAfter = true; why = Abort::ServerRefused; break;
    }
    tally_.seconds = env_.now() - startedAt_;
    if (r.result <= 5 && opt.sendEndSynth) {
#if EMBER_CRAFT_ALLOW_SEND
        std::array<uint8_t, 0x10> e; BuildEndSynth(&e); if (env_.send) env_.send(e.data(), e.size());
#endif
    }
    if (abortAfter) { Finish(why); return; }

    // --- what next?
    const PlayerState ps = env_.player ? env_.player() : PlayerState{};
    int lvl = 0; for (int c = 0; c < kCraftCount; ++c) if (rec.skillMask & (1u << c)) lvl = std::max<int>(lvl, rec.skill[c]);
    if (stopAfter_) { Finish(Abort::Finished); return; }
    if (opt.stopAtCap && ps.capped[rec.home]) { Finish(Abort::SkillCapped); return; }
    if (opt.stopAtLevel > 0 && ps.skill[rec.home] >= opt.stopAtLevel) { Finish(Abort::TargetReached); return; }
    if (opt.stopAtNoGain && engine::ExpectedGain(lvl - ps.skill[rec.home], ps.skill[rec.home], false) <= 0) { Finish(Abort::SkillCapped); return; }
    if (nextRequested_) {
        nextRequested_ = false;
        const Recipe* nx = nullptr; Job nj;
        if (!queue_.empty()) { nj = queue_.front(); queue_.pop_front(); nx = nj.recipe; }
        else if (env_.suggestNext) { nx = env_.suggestNext(); nj = { nx, 0 }; }
        phase_ = Phase::Idle;
        if (nx) { std::string w; if (Start(*nx, nj.count, &w)) return; Say("Craft All: " + w); }
        Finish(Abort::Finished); return;
    }
    const MakeInfo m = ComputeMake(rec, env_.inventory(), env_.item, opt.reserveSlots);
    if (fixedCount_) {
        if (tally_.synths >= total_) { Finish(Abort::Finished); return; }
        if (m.n <= 0) { Finish(m.limit == Limit::Crystal ? Abort::NoCrystal : m.limit == Limit::Space ? Abort::InvFull : m.limit == Limit::Rare ? Abort::RareOwned : Abort::NoIngredient); return; }
    } else {
        if (m.n <= 0) { Finish(Abort::Finished); return; }          // "all" runs until nothing is left (failed synths hand back ~half, so N can grow)
        total_ = tally_.synths + m.n;
    }
    ScheduleNext(0);
}

void Crafter::Update() {
    if (!Running()) return;
    const double now = env_.now();
    tally_.seconds = now - startedAt_;
    const PlayerState ps = env_.player ? env_.player() : PlayerState{};
    if (!ps.valid) { Finish(Abort::LoggedOut); return; }
    if (ps.zoning) { Finish(Abort::Zone); return; }
    if (ps.status == 1 || ps.status == 2 || ps.status == 3) { Finish(Abort::Combat); return; }
    if (opt.abortOnHpDrop) { if (ps.hpp < hppBase_) { Finish(Abort::HpDrop); return; } }
    if (ps.hpp > hppBase_) hppBase_ = ps.hpp;
    switch (phase_) {
        case Phase::Ready: case Phase::Cooldown: {
            if (now < nextSendAt_) break;
            if (ps.status != 0) {                                            // menu / event / resting: wait a little, then give up
                if (busySince_ == 0) busySince_ = now;
                if (now - busySince_ > 10.0) Finish(Abort::PlayerBusy);
                break;
            }
            busySince_ = 0;
            Inventory inv; MakeInfo m;
            if (!Preflight(&m, &inv)) break;
            SendNow(inv);
            break; }
        case Phase::Sent:
            if (now - sentAt_ > opt.ackTimeout) {
                if (retries_++ < opt.maxRetries) { nextSendAt_ = now + 3.0; phase_ = Phase::Cooldown; }
                else Finish(Abort::NoResponse);
            }
            break;
        case Phase::Animating:
            if (now - sentAt_ > opt.doneTimeout) Finish(Abort::Timeout);
            break;
        default: break;
    }
}

void Crafter::OnPacketIn(uint16_t id, const uint8_t* d, size_t n) {
    if (!Running()) {                                          // a manual synth just finished: the server's 15 s clock started ~12 s ago
        if (id == kPktSynthDone) lastSend_ = env_.now() - kSynthAnimSeconds;
        return;
    }
    if (id == kPktZoneIn || id == kPktZoneOut) { Finish(Abort::Zone); return; }
    if (id == kPktSynthAnim && phase_ == Phase::Sent) {
        SynthAnim a; const PlayerState ps = env_.player ? env_.player() : PlayerState{};
        if (ParseSynthAnim(d, n, &a) && (!ps.index || a.actIndex == ps.index)) { animType_ = a.type; phase_ = Phase::Animating; }
        return;
    }
    if (id == kPktSynthDone && (phase_ == Phase::Sent || phase_ == Phase::Animating)) {
        SynthResult r; if (ParseSynthDone(d, n, &r)) OnDone(r);
    }
}

// ============================================================================ recipe lookup
const char* CraftAlias(int c) {
    static const char* a[kCraftCount] = { "wood", "smith", "gold", "cloth", "leather", "bone", "alch", "cook" };
    return (c >= 0 && c < kCraftCount) ? a[c] : "";
}
int CraftFromAlias(const std::string& s0) {
    const std::string s = Lower(s0); if (s.empty()) return -1;
    for (int c = 0; c < kCraftCount; ++c) {
        if (s == CraftAlias(c)) return c;
        const std::string full = Lower(kCraftNames[c]); if (full.compare(0, s.size(), s) == 0) return c;
    }
    return -1;
}
const Recipe* RecipeById(uint32_t id) { for (size_t i = 0; i < kRecipeCount; ++i) if (kRecipes[i].id == id) return &kRecipes[i]; return nullptr; }

std::vector<const Recipe*> FindRecipes(const std::string& query0, int craftHint, const Inventory* inv, int maxResults) {
    std::string q = Lower(Trim(query0)); std::vector<const Recipe*> out;
    if (q.empty()) return out;
    if (q[0] == '#') { if (const Recipe* r = RecipeById((uint32_t)std::strtoul(q.c_str() + 1, nullptr, 10))) out.push_back(r); return out; }
    const size_t colon = q.find(':');
    if (colon != std::string::npos) { const int c = CraftFromAlias(q.substr(0, colon)); if (c >= 0) { craftHint = c; q = Trim(q.substr(colon + 1)); } }
    struct Hit { const Recipe* r; int rank; int can; };
    std::vector<Hit> hits;
    for (size_t i = 0; i < kRecipeCount; ++i) {
        const Recipe& r = kRecipes[i];
        if (craftHint >= 0 && r.home != craftHint) continue;
        const std::string nm = Lower(r.name); int rank = -1;
        if (nm == q) rank = 0; else if (nm.compare(0, q.size(), q) == 0) rank = 1;
        else if (nm.find(" " + q) != std::string::npos) rank = 2; else if (nm.find(q) != std::string::npos) rank = 3;
        if (rank < 0) continue;
        int can = 0; if (inv) { MakeInfo m = ComputeMake(r, *inv, nullptr, 0); can = m.byIngredients; }
        hits.push_back({ &r, rank, can });
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        if ((a.can > 0) != (b.can > 0)) return a.can > 0;
        return std::strlen(a.r->name) < std::strlen(b.r->name); });
    for (const Hit& h : hits) { out.push_back(h.r); if ((int)out.size() >= maxResults) break; }
    return out;
}

// ============================================================================ Controller + commands
Controller::Controller(Env e) : own_(new Config()), env(e), cfg(*own_), crafter(std::move(e)) {}
Controller::~Controller() = default;
void Crafter::NoteSuggest(std::function<const Recipe*()> fn) { env_.suggestNext = std::move(fn); }
void Crafter::Rebind(Env e) {
    if (!e.suggestNext)
        e.suggestNext = std::move(env_.suggestNext);
    env_ = std::move(e);
}
void Controller::Sync() { crafter.opt = cfg.opt; }
void Controller::Rebind(Env e) { env = e; crafter.Rebind(env); }
void Controller::Update() {
    Sync();
    if (env.suggestNext)
        crafter.NoteSuggest(env.suggestNext);
    crafter.Update();
}

std::vector<std::string> Command(Controller& c, const std::string& args) {
    std::vector<std::string> out; auto say = [&](const std::string& s) { out.push_back(s); };
    const std::vector<std::string> t = Split(args);
    const std::string verb = t.empty() ? "open" : Lower(t[0]);
    c.Sync();
    auto rest = [&](size_t from, int* count) {                              // recipe words (and an optional trailing count)
        std::string q; *count = 0;
        size_t end = t.size();
        if (end > from + 1 && !t[end - 1].empty() && std::all_of(t[end - 1].begin(), t[end - 1].end(), ::isdigit) && t[end - 1][0] != '#') { *count = std::atoi(t[end - 1].c_str()); --end; }
        for (size_t i = from; i < end; ++i) { if (!q.empty()) q += ' '; q += t[i]; }
        return q;
    };
    auto pick = [&](const std::string& q, const Recipe** r) {
        if (q.empty() || q == ".") { if (!c.selected) { say("Craft Guide: nothing selected. Open the panel and click a recipe, or give a name."); return false; } *r = c.selected; return true; }
        const Inventory inv = c.env.inventory ? c.env.inventory() : Inventory{};
        const auto hits = FindRecipes(q, -1, &inv, 5);
        if (hits.empty()) { say("Craft Guide: no recipe matches '" + q + "'."); return false; }
        if (hits.size() > 1 && Lower(hits[0]->name) != Lower(q) ) {
            std::string l = "Craft Guide: several match - using the first. Others:"; for (size_t i = 1; i < hits.size() && i < 4; ++i) l += std::string(" [") + hits[i]->name + "]";
            say(l);
        }
        *r = hits[0]; return true;
    };
#if !EMBER_CRAFT_ALLOW_SEND
    if (verb == "all" || verb == "one" || verb == "1" || verb == "next" || verb == "resume" || verb == "queue" || verb == "allow") {
        say("Craft Guide does not craft for you. Make it in the game's own menu.");
        return out;
    }
#endif
    if (verb == "all" || verb == "one" || verb == "1") {
        int cnt = 0; const Recipe* r = nullptr; const std::string q = rest(1, &cnt);
        if (!pick(q, &r)) return out;
        std::string why;
        if (!c.crafter.Start(*r, verb == "all" ? cnt : 1, &why)) say("Craft All: " + why);
        else c.selected = r;
    } else if (verb == "stop") {
        if (t.size() > 1 && Lower(t[1]) == "after") { c.crafter.StopAfterCurrent(); say("Craft All: will stop after this synth."); }
        else { c.crafter.Stop(Abort::User); say("Craft All: stopped."); }
    } else if (verb == "next") {
        std::string why; if (!c.crafter.Next(&why)) say("Craft All: " + why);
    } else if (verb == "resume") {
        std::string why; if (!c.crafter.Resume(&why)) say("Craft All: " + why);
    } else if (verb == "dismiss") { c.crafter.Dismiss();
    } else if (verb == "queue") {
        int cnt = 0; const Recipe* r = nullptr; if (!pick(rest(1, &cnt), &r)) return out;
        c.crafter.Enqueue(*r, cnt); say(Fmt("Craft All: queued %s%s.", r->name, cnt ? Fmt(" x%d", cnt).c_str() : " (all)"));
    } else if (verb == "allow") {
#if EMBER_CRAFT_ALLOW_SEND
        const bool on = t.size() > 1 && (Lower(t[1]) == "on" || t[1] == "1");
        c.cfg.opt.allowSend = on; c.Sync();
        say(on ? "Craft All: ON. This sends synth packets - automated crafting may break the server rules. Your call."
               : "Craft All: OFF (guide and 'Can make' still work).");
#else
        say("Craft Guide does not craft for you. Make it in the game's own menu.");
#endif
    } else if (verb == "status") {
        const Crafter& k = c.crafter;
        if (k.recipe() && (k.Running() || k.Finished())) {
            char b[96]; say(Fmt("Craft All: %s %d/%d  NQ %d  HQ %d  lost %d  - %s", k.recipe()->name, k.done(), k.total(), k.tally().nq,
                                k.tally().hq[0] + k.tally().hq[1] + k.tally().hq[2], k.tally().lost, k.StatusLine(b, sizeof b)));
        } else say("Craft All: idle.");
    } else if (verb == "open" || verb == "toggle") { if (c.setPanelOpen) c.setPanelOpen(true);
#if EMBER_CRAFT_ALLOW_SEND
    } else say("Craft Guide: /fpui craft all [recipe|.] [count] | one [recipe] | stop [after] | next | resume | queue <recipe> [count] | status | allow on|off | open");
#else
    } else say("Craft Guide: /fpui craft open | status. Make the item in the game's own menu.");
#endif
    return out;
}

// ============================================================================ config
static int GetI(const std::function<const char*(const char*)>& g, const std::string& k, int d) { const char* s = g(k.c_str()); return s && *s ? std::atoi(s) : d; }
static double GetD(const std::function<const char*(const char*)>& g, const std::string& k, double d) { const char* s = g(k.c_str()); return s && *s ? std::atof(s) : d; }
void LoadConfig(Config& c, const std::function<const char*(const char*)>& g) {
    Options& o = c.opt;
    o.allowSend = GetI(g, "allow_send", 0) != 0;
#if !EMBER_CRAFT_ALLOW_SEND
    o.allowSend = false; // a saved ini cannot turn packet send back on
#endif
    o.confirmAll = GetI(g, "confirm_all", 1) != 0;
    o.cooldown = std::max(15.0, GetD(g, "cooldown", o.cooldown));                     // never faster than the server's 15 s
    o.jitterMin = std::max(0.0, GetD(g, "jitter_min", o.jitterMin)); o.jitterMax = std::max(o.jitterMin, GetD(g, "jitter_max", o.jitterMax));
    o.stopAtCap = GetI(g, "stop_at_cap", 1) != 0; o.stopAtNoGain = GetI(g, "stop_at_no_gain", 0) != 0;
    o.reserveSlots = std::max(0, std::min(10, GetI(g, "reserve_slots", 1))); o.abortOnHpDrop = GetI(g, "abort_on_hp_drop", 1) != 0;
    o.sendEndSynth = GetI(g, "send_end_synth", 1) != 0;
    c.keyBind = GetI(g, "show_bind_hint", 1) != 0; c.lastTab = GetI(g, "tab", 0);
    engine::Config& p = c.plan;
    p.useRegional = GetI(g, "regional", 1) != 0; p.sellResults = GetI(g, "sell_results", 1) != 0; p.allowKeyItems = GetI(g, "key_items", 0) != 0; p.modern = GetI(g, "modern", 0) != 0;
    p.priceMode = (engine::PriceMode)std::max(0, std::min(2, GetI(g, "price_mode", 0)));
    p.fame.sandoria = std::max(1, std::min(10, GetI(g, "fame_sandoria", 1))); p.fame.bastok = std::max(1, std::min(10, GetI(g, "fame_bastok", 1)));
    p.fame.windurst = std::max(1, std::min(10, GetI(g, "fame_windurst", 1))); p.fame.norg = std::max(1, std::min(10, GetI(g, "fame_norg", 1)));
    for (int i = 0; i < kCraftCount; ++i) {
        p.crystalPrice[i] = GetI(g, "crystal_price_" + std::to_string(i), 150);
        c.targetLevel[i] = GetI(g, "target_" + std::to_string(i), 0); c.tenths[i] = GetI(g, "tenths_" + std::to_string(i), -1);
        const char* rd = g(("ranks_done_" + std::to_string(i)).c_str());
        for (int k = 0; k < 10; ++k) c.ranksDone[i][k] = rd && (int)std::strlen(rd) > k && rd[k] == '1';
    }
    p.customPrices.clear();
    if (const char* cp = g("custom_prices")) {                                          // "id=price,id=price"
        std::string s = cp; size_t i = 0;
        while (i < s.size()) { size_t j = s.find(',', i); if (j == std::string::npos) j = s.size(); const std::string e = s.substr(i, j - i);
            const size_t eq = e.find('='); if (eq != std::string::npos) p.customPrices[(uint16_t)std::atoi(e.c_str())] = std::atoi(e.c_str() + eq + 1); i = j + 1; }
    }
}
void SaveConfig(const Config& c, const std::function<void(const char*, const std::string&)>& set) {
    const Options& o = c.opt;
    set("allow_send", o.allowSend ? "1" : "0"); set("confirm_all", o.confirmAll ? "1" : "0");
    set("cooldown", Fmt("%.1f", o.cooldown)); set("jitter_min", Fmt("%.1f", o.jitterMin)); set("jitter_max", Fmt("%.1f", o.jitterMax));
    set("stop_at_cap", o.stopAtCap ? "1" : "0"); set("stop_at_no_gain", o.stopAtNoGain ? "1" : "0");
    set("reserve_slots", std::to_string(o.reserveSlots)); set("abort_on_hp_drop", o.abortOnHpDrop ? "1" : "0"); set("send_end_synth", o.sendEndSynth ? "1" : "0");
    set("show_bind_hint", c.keyBind ? "1" : "0"); set("tab", std::to_string(c.lastTab));
    const engine::Config& p = c.plan;
    set("regional", p.useRegional ? "1" : "0"); set("sell_results", p.sellResults ? "1" : "0"); set("key_items", p.allowKeyItems ? "1" : "0"); set("modern", p.modern ? "1" : "0");
    set("price_mode", std::to_string((int)p.priceMode));
    set("fame_sandoria", std::to_string(p.fame.sandoria)); set("fame_bastok", std::to_string(p.fame.bastok));
    set("fame_windurst", std::to_string(p.fame.windurst)); set("fame_norg", std::to_string(p.fame.norg));
    for (int i = 0; i < kCraftCount; ++i) {
        set(("crystal_price_" + std::to_string(i)).c_str(), std::to_string(p.crystalPrice[i]));
        set(("target_" + std::to_string(i)).c_str(), std::to_string(c.targetLevel[i])); set(("tenths_" + std::to_string(i)).c_str(), std::to_string(c.tenths[i]));
        std::string rd; for (int k = 0; k < 10; ++k) rd += c.ranksDone[i][k] ? '1' : '0';
        set(("ranks_done_" + std::to_string(i)).c_str(), rd);
    }
    std::string cp; for (const auto& kv : p.customPrices) { if (!cp.empty()) cp += ','; cp += std::to_string(kv.first) + "=" + std::to_string(kv.second); }
    set("custom_prices", cp);
}

uint64_t ConfigStamp(const Config& c) {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    auto mixD = [&](double d) { uint64_t u = 0; std::memcpy(&u, &d, sizeof u); mix(u); };
    const Options& o = c.opt;
    mix(o.allowSend); mix(o.confirmAll); mixD(o.cooldown); mixD(o.jitterMin); mixD(o.jitterMax);
    mix(o.stopAtCap); mix(o.stopAtNoGain); mix(static_cast<uint64_t>(o.reserveSlots));
    mix(o.abortOnHpDrop); mix(o.sendEndSynth); mix(c.keyBind);
    const engine::Config& p = c.plan;
    mix(p.useRegional); mix(p.sellResults); mix(p.allowKeyItems); mix(p.modern);
    mix(static_cast<uint64_t>(p.priceMode));
    mix(static_cast<uint64_t>(p.fame.sandoria)); mix(static_cast<uint64_t>(p.fame.bastok));
    mix(static_cast<uint64_t>(p.fame.windurst)); mix(static_cast<uint64_t>(p.fame.norg));
    for (int i = 0; i < kCraftCount; ++i) {
        mix(static_cast<uint64_t>(p.crystalPrice[i])); mix(static_cast<uint64_t>(c.targetLevel[i])); mix(static_cast<uint64_t>(c.tenths[i]));
        uint64_t ranks = 0; for (int k = 0; k < 10; ++k) if (c.ranksDone[i][k]) ranks |= 1ull << k;
        mix(ranks);
    }
    for (const auto& kv : p.customPrices) { mix(kv.first); mix(static_cast<uint64_t>(kv.second)); }
    return h;
}

} // namespace
