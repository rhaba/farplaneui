// Headless checks for chatowner::CloseKey (src/chatowner.hpp): the Enter or Escape that closed the input line stays
// ours while it is held, and never longer than its guard. Times are GetTickCount64 ticks (never 0 on a running PC;
// 0 means "never" in CloseKey).
#include "chatowner.hpp"
#include <cstdio>
#include <cstdlib>

using namespace farplaneui::chatowner;

static int failures = 0;
static void Check(bool ok, const char* expected)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: expected %s\n", expected);
        ++failures;
    }
}

// What Decide answers for a usable, closed input line with this close-key state and these keys held.
static auto Ask(const CloseKey& k, uint64_t now, bool enterDown, bool escapeDown) -> Answer
{
    Facts f;
    f.lineUsable = true;
    k.Fill(f, now, enterDown, escapeDown);
    return Decide(f);
}

int main()
{
    const bool held = true, up = false;

    // Enter sends the line: its repeat and key-up are ours, then a short grace for DirectInput.
    {
        CloseKey k;
        k.Closed(kVkEnter, 1000);
        Check(k.Key() == kVkEnter, "Enter to be the close key");
        Check(k.Message(kVkEnter, false, 1100), "Enter's auto-repeat to stay ours");
        Check(!k.Message(kVkEscape, false, 1100), "another key not to be held back");
        Check(Ask(k, 1100, held, up).blockEnter, "held Enter hidden from DirectInput");
        Check(k.Message(kVkEnter, true, 1200), "Enter's key-up to stay ours");
        Check(k.Key() == 0, "the key-up to free the close key");
        Check(!k.Message(kVkEnter, false, 1300), "the next Enter press to reach the game");
        Check(Ask(k, 1599, up, up).blockEnter, "Enter still hidden within 400 ms of its release");
        Check(!Ask(k, 1600, up, up).blockEnter, "and free after");
    }

    // The sent-line guard needs Enter physically down and ends after 3 s.
    {
        CloseKey k;
        k.Sent(5000);
        Check(!Ask(k, 6000, up, up).blockEnter, "a released Enter not blocked by the sent-line guard");
        Check(Ask(k, 7999, held, up).blockEnter, "a held Enter blocked up to 3 s after sending");
        Check(!Ask(k, 8000, held, up).blockEnter, "and not after");
    }

    // Escape cancels: held Escape stays ours for 1.5 s; Enter is not affected.
    {
        CloseKey k;
        k.Closed(kVkEscape, 10000);
        const Answer a = Ask(k, 10100, up, held);
        Check(a.blockEscape && !a.blockEnter, "a held Escape blocked, Enter not");
        k.Message(kVkEscape, true, 10200);
        Check(Ask(k, 11499, up, held).blockEscape, "Escape held again within 1.5 s still blocked (the release may be lost)");
        Check(!Ask(k, 11500, up, held).blockEscape, "and not after 1.5 s");
        Check(!Ask(k, 10300, up, up).blockEscape, "a released Escape never blocked");
        Check(Ask(k, 10599, held, up).blockEnter && !Ask(k, 10600, held, up).blockEnter,
              "Escape's release to start the 400 ms grace that hides Enter, as before");
    }

    // The line closes without the key's release (a command hid chat): the held guards take over.
    {
        CloseKey k;
        k.Closed(kVkEscape, 9000);
        k.Dropped();
        Check(k.Key() == 0, "dropping to forget the close key");
        Check(Ask(k, 10000, up, held).blockEscape && !Ask(k, 10500, up, held).blockEscape,
              "the cancel guard, from when Escape went down, still to cover the held Escape");

        CloseKey sent;
        sent.Closed(kVkEnter, 9000);
        sent.Dropped();
        Check(Ask(sent, 11999, held, up).blockEnter && !Ask(sent, 12000, held, up).blockEnter,
              "the sent guard to cover a held Enter after a drop, for 3 s from the send");
    }

    // ImGui saw Escape the hook missed: only the time guard, no close key.
    {
        CloseKey k;
        k.Cancelled(5000);
        Check(k.Key() == 0 && Ask(k, 5100, up, held).blockEscape, "a cancel without the key message to guard the held Escape");
    }

    // The close key only swallows while the line can be used.
    {
        CloseKey k;
        k.Closed(kVkEnter, 0);
        Facts f;
        f.lineUsable = false;
        k.Fill(f, 5000, true, false);
        Check(!f.swallowEnter, "no close-key swallow while the input line is unusable");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("closekey: all checks passed\n");
    return EXIT_SUCCESS;
}
