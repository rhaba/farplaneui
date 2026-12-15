#include "notify_resync.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
    auto Fail(const char* what) -> int
    {
        std::fprintf(stderr, "%s\n", what);
        return EXIT_FAILURE;
    }
}

int main()
{
    using farplaneui::notify::Begin;
    using farplaneui::notify::NoteFinish;
    using farplaneui::notify::Observe;
    using farplaneui::notify::Resync;

    // Items still arriving after the finish packet keep the window closed,
    // and it opens 3 seconds after the last change, not 3 seconds after the packet.
    {
        Resync s;
        Begin(s, 0);
        NoteFinish(s, 1);
        if (!Observe(s, 1.0, 5, true).quiet)
            return Fail("a change after inventory-finished should stay quiet");
        if (!Observe(s, 3.9, 5, false).quiet)
            return Fail("2.9 s of stillness after the last change should stay quiet");
        const auto done = Observe(s, 4.0, 5, false);
        if (done.quiet || done.done == nullptr || s.loading)
            return Fail("3 s of stillness after the last change should end the resync");
    }

    // Without the finish packet, 20 seconds of unchanged counts ends it.
    // An empty scan is a change even when the caller says the counts match.
    {
        Resync s;
        Begin(s, 0);
        if (!Observe(s, 19.9, 5, false).quiet)
            return Fail("19.9 s without the finish packet should stay quiet");
        const auto done = Observe(s, 20.0, 5, false);
        if (done.quiet || done.done == nullptr || s.loading)
            return Fail("20 s without the finish packet should end the resync");

        Begin(s, 0);
        NoteFinish(s, 1);
        if (!Observe(s, 30.0, 0, false).quiet || !s.loading)
            return Fail("an empty scan should not count as settled");
    }

    // A load that never settles stops muting past 120 seconds.
    {
        Resync s;
        Begin(s, 10);
        if (!Observe(s, 130.0, 5, true).quiet)
            return Fail("exactly 120 s should stay quiet");
        const auto done = Observe(s, 130.1, 5, true);
        if (done.quiet || done.done == nullptr || s.loading)
            return Fail("past 120 s should end the resync while counts are still changing");
    }

    // The first scan that sees items does not announce them. The next one can.
    {
        Resync s;
        Begin(s, 0);
        NoteFinish(s, 1);
        if (!Observe(s, 3.0, 5, false).quiet)
            return Fail("the scan that ends the resync should not announce");
        const auto next = Observe(s, 4.0, 5, true);
        if (next.quiet || next.done != nullptr || s.loading)
            return Fail("a later change should announce");
    }

    std::puts("notify resync tests passed");
    return EXIT_SUCCESS;
}
