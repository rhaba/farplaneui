/**
 * Equivalence test for src/action.hpp (the shared 0x028 decoder).
 *
 * Compares action::Decode against a reference that uses the modules' original bit-by-bit reader and
 * their original target / action walk (as in mod_dps.cpp, mod_mobfx.cpp, mod_combattext.cpp). Runs
 * on random packets of random length, including truncated ones, plus packets shaped like real actions.
 *
 * Build and run (x86 Developer Command Prompt, from the repo root):
 *   cl /nologo /std:c++17 /EHsc /W4 /O2 /Isrc tools\test_action.cpp /Fe:out\test_action.exe && out\test_action.exe
 * Exit code 0 = every packet matched.
 */

#include "action.hpp"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace farplaneui;

namespace
{
    // The modules' original reader: one bit at a time, stopping at the first bit past the end.
    auto RefBits(const uint8_t* d, uint32_t size, uint32_t pos, uint32_t count) -> uint32_t
    {
        uint32_t v = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t b = pos + i;
            if (b / 8 >= size)
                break;
            v |= static_cast<uint32_t>((d[b / 8] >> (b % 8)) & 1u) << i;
        }
        return v;
    }

    int failures = 0;

    void Check(bool ok, const char* what, uint32_t seed, uint32_t got, uint32_t want)
    {
        if (ok)
            return;
        if (++failures <= 20)
            std::printf("MISMATCH seed=%u %s: got %u want %u\n", seed, what, got, want);
    }
#define EQ(field, ref) Check((field) == (ref), #field, seed, static_cast<uint32_t>(field), static_cast<uint32_t>(ref))

    // Reference walk, written the way the modules wrote it, checked against the decoded packet.
    void Compare(const uint8_t* d, uint32_t size, const action::Packet& p, uint32_t seed)
    {
        EQ(p.actor, RefBits(d, size, 40, 32));
        EQ(p.targetCount, RefBits(d, size, 72, 6));
        EQ(p.category, RefBits(d, size, 82, 4));
        EQ(p.param, RefBits(d, size, 86, 16));
        EQ(p.paramWide, RefBits(d, size, 86, 17));
        EQ(p.recast, RefBits(d, size, 118, 32));
        // Fixed-offset first target / action (mod_crankwatch, mod_skillchain, mod_castbar style).
        EQ(p.firstTargetId, RefBits(d, size, 150, 32));
        EQ(p.firstAction.param, RefBits(d, size, 213, 17));
        EQ(p.firstAction.message, RefBits(d, size, 230, 10));
        {
            const uint32_t pos = 186 + 27 + 17 + 10 + 31; // mod_crankwatch: flag at pos, kind at pos + 1
            const bool add     = RefBits(d, size, pos, 1) != 0;
            EQ(p.firstAction.hasAdd, add);
            if (add)
            {
                EQ(p.firstAction.addKind, RefBits(d, size, pos + 1, 6));
                EQ(p.firstAction.addParam, RefBits(d, size, pos + 11, 17));
                EQ(p.firstAction.addMessage, RefBits(d, size, pos + 28, 10));
            }
        }

        const uint32_t targets = RefBits(d, size, 72, 6);
        uint32_t pos = 150, t = 0, n = 0;
        for (; t < targets && pos / 8 < size; ++t)
        {
            Check(t < p.targetsDecoded, "target present", seed, t, p.targetsDecoded);
            if (t >= p.targetsDecoded)
                return;
            const action::Target& tg = p.targets[t];
            EQ(tg.id, RefBits(d, size, pos, 32));
            const uint32_t actions = RefBits(d, size, pos + 32, 4);
            EQ(tg.declared, actions);
            pos += 36;
            uint32_t a = 0;
            for (; a < actions && pos / 8 < size; ++a, ++n)
            {
                Check(a < tg.count, "action present", seed, a, tg.count);
                if (a >= tg.count)
                    return;
                const action::Action& x = p.ActionOf(tg, a);
                EQ(x.reaction, RefBits(d, size, pos, 5));
                EQ(x.animation, RefBits(d, size, pos + 5, 12));
                EQ(x.effect, RefBits(d, size, pos + 17, 7));
                EQ(x.stagger, RefBits(d, size, pos + 24, 3));
                pos += 5 + 12 + 7 + 3;
                EQ(x.param, RefBits(d, size, pos, 17));
                pos += 17;
                EQ(x.message, RefBits(d, size, pos, 10));
                pos += 10 + 31;
                const bool add = RefBits(d, size, pos++, 1) != 0;
                EQ(x.hasAdd, add);
                if (add)
                {
                    EQ(x.addKind, RefBits(d, size, pos, 6));
                    pos += 10;
                    EQ(x.addParam, RefBits(d, size, pos, 17));
                    pos += 17;
                    EQ(x.addMessage, RefBits(d, size, pos, 10));
                    pos += 10;
                }
                const bool spikes = RefBits(d, size, pos++, 1) != 0;
                EQ(x.hasSpikes, spikes);
                if (spikes)
                {
                    EQ(x.spikesKind, RefBits(d, size, pos, 10));
                    EQ(x.spikesParam, RefBits(d, size, pos + 10, 14));
                    EQ(x.spikesMessage, RefBits(d, size, pos + 24, 10));
                    pos += 10 + 14 + 10;
                }
            }
            EQ(tg.count, a);
        }
        EQ(p.targetsDecoded, t);
        EQ(p.actionsDecoded, n);
    }

    // Sets count bits at pos (LSB first).
    void Put(std::vector<uint8_t>& d, uint32_t pos, uint32_t count, uint32_t value)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t b = pos + i;
            if (b / 8 >= d.size())
                d.resize(b / 8 + 1, 0);
            if ((value >> i) & 1u)
                d[b / 8] |= static_cast<uint8_t>(1u << (b % 8));
            else
                d[b / 8] &= static_cast<uint8_t>(~(1u << (b % 8)));
        }
    }

    // A well-formed action packet with random content; flags for procs and spikes set at random.
    auto Shaped(std::mt19937& rng) -> std::vector<uint8_t>
    {
        std::vector<uint8_t> d(19, 0);
        auto r = [&](uint32_t bits) { return bits >= 32 ? rng() : rng() & ((1u << bits) - 1u); };
        Put(d, 40, 32, r(32));
        const uint32_t targets = 1 + rng() % 8;
        Put(d, 72, 6, targets);
        Put(d, 82, 4, r(4));
        Put(d, 86, 16, rng() % 2 ? 24931u : r(16));
        Put(d, 118, 32, r(32));
        uint32_t pos = 150;
        for (uint32_t t = 0; t < targets; ++t)
        {
            Put(d, pos, 32, r(32));
            const uint32_t actions = 1 + rng() % 4;
            Put(d, pos + 32, 4, actions);
            pos += 36;
            for (uint32_t a = 0; a < actions; ++a)
            {
                Put(d, pos, 27 + 17 + 10, r(32));
                Put(d, pos + 27, 17, r(17));
                Put(d, pos + 44, 10, r(10));
                Put(d, pos + 54, 31, r(31));
                pos += 85;
                const bool add = rng() % 3 == 0, spikes = rng() % 5 == 0;
                Put(d, pos++, 1, add ? 1u : 0u);
                if (add)
                    Put(d, pos, 10, r(10)), Put(d, pos + 10, 17, r(17)), Put(d, pos + 27, 10, r(10)), pos += 37;
                Put(d, pos++, 1, spikes ? 1u : 0u);
                if (spikes)
                    Put(d, pos, 10, r(10)), Put(d, pos + 10, 14, r(14)), Put(d, pos + 24, 10, r(10)), pos += 34;
            }
        }
        d.resize((pos + 7) / 8 + rng() % 4, 0);
        return d;
    }
} // namespace

int main()
{
    std::mt19937 rng(12345);
    static action::Packet p; // large: keep it off the stack
    uint32_t packets = 0;

    // Random bytes of every length 0..600 (truncation everywhere).
    for (uint32_t seed = 0; seed < 200000; ++seed)
    {
        std::vector<uint8_t> d(rng() % 601);
        for (auto& b : d)
            b = static_cast<uint8_t>(rng());
        action::Decode(d.data(), static_cast<uint32_t>(d.size()), p);
        Compare(d.data(), static_cast<uint32_t>(d.size()), p, seed);
        ++packets;
    }
    // Well-formed packets, whole and cut short at every byte.
    for (uint32_t seed = 0; seed < 3000; ++seed)
    {
        const std::vector<uint8_t> full = Shaped(rng);
        for (uint32_t cut = 0; cut <= full.size(); ++cut)
        {
            action::Decode(full.data(), cut, p);
            Compare(full.data(), cut, p, 1000000 + seed);
            ++packets;
        }
    }
    // Null data must read as all zero.
    action::Decode(nullptr, 100, p);
    Check(p.actor == 0 && p.targetsDecoded == 0 && p.actionsDecoded == 0, "null data", 0, p.actor, 0);
    // ReadBits against the reference on every offset / width.
    {
        std::vector<uint8_t> d(64);
        for (auto& b : d)
            b = static_cast<uint8_t>(rng());
        for (uint32_t size = 0; size <= 64; ++size)
            for (uint32_t pos = 0; pos < 64 * 8 + 16; ++pos)
                for (uint32_t count = 1; count <= 32; ++count)
                    Check(action::ReadBits(d.data(), size, pos, count) == RefBits(d.data(), size, pos, count), "ReadBits", pos * 100 + count,
                          action::ReadBits(d.data(), size, pos, count), RefBits(d.data(), size, pos, count));
    }

    std::printf("%u packets compared, %d mismatches\n", packets, failures);
    return failures == 0 ? 0 : 1;
}
