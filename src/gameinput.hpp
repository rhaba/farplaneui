#pragma once

// The game input bar, opened by the game while the input line is usable (a search result's "send tell",
// another menu that writes "/tell Name " into it), is redirected to the input line: its text is taken, the
// bar is closed with Escape (nothing in the SDK closes it), and the input line opens with that text.
//
// The Escape has to reach the game, so it is sent before the input line opens (an open input line keeps the whole
// keyboard from the game). If the bar does not close, it is left open with its text put back.
//
// No Ashita and no Windows headers: tools/test_gameinput.cpp runs it headless; mod_chat.cpp feeds it the bar's
// state and does what it returns.

#include <cstdint>
#include <string>

namespace farplaneui::gameinput
{
    constexpr uint8_t kDikEscape     = 0x01;
    constexpr uint64_t kHoldMs       = 50;  // Escape's press to its release
    constexpr uint64_t kCloseWaitMs  = 250; // after the release, how long the bar gets to close
    constexpr int kMaxEscapes        = 2;   // then it is left to the player

    enum class Key
    {
        None,
        EscapeDown,
        EscapeUp,
    };

    // What the caller does this frame, in this order: empty the game input bar, send the key, put text back in the
    // game input bar, open the input line with text.
    struct Action
    {
        bool clearGameBar{false};
        Key key{Key::None};
        bool restoreGameBar{false};
        bool openLine{false};
        std::string text;
    };

    class Redirect
    {
    public:
        // One frame. barOpen: the game input bar is open. lineUsable: the input line could take it (shown,
        // enabled, not already open). barText: the bar's text as plain text. enterHeld: Enter is down; the line
        // waits for it to come up, so the Enter that chose "send tell" can't send the half-written line.
        auto Step(uint64_t now, bool barOpen, bool lineUsable, const std::string& barText, bool enterHeld = false) -> Action
        {
            Action a;
            const bool opened = barOpen && !wasOpen_;
            wasOpen_          = barOpen;
            switch (phase_)
            {
            case Phase::Idle:
                if (!opened || !lineUsable)
                    break;
                text_    = barText;
                escapes_ = 1;
                phase_ = Phase::EscapeHeld, at_ = now;
                a.clearGameBar = true; // so the Escape only closes it
                a.key          = Key::EscapeDown;
                break;
            case Phase::EscapeHeld:
                if (now - at_ < kHoldMs)
                    break;
                phase_ = Phase::Waiting, at_ = now;
                a.key = Key::EscapeUp;
                break;
            case Phase::Waiting:
                if (!barOpen && enterHeld)
                    break;
                if (!barOpen)
                {
                    phase_      = Phase::Idle;
                    a.openLine = true;
                    a.text     = text_;
                    break;
                }
                if (now - at_ < kCloseWaitMs)
                    break;
                if (escapes_ < kMaxEscapes)
                {
                    ++escapes_;
                    phase_ = Phase::EscapeHeld, at_ = now;
                    a.key = Key::EscapeDown;
                    break;
                }
                phase_            = Phase::Idle; // the bar stayed: leave it as the game opened it
                a.restoreGameBar = true;
                a.text           = text_;
                break;
            }
            return a;
        }
        auto Busy(void) const -> bool { return phase_ != Phase::Idle; }

    private:
        enum class Phase
        {
            Idle,
            EscapeHeld,
            Waiting,
        };
        Phase phase_{Phase::Idle};
        uint64_t at_{0};
        int escapes_{0};
        bool wasOpen_{false};
        std::string text_;
    };
}
