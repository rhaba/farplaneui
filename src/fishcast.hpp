#pragma once

// One fishing cast from line out to its end, and the session it counts toward (the tracker's fishing tab): what each
// fishing message means, when a cast begins and ends, how its outcome is counted, and the cues a bite gives (the
// verdict banner, the sound clip, the rumble). A cast is counted once; a later, firmer outcome replaces an earlier
// guess (a cast that went quiet is "gave up" until the game says otherwise).
//
// No Ashita and no Windows headers: tools/test_fishcast.cpp runs it headless; the caller passes the time in seconds.

#include <cstdint>
#include <iterator>
#include <string>

namespace farplaneui::fishcast
{
    // Fishing message ids (packet 0x027 / 0x036 / 0x043), as the PhoenixTracker addon names them.
    constexpr int kMsgNocatch = 0x04, kMsgMonster = 0x05, kMsgLine = 0x06, kMsgRod = 0x07, kMsgSmall = 0x08, kMsgLost = 0x09;
    constexpr int kMsgFull = 0x0A, kMsgMulti = 0x0E, kMsgRodBig = 0x11, kMsgRodHeavy = 0x12, kMsgLostSmall = 0x13;
    constexpr int kMsgLostSkill = 0x14, kMsgGiveBait = 0x24, kMsgGive = 0x25, kMsgCatch = 0x27, kMsgLarge = 0x32;
    constexpr int kMsgItem = 0x33, kMsgHookMob = 0x34, kMsgGood = 0x29, kMsgBad = 0x2A, kMsgTerrible = 0x2B;
    constexpr int kMsgUnsure = 0x2C, kMsgSure = 0x2D, kMsgPositive = 0x2E, kMsgKeen = 0x35, kMsgEpic = 0x36;
    constexpr int kMsgLostBig = 0x3C, kMsgChest = 0x40;

    // Player animations while fishing: 56 casting / line out, 57 a fish on the line.
    constexpr int kAnimCasting = 56, kAnimHooked = 57;

    // A cast whose line came in with no message is "gave up" after this long.
    constexpr double kQuietGiveUpSeconds = 2.0;

    // How a cast ended, as the session counts it.
    enum class Out : int
    {
        None = 0,
        Nothing,
        Monster,
        Snapped,
        Broke,
        Lost,
        Full,
        GaveUp,
        Caught,
        Chest,
        Count
    };

    // The bite a message announces, or nullptr when it isn't a bite.
    inline auto HookName(int msg) -> const char*
    {
        switch (msg)
        {
        case kMsgSmall: return "Small fish";
        case kMsgLarge: return "Large fish";
        case kMsgItem: return "Item";
        case kMsgHookMob: return "Monster";
        default: return nullptr;
        }
    }

    // The feeling a message gives about the bite, or nullptr.
    inline auto FeelingName(int msg) -> const char*
    {
        switch (msg)
        {
        case kMsgGood:
        case kMsgKeen:
        case kMsgUnsure:
        case kMsgSure:
        case kMsgPositive: return "Good catch";
        case kMsgBad: return "Bad feeling";
        case kMsgTerrible: return "Terrible feeling";
        case kMsgEpic: return "Epic catch";
        default: return nullptr;
        }
    }

    // How a message ends a cast, or Out::None when it doesn't.
    inline auto OutcomeOf(int msg) -> Out
    {
        switch (msg)
        {
        case kMsgNocatch: return Out::Nothing;
        case kMsgMonster: return Out::Monster;
        case kMsgLine: return Out::Snapped;
        case kMsgRod:
        case kMsgRodBig:
        case kMsgRodHeavy: return Out::Broke;
        case kMsgLost:
        case kMsgLostSmall:
        case kMsgLostSkill:
        case kMsgLostBig: return Out::Lost;
        case kMsgFull: return Out::Full;
        case kMsgGive:
        case kMsgGiveBait: return Out::GaveUp;
        case kMsgCatch:
        case kMsgMulti: return Out::Caught;
        case kMsgChest: return Out::Chest;
        default: return Out::None;
        }
    }

    // Items that don't count toward the daily fishing limit.
    inline auto FreeCatch(uint32_t id) -> bool
    {
        switch (id)
        {
        case 591:
        case 1624:
        case 1638:
        case 2341:
        case 5329:
        case 5330:
        case 65535: return true;
        default: return false;
        }
    }

    // --- Cues: what the tracker tells the player about a bite ---

    // The bite kinds the tracker shows (fishpool::KindOf): small fish, large fish, item, monster.
    constexpr int kBiteKinds = 4;

    // The bite card's banner: whether to reel this one in. Tone picks the banner colour.
    enum class Tone
    {
        Bad,
        Amber,
        Ok
    };
    struct Verdict
    {
        const char* text{nullptr}; // nullptr: no banner (no feeling yet)
        Tone tone{Tone::Bad};
    };
    // kind: the bite kind (-1 unknown); wanted: the kinds the player wants; feeling: the feeling message so far (-1
    // none); breakLine: a bad feeling warns the line could snap.
    inline auto VerdictFor(int kind, const bool (&wanted)[kBiteKinds], int feeling, bool breakLine) -> Verdict
    {
        if (kind < 0 || kind >= kBiteKinds)
            return {};
        if (!wanted[kind])
            return {"Bad Catch - Not Wanted", Tone::Bad};
        if (feeling == kMsgEpic)
            return {"Epic Catch - Unknown", Tone::Amber};
        if (FeelingName(feeling) == nullptr)
            return {};
        if (feeling == kMsgTerrible)
            return {"Bad Catch - Could Break", Tone::Bad};
        if (breakLine && feeling == kMsgBad)
            return {"Bad Catch - Could Snap", Tone::Bad};
        return {"Good Catch - No Break", Tone::Ok};
    }

    // The sound clip a bite plays: fish-on when the target fish can be on the line, release for anything else.
    enum class Clip
    {
        None,
        FishOn,
        Release
    };
    // The player's cue settings.
    struct ClipSettings
    {
        bool on{false};        // sound cues on
        std::string target;    // the fish to listen for (empty: none chosen)
        bool release{true};    // play the release clip for anything else
    };
    // Whether the target can be what's on the line: a row of the bite's pool (fishpool rows, anything with .name).
    template <class Rows>
    auto CanBite(const Rows& rows, const std::string& target) -> bool
    {
        if (target.empty())
            return false;
        for (const auto& row : rows)
            if (row.name != nullptr && target == row.name)
                return true;
        return false;
    }
    // knownBite: the bite's kind is known; canBite: CanBite for that kind's pool.
    inline auto ClipFor(const ClipSettings& cues, bool knownBite, bool canBite) -> Clip
    {
        if (!cues.on || !knownBite || cues.target.empty())
            return Clip::None;
        if (canBite)
            return Clip::FishOn;
        return cues.release ? Clip::Release : Clip::None;
    }

    // Gamepad rumble: motor strengths (0-255) and how long.
    struct Pulse
    {
        int strong, weak;
        double seconds;
    };
    constexpr Pulse kBitePulse[kBiteKinds] = {{140, 140, 0.35}, {255, 200, 0.80}, {80, 160, 0.30}, {255, 255, 1.00}};
    constexpr Pulse kNothingPulse          = {60, 60, 0.25};
    // The rumble for a bite of this kind, or nullptr when that kind's rumble is off.
    inline auto BitePulse(int kind, const bool (&enabled)[kBiteKinds]) -> const Pulse*
    {
        return kind >= 0 && kind < kBiteKinds && enabled[kind] ? &kBitePulse[kind] : nullptr;
    }
    // The rumble when a cast ends, or nullptr: only "nothing caught", and only when the player asked for it.
    inline auto EndPulse(int msg, bool nothingOn) -> const Pulse*
    {
        return msg == kMsgNocatch && nothingOn ? &kNothingPulse : nullptr;
    }

    // The fishing tab's session totals (until /fpui tracker reset).
    struct Session
    {
        int casts{0}, bites{0}, points{0}, outcome[static_cast<int>(Out::Count)]{};
        double started{0}; // seconds of the first counted cast (0 = none yet)
        float skill{0};    // skill gained this session
        auto Of(Out o) const -> int { return outcome[static_cast<int>(o)]; } // casts that ended this way
    };

    // The open cast (at most one) and the session it counts toward.
    class Casts
    {
    public:
        // The line went out (or a bite or animation shows one is out): a new cast. One left unresolved is gave up.
        void Begin(double now)
        {
            if (cast_.on && cast_.outcome == Out::None)
                Record(Out::GaveUp, true, now);
            cast_    = {};
            cast_.on = true;
        }
        // The line came in. With no outcome yet, Tick calls it gave up after kQuietGiveUpSeconds.
        void End(double now)
        {
            if (cast_.on && cast_.outcome == Out::None && cast_.endingAt == 0)
                cast_.endingAt = now;
        }
        // A bite message. True for the cast's first bite (counted); a repeat is ignored. Starts a cast when none is
        // open or the last one has its outcome.
        auto Bite(double now) -> bool
        {
            if (!cast_.on || cast_.outcome != Out::None)
                Begin(now);
            if (cast_.hooked)
                return false;
            cast_.hooked = true;
            ++session_.bites;
            return true;
        }
        // An outcome. final: the game said so, and nothing replaces it. False when the cast already has a final one.
        auto Record(Out outcome, bool final, double now) -> bool
        {
            if (!cast_.on)
                cast_ = {};
            cast_.on = true;
            if (cast_.final)
                return false;
            if (session_.started == 0)
                session_.started = now;
            if (cast_.outcome != Out::None)
                --session_.outcome[static_cast<int>(cast_.outcome)];
            else
                ++session_.casts;
            const int slot = static_cast<int>(outcome);
            if (slot > 0 && slot < static_cast<int>(std::size(session_.outcome)))
                ++session_.outcome[slot];
            cast_.outcome  = outcome;
            cast_.final    = final;
            cast_.endingAt = 0;
            return true;
        }
        // The player's animation changed (packet 0x037). True when a cast began or the line came in: the bite the
        // caller shows belongs to the old cast and is cleared.
        auto Animation(int prev, int anim, double now) -> bool
        {
            if (anim == kAnimCasting)
            {
                if (prev == kAnimCasting)
                    return false;
                Begin(now);
                return true;
            }
            if (anim == kAnimHooked)
            {
                if (cast_.on)
                    return false;
                Begin(now);
                return true;
            }
            End(now);
            return true;
        }
        // Every frame: a cast that went quiet with no message becomes gave up (replaceable).
        void Tick(double now)
        {
            if (cast_.on && cast_.endingAt > 0 && now - cast_.endingAt >= kQuietGiveUpSeconds && cast_.outcome == Out::None)
                Record(Out::GaveUp, false, now);
        }
        void AddPoint(void) { ++session_.points; }                  // a catch that counts toward the daily limit
        void AddSkill(float gained) { session_.skill += gained; }   // a fishing skill-up
        void ResetSession(void) { session_ = {}; }                  // /fpui tracker reset on the fishing tab
        void ResetCast(void) { cast_ = {}; }                        // forget the open cast without counting it

        auto Session(void) const -> const fishcast::Session& { return session_; }
        auto Open(void) const -> bool { return cast_.on; }          // a cast is in progress (or just ended)
        auto Outcome(void) const -> Out { return cast_.outcome; }   // the open cast's outcome so far (None = unknown)

    private:
        struct Cast
        {
            bool on{false}, hooked{false}, final{false};
            Out outcome{Out::None};
            double endingAt{0}; // when the line came in with no outcome (0 = not yet)
        };
        Cast cast_{};
        fishcast::Session session_{};
    };
}
