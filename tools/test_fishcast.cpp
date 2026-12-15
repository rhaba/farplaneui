// Headless checks for src/fishcast.hpp: how a fishing cast is counted in the tracker's session.
#include "fishcast.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace farplaneui::fishcast;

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
    // Messages.
    Check(std::strcmp(HookName(kMsgSmall), "Small fish") == 0 && HookName(kMsgCatch) == nullptr, "only bite messages to name a bite");
    Check(std::strcmp(FeelingName(kMsgKeen), "Good catch") == 0 && FeelingName(kMsgSmall) == nullptr, "keen to read as a good catch");
    Check(OutcomeOf(kMsgMulti) == Out::Caught && OutcomeOf(kMsgRodHeavy) == Out::Broke && OutcomeOf(kMsgLostBig) == Out::Lost,
          "every catch / rod / lost message to map to its outcome");
    Check(OutcomeOf(kMsgSmall) == Out::None && OutcomeOf(kMsgGood) == Out::None, "bites and feelings not to end a cast");
    Check(FreeCatch(5329) && !FreeCatch(4401), "free catches not to count toward the limit");

    // A normal catch: cast, bite, caught.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 10.0);
        Check(c.Open() && c.Session().casts == 0, "the line going out to open a cast without counting it yet");
        Check(c.Bite(11.0), "the first bite to count");
        Check(!c.Bite(11.5), "a second bite message in the same cast to be ignored");
        Check(c.Record(Out::Caught, true, 12.0), "the catch to be recorded");
        Check(c.Session().casts == 1 && c.Session().bites == 1 && c.Session().Of(Out::Caught) == 1, "one cast, one bite, one catch");
        Check(c.Session().started == 12.0, "the session to start at its first counted cast");
        Check(!c.Record(Out::Lost, true, 12.1), "a final outcome not to be replaced");
        Check(c.Session().Of(Out::Lost) == 0, "the replaced attempt not counted");
    }

    // The line comes in quietly: gave up after 2 s, and a late message replaces the guess without a second cast.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 0.0);
        c.Animation(kAnimCasting, 0, 5.0);
        c.Tick(6.9);
        Check(c.Session().casts == 0, "no outcome before 2 s of quiet");
        c.Tick(7.0);
        Check(c.Session().casts == 1 && c.Session().Of(Out::GaveUp) == 1, "gave up after 2 s of quiet");
        Check(c.Record(Out::Nothing, true, 7.5), "a late message to replace the guess");
        Check(c.Session().casts == 1 && c.Session().Of(Out::GaveUp) == 0 && c.Session().Of(Out::Nothing) == 1,
              "the late outcome to replace gave up, still one cast");
    }

    // Casting again with the last cast unresolved: that one is gave up.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 0.0);
        c.Animation(kAnimCasting, kAnimCasting, 1.0);
        Check(c.Session().casts == 0, "staying in the casting animation not to start another cast");
        c.Animation(kAnimHooked, kAnimCasting, 2.0);
        Check(c.Session().casts == 1 && c.Session().Of(Out::GaveUp) == 1, "a new cast to close the unresolved one as gave up");
    }

    // A bite after the last cast ended opens a new one.
    {
        Casts c;
        c.Bite(0.0);
        c.Record(Out::Caught, true, 1.0);
        Check(c.Bite(2.0), "a bite after a finished cast to start and count a new cast");
        Check(c.Session().bites == 2 && c.Session().casts == 1 && c.Outcome() == Out::None, "two bites, the new cast still open");
    }

    // The animation reports when the shown bite goes stale: a new cast, or the line coming in.
    {
        Casts c;
        Check(c.Animation(0, kAnimCasting, 0.0), "casting to begin a cast");
        Check(!c.Animation(kAnimCasting, kAnimCasting, 0.5), "staying in casting not to");
        Check(!c.Animation(kAnimCasting, kAnimHooked, 1.0), "a fish on the line of the open cast not to");
        Check(c.Animation(kAnimHooked, 0, 2.0), "the line coming in to");
    }

    // The quiet clock starts at the first End; a second End (0x052 after 0x037) does not restart it.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 0.0);
        c.End(5.0);
        c.End(6.5);
        c.Tick(7.0);
        Check(c.Session().Of(Out::GaveUp) == 1, "gave up 2 s after the first End, not the second");
    }

    // Once a cast has an outcome, End and Tick leave it alone.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 0.0);
        c.Record(Out::Caught, true, 1.0);
        c.End(2.0);
        c.Tick(10.0);
        Check(c.Session().casts == 1 && c.Session().Of(Out::GaveUp) == 0, "no gave up after a catch");
    }

    // A message with no cast open (after a reset) still counts as one cast.
    {
        Casts c;
        Check(c.Record(Out::Nothing, true, 3.0), "an outcome with no cast open to be recorded");
        Check(c.Session().casts == 1 && c.Session().Of(Out::Nothing) == 1, "and counted once");
    }

    // A new cast over a guessed gave up keeps that guess and adds no second one.
    {
        Casts c;
        c.Animation(0, kAnimCasting, 0.0);
        c.End(1.0);
        c.Tick(3.0);
        c.Begin(4.0);
        Check(c.Session().casts == 1 && c.Session().Of(Out::GaveUp) == 1, "one gave up, not two");
    }

    // Every feeling has a name.
    Check(std::strcmp(FeelingName(kMsgBad), "Bad feeling") == 0 && std::strcmp(FeelingName(kMsgTerrible), "Terrible feeling") == 0 &&
              std::strcmp(FeelingName(kMsgEpic), "Epic catch") == 0 && std::strcmp(FeelingName(kMsgPositive), "Good catch") == 0,
          "bad, terrible, epic and the good-catch feelings to be named");

    // Hooked animation with nothing open starts a cast; reset clears the session.
    {
        Casts c;
        c.Animation(0, kAnimHooked, 0.0);
        Check(c.Open(), "the hooked animation to open a cast when none is open");
        c.AddPoint();
        c.AddSkill(0.3f);
        Check(c.Session().points == 1 && c.Session().skill > 0.29f, "points and skill to add to the session");
        c.ResetSession();
        c.ResetCast();
        Check(c.Session().points == 0 && !c.Open(), "reset to clear the session and the cast");
    }

    // The bite card's verdict.
    {
        auto is = [](Verdict v, const char* text, Tone tone) { return v.text != nullptr && std::strcmp(v.text, text) == 0 && v.tone == tone; };
        const bool all[kBiteKinds]     = {true, true, true, true};
        const bool noSmall[kBiteKinds] = {false, true, true, true};
        Check(VerdictFor(-1, all, kMsgGood, false).text == nullptr && VerdictFor(kBiteKinds, all, kMsgGood, false).text == nullptr,
              "no verdict for an unknown bite kind");
        Check(is(VerdictFor(0, noSmall, kMsgGood, false), "Bad Catch - Not Wanted", Tone::Bad), "an unwanted kind to be not wanted");
        Check(is(VerdictFor(0, noSmall, kMsgEpic, false), "Bad Catch - Not Wanted", Tone::Bad), "not wanted to win over epic");
        Check(is(VerdictFor(1, all, kMsgEpic, false), "Epic Catch - Unknown", Tone::Amber), "epic to be amber");
        Check(VerdictFor(1, all, -1, false).text == nullptr, "no verdict before a feeling");
        Check(is(VerdictFor(1, all, kMsgTerrible, false), "Bad Catch - Could Break", Tone::Bad), "terrible to warn the rod could break");
        Check(is(VerdictFor(1, all, kMsgBad, true), "Bad Catch - Could Snap", Tone::Bad), "bad with the line warning on to warn it could snap");
        Check(is(VerdictFor(1, all, kMsgBad, false), "Good Catch - No Break", Tone::Ok), "bad with the line warning off to read as no break");
        for (int good : {kMsgGood, kMsgKeen, kMsgUnsure, kMsgSure, kMsgPositive})
            Check(is(VerdictFor(3, all, good, false), "Good Catch - No Break", Tone::Ok), "every good feeling to be good");
    }

    // The sound clip.
    {
        struct Row
        {
            const char* name;
        };
        const Row pool[] = {{"Bluetail"}, {nullptr}, {"Moat Carp"}};
        Check(CanBite(pool, "Moat Carp") && !CanBite(pool, "Gigant Squid") && !CanBite(pool, ""), "the target found in the pool by name");

        ClipSettings cues;
        cues.on     = true;
        cues.target = "Moat Carp";
        const bool known = true, canBite = true;
        Check(ClipFor(cues, known, canBite) == Clip::FishOn, "fish-on when the target can be on the line");
        Check(ClipFor(cues, known, !canBite) == Clip::Release, "release when it can't");
        Check(ClipFor(cues, !known, canBite) == Clip::None, "nothing for a bite of unknown kind");
        ClipSettings noRelease = cues;
        noRelease.release      = false;
        Check(ClipFor(noRelease, known, !canBite) == Clip::None, "nothing when it can't and release is off");
        ClipSettings off = cues;
        off.on           = false;
        ClipSettings noTarget = cues;
        noTarget.target       = "";
        Check(ClipFor(off, known, canBite) == Clip::None && ClipFor(noTarget, known, canBite) == Clip::None, "nothing with cues off or no target fish");
    }

    // The rumble.
    {
        const bool on[kBiteKinds] = {true, false, true, true};
        Check(BitePulse(1, on) == nullptr && BitePulse(-1, on) == nullptr && BitePulse(kBiteKinds, on) == nullptr,
              "no rumble for a kind turned off or unknown");
        Check(BitePulse(3, on) != nullptr && BitePulse(3, on)->strong == 255 && BitePulse(3, on)->seconds == 1.0, "a monster to rumble hardest and longest");
        Check(EndPulse(kMsgNocatch, true) != nullptr && EndPulse(kMsgNocatch, false) == nullptr && EndPulse(kMsgCatch, true) == nullptr,
              "a rumble at the end only for nothing caught, when asked for");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("fishcast: all checks passed\n");
    return EXIT_SUCCESS;
}
