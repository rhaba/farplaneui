// src/ember_craft_engine.h
// C++ port of Randy's craftguide planning engine (cg/engine.lua + cg/planner.lua + cg/fame.lua).
// Pure C++17: no Ashita, no ImGui. Unit-tested against the Lua original (tools/parity/).
//
// What it does (same maths as the addon, PhoenixXI synthutils.cpp rules):
//   * fame -> price rank -> NPC buy/sell prices                           (Fame)
//   * success rate, skill-up chance/amount, expected gil per 0.1 skill   (successRate, expectedGain, evaluate)
//   * cheapest ingredient source incl. "make it yourself" intermediates   (Pricer)
//   * recipes that skill-up at a level, cheapest first                    (optionsAt)
//   * the whole path from your skill to a target, merged into segments    (Plan)
//   * the shopping list for one segment, with the 50% loss on failures    (Shopping)
#pragma once
#include "ember_craft_data.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace farplaneui::ember::craft::engine {

using data::Offer; using data::Recipe;

// ---- fame -----------------------------------------------------------------------------------------------
struct FameLevels { int sandoria = 1, bastok = 1, windurst = 1, norg = 1; };      // 1..10 (10 = "9 (maxed)")
namespace fame {
extern const int kLevelPoints[10];
int  Points(const FameLevels& f, data::FameArea a);
int  Rank(const FameLevels& f, data::FameArea a);                // 1..21 ; Jeuno / none = 11
int  BuyPrice(const FameLevels& f, const Offer& o);               // what the shop charges you
int  BestSellRank(const FameLevels& f, data::FameArea* where = nullptr);
int  SellPrice(int base, int rank);                               // 0 = no sale
inline int    BuyPercent(int rank)  { return 11 - rank; }
inline double SellPercent(int rank) { return (rank - 11) / 4.0; }
const char* AreaLabel(data::FameArea a);
}

// ---- config / player ------------------------------------------------------------------------------------
enum class PriceMode { Both, Npc, Ah };
struct Config {
    int  crystalPrice[data::kCraftCount] = {};                       // per crystal id 4096+i (index i). Default 150 each
    std::map<uint16_t, int> customPrices;                            // item id -> gil you typed in
    bool useRegional = true, sellResults = true, allowKeyItems = false, modern = false;
    PriceMode priceMode = PriceMode::Both;
    FameLevels fame;
    std::function<int(uint16_t)> ahPrice;                            // optional live AH price per item (0 = unknown); giltracker file reader
    Config() { for (int& p : crystalPrice) p = 150; }
};
struct Player {
    int skill[data::kCraftCount] = {}; int rank[data::kCraftCount] = {};
    int tenths = -1;                                                  // 0..9 progress into the current level of the craft being planned, -1 unknown
};

// ---- engine ---------------------------------------------------------------------------------------------
struct Opts {                                                         // the Lua "opts" table
    bool useRegional, sellResults, modern, allowKeyItems, ahOnly;
    const std::map<uint16_t, int>* custom = nullptr;
    int crystalPrice[data::kCraftCount];
    int skills[data::kCraftCount]; int ranks[data::kCraftCount];
    FameLevels fame_; int sellRank = 11;
    std::function<int(uint16_t)> ah;                                  // may be empty
    int OfferPrice(const Offer& o) const;
    int SellPrice(uint16_t item) const;                               // NPC sell at the best rank (0 = none)
    // best resale per unit and where: 1 = npc, 2 = ah, 0 = none
    int ResultSale(uint16_t item, int* where) const;
};
Opts MakeBase(const Config& cfg);
Opts At(const Opts& base, const Player& p, int craft, int level);     // planner.at

struct Source {
    enum Kind { None, Crystal, Custom, Craft, Ah, Shop } kind = None;
    const Offer*  offer  = nullptr;                                   // kind == Shop
    const Recipe* recipe = nullptr;                                   // kind == Craft
};

class Pricer {
public:
    Pricer(const Opts& o) : o_(o) {}
    // cost of ONE item, and where it comes from. false = no way to get it.
    bool Cost(uint16_t item, double* cost, Source* src, int depth = 0);
    const Opts& opts() const { return o_; }
private:
    Opts o_;
    struct Cached { bool has; double cost; Source src; };
    std::map<uint16_t, Cached> cache_;
    std::map<uint16_t, bool> making_;
};

double SuccessRate(int d);
double ExpectedGain(int d, int level, bool modern);

struct Eval {
    const Recipe* recipe = nullptr; int level = 0, d = 0;
    double success = 0, gain = 0, attemptCost = 0, costPerTenth = 0, synthsPerLevel = 0;
    std::vector<uint16_t> missing;                                    // ingredients nobody sells and you did not price
};
bool Evaluate(const Recipe& r, int craft, int level, Pricer& pr, const Opts& o, Eval* out);
void OptionsAt(int craft, int level, Pricer& pr, const Opts& o, std::vector<Eval>* priced, std::vector<Eval>* unpriced);
const std::vector<const Recipe*>& ByCraft(int craft);

struct Segment {
    int from = 0, to = 0; bool gap = false;
    Eval option; double synths = 0, cost = 0;
    std::shared_ptr<Opts> opts; std::shared_ptr<Pricer> pricer;
};
struct Plan { std::vector<Segment> segments; double total = 0; };
Plan MakePlan(const Config& cfg, const Player& p, int craft, int target);

struct ShopLine { uint16_t id; int qty; double each; bool priced; Source src; };
std::vector<ShopLine> Shopping(const Segment& s);

std::string DescribeSource(const Source& s, bool hasSource);          // "Beugungel, Carpenters Landing (guild shop 5:00-22:00, ...)"

// cheapest-path "turn-in" recipe for a rank test item
const Recipe* TurnInRecipe(int craft, uint16_t item);
// simple item lookups on the generated tables
const std::vector<const Offer*>& OffersFor(uint16_t item);
int BasePrice(uint16_t item);                                         // 0 = none

} // namespace
