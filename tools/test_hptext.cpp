#include "hptext.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

int main()
{
    // Test each boundary on damage and healing, as well as empty/full HP.
    const float fractions[] = {1.0f, .76f, .75f, .74f, .51f, .50f, .49f, .26f, .25f, .24f, 0.0f};
    const uint32_t expected[] = {0xffffff, 0xffffff, 0xffff40, 0xffff40, 0xffff40,
        0xffa040, 0xffa040, 0xffa040, 0xff4040, 0xff4040, 0xff4040};
    for (int direction : {1, -1})
        for (int step = 0; step < 11; ++step)
        {
            const int i = direction == 1 ? step : 10 - step;
            if (farplaneui::hptext::Color(fractions[i]) != expected[i])
            {
                std::fprintf(stderr, "Wrong HP text color at %.0f%%\n", fractions[i] * 100.0f);
                return EXIT_FAILURE;
            }
        }
    std::puts("HP text threshold tests passed");
}
