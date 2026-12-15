// Headless test for src/killcount.hpp (the DPS meter's kill counter).
#include "killcount.hpp"

#include <cstdio>
#include <string>

using namespace farplaneui::kills;

namespace
{
    int failures = 0, checks = 0;
    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::printf("FAIL: %s\n", what.c_str());
        }
    }
}

int main(void)
{
    Counter c;
    c.Set(Parse("120")); // typed in to start at
    Check(c.Count() == 120, "starts at the typed number");
    Check(c.OnMessage(6, 0x01000123, true, 10.0) && c.Count() == 121, "a defeat counts one");
    Check(!c.OnMessage(6, 0x01000123, true, 11.0) && c.Count() == 121, "the same defeat twice counts once");
    Check(c.OnMessage(6, 0x01000124, true, 11.5) && c.Count() == 122, "the next monster counts");
    Check(!c.OnMessage(6, 0x01000125, false, 12.0) && c.Count() == 122, "someone else's kill doesn't count");
    Check(!c.OnMessage(20, 0x01000126, true, 13.0) && c.Count() == 122, "only the defeat message");
    Check(!c.OnMessage(6, 0, true, 14.0), "no target, no count");
    Check(c.OnMessage(6, 0x01000123, true, 30.0) && c.Count() == 123, "the same id later is a new monster (it respawned)");

    Check(Parse("") == 0 && Parse("0") == 0, "empty or 0 reads 0");
    Check(Parse("1,234") == 1234 && Parse(" 42 ") == 42, "only the digits");
    Check(Parse("99999999999") == kMax, "capped");
    c.Set(kMax);
    c.OnMessage(6, 0x01000200, true, 40.0);
    Check(c.Count() == kMax, "never past the cap");

    std::printf("killcount: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
