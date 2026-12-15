// Tests for src/readylayout.hpp: the Ready Check popout's floored layout, texture size picking and command words.
// Checks rather than assert, so a Release build (NDEBUG) still checks.
#include "readylayout.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
    struct Rect
    {
        float x{0}, y{0}, w{0}, h{0};
    };
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
    auto Whole(const Rect& r) -> bool { return r.x == static_cast<float>(static_cast<int>(r.x)) && r.y == static_cast<float>(static_cast<int>(r.y)) &&
                                               r.w == static_cast<float>(static_cast<int>(r.w)) && r.h == static_cast<float>(static_cast<int>(r.h)); }
    auto Inside(const Rect& in, const Rect& out) -> bool { return in.x >= out.x && in.y >= out.y && in.x + in.w <= out.x + out.w && in.y + in.h <= out.y + out.h; }
} // namespace

int main()
{
    using namespace farplaneui::ready;

    // 1080p, six members: the spec's 320 x 378 popout.
    const auto L = MakeLayout<Rect>(1.0f, 100.0f, 50.0f, 6);
    Check(L.win.w == 320.0f && L.win.h == 378.0f, "1080p window is 320 x 378 for six rows");
    Check(L.close.w == 28.0f && L.close.h == 28.0f && L.close.x == 100.0f + 320.0f - 14.0f - 28.0f && L.close.y == 50.0f + 10.0f, "close 28x28, 14 from the right, centred in the header");
    Check(L.voteUp.w == 44.0f && L.voteDown.x - (L.voteUp.x + L.voteUp.w) == 20.0f, "vote buttons 44, gap 20");
    Check(std::abs((L.voteUp.x - L.win.x) - (L.win.x + L.win.w - (L.voteDown.x + L.voteDown.w))) <= 1.0f, "vote pair centred");
    Check(L.list.y == 50.0f + 120.0f && L.list.h == 168.0f, "list band 120-288 at 1080p");
    Check(L.voteUp.y == 50.0f + 298.0f, "vote row at 298");
    Check(L.jobX - L.nameX == 120.0f && L.stateX - L.nameX == 168.0f && L.nameW < L.jobX - L.nameX && L.jobX + L.jobW < L.stateX,
        "fixed columns: name, job and state never overlap");

    // 1440p and an odd scale: every rect whole, inside the window, hit targets big enough.
    for (const float k : {1440.0f / 1080.0f, 900.0f / 1080.0f, 2160.0f / 1080.0f})
        for (const int rows : {1, 6, 12})
        {
            const auto M = MakeLayout<Rect>(k, 33.7f, 12.2f, rows);
            const Rect parts[] = {M.head, M.close, M.prompt, M.tally[0], M.tally[1], M.tally[2], M.list, M.voteUp, M.voteDown, M.labelUp, M.labelDown};
            bool whole = Whole(M.win), inside = true;
            for (const Rect& r : parts)
                whole &= Whole(r), inside &= Inside(r, M.win);
            Check(whole, "every rect floored");
            Check(inside, "every rect inside the window");
            Check(M.close.w >= 24.0f && M.voteUp.w >= 24.0f, "hit targets at least 24 px");
            Check(M.labelUp.y + M.labelUp.h <= M.win.y + M.win.h, "labels above the bottom edge");
        }

    Check(VisibleRows(0) == 1 && VisibleRows(4) == 4 && VisibleRows(6) == 6 && VisibleRows(9) == 9 && VisibleRows(18) == 12, "visible rows");

    static const int kClose[] = {22, 28, 44, 56}, kBtn[] = {44, 59}, kGlyph[] = {16, 20, 24, 28, 32, 44, 64};
    Check(PickSize(28.0f, kClose) == 28 && PickSize(37.0f, kClose) == 28 && PickSize(56.0f, kClose) == 56 && PickSize(10.0f, kClose) == 22, "close size");
    Check(PickSize(44.0f, kBtn) == 44 && PickSize(58.0f, kBtn) == 44 && PickSize(59.0f, kBtn) == 59 && PickSize(88.0f, kBtn) == 59, "button size");
    Check(PickSize(16.0f, kGlyph) == 16 && PickSize(21.0f, kGlyph) == 20, "glyph size");

    Check(ParseVerb("") == Verb::Start && ParseVerb("start") == Verb::Start, "start");
    for (const char* w : {"up", "yes", "ready", "y"})
        Check(ParseVerb(w) == Verb::Up, "up words");
    for (const char* w : {"down", "no", "notready", "not", "n"})
        Check(ParseVerb(w) == Verb::Down, "down words");
    Check(ParseVerb("close") == Verb::Close && ParseVerb("hide") == Verb::Close && ParseVerb("maybe") == Verb::Unknown, "close and unknown");

    std::printf("%d failures\n", failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
