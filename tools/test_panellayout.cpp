#include "panellayout.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

struct Rect { float x, y, w, h; };
static void Check(bool ok, const char* message)
{
    if (!ok) { std::fprintf(stderr, "%s\n", message); std::exit(EXIT_FAILURE); }
}
int main()
{
    using farplaneui::panellayout::ReadBack;
    Rect saved{100, 100, 200, 80};
    // Enemy rows appear/disappear and distance/name widths change in combat.
    for (float height : {40.f, 80.f, 160.f, 40.f})
        Check(!ReadBack(saved, Rect{100, 100, 300, height}, true, false), "Auto-size scheduled a save");
    Check(saved.w == 200 && saved.h == 80, "Auto-size overwrote saved dimensions");
    Check(ReadBack(saved, Rect{120, 130, 300, 160}, true, false), "Dragging auto-size panel was not saved");
    Check(saved.x == 120 && saved.y == 130 && saved.w == 200 && saved.h == 80, "Drag changed saved size");
    Check(!ReadBack(saved, Rect{0, 0, 400, 400}, false, false), "Locked panel scheduled a save");
    Check(saved.x == 120 && saved.y == 130 && saved.w == 200 && saved.h == 80, "Locked geometry changed");
    Check(ReadBack(saved, Rect{120, 130, 250, 90}, true, true), "Manual resize was not saved");
    Check(saved.w == 250 && saved.h == 90, "Manual size was not retained");
    Check(!ReadBack(saved, Rect{120.25f, 130, 250, 90}, true, true), "Subpixel noise scheduled a save");
    std::puts("Panel layout tests passed");
}
