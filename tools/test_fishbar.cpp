// Tests for src/fishbar.hpp: turning the client's fishing struct into what the fatigue bar shows.
#include "fishbar.hpp"

#include <cmath>
#include <cstdio>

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
    auto Near(double a, double b) -> bool { return std::fabs(a - b) < 1e-4; }
} // namespace

int main()
{
    namespace fb = farplaneui::fishbar;
    int32_t f[fb::kFieldCount] = {};

    // A fight in progress: max 400, live 300, shown 320, 30 s left.
    f[fb::kMax] = 400, f[fb::kLive] = 300, f[fb::kShown] = 320, f[fb::kTimeLeft] = 30 * 60;
    fb::View v = fb::Interpret(f, fb::kFieldCount, false);
    Check(v.valid, "a normal fight is valid");
    Check(Near(v.live, 0.75) && Near(v.shown, 0.8), "fractions of max");
    Check(Near(v.secondsLeft, 30.0), "time left in seconds");
    Check(!v.exhausted && !v.warning && !v.gold, "no flags");
    Check(v.max == 400 && v.liveRaw == 300, "raw numbers kept");

    // Under the game's 7-second warning (0x1A4 ticks).
    f[fb::kTimeLeft] = fb::kWarnTicks - 1;
    Check(fb::Interpret(f, fb::kFieldCount, false).warning, "warning below 7 s");
    f[fb::kTimeLeft] = fb::kWarnTicks;
    Check(!fb::Interpret(f, fb::kFieldCount, false).warning, "no warning at exactly 7 s");
    f[fb::kTimeLeft] = 0;
    v = fb::Interpret(f, fb::kFieldCount, false);
    Check(v.valid && !v.warning && v.secondsLeft == 0.0, "time out: still valid, no countdown");

    // Exhausted fish.
    f[fb::kTimeLeft] = 600, f[fb::kLive] = 0, f[fb::kShown] = 12;
    v = fb::Interpret(f, fb::kFieldCount, true);
    Check(v.valid && v.exhausted && v.live == 0.0f, "exhausted at 0");
    Check(v.gold, "gold arrow passed through");

    // Garbage (a freed or wrong struct) draws nothing.
    int32_t g[fb::kFieldCount] = {};
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "all zero");
    g[fb::kMax] = 400, g[fb::kLive] = 401, g[fb::kShown] = 100, g[fb::kTimeLeft] = 600;
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "live above max");
    g[fb::kLive] = -1;
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "negative live");
    g[fb::kLive] = 100, g[fb::kShown] = 500;
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "shown above max");
    g[fb::kShown] = 100, g[fb::kMax] = 0x10000, g[fb::kLive] = 100;
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "max above 0xFFFF");
    g[fb::kMax] = 400, g[fb::kTimeLeft] = 60 * 60 * 60 + 1;
    Check(!fb::Interpret(g, fb::kFieldCount, false).valid, "over an hour left");
    g[fb::kTimeLeft] = 600;
    Check(fb::Interpret(g, fb::kFieldCount, false).valid, "fixed up: valid again");
    Check(!fb::Interpret(nullptr, fb::kFieldCount, false).valid, "null");
    Check(!fb::Interpret(g, fb::kFieldCount - 1, false).valid, "short read");

    // Pattern cross-check.
    Check(fb::Agree(0x1234, 0x1234) == 0x1234, "patterns agree");
    Check(fb::Agree(0x1234, 0x1238) == 0, "patterns disagree");
    Check(fb::Agree(0, 0) == 0, "neither found");
    Check(fb::Agree(0x1234, 0) == 0, "only one found");

    // Fishing statuses (Phoenix animation enum) and the compass fold.
    Check(fb::IsFishingStatus(56) && fb::IsFishingStatus(57) && fb::IsFishingStatus(62), "new fishing 56-62");
    Check(fb::IsFishingStatus(38) && fb::IsFishingStatus(43) && fb::IsFishingStatus(50) && fb::IsFishingStatus(53), "old fishing 38-43, 50-53");
    Check(!fb::IsFishingStatus(0) && !fb::IsFishingStatus(1) && !fb::IsFishingStatus(33) && !fb::IsFishingStatus(4), "idle, engaged, resting, event");
    Check(!fb::IsFishingStatus(44) && !fb::IsFishingStatus(49) && !fb::IsFishingStatus(54) && !fb::IsFishingStatus(55) && !fb::IsFishingStatus(63),
        "the gaps around the ranges");
    Check(Near(fb::StepFold(0.0f, true, 0.125f), 0.5), "half way in half the time");
    Check(fb::StepFold(0.9f, true, 0.1f) == 1.0f, "clamps at folded");
    Check(fb::StepFold(0.1f, false, 0.1f) == 0.0f, "clamps at open");
    Check(fb::StepFold(0.5f, true, 0.0f) == 0.5f && fb::StepFold(0.5f, true, -1.0f) == 0.5f, "no time, no move");
    Check(fb::Ease(0.0f) == 0.0f && fb::Ease(1.0f) == 1.0f && Near(fb::Ease(0.5f), 0.5), "ease ends and middle");
    Check(fb::Ease(-1.0f) == 0.0f && fb::Ease(2.0f) == 1.0f, "ease clamps");

    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
