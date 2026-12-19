#include "mapgrid.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

int main()
{
    const struct { float u, v; const char* expected; } cases[] = {
        {256, 256, "H-8"}, {240, 240, "H-8"}, {271.9f, 271.9f, "H-8"}, // the middle square, corner to corner
        {239.9f, 256, "G-8"}, {272, 256, "I-8"}, {256, 239.9f, "H-7"}, {256, 272, "H-9"},
        {16, 16, "A-1"}, {495.9f, 495.9f, "O-15"},                     // first and last printed squares
        {15.9f, 256, ""}, {256, 15.9f, ""}, {496, 256, ""}, {256, 496, ""}, {-5000, 1e12f, ""},
        {std::numeric_limits<float>::quiet_NaN(), 256, ""},
    };
    for (const auto& c : cases)
    {
        const std::string got = farplaneui::mapgrid::Square(c.u, c.v);
        if (got != c.expected)
        {
            std::fprintf(stderr, "Wrong square at %.1f, %.1f: \"%s\", expected \"%s\"\n", c.u, c.v, got.c_str(), c.expected);
            return EXIT_FAILURE;
        }
    }
    std::puts("Map grid tests passed");
}
