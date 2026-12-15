// Headless checks for copyimage (src/copyimage.hpp): the shadow count in a buff list, and its animation (a shadow
// lost flashes its slot, the last one gone fades the effect out, a recast fades the new ones in).
#include "copyimage.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace farplaneui::copyimage;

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
    const std::vector<uint16_t> none{1, 33, 40};
    Check(Count(none.begin(), none.end()) == 0, "no shadows without Copy Image");
    const std::vector<uint16_t> two{33, 444, 40};
    Check(Count(two.begin(), two.end()) == 2, "444 to be two shadows");
    const int16_t self[4] = {66, -1, 255, 0};
    Check(Count(self, self + 4) == 1, "66 to be one shadow, empty slots ignored");
    const std::vector<uint16_t> four{446};
    Check(Count(four.begin(), four.end()) == 4, "446 to be four (or more) shadows");
    Check(Shadows(36) == 0, "Blink (36) not to count as Copy Image");

    constexpr float kLost = 0.45f, kOut = 0.6f;
    Anim a;
    Check(!a.Showing(kOut) && a.LostIdx(kLost) == -1, "nothing showing before any shadows");
    a.Step(3, 0.016f);
    Check(a.Showing(kOut) && a.Shown() == 3, "three shadows showing after the cast");
    Check(a.InA() < 0.1f, "new shadows to start faded out (fading in)");
    a.Step(3, 0.5f);
    Check(a.InA() == 1.0f && a.LostIdx(kLost) == -1, "fully faded in, no slot flashing, when the count holds");
    a.Step(2, 0.016f);
    Check(a.LostIdx(kLost) == 2 && a.LostA(kLost) > 0.9f, "slot 2 flashing at full strength right after it is lost");
    a.Step(2, 0.5f);
    Check(a.LostIdx(kLost) == -1, "no slot flashing once the lost time has passed");
    Check(a.OutFade(kOut) == 0.0f, "no fade-out while shadows are up");
    a.Step(0, 0.016f);
    Check(a.Showing(kOut) && a.OutFade(kOut) < 0.1f && a.LostIdx(kLost) == 0, "the last shadow's loss to flash slot 0 and start the fade-out");
    a.Step(2, 0.016f);
    Check(a.OutFade(kOut) == 0.0f && a.InA() < 0.1f, "a recast during the fade-out to cancel it and fade the new shadows in");
    a.Step(0, 0.016f);
    a.Step(0, 1.0f);
    Check(!a.Showing(kOut) && a.OutFade(kOut) == 1.0f, "nothing showing once the fade-out is over");
    a.Step(4, 0.016f);
    Check(a.Showing(kOut) && a.OutFade(kOut) == 0.0f && a.InA() < 0.1f, "a recast after the fade-out to fade in");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("copyimage: all checks passed\n");
    return EXIT_SUCCESS;
}
