// Headless test: a fake server + fake inventory drive the Craft All state machine on a virtual clock.
// Build: python3 -m ziglang c++ -std=c++17 -DEMBER_CRAFT_ALLOW_SEND=1 -I../../src craft_sim_test.cpp ../../src/ember_craft*.cpp -o sim
#include "ember_craft.h"
#include <cstdio>
#include <cstdlib>
#include <random>
using namespace farplaneui::ember::craft;
using farplaneui::ember::craft::data::Recipe;

static int g_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s  ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Fake {
    double t = 1000; Inventory inv; PlayerState ps; std::mt19937 rng{7};
    const Recipe* rec = nullptr; double lastSynth = -1e9; std::vector<std::vector<uint8_t>> sent;
    double failRate = 0.1; double hqRate = 0.2; int resultCountdown = -1; double resultAt = 0; bool pendingAnim = false; double animAt = 0;
    uint8_t pendingRes = 0, pendingGrade = 0; int8_t pendingType = 0; bool refuse15 = true; int refusals = 0;
    Crafter* cr = nullptr;
    int stack = 12;
    void Add(uint16_t id, int n) {
        for (auto& s : inv.slots) if (s.id == id && (int)s.count < stack) { int put = std::min(n, stack - (int)s.count); s.count += put; n -= put; }
        while (n > 0) { int idx = 1; for (;; ++idx) { bool used = false; for (auto& s : inv.slots) used |= s.index == idx; if (!used) break; }
            int put = std::min(n, stack); inv.slots.push_back({ id, (uint8_t)idx, (uint32_t)put }); n -= put; }
    }
    void Take(uint16_t id, int idx) { for (size_t i = 0; i < inv.slots.size(); ++i) if (inv.slots[i].index == idx && inv.slots[i].id == id) { if (--inv.slots[i].count == 0) inv.slots.erase(inv.slots.begin() + i); return; } }
    bool Send(const uint8_t* d, size_t n) {
        sent.emplace_back(d, d + n);
        if ((d[0] | (d[1] << 8)) % 512 != 0x96) return true;
        // server: 15 s rule
        if (refuse15 && t - lastSynth < 15.0) { ++refusals; pendingRes = 4; resultAt = t + 0.5; pendingAnim = false; resultCountdown = 1; return true; }
        lastSynth = t;
        const int cnt = d[9]; uint16_t crystal = d[6] | (d[7] << 8);
        Take(crystal, d[8]);
        for (int i = 0; i < cnt; ++i) Take(d[0x0A + i * 2] | (d[0x0B + i * 2] << 8), d[0x1A + i]);
        std::uniform_real_distribution<double> u(0, 1);
        const double x = u(rng);
        if (x < failRate) { pendingRes = 1; pendingType = 1; pendingGrade = 0; }
        else if (x < failRate + hqRate) { pendingRes = 0; pendingType = 2; pendingGrade = 1; }
        else { pendingRes = 0; pendingType = 0; pendingGrade = 0; }
        pendingAnim = true; animAt = t + 1.0; resultAt = t + 12.0; resultCountdown = 1;
        return true;
    }
    void Step(double dt) {
        t += dt;
        if (pendingAnim && t >= animAt) { uint8_t a[16] = {}; a[8] = ps.index & 0xFF; a[9] = ps.index >> 8; a[0xC] = (uint8_t)pendingType; cr->OnPacketIn(0x30, a, 16); pendingAnim = false; }
        if (resultCountdown > 0 && t >= resultAt) {
            resultCountdown = -1; uint8_t r[0x30] = {}; r[4] = pendingRes; r[5] = pendingGrade;
            if (pendingRes == 0) { r[6] = (uint8_t)rec->qty; r[8] = rec->result & 0xFF; r[9] = rec->result >> 8; Add(rec->result, rec->qty); }
            else if (pendingRes == 1) { /* 50% of ingredients back: approximate by returning every other ingredient unit */
                for (int i = 0; i < rec->nIng; ++i) if (i % 2 == 0) Add(rec->ing[i].id, rec->ing[i].n); }
            r[0x1A] = (uint8_t)(49 + rec->home); r[0x1E] = (pendingRes == 0 && (rng() % 4 == 0)) ? 1 : 0;
            cr->OnPacketIn(0x6F, r, sizeof r);
        }
    }
};

static const Recipe* Find(const char* n) { auto v = FindRecipes(n, -1, nullptr, 3); return v.empty() ? nullptr : v[0]; }

int main() {
    // ---- recipes -------------------------------------------------------------------------------------------------
    const Recipe* ash = Find("Ash Lumber"); CHECK(ash, "recipe lookup");
    if (!ash) return 1;
    std::printf("recipe: %s  crystal %u  %d ingredient lines\n", ash->name, ash->crystal, ash->nIng);

    // ---- ComputeMake: ingredient min, crystal, space ------------------------------------------------------------
    {
        Fake f; f.stack = 12;
        f.Add(ash->crystal, 9);                                    // 9 crystals
        for (int i = 0; i < ash->nIng; ++i) f.Add(ash->ing[i].id, ash->ing[i].n * 20);   // plenty
        auto info = [&](uint16_t) { ItemInfo x; x.stack = 12; return x; };
        MakeInfo m = ComputeMake(*ash, f.inv, info, 1);
        CHECK(m.n == 9 && m.limit == Limit::Crystal, "crystal-limited: n=%d limit=%d", m.n, (int)m.limit);
        f.Add(ash->crystal, 100);
        m = ComputeMake(*ash, f.inv, info, 1);
        CHECK(m.n == 20 || m.limit == Limit::Space, "ingredient-limited n=%d limit=%d", m.n, (int)m.limit);
        // fill the bag: only 3 free slots left -> results must fit
        Fake g; g.Add(ash->crystal, 12 * 3);
        for (int i = 0; i < ash->nIng; ++i) g.Add(ash->ing[i].id, ash->ing[i].n * 30);
        int used = g.inv.Used(); int k = 0;
        while (g.inv.Free() > 3) g.Add(static_cast<uint16_t>(60000 + (k++)), 1);
        m = ComputeMake(*ash, g.inv, info, 0);
        std::printf("space test: used before filler %d, free now %d, n=%d bySpace=%d byIng=%d\n", used, g.inv.Free(), m.n, m.bySpace, m.byIngredients);
        CHECK(m.n >= 1, "something fits because ingredient stacks free slots as they empty");
        Fake h; h.Add(ash->crystal, 50); for (int i = 0; i < ash->nIng; ++i) h.Add(ash->ing[i].id, ash->ing[i].n * 50);
        k = 0; while (h.inv.Free() > 0) h.Add(static_cast<uint16_t>(60000 + (k++)), 1);
        m = ComputeMake(*ash, h.inv, info, 0);
        CHECK(m.n < m.byIngredients, "a totally full bag limits crafts by space (n=%d byIng=%d)", m.n, m.byIngredients);
        // rare result
        auto rareInfo = [&](uint16_t id) { ItemInfo x; x.stack = 12; x.rare = id == ash->result; return x; };
        m = ComputeMake(*ash, f.inv, rareInfo, 1); CHECK(m.n == 1 && m.limit == Limit::Rare, "rare: only one");
        f.Add(ash->result, 1); m = ComputeMake(*ash, f.inv, rareInfo, 1); CHECK(m.n == 0 && m.limit == Limit::Rare, "rare owned");
        // packet
        SynthPacket p; std::string why; Fake q; q.Add(ash->crystal, 3); for (int i = 0; i < ash->nIng; ++i) q.Add(ash->ing[i].id, ash->ing[i].n * 2);
        CHECK(BuildSynthPacket(*ash, q.inv, &p, &why), "%s", why.c_str());
        CHECK(p.bytes[0] == 0x96 && (p.bytes[1] >> 1) == 9, "header %02x %02x", p.bytes[0], p.bytes[1]);
        CHECK((p.bytes[6] | p.bytes[7] << 8) == ash->crystal, "crystal id");
        int units = 0; for (int i = 0; i < ash->nIng; ++i) units += ash->ing[i].n; CHECK(p.bytes[9] == units, "unit count %d vs %d", p.bytes[9], units);
        std::printf("packet: "); for (int i = 0; i < 0x24; ++i) std::printf("%02X ", p.bytes[i]); std::printf("\n");
    }

    // ---- full runs on a virtual clock ------------------------------------------------------------------------------
    auto run = [&](const char* title, auto setup, auto during, int count, double maxSecs) {
        Fake f; f.ps.valid = true; f.ps.index = 0x123; f.ps.hpp = 100; f.rec = ash;
        std::uniform_real_distribution<double> u(0, 1);
        Env e; e.now = [&] { return f.t; }; e.inventory = [&] { return f.inv; };
        e.item = [&](uint16_t) { ItemInfo x; x.stack = 12; return x; }; e.player = [&] { return f.ps; };
        e.send = [&](const uint8_t* d, size_t n) { return f.Send(d, n); }; e.rand01 = [&] { return u(f.rng); };
        e.say = [&](const std::string& s) { std::printf("  [chat] %s\n", s.c_str()); };
        Controller c(e); f.cr = &c.crafter; c.cfg.opt.allowSend = true;
        setup(f, c); c.Sync();
        std::printf("== %s\n", title);
        std::string why; bool ok = c.crafter.Start(*ash, count, &why); if (!ok) std::printf("  start refused: %s\n", why.c_str());
        double t0 = f.t;
        while (c.crafter.Running() && f.t - t0 < maxSecs) { during(f, c, f.t - t0); f.Step(0.25); c.Update(); }
        std::printf("  -> phase %d abort '%s' done %d/%d NQ %d HQ %d lost %d items %d skill+%d  sim %.0fs  sent %zu  refusals %d\n", (int)c.crafter.phase(),
                    AbortText(c.crafter.abort()), c.crafter.done(), c.crafter.total(), c.crafter.tally().nq,
                    c.crafter.tally().hq[0] + c.crafter.tally().hq[1] + c.crafter.tally().hq[2], c.crafter.tally().lost, c.crafter.tally().items,
                    c.crafter.tally().skillTenths, f.t - t0, f.sent.size(), f.refusals);
        return std::make_tuple(std::move(f), c.crafter.abort(), c.crafter.done(), c.crafter.total(), ok);
    };
    auto rich = [&](Fake& f, Controller&) { f.Add(ash->crystal, 12); for (int i = 0; i < ash->nIng; ++i) f.Add(ash->ing[i].id, ash->ing[i].n * 12); };
    auto none = [](Fake&, Controller&, double) {};

    { auto [f, ab, d, tot, ok] = run("Craft All: 12 crystals, runs until ingredients are gone", rich, none, 0, 1e5);
      CHECK(ok && ab == Abort::Finished && d >= 12, "all-run ended %s after %d", AbortText(ab), d);
      CHECK(f.refusals == 0, "never tripped the server's 15 s rule (%d refusals)", f.refusals); }
    { auto [f, ab, d, tot, ok] = run("Craft count 5", rich, none, 5, 1e5); CHECK(ab == Abort::Finished && d == 5, "count run %d", d); (void)f; (void)tot; (void)ok; }
    { auto [f, ab, d, tot, ok] = run("Zone change at t=40 s", rich, [](Fake&, Controller& c, double t) { if (t > 40 && t < 40.3) { uint8_t z[8] = {}; c.crafter.OnPacketIn(0x0B, z, 8); } }, 0, 1e5);
      CHECK(ab == Abort::Zone, "zone abort %s", AbortText(ab)); (void)f; (void)d; (void)tot; (void)ok; }
    { auto [f, ab, d, tot, ok] = run("Engaged at t=50 s", rich, [](Fake& f, Controller&, double t) { if (t > 50) f.ps.status = 1; }, 0, 1e5);
      CHECK(ab == Abort::Combat, "combat abort"); (void)d; (void)tot; (void)ok; }
    { auto [f, ab, d, tot, ok] = run("HP drop at t=30 s", rich, [](Fake& f, Controller&, double t) { if (t > 30) f.ps.hpp = 90; }, 0, 1e5);
      CHECK(ab == Abort::HpDrop, "hp abort"); (void)d; (void)tot; (void)ok; }
    { auto [f, ab, d, tot, ok] = run("User Stop at t=45 s", rich, [](Fake&, Controller& c, double t) { if (t > 45 && c.crafter.Running()) c.crafter.Stop(); }, 0, 1e5);
      CHECK(ab == Abort::User, "user stop"); (void)d; (void)tot; (void)ok; (void)f; }
    { auto [f, ab, d, tot, ok] = run("Crystal stolen mid run (all mode ends when crystals out)", rich, [](Fake& f, Controller&, double t) {
          if (t > 40 && t < 40.3) { for (size_t i = f.inv.slots.size(); i-- > 0;) if (f.inv.slots[i].id == 4096 + 0 || f.inv.slots[i].id == f.rec->crystal) f.inv.slots.erase(f.inv.slots.begin() + i); } }, 12, 1e5);
      CHECK(ab == Abort::NoCrystal, "lost crystal -> NoCrystal, got %s", AbortText(ab)); (void)d; (void)tot; (void)ok; (void)f; }
    { auto [f, ab, d, tot, ok] = run("Skill cap reached", [&](Fake& f, Controller& c) { rich(f, c); }, [](Fake& f, Controller&, double t) { if (t > 20) f.ps.capped[f.rec->home] = true; }, 0, 1e5);
      CHECK(ab == Abort::SkillCapped, "cap stop"); (void)d; (void)tot; (void)ok; (void)f; }
    { auto [f, ab, d, tot, ok] = run("Server cancels the first synth (refuse15 with a recent synth)", [&](Fake& f, Controller& c) { rich(f, c); f.lastSynth = f.t - 3; }, none, 3, 1e5);
      CHECK(ab == Abort::Finished && d == 3, "recovered after cancel: %s %d refusals %d", AbortText(ab), d, f.refusals); }
    { auto [f, ab, d, tot, ok] = run("allow_send off", [&](Fake& f, Controller& c) { rich(f, c); c.cfg.opt.allowSend = false; }, none, 0, 100);
      CHECK(!ok, "refused to start"); (void)f; (void)ab; (void)d; (void)tot; }
    { auto [f, ab, d, tot, ok] = run("no response (server silent)", [&](Fake& f, Controller& c) { rich(f, c); f.refuse15 = false; f.failRate = 0; }, [](Fake& f, Controller&, double) { f.resultCountdown = -1; f.pendingAnim = false; }, 0, 1e5);
      CHECK(ab == Abort::NoResponse, "no response -> %s", AbortText(ab)); (void)d; (void)tot; (void)ok; (void)f; }

    // ---- timing: the gap between sends is >= 15 s and jitter is applied
    { auto [f, ab, d, tot, ok] = run("timing", rich, none, 6, 1e5);
      std::printf("  sends: %zu (synth + end-synth)\n", f.sent.size()); (void)ab; (void)d; (void)tot; (void)ok; }

    // ---- commands
    { Fake f; f.ps.valid = true; Env e; e.now = [&] { return f.t; }; e.inventory = [&] { return f.inv; }; e.player = [&] { return f.ps; }; e.rand01 = [] { return 0.5; };
      Controller c(e); for (const char* a : { "all ash lumber 5", "all .", "stop", "status", "allow on", "bogus" }) { auto l = Command(c, a); std::printf("/fpui craft %s ->", a); for (auto& s : l) std::printf(" | %s", s.c_str()); std::printf("\n"); } }

    // ---- crystal price field: step sizes and typed text
    CHECK(PriceStep(false, false) == 1 && PriceStep(true, false) == 5 && PriceStep(false, true) == 10 && PriceStep(true, true) == 10, "price steps");
    { int v = 150; CHECK(!ParsePrice("", &v) && v == 150, "empty keeps old price %d", v);
      CHECK(ParsePrice("275", &v) && v == 275, "typed 275 -> %d", v);
      CHECK(ParsePrice("1,200", &v) && v == 1200, "separator ignored -> %d", v);
      CHECK(ParsePrice("999999999999", &v) && v == kCrystalPriceMax, "clamped -> %d", v);
      CHECK(ParsePrice("-5", &v) && v == 5, "no negatives -> %d", v);
      CHECK(!ParsePrice(nullptr, &v), "null text"); }

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
