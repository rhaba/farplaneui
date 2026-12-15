// Headless checks for src/chatexpand.hpp: the expanded log's keys, scrolling, animation and place, and the two F
// taps F, F gives the game.
#include "chatexpand.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace farplaneui::chatexpand;

static int failures = 0;
static void Check(bool ok, const char* expected)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: expected %s\n", expected);
        ++failures;
    }
}
static auto Near(float a, float b) -> bool { return std::fabs(a - b) < 0.001f; }

static void ScrollKeys()
{
    Check(ScrollKeyOf(kVkUp, kExtendedKey) == ScrollKey::LineUp, "the arrow block's Up to scroll a line up");
    Check(ScrollKeyOf(kVkDown, kExtendedKey) == ScrollKey::LineDown, "Down to scroll a line down");
    Check(ScrollKeyOf(kVkPageUp, kExtendedKey) == ScrollKey::PageUp, "Page Up to scroll a page up");
    Check(ScrollKeyOf(kVkPageDown, kExtendedKey) == ScrollKey::PageDown, "Page Down to scroll a page down");
    Check(ScrollKeyOf(kVkHome, kExtendedKey) == ScrollKey::Top, "Home to go to the top");
    Check(ScrollKeyOf(kVkEnd, kExtendedKey) == ScrollKey::Latest, "End to go to the latest line");
    Check(ScrollKeyOf(kVkUp, 0) == ScrollKey::None, "the keypad's 8 (no extended flag) to keep moving the character");
    Check(ScrollKeyOf(kVkF, kExtendedKey) == ScrollKey::None, "F not to scroll");
}

static void Scrolling()
{
    ScrollQueue q;
    Check(!q.Pending(), "an empty queue to have nothing pending");
    q.Add(ScrollKey::LineDown);
    q.Add(ScrollKey::LineDown);
    q.Add(ScrollKey::PageDown);
    // 20 px lines, a 200 px view (a page is 180 px), 1000 px of content.
    Check(Near(q.Apply(100.0f, 20.0f, 200.0f, 1000.0f), 320.0f), "two lines and a page down from 100 to land at 320");
    Check(!q.Pending(), "Apply to empty the queue");
    q.Add(ScrollKey::PageUp);
    Check(Near(q.Apply(50.0f, 20.0f, 200.0f, 1000.0f), 0.0f), "a page up near the top to stop at the top");
    q.Add(ScrollKey::PageDown);
    q.Add(ScrollKey::PageDown);
    Check(Near(q.Apply(700.0f, 20.0f, 200.0f, 1000.0f), 800.0f), "paging past the end to stop at the last screen");
    q.Add(ScrollKey::LineDown);
    q.Add(ScrollKey::Top);
    Check(Near(q.Apply(500.0f, 20.0f, 200.0f, 1000.0f), 0.0f), "Home to go to the top and drop earlier keys");
    q.Add(ScrollKey::LineUp);
    Check(q.Add(ScrollKey::Latest), "End to ask for the jump to the latest line");
    Check(!q.Pending(), "End to drop the queued keys");
}

static void Animation()
{
    float p = 0.0f;
    int frames = 0;
    while (p < 1.0f && frames < 100)
        p = StepExpand(p, true, 0.1f, true), ++frames; // 10 fps
    Check(frames == 3, "the 0.22 s grow to take 3 frames at 10 fps, not be slowed by a per-frame cap");
    Check(Near(StepExpand(0.0f, true, 5.0f, true), 1.0f), "a long hitch to finish the grow");
    Check(Near(StepExpand(1.0f, false, 0.11f, true), 0.5f), "folding to run the same speed back");
    Check(Near(StepExpand(0.3f, true, 0.0f, false), 1.0f), "no animation to open at once");
    Check(Near(StepExpand(0.3f, false, 0.0f, false), 0.0f), "no animation to close at once");
    Check(Near(EaseOut(0.0f), 0.0f) && Near(EaseOut(1.0f), 1.0f) && EaseOut(0.5f) > 0.5f, "ease-out to start quick and end at 1");
}

static void Placement()
{
    const Rect none{};
    const Rect full = ExpandedRect(1920.0f, 1080.0f, false, none);
    Check(Near(full.y, 21.6f) && Near(full.h, 1080.0f - 21.6f - 8.0f), "the log to fill the screen's height");

    const Rect lowDock{4.0f, 800.0f, 700.0f, 235.0f};
    const Rect typingLow = ExpandedRect(1920.0f, 1080.0f, true, lowDock);
    Check(Near(typingLow.y + typingLow.h, 792.0f), "with the input open, the log to end above a chat window at the bottom");
    Check(Near(ExpandedRect(1920.0f, 1080.0f, false, lowDock).h, full.h), "without the input open, the dock not to matter");

    const Rect highDock{4.0f, 60.0f, 700.0f, 235.0f};
    const Rect typingHigh = ExpandedRect(1920.0f, 1080.0f, true, highDock);
    Check(typingHigh.y >= highDock.y + highDock.h, "with the chat window near the top, the log to go below it, not over it");
    Check(Near(typingHigh.y + typingHigh.h, 1072.0f), "the log below the chat window to reach the bottom margin");

    const Rect start = GrowRect(lowDock, full, 1080.0f, 0.0f);
    Check(Near(start.x, lowDock.x) && Near(start.y, lowDock.y) && Near(start.w, lowDock.w) && Near(start.h, lowDock.h),
          "the grow to start on the chat window");
    const Rect end = GrowRect(lowDock, full, 1080.0f, 1.0f);
    Check(Near(end.y, std::floor(full.y)) && Near(end.h, std::floor(full.h)), "the grow to end on the open place");
}

static void Trace()
{
    Check(TracedKey(kVkF) && TracedKey(kVkNumpadAdd) && TracedKey(kVkEnter), "enterlog to trace F, numpad + and Enter");
    Check(!TracedKey('A') && !TracedKey('1') && !TracedKey(0x20), "enterlog to leave typed letters, digits and spaces out of its file");
}

static void StatusTapsRun()
{
    Check(StartsStatusTaps(kVkF, 1000, 1500, false, true), "a second F inside the window to start the taps");
    Check(StartsStatusTaps(kVkNumpadAdd, 1000, 1500, false, true), "numpad +, + to go to the status icons as F, F does");
    Check(!StartsStatusTaps(kVkEnter, 1000, 1500, false, true), "Enter in the window to open the log, not tap");
    Check(!StartsStatusTaps(kVkF, 1600, 1500, false, true), "F after the window to arm the log again instead");
    Check(!StartsStatusTaps(kVkF, 1000, 0, false, true), "a first F not to start the taps");
    Check(!StartsStatusTaps(kVkF, 1000, 1500, true, true), "an F while tapping not to restart the taps");
    Check(!StartsStatusTaps(kVkF, 1000, 1500, false, false), "with no status icons, F, F to send the game nothing (#15)");
    Check(!StartsStatusTaps(kVkNumpadAdd, 1000, 1500, false, false), "with no status icons, +, + to send the game nothing");
    const int16_t none[32]   = {-1, 0, 255, 255};
    const int16_t sneak[32]  = {255, 71, -1};
    Check(!AnyStatusIcon(none, 32) && !AnyStatusIcon(nullptr, 32), "empty and 255 / -1 slots to count as no status icons");
    Check(AnyStatusIcon(sneak, 32), "a Sneak icon (71) to count as a status icon");

    StatusTaps t;
    t.Start(0, kVkF);
    Check(t.Step(10, true, false, true, false) == KeyEvent::None, "the taps to wait while the real F is held");
    Check(t.Step(20, true, false, false, false) == KeyEvent::Down, "the first tap's press once F is released");
    Check(t.PassesF(21), "F to pass to the game while the taps go");
    Check(t.Step(40, true, false, false, false) == KeyEvent::None, "the press to be held for kTapHoldMs");
    Check(t.Step(70, true, false, false, false) == KeyEvent::Up, "the first tap's release");
    Check(t.Step(100, true, false, false, false) == KeyEvent::None, "a gap after the release");
    Check(t.Step(150, true, false, false, false) == KeyEvent::Down, "the second tap's press");
    Check(t.Step(200, true, false, false, false) == KeyEvent::Up, "the second tap's release");
    Check(t.Step(300, true, false, false, false) == KeyEvent::None && !t.Active(), "the taps to end after the last release");
    Check(!t.PassesF(301), "F to be ours again after the taps");

    StatusTaps one;
    one.Start(0, kVkF);
    one.Step(1, true, false, false, false);
    one.Step(60, true, false, false, false);
    Check(one.Step(150, true, false, false, true) == KeyEvent::None && !one.Active(), "one tap to be enough when the status icons opened");

    StatusTaps lost;
    lost.Start(0, kVkF);
    Check(lost.Step(1, true, false, false, false) == KeyEvent::Down, "the first press");
    Check(lost.Step(2, false, false, false, false) == KeyEvent::Up && !lost.Active(), "losing focus mid-press to release F, never leave it down");

    StatusTaps held;
    held.Start(0, kVkF);
    Check(held.Step(3001, true, false, true, false) == KeyEvent::None && !held.Active(), "F held past kTapGiveUpMs to end the taps");
}

// The expanded log's keys, in order (OnLogKey), and the fallback chord before the game's log slot is known.
static void LogKeys()
{
    LogFacts on;
    on.ownsLogKey  = true;
    on.blockF      = true;
    on.statusIcons = true;
    // F arms; its release and repeat are swallowed.
    auto r = OnLogKey(kVkF, false, false, 1000, 0, on);
    Check(r.step == LogStep::Arm && r.armUntil == 1000 + kLogArmMs, "F to arm the log for kLogArmMs");
    Check(OnLogKey(kVkF, true, true, 1010, r.armUntil, on).step == LogStep::Swallow, "F's release to stay ours");
    Check(OnLogKey(kVkF, false, true, 1010, r.armUntil, on).step == LogStep::Swallow, "F's repeat to stay ours");
    // F, F: the status icons; with none, F arms again.
    r = OnLogKey(kVkF, false, false, 1200, 2500, on);
    Check(r.step == LogStep::StartTaps && r.armUntil == 0, "a second F inside the window to start the taps and disarm");
    LogFacts bare = on;
    bare.statusIcons = false;
    r = OnLogKey(kVkF, false, false, 1200, 2500, bare);
    Check(r.step == LogStep::Arm && r.armUntil == 1200 + kLogArmMs, "F, F with no status icons to arm again (#15)");
    // Enter while armed toggles; held, it is only swallowed; outside the window or with a menu up it passes.
    r = OnLogKey(kVkEnter, false, false, 1200, 2500, on);
    Check(r.step == LogStep::Toggle && r.armUntil == 0, "Enter inside the window to toggle the log and disarm");
    Check(OnLogKey(kVkEnter, false, true, 1200, 2500, on).step == LogStep::Swallow, "a held Enter to be swallowed, not toggle twice");
    Check(OnLogKey(kVkEnter, false, false, 2600, 2500, on).step == LogStep::Pass, "Enter after the window to reach the game");
    LogFacts menu = on;
    menu.menuOpen = true;
    Check(OnLogKey(kVkEnter, false, false, 1200, 2500, menu).step == LogStep::Pass, "Enter with a menu up to confirm the menu");
    // Key-ups leave the arm alone; any other press disarms; F that is not ours reaches the game.
    r = OnLogKey(kVkEnter, true, true, 1200, 2500, on);
    Check(r.step == LogStep::Pass && r.armUntil == 2500, "Enter's release to pass and keep the arm");
    r = OnLogKey(kVkEscape, true, true, 1200, 2500, on);
    Check(r.step == LogStep::Pass && r.armUntil == 2500, "Escape's release to pass and keep the arm");
    r = OnLogKey('A', false, false, 1200, 2500, on);
    Check(r.step == LogStep::Pass && r.armUntil == 0, "another key to disarm and pass");
    LogFacts notOurs = on;
    notOurs.ownsLogKey = false;
    Check(OnLogKey(kVkF, false, false, 1000, 0, notOurs).step == LogStep::Pass, "F to reach the game when it is not ours");
    r = OnLogKey(kVkEnter, false, false, 1200, 2500, notOurs);
    Check(r.step == LogStep::Toggle, "Enter after our F to toggle even once F is no longer ours (blockF)");
    // Escape closes the open log, unless the input line or a menu has it.
    LogFacts open = on;
    open.forced = true;
    Check(OnLogKey(kVkEscape, false, false, 1000, 0, open).step == LogStep::Close, "Escape to close the open log");
    Check(OnLogKey(kVkEscape, false, true, 1000, 0, open).step == LogStep::Pass, "a held Escape not to close it again");
    Check(OnLogKey(kVkEscape, false, false, 1000, 0, on).step == LogStep::Pass, "Escape with the log closed to reach the game");
    LogFacts typing = open;
    typing.inputOpen = true;
    Check(OnLogKey(kVkEscape, false, false, 1000, 0, typing).step == LogStep::Pass, "Escape on an open input line to be the line's");
    LogFacts menuOpen = open;
    menuOpen.menuOpen = true;
    Check(OnLogKey(kVkEscape, false, false, 1000, 0, menuOpen).step == LogStep::Pass, "Escape with a menu up to close the menu");
    r = OnLogKey(kVkEscape, false, false, 1200, 2500, open);
    Check(r.step == LogStep::Close && r.armUntil == 0, "Escape while armed to disarm and close");
}

// The fallback chord (OnFallbackChord), used until the game's fulllog slot is known.
static void FallbackChord()
{
    LogAnswer r;
    ChordFacts fb;
    r = OnFallbackChord(kVkF, false, false, 1000, 0, fb);
    Check(r.step == LogStep::Pass && r.armUntil == 1000 + kLogArmMs, "fallback: F to reach the game and arm");
    ChordFacts fbMenu;
    fbMenu.menuOpen = true;
    Check(OnFallbackChord(kVkF, false, false, 1000, 0, fbMenu).armUntil == 0, "fallback: F with a menu up not to arm");
    r = OnFallbackChord(kVkEnter, false, false, 1200, 2500, fb);
    Check(r.step == LogStep::Toggle && r.armUntil == 0, "fallback: Enter while armed to toggle");
    Check(OnFallbackChord(kVkEnter, false, true, 1200, 2500, fb).step == LogStep::Swallow, "fallback: a held Enter to be swallowed");
    Check(OnFallbackChord(kVkEnter, false, false, 2600, 2500, fb).step == LogStep::Pass, "fallback: Enter after the window to pass");
    Check(OnFallbackChord(kVkF, true, true, 1100, 2500, fb).armUntil == 2500, "fallback: a key-up to leave the arm alone");
    ChordFacts fbBlocked;
    fbBlocked.blocked = true;
    r = OnFallbackChord(kVkEnter, false, false, 1200, 2500, fbBlocked);
    Check(r.step == LogStep::Pass && r.armUntil == 0, "fallback: another addon's key to disarm and pass");
    ChordFacts fbOpen;
    fbOpen.expanded = true;
    Check(OnFallbackChord(kVkEscape, false, false, 1000, 0, fbOpen).step == LogStep::Close, "fallback: Escape to close the open log");
    Check(OnFallbackChord(kVkEscape, false, false, 1000, 0, fb).step == LogStep::Pass, "fallback: Escape with the log closed to pass");
    Check(OnFallbackChord(kVkEscape, false, true, 1000, 0, fbOpen).step == LogStep::Pass, "fallback: a held Escape not to close again");
    ChordFacts fbOpenMenu = fbOpen;
    fbOpenMenu.menuOpen = true;
    Check(OnFallbackChord(kVkEscape, false, false, 1000, 0, fbOpenMenu).step == LogStep::Pass, "fallback: Escape with a menu up to close the menu");
    ChordFacts fbMod, fbBar, fbField;
    fbMod.modifier      = true;
    fbBar.gameBarOpen   = true;
    fbField.textField   = true;
    for (const ChordFacts* f : {&fbMod, &fbBar, &fbField})
    {
        r = OnFallbackChord(kVkEnter, false, false, 1200, 2500, *f);
        Check(r.step == LogStep::Pass && r.armUntil == 0, "fallback: a modifier, the game bar or a text field to disarm and pass");
    }
}

int main()
{
    ScrollKeys();
    Scrolling();
    Animation();
    Placement();
    Trace();
    StatusTapsRun();
    LogKeys();
    FallbackChord();
    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("chatexpand: all checks passed\n");
    return EXIT_SUCCESS;
}
