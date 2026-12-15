// Headless test for src/pointsmath.hpp (the points strip's "lvl in H:MM").
#include "pointsmath.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

using namespace farplaneui::pointsmath;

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
    auto Show(std::optional<double> h) -> std::string { return h ? Clock(*h) : std::string("(hidden)"); }
}

int main(void)
{
    // Zero, negative and not-a-number rates hide the segment.
    Check(!HoursToLevel(1000, 2000, 0.0), "a 0 XP/hr rate shows nothing, got " + Show(HoursToLevel(1000, 2000, 0.0)));
    Check(!HoursToLevel(1000, 2000, -50.0), "a negative rate shows nothing");
    Check(!HoursToLevel(1000, 2000, std::numeric_limits<double>::quiet_NaN()), "a NaN rate shows nothing");
    Check(!HoursToLevel(1000, 2000, std::numeric_limits<double>::infinity()), "an infinite rate shows nothing");

    // Exact multiple: 10,000 left at 5,000/hr is two hours.
    Check(Show(HoursToLevel(2000, 12000, 5000.0)) == "2:00", "10,000 left at 5,000/hr should read 2:00, got " + Show(HoursToLevel(2000, 12000, 5000.0)));
    Check(Show(HoursToLevel(0, 4500, 6000.0)) == "0:45", "4,500 left at 6,000/hr should read 0:45, got " + Show(HoursToLevel(0, 4500, 6000.0)));

    // Rounding: minutes round up, so a running countdown never reads 0:00.
    Check(Show(HoursToLevel(11999, 12000, 6000.0)) == "0:01", "1 XP left should read 0:01, got " + Show(HoursToLevel(11999, 12000, 6000.0)));
    Check(Show(HoursToLevel(0, 1001, 1000.0)) == "1:01", "1.001 hours should read 1:01, got " + Show(HoursToLevel(0, 1001, 1000.0)));
    Check(Show(HoursToLevel(0, 1000, 1000.0)) == "1:00", "exactly an hour should read 1:00, not 1:01");

    // Nothing left to earn.
    Check(!HoursToLevel(12000, 12000, 5000.0), "exp == tnl shows nothing");
    Check(!HoursToLevel(13000, 12000, 5000.0), "exp > tnl shows nothing (no unsigned wrap to a huge countdown)");

    // Absurdly slow: over 99 hours hides; exactly 99 shows.
    Check(!HoursToLevel(0, 100000, 1000.0), "100 hours is over the cap and hides");
    Check(Show(HoursToLevel(0, 99000, 1000.0)) == "99:00", "99 hours exactly still shows, got " + Show(HoursToLevel(0, 99000, 1000.0)));

    // Overflow-safe input: the largest counters and rates do not wrap or divide badly.
    const uint32_t big = std::numeric_limits<uint32_t>::max();
    Check(!HoursToLevel(0, big, 1.0), "4 billion XP at 1/hr hides rather than overflowing");
    Check(Show(HoursToLevel(0, big, 1e12)) == "0:01", "a huge rate reads 0:01, got " + Show(HoursToLevel(0, big, 1e12)));
    Check(!HoursToLevel(big, big, 1e12), "max exp at max tnl shows nothing");
    Check(Show(HoursToLevel(0, 1000, std::numeric_limits<double>::denorm_min())) == "(hidden)", "a denormal rate hides");

    std::printf("pointsmath: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
