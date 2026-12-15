// src/ember_craft_engine.cpp  - see header. Mirrors the Lua line by line; keep it that way so the parity test keeps passing.
#include "ember_craft_engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace farplaneui::ember::craft::engine {
using namespace data;

// ============================================================================ fame
namespace fame {
const int kLevelPoints[10] = { 0, 200, 500, 900, 1300, 1700, 1950, 2200, 2450, 2500 };
static int Clamp(int r) { return std::max(1, std::min(21, r)); }
static int Pts(int level) { level = std::max(1, std::min(10, level)); return kLevelPoints[level - 1]; }
static int FloorDiv(int a, int b) { return (int)std::floor((double)a / (double)b); }
int Points(const FameLevels& f, FameArea a) {
    switch (a) { case FameArea::Sandoria: return Pts(f.sandoria); case FameArea::Bastok: return Pts(f.bastok);
                 case FameArea::Windurst: return Pts(f.windurst); case FameArea::Norg: return Pts(f.norg); default: return 0; }
}
int Rank(const FameLevels& f, FameArea a) {
    const int s = Pts(f.sandoria), b = Pts(f.bastok), w = Pts(f.windurst);
    switch (a) {
        case FameArea::Sandoria:     return Clamp(FloorDiv(2400 + s * 4 - (b + w) + 399, 400));
        case FameArea::Bastok:       return Clamp(FloorDiv(2400 + b * 4 - (s + w) + 399, 400));
        case FameArea::Windurst:     return Clamp(FloorDiv(2400 + w * 4 - (s + b) + 399, 400));
        case FameArea::SelbinaRabao: return Clamp(FloorDiv(1200 + s + b - w + 199, 200));
        case FameArea::Norg:         return Clamp(FloorDiv(7200 + Pts(f.norg) * 12 - (s + b + w) + 1199, 1200));
        default: return 11;
    }
}
int BuyPrice(const FameLevels& f, const Offer& o) {
    if (o.fame == FameArea::None) return (int)o.price;
    return std::max(1, (int)std::floor((double)o.price * (111 - Rank(f, o.fame)) / 100.0));
}
int BestSellRank(const FameLevels& f, FameArea* where) {
    int best = 11; FameArea w = FameArea::Jeuno;
    for (FameArea a : { FameArea::Sandoria, FameArea::Bastok, FameArea::Windurst, FameArea::SelbinaRabao, FameArea::Norg }) {
        const int r = Rank(f, a); if (r > best) { best = r; w = a; }
    }
    if (where) *where = w; return best;
}
int SellPrice(int base, int rank) { if (base <= 0) return 0; return std::max(1, (int)std::floor((double)base * (rank + 389) / 400.0)); }
const char* AreaLabel(FameArea a) {
    switch (a) { case FameArea::Sandoria: return "San d'Oria"; case FameArea::Bastok: return "Bastok"; case FameArea::Windurst: return "Windurst";
                 case FameArea::Norg: return "Norg"; case FameArea::SelbinaRabao: return "Selbina/Rabao"; case FameArea::Jeuno: return "Jeuno"; default: return ""; }
}
}

// ============================================================================ lookups
static const std::unordered_map<uint16_t, std::vector<const Offer*>>& OfferIndex() {
    static std::unordered_map<uint16_t, std::vector<const Offer*>> idx;
    if (idx.empty()) for (size_t i = 0; i < kOfferCount; ++i) idx[kOffers[i].item].push_back(&kOffers[i]);
    return idx;
}
const std::vector<const Offer*>& OffersFor(uint16_t item) {
    static const std::vector<const Offer*> none;
    auto& m = OfferIndex(); auto it = m.find(item); return it == m.end() ? none : it->second;
}
int BasePrice(uint16_t item) {
    size_t lo = 0, hi = kBaseCount;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (kBase[mid].item < item) lo = mid + 1; else hi = mid; }
    return (lo < kBaseCount && kBase[lo].item == item) ? (int)kBase[lo].price : 0;
}
const std::vector<const Recipe*>& ByCraft(int craft) {
    static std::vector<const Recipe*> lists[kCraftCount]; static bool built = false;
    if (!built) { for (size_t i = 0; i < kRecipeCount; ++i) for (int c = 0; c < kCraftCount; ++c) if (kRecipes[i].skillMask & (1 << c)) lists[c].push_back(&kRecipes[i]); built = true; }
    return lists[craft];
}
static const std::unordered_map<uint16_t, std::vector<const Recipe*>>& Producers() {
    static std::unordered_map<uint16_t, std::vector<const Recipe*>> m;
    if (m.empty()) for (size_t i = 0; i < kRecipeCount; ++i) m[kRecipes[i].result].push_back(&kRecipes[i]);
    return m;
}
const Recipe* TurnInRecipe(int craft, uint16_t item) {
    const Recipe* best = nullptr;
    for (size_t i = 0; i < kRecipeCount; ++i) { const Recipe& r = kRecipes[i];
        if (r.result == item && (r.skillMask & (1 << craft))) if (!best || r.skill[craft] < best->skill[craft]) best = &r; }
    return best;
}

// ============================================================================ opts
int Opts::OfferPrice(const Offer& o) const { return fame::BuyPrice(fame_, o); }
int Opts::SellPrice(uint16_t item) const { return fame::SellPrice(BasePrice(item), sellRank); }
int Opts::ResultSale(uint16_t item, int* where) const {
    const int npc = SellPrice(item); const int a = (ah ? ah(item) : 0);
    if (a > npc && a > 0) { if (where) *where = 2; return a; }
    if (npc > 0) { if (where) *where = 1; return npc; }
    if (where) *where = 0; return 0;
}
Opts MakeBase(const Config& c) {
    Opts o{}; o.useRegional = c.useRegional; o.sellResults = c.sellResults; o.modern = c.modern; o.allowKeyItems = c.allowKeyItems;
    o.custom = &c.customPrices; std::memcpy(o.crystalPrice, c.crystalPrice, sizeof o.crystalPrice);
    o.fame_ = c.fame; o.sellRank = fame::BestSellRank(c.fame, nullptr);
    o.ahOnly = (c.priceMode == PriceMode::Ah);
    if (c.priceMode != PriceMode::Npc) o.ah = c.ahPrice;
    return o;
}
Opts At(const Opts& base, const Player& p, int craft, int level) {
    Opts o = base;
    for (int i = 0; i < kCraftCount; ++i) { o.skills[i] = p.skill[i]; o.ranks[i] = p.rank[i]; }
    o.skills[craft] = level; o.ranks[craft] = std::max(p.rank[craft], level / 10);
    return o;
}

// ============================================================================ engine.lua
double SuccessRate(int d) {
    double rate;
    if (d <= 0) rate = 95; else if (d <= 3) rate = 95 - 5 * d; else rate = 80 - 10 * (d - 3);
    return std::max(0.0, std::min(99.0, rate)) / 100.0;
}
static const int kWeights[15][5] = {
    {85,15,0,0,0},{85,15,0,0,0},{85,15,0,0,0},{80,20,0,0,0},{80,20,0,0,0},{70,30,0,0,0},{70,30,0,0,0},{60,40,0,0,0},
    {60,40,0,0,0},{50,40,10,0,0},{40,40,20,0,0},{40,40,20,0,0},{15,45,30,10,0},{10,40,25,25,0},{0,40,30,20,10} };
static double ExpectedAmount(int d, int skillTenths) {
    if (skillTenths >= 600) return 1;
    const int* w = kWeights[std::max(0, std::min(14, d))];
    return (w[0] * 1 + w[1] * 2 + w[2] * 3 + w[3] * 4 + w[4] * 5) / 100.0;
}
static double SkillUpChance(int d, int level, bool modern) {
    const int tenths = level * 10;
    if (modern) {
        if (d <= -11) return 0;
        const double base = 3.0 - std::log(1.2 + tenths / 100.0);
        if (d > 1) return d * base / 5; return base / (6 - d);
    }
    if (d <= 0) return 0; return (tenths < 500) ? 0.6 : 0.25;
}
double ExpectedGain(int d, int level, bool modern) {
    const double c = SkillUpChance(d, level, modern); if (c <= 0) return 0;
    const double p = SuccessRate(d); const double onFail = (d > 0 && d <= 5) ? (c / 2) : 0;
    return (p * c + (1 - p) * onFail) * ExpectedAmount(d, level * 10);
}
static double LossRate(uint16_t id) {
    switch (id) { case 489: case 9091: return 0; case 722: case 860: case 1288: case 1289: case 1290: case 1291: case 1292: case 1409: case 2169: return 1; default: return 0.5; }
}

bool Pricer::Cost(uint16_t item, double* cost, Source* src, int depth) {
    auto c = cache_.find(item);
    if (c != cache_.end()) { if (!c->second.has) return false; *cost = c->second.cost; if (src) *src = c->second.src; return true; }
    bool has = false; double best = 0; Source source;
    auto cu = o_.custom ? o_.custom->find(item) : std::map<uint16_t, int>::const_iterator();
    if (o_.custom && cu != o_.custom->end()) { has = true; best = cu->second; source.kind = Source::Custom; }
    int ahHere = (o_.ah ? o_.ah(item) : 0);
    if (o_.ahOnly && ahHere > 0) {
        if (!has || ahHere < best) { has = true; best = ahHere; source = Source{}; source.kind = Source::Ah; }
        cache_[item] = { has, best, source }; *cost = best; if (src) *src = source; return true;
    }
    for (const Offer* o : OffersFor(item)) {
        bool usable = true;
        if (o->kind == OfferKind::Regional && !o_.useRegional) usable = false;
        if (o->kind == OfferKind::GuildSupply) { const int rank = (o->craft ? o_.ranks[o->craft - 1] : 0); if (rank < o->rank) usable = false; }
        if (!usable) continue;
        const double price = o_.OfferPrice(*o);
        if (!has || price < best) { has = true; best = price; source = Source{}; source.kind = Source::Shop; source.offer = o; }
    }
    if (ahHere > 0 && (!has || ahHere < best)) { has = true; best = ahHere; source = Source{}; source.kind = Source::Ah; }
    if (depth < 3 && !making_[item]) {
        making_[item] = true;
        auto pr = Producers().find(item);
        if (pr != Producers().end()) for (const Recipe* r : pr->second) {
            bool safe = !r->keyItem;
            if (safe) for (int cr = 0; cr < kCraftCount; ++cr) if ((r->skillMask & (1 << cr)) && o_.skills[cr] < r->skill[cr]) { safe = false; break; }
            if (!safe) continue;
            double total = o_.crystalPrice[r->crystal - 4096]; bool ok = true;
            for (int i = 0; i < r->nIng; ++i) { double ci; if (!Cost(r->ing[i].id, &ci, nullptr, depth + 1)) { ok = false; break; } total += ci * r->ing[i].n; }
            if (ok) { const double each = total / std::max(1, (int)r->qty); if (!has || each < best) { has = true; best = each; source = Source{}; source.kind = Source::Craft; source.recipe = r; } }
        }
        making_[item] = false;
    }
    cache_[item] = { has, best, source };
    if (!has) return false; *cost = best; if (src) *src = source; return true;
}

bool Evaluate(const Recipe& r, int craft, int level, Pricer& pr, const Opts& o, Eval* out) {
    if (!(r.skillMask & (1 << craft))) return false;
    if (r.keyItem && !o.allowKeyItems) return false;
    const int recipeLevel = r.skill[craft]; const int d = recipeLevel - level;
    const double gain = ExpectedGain(d, level, o.modern); if (gain <= 0) return false;
    double success = SuccessRate(d);
    for (int other = 0; other < kCraftCount; ++other) if (other != craft && (r.skillMask & (1 << other))) {
        const int need = r.skill[other], have = o.skills[other];
        if (need - have > 0) success *= SuccessRate(need - have);
    }
    double ingredients = 0, kept = 0; std::vector<uint16_t> missing;
    for (int i = 0; i < r.nIng; ++i) {
        double c; if (!pr.Cost(r.ing[i].id, &c, nullptr)) { missing.push_back(r.ing[i].id); continue; }
        ingredients += c * r.ing[i].n; kept += c * r.ing[i].n * (1 - LossRate(r.ing[i].id));
    }
    const double crystal = o.crystalPrice[r.crystal - 4096];
    const int sellEach = o.ResultSale(r.result, nullptr);
    const double resultValue = o.sellResults ? (double)sellEach * r.qty : 0;
    const double attempt = crystal + success * (ingredients - resultValue) + (1 - success) * (ingredients - kept);
    out->recipe = &r; out->level = recipeLevel; out->d = d; out->success = success; out->gain = gain; out->attemptCost = attempt;
    out->costPerTenth = attempt / gain; out->synthsPerLevel = 10 / gain; out->missing = std::move(missing);
    return true;
}
void OptionsAt(int craft, int level, Pricer& pr, const Opts& o, std::vector<Eval>* priced, std::vector<Eval>* unpriced) {
    priced->clear(); unpriced->clear();
    for (const Recipe* r : ByCraft(craft)) { Eval e; if (Evaluate(*r, craft, level, pr, o, &e)) (e.missing.empty() ? priced : unpriced)->push_back(std::move(e)); }
    std::stable_sort(priced->begin(), priced->end(), [](const Eval& a, const Eval& b) { return a.costPerTenth < b.costPerTenth; });
    std::stable_sort(unpriced->begin(), unpriced->end(), [](const Eval& a, const Eval& b) { if (a.missing.size() != b.missing.size()) return a.missing.size() < b.missing.size(); return a.d < b.d; });
}

// engine.path
static void Path(int craft, int from, int to, std::shared_ptr<Pricer> pr, std::shared_ptr<Opts> o, int startTenths, std::vector<Segment>* segs, double* total) {
    for (int level = from; level < to; ++level) {
        std::vector<Eval> priced, unpriced; OptionsAt(craft, level, *pr, *o, &priced, &unpriced);
        if (priced.empty()) {
            if (!segs->empty() && segs->back().gap) segs->back().to = level + 1;
            else { Segment s; s.from = level; s.to = level + 1; s.gap = true; segs->push_back(std::move(s)); }
        } else {
            const Eval& best = priced[0];
            const double share = (level == from && startTenths >= 0) ? ((10 - startTenths) / 10.0) : 1.0;
            const double cost = best.costPerTenth * 10 * share, synths = best.synthsPerLevel * share;
            *total += cost;
            if (!segs->empty() && !segs->back().gap && segs->back().option.recipe == best.recipe) { auto& l = segs->back(); l.to = level + 1; l.synths += synths; l.cost += cost; }
            else { Segment s; s.from = level; s.to = level + 1; s.option = best; s.synths = synths; s.cost = cost; s.pricer = pr; s.opts = o; segs->push_back(std::move(s)); }
        }
    }
}
// planner.plan
Plan MakePlan(const Config& cfg, const Player& p, int craft, int target) {
    Plan plan; Opts base = MakeBase(cfg);
    const int level = p.skill[craft]; int from = level;
    while (from < target) {
        const int to = std::min(target, (from / 10 + 1) * 10);
        auto o = std::make_shared<Opts>(At(base, p, craft, from)); auto pr = std::make_shared<Pricer>(*o);
        std::vector<Segment> segs; double cost = 0; Path(craft, from, to, pr, o, from == level ? p.tenths : -1, &segs, &cost);
        plan.total += cost;
        for (Segment& s : segs) {
            if (!plan.segments.empty()) { Segment& l = plan.segments.back();
                if (l.to == s.from && ((l.gap && s.gap) || (!l.gap && !s.gap && l.option.recipe == s.option.recipe))) {
                    l.to = s.to; if (!s.gap) { l.synths += s.synths; l.cost += s.cost; } continue; } }
            plan.segments.push_back(std::move(s));
        }
        from = to;
    }
    return plan;
}
std::vector<ShopLine> Shopping(const Segment& s) {
    std::vector<ShopLine> v; const Eval& o = s.option; const Recipe& r = *o.recipe;
    { ShopLine l{}; l.id = r.crystal; l.qty = (int)std::ceil(s.synths); l.each = s.opts->crystalPrice[r.crystal - 4096]; l.priced = true; l.src.kind = Source::Crystal; v.push_back(l); }
    for (int i = 0; i < r.nIng; ++i) {
        ShopLine l{}; l.id = r.ing[i].id; double c = 0; l.priced = s.pricer->Cost(r.ing[i].id, &c, &l.src); l.each = c;
        const double used = s.synths * r.ing[i].n * (o.success + (1 - o.success) * 0.5); l.qty = (int)std::ceil(used); v.push_back(l);
    }
    return v;
}
std::string DescribeSource(const Source& s, bool has) {
    if (!has) return "no NPC sells this: farm it, buy it, or set your price";
    char buf[512];
    switch (s.kind) {
        case Source::Crystal: return "crystal (your price in Settings)";
        case Source::Custom:  return "your price";
        case Source::Craft:   return std::string("make it: ") + s.recipe->name;
        case Source::Ah:      return "auction house (live price)";
        case Source::Shop: break;
        default: return "";
    }
    const Offer& o = *s.offer; std::string where = std::string(o.npc) + ", " + o.zone;
    auto fameNote = [&]() { return o.fame == FameArea::None ? std::string() : std::string(", ") + fame::AreaLabel(o.fame) + " fame prices"; };
    switch (o.kind) {
        case OfferKind::Shop: { std::string note = fameNote(); const bool loc = o.loc && *o.loc;
            if (loc) return where + " (" + o.loc + note + ")"; if (!note.empty()) return where + " (" + note.substr(2) + ")"; return where; }
        case OfferKind::GuildSupply: std::snprintf(buf, sizeof buf, "%s (%s guild supply%s%d+)", where.c_str(), data::kCraftNames[o.craft - 1], o.rank > 0 ? ", rank " : "", o.rank);
            if (o.rank <= 0) return where + " (" + data::kCraftNames[o.craft - 1] + " guild supply)"; return buf;
        case OfferKind::Regional: return where + " (while " + o.nation + " holds " + o.region + fameNote() + ")";
        case OfferKind::GuildShop: return where + " (guild shop " + (o.hours ? o.hours : "") + ((o.holiday && *o.holiday) ? std::string(", closed ") + o.holiday : std::string()) + ", price varies with stock)";
    }
    return where;
}
} // namespace
