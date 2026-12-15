// Tests for src/aggrocolor.hpp: the server's "too weak to aggro" rule and the nameplate colour it picks.
#include "aggrocolor.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
    auto Mob(bool aggressive, int minLevel, int maxLevel) -> farplaneui::aggro::MobFacts
    {
        farplaneui::aggro::MobFacts m;
        m.known = true, m.aggressive = aggressive, m.minLevel = minLevel, m.maxLevel = maxLevel;
        return m;
    }
} // namespace

int main()
{
    namespace ag = farplaneui::aggro;
    using ag::Stance;

    // GetBaseExp reads the table by level difference and your level's bracket.
    Check(ag::BaseExp(1, 1) == 200, "an even match at 1 is worth 200 (row 0)");
    Check(ag::BaseExp(75, 60) == 112, "level 60 at 75 is row -15, bracket 71-75: 112");
    Check(ag::BaseExp(75, 55) == 60, "level 55 at 75 is row -20, bracket 71-75: 60");
    Check(ag::BaseExp(75, 54) == 0, "level 54 at 75 is row -21, bracket 71-75: 0");
    Check(ag::BaseExp(99, 70) == 36, "level 70 at 99 is row -29, bracket 96-100: 36");
    Check(ag::BaseExp(150, 140) == ag::BaseExp(99, 140), "your level is capped at 99");
    Check(ag::BaseExp(10, 90) == 800, "a difference past +15 reads the +15 row");
    Check(ag::BaseExp(0, 10) == 0, "an unknown level gives nothing");

    // Too weak is not a fixed gap: the table's 60 step, and Incredibly Easy Prey from level 56.
    Check(!ag::TooWeak(75, 55), "at 75 a level 55 mob still aggroes (60 exp is Easy Prey)");
    Check(ag::TooWeak(75, 54), "at 75 a level 54 mob is too weak");
    Check(!ag::TooWeak(99, 56), "at 99 a level 56 mob gives 14 exp, Incredibly Easy Prey: it aggroes");
    Check(ag::TooWeak(99, 55), "at 99 a level 55 mob gives nothing: too weak");
    Check(!ag::TooWeak(10, 2), "at 10 a level 2 mob gives 60: not too weak");
    Check(ag::TooWeak(10, 1), "at 10 a level 1 mob gives 0: too weak");
    Check(ag::TooWeak(30, 19), "at 30 a level 19 mob gives 0 (row -11, bracket 26-30): too weak");
    Check(!ag::TooWeak(30, 20), "at 30 a level 20 mob gives 80 (row -10): it aggroes");
    Check(!ag::TooWeak(0, 5) && !ag::TooWeak(50, 0), "an unknown level is never too weak");

    // The colour rule.
    Check(ag::Classify(ag::MobFacts{}, 75, false) == Stance::Unknown, "not in our data: grey");
    Check(ag::Classify(Mob(true, 60, 62), 75, false) == Stance::Attacks, "aggressive, strong enough: red");
    Check(ag::Classify(Mob(false, 60, 62), 75, false) == Stance::Ignores, "passive: green");
    Check(ag::Classify(Mob(true, 40, 44), 75, false) == Stance::Ignores, "aggressive but too weak: green");
    Check(ag::Classify(Mob(true, 40, 44), 75, true) == Stance::Attacks, "too weak, but you are resting: red");
    Check(ag::Classify(Mob(true, 50, 56), 75, false) == Stance::Attacks, "a range whose top can aggro: red");
    Check(ag::Classify(Mob(true, 50, 54), 75, false) == Stance::Ignores, "a range whose top is too weak: green");
    Check(ag::Classify(Mob(true, 0, 0), 75, false) == Stance::Attacks, "aggressive with no level: red");

    ag::MobFacts nm = Mob(true, 70, 72);
    nm.notorious = true;
    Check(ag::Classify(nm, 75, false) == Stance::NmAttacks, "an NM that aggroes: orange");
    nm.aggressive = false;
    Check(ag::Classify(nm, 75, false) == Stance::NmIgnores, "a passive NM: gold");
    nm.aggressive = true, nm.minLevel = nm.maxLevel = 20;
    Check(ag::Classify(nm, 75, false) == Stance::NmIgnores, "a too-weak NM: gold");

    ag::MobFacts ph = Mob(true, 60, 62);
    ph.placeholder = true;
    Check(ag::Classify(ph, 75, false) == Stance::Placeholder, "a placeholder: purple, whatever it does");
    ph.notorious = true;
    Check(ag::Classify(ph, 75, false) == Stance::NmAttacks, "an NM is shown as an NM even if it is on a PH list");

    // Every stance has its own colour.
    const Stance all[] = {Stance::Unknown, Stance::Attacks, Stance::Ignores, Stance::NmAttacks, Stance::NmIgnores, Stance::Placeholder};
    for (const Stance a : all)
        for (const Stance b : all)
            if (a != b && ag::ColorOf(a) == ag::ColorOf(b))
                Check(false, "two stances share a colour; the plates could not tell them apart");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d aggrocolor check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    // Con (the /check rating), Phoenix's thresholds. At 75: a 75 is Even Match, 76 Tough, 55 Easy Prey, 54 Too Weak.
    // Below 60 exp is Too Weak, except Incredibly Easy Prey (exp >= 1 and level >= 56): at 99 a 56 is that.
    Check(ag::ConOf(75, 75) == ag::Con::EvenMatch, "con: even match");
    Check(ag::ConOf(75, 76) == ag::Con::Tough, "con: +1 is tough");
    Check(ag::ConOf(75, 78) == ag::Con::Tough && ag::ConOf(75, 82) == ag::Con::VeryTough, "con: +3 (300) tough, +7 (360) very tough");
    Check(ag::ConOf(30, 40) == ag::Con::IncrediblyTough, "con: +10 incredibly tough");
    Check(ag::ConOf(75, 74) == ag::Con::DecentChallenge, "con: -1 decent challenge");
    Check(ag::ConOf(75, 65) == ag::Con::EasyPrey, "con: -10 easy prey");
    Check(ag::ConOf(75, 30) == ag::Con::TooWeak, "con: far below");
    Check(ag::ConOf(0, 30) == ag::Con::Unknown && ag::ConOf(30, 0) == ag::Con::Unknown, "con: unknown levels");
    Check(ag::ConOf(75, 55) == ag::Con::EasyPrey && ag::ConOf(75, 54) == ag::Con::TooWeak, "con: 55 easy prey, 54 too weak at 75");
    Check(ag::ConOf(99, 56) == ag::Con::IncrediblyEasyPrey, "con: IEP at 56+");
    // The con and the aggro rule agree: too weak to aggro <=> Too Weak.
    for (int me = 1; me <= 99; ++me)
        for (int mob = 1; mob <= 120; ++mob)
            if (ag::TooWeak(me, mob) != (ag::ConOf(me, mob) == ag::Con::TooWeak))
            {
                Check(false, "con Too Weak matches TooWeak()");
                me = 100;
                break;
            }
    Check(std::string(ag::ConName(ag::Con::Tough)) == "TOUGH", "con name");

    std::printf("aggrocolor: all checks passed\n");
    return EXIT_SUCCESS;
}
