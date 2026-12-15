#include "jobline.hpp"
#include <cstdio>
#include <cstdlib>

using farplaneui::jobline::Spaced;

static void Check(bool ok, const char* label)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", label);
        std::exit(1);
    }
}

int main()
{
    Check(Spaced("NIN75/WAR37") == "NIN 75 / WAR 37", "main and support job");
    Check(Spaced("RDM34/WHM17") == "RDM 34 / WHM 17", "two-digit levels");
    Check(Spaced("WHM7/BLM3") == "WHM 7 / BLM 3", "one-digit levels");
    Check(Spaced("PLD75") == "PLD 75", "no support job");
    Check(Spaced("").empty(), "no job yet");
    Check(Spaced("pet") == "pet", "no level");
    std::puts("jobline: all checks passed");
    return 0;
}
