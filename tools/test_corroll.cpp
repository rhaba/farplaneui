// Headless checks for cor::PowerAt (src/corroll.hpp): a roll's effect at each total, and nothing outside 1..11.
#include "corroll.hpp"

#include <cstdio>

using namespace farplaneui::cor;

static int failures = 0;
static void Check(bool ok, const char* expected)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: expected %s\n", expected);
        ++failures;
    }
}

int main()
{
    const Roll& fighters = kRolls[0]; // Fighter's Roll: 2, 2, 3, 4, 12, 5, 6, 7, 1, 9, 18
    Check(PowerAt(fighters, 1) == 2, "a total of 1 to give the first power");
    Check(PowerAt(fighters, 5) == 12, "a total of 5 to give the fifth power (lucky)");
    Check(PowerAt(fighters, 11) == 18, "a total of 11 to give the last power");
    Check(PowerAt(fighters, 0) == 0, "no roll (0) to give no effect, not the first power");
    Check(PowerAt(fighters, 12) == 0, "a bust (12) to give no effect, not the last power");
    Check(PowerAt(fighters, -1) == 0, "a negative total to give no effect");
    if (failures != 0)
        return 1;
    std::printf("corroll: all checks passed\n");
    return 0;
}
