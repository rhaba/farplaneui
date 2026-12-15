#include "actorcast.hpp"
#include "chatowner.hpp"
#include "poolact.hpp"
#include "rendered.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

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
    using farplaneui::actorcast::Classify;
    using farplaneui::actorcast::Event;
    using farplaneui::chatowner::Answer;
    using farplaneui::chatowner::Decide;
    using farplaneui::chatowner::Facts;
    using farplaneui::rendered::IsLivingEnemy;
    using farplaneui::rendered::IsMonster;
    using farplaneui::rendered::IsPartyVisible;
    using farplaneui::rendered::IsRendered;

    {
        const Answer closed = Decide({});
        if (closed.ownsKeyboard || closed.chatOpen || closed.blockEnter || closed.blockEscape)
            return Fail("an idle line should own nothing");
        const Answer open = Decide(Facts{true, true, false, false, false, false, false, false});
        if (!open.ownsKeyboard || !open.chatOpen || !open.blockEnter || open.blockEscape)
            return Fail("an open line should own the keyboard and Enter, and leave Escape to the game");
        const Answer release = Decide(Facts{false, false, false, false, true, false, false, true});
        if (release.ownsKeyboard || release.chatOpen || release.blockEnter || !release.blockEscape)
            return Fail("a held Escape after the line closed should stay swallowed");
        const Answer submit = Decide(Facts{false, false, false, false, false, true, true, false});
        if (submit.ownsKeyboard || !submit.blockEnter || submit.blockEscape)
            return Fail("Enter should stay swallowed through the submit hold");
    }

    {
        using farplaneui::chatowner::HideTellReply;
        using farplaneui::chatowner::TellChord;
        const auto reply = HideTellReply(TellChord{true, false, false, true});
        if (!reply.r || !reply.ctrl)
            return Fail("Ctrl+R should be hidden from the client so only our tell line opens");
        const auto plain = HideTellReply(TellChord{false, false, false, true});
        if (plain.r || plain.ctrl)
            return Fail("R alone is not the tell reply");
        const auto shifted = HideTellReply(TellChord{true, false, true, true});
        if (shifted.r || shifted.ctrl)
            return Fail("Ctrl+Shift+R stays with the client");
        const auto alt = HideTellReply(TellChord{true, true, false, true});
        if (alt.r || alt.ctrl)
            return Fail("Ctrl+Alt+R stays with the client");
    }

    {
        if (!IsMonster(0x10) || IsMonster(0x01))
            return Fail("monster is spawn flag 0x10");
        if (!IsRendered(0x200) || IsRendered(0x4200) || !IsRendered(0x200 | 0x1) || IsRendered(0))
            return Fail("rendered is the 0x200 bit inside the 0x4200 mask");
        if (!IsPartyVisible(0x200) || !IsPartyVisible(0x4200) || IsPartyVisible(0x4000))
            return Fail("a party member is visible from the 0x200 bit alone");
        if (!IsLivingEnemy(true, 0x10, 0x200, 1) || IsLivingEnemy(true, 0x10, 0x200, 0) || IsLivingEnemy(false, 0x10, 0x200, 50))
            return Fail("a living enemy exists, is a monster, is rendered, and has HP");
        if (IsLivingEnemy(true, 0x01, 0x200, 100))
            return Fail("a rendered party member is not a living enemy");
    }

    {
        farplaneui::action::Packet p;
        p.category = farplaneui::action::kSpellStart;
        p.param    = farplaneui::action::kStart;
        if (Classify(p) != Event::SpellStart)
            return Fail("category 8 param 24931 is a spell start");
        p.category = farplaneui::action::kTpMoveStart;
        if (Classify(p) != Event::TpStart)
            return Fail("category 7 param 24931 is a TP move start");
        p.param = farplaneui::action::kInterrupted;
        if (Classify(p) != Event::Interrupted)
            return Fail("param 28787 is an interrupt");
        p.param = farplaneui::action::kStart;
        p.firstAction.message = 84;
        if (Classify(p) != Event::Interrupted)
            return Fail("an interrupt message beats a start param");
        p.firstAction.message = 0;
        p.param = 1;
        if (Classify(p) != Event::None)
            return Fail("a start category with an unknown param is not a cast");
        p.category = farplaneui::action::kSpellFinish;
        if (Classify(p) != Event::Finished)
            return Fail("category 4 finishes a cast");
        p.category = farplaneui::action::kWeaponSkill;
        if (Classify(p) != Event::Finished)
            return Fail("a weapon skill finishes a TP move");
        p.category = farplaneui::action::kMeleeAttack;
        if (Classify(p) != Event::None)
            return Fail("a melee swing is not a cast");
    }

    {
        using farplaneui::poolact::Click;
        using farplaneui::poolact::ClockInput;
        using farplaneui::poolact::ExpiryFromDrop;
        using farplaneui::poolact::FormatRemaining;
        using farplaneui::poolact::HoldExpiry;
        using farplaneui::poolact::SecondsLeft;
        using farplaneui::poolact::SeenDrop;
        using farplaneui::poolact::Want;
        using farplaneui::poolact::kPassed;
        using farplaneui::poolact::kUnknown;
        if (Want(0, true, false) != Click::Lot || Want(0, false, true) != Click::Pass || Want(0, false, false) != Click::None)
            return Fail("an undecided pool slot lots on left-click and passes on right-click");
        if (Want(40, true, false) != Click::None || Want(kPassed, false, true) != Click::None)
            return Fail("a slot already lotted or passed does not send again");
        constexpr int64_t now = 1700000000;
        if (SecondsLeft(ClockInput{0, 0, now, now + 125}) != 125)
            return Fail("a drop packet's expiry is the time left");
        if (SecondsLeft(ClockInput{90, 0, now, 0}) != 90)
            return Fail("a small TimeToLive is seconds left");
        if (SecondsLeft(ClockInput{0, static_cast<uint32_t>(now - 40), now, 0}) != 260)
            return Fail("a unix DropTime is when the item entered, plus five minutes");
        if (SecondsLeft(ClockInput{static_cast<uint32_t>(now + 200), 0, now, 0}) != 200)
            return Fail("a unix TimeToLive ahead of now is the expiry");
        if (SecondsLeft(ClockInput{static_cast<uint32_t>(now - 20), 0, now, 0}) != 280)
            return Fail("a unix TimeToLive just behind now is the entry time");
        if (SecondsLeft(ClockInput{90000u, 0, now, 0}) != 90)
            return Fail("a TimeToLive in milliseconds is seconds left");
        if (SecondsLeft(ClockInput{0, 0, now, 0}) != kUnknown || SecondsLeft(ClockInput{4000000000u, 12345u, now, 0}) != kUnknown)
            return Fail("a clock that is not seconds or a nearby unix time stays unknown");
        if (SecondsLeft(ClockInput{40, 0, now, now - 100}) != 40)
            return Fail("a stale packet expiry falls through to the slot's own seconds");
        if (ExpiryFromDrop(static_cast<uint32_t>(now - 10), now) != now + 290)
            return Fail("a fresh drop expires 300 seconds after its timestamp");
        if (ExpiryFromDrop(static_cast<uint32_t>(now + 40), now) != now + 300)
            return Fail("a timestamp in the future is capped at 300 seconds from now");
        if (ExpiryFromDrop(static_cast<uint32_t>(now - 400), now) != 0 || ExpiryFromDrop(0, now) != 0)
            return Fail("a timestamp already past the pool window is not a clock");
        char text[8]{};
        FormatRemaining(125, text, sizeof(text));
        if (std::strcmp(text, "2:05") != 0)
            return Fail("125 seconds formats as 2:05");
        FormatRemaining(kUnknown, text, sizeof(text));
        if (text[0] != '\0')
            return Fail("an unknown clock formats as nothing");
        SeenDrop seen;
        if (HoldExpiry(seen, 42, 99, now) != now + 300 || seen.itemId != 42 || seen.dropTime != 99)
            return Fail("a drop with no clock starts at five minutes");
        if (HoldExpiry(seen, 42, 99, now + 20) != now + 300)
            return Fail("the same drop keeps the clock it started with");
        if (HoldExpiry(seen, 42, 0, now + 20) != now + 300 || seen.dropTime != 99)
            return Fail("a drop stamp that arrives as zero does not restart the clock");
        SeenDrop late;
        late.itemId = 42, late.dropTime = 0, late.expiry = now + 300;
        if (HoldExpiry(late, 42, 99, now + 20) != now + 300 || late.dropTime != 99)
            return Fail("learning the drop stamp keeps the clock already running");
        if (HoldExpiry(seen, 42, 500, now + 20) != now + 300)
            return Fail("a jittering drop stamp does not restart the same item");
        if (HoldExpiry(seen, 7, 99, now + 20) != now + 320)
            return Fail("a different item in the slot starts its own five minutes");
        using farplaneui::poolact::ExpiryFromServerMs;
        using farplaneui::poolact::NoteFresh;
        using farplaneui::poolact::ServerClock;
        ServerClock cal;
        NoteFresh(cal, 500000u, now);
        if (cal.ms != 500000u || ExpiryFromServerMs(500000u - 40000u, now, cal) != now + 260)
            return Fail("a server-uptime stamp ages from the fresh drop that calibrated it");
        if (ExpiryFromServerMs(500000u, now, ServerClock{}) != 0)
            return Fail("an uptime stamp with no fresh drop is not a clock yet");
    }

    std::puts("seam tests passed");
    return EXIT_SUCCESS;
}
