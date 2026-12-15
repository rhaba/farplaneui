#pragma once

// One answer for who owns the keyboard. The chat window, both DirectInput hooks, and GearSwap's
// chat_open all read it. Hiding the game's own log is a separate fact.
//
// CloseKey: the key that closed the input line (Enter sent it, Escape cancelled it) or toggled the expanded log stays
// ours while it is held, so its repeat and release never reach the game as confirm / clear target. Tested by
// tools/test_closekey.cpp.

#include <cstdint>

namespace farplaneui::chatowner
{
    struct Facts
    {
        bool lineUsable{false};
        bool wantsKeys{false};
        bool focus{false};
        bool swallowEnter{false};
        bool swallowEscape{false};
        bool withinEnterBlock{false};
        bool submitHeld{false};
        bool cancelHeld{false};
    };

    struct Answer
    {
        bool ownsKeyboard{false};
        bool blockEnter{false};
        bool blockEscape{false};
        bool chatOpen{false};
    };

    inline auto Decide(const Facts& f) -> Answer
    {
        Answer a;
        a.ownsKeyboard = f.lineUsable && (f.wantsKeys || f.focus);
        a.chatOpen     = a.ownsKeyboard;
        a.blockEnter   = a.ownsKeyboard || f.swallowEnter || f.withinEnterBlock || f.submitHeld;
        a.blockEscape  = f.swallowEscape || f.cancelHeld;
        return a;
    }

    constexpr uint32_t kVkEnter  = 0x0D; // VK_RETURN
    constexpr uint32_t kVkEscape = 0x1B; // VK_ESCAPE

    // How long each guard lasts. The held-key guards also need the key physically down, so a release the window
    // never saw (alt-tab while holding it) can't keep a key blocked.
    constexpr uint64_t kReleaseGraceMs = 400;  // after the close key's key-up, Enter stays hidden: DirectInput may lag
    constexpr uint64_t kSentHeldMs     = 3000; // the Enter that sent a line, while held
    constexpr uint64_t kCancelHeldMs   = 1500; // the Escape that cancelled the line, while held

    class CloseKey
    {
    public:
        // This key (Enter or Escape), going down now, closed the input line or toggled the expanded log: it is ours
        // until its key-up.
        void Closed(uint32_t vk, uint64_t now)
        {
            key_ = vk;
            if (vk == kVkEnter)
                sentAt_ = now;
            else if (vk == kVkEscape)
                cancelAt_ = now;
        }
        // The line was sent or cancelled without the key message (ImGui saw the key, the hook did not): only the
        // time-bounded held guard applies.
        void Sent(uint64_t now) { sentAt_ = now; }
        void Cancelled(uint64_t now) { cancelAt_ = now; }

        // A key message (WM_KEYDOWN / UP) for vk. True when it is the close key and stays ours; its key-up frees it
        // and starts the release grace, which hides Enter (either close key's release starts it, as it always has).
        auto Message(uint32_t vk, bool keyUp, uint64_t now) -> bool
        {
            if (key_ == 0 || vk != key_)
                return false;
            if (keyUp)
            {
                key_          = 0;
                graceUntil_   = now + kReleaseGraceMs;
            }
            return true;
        }

        // The line went away without its close key's release (a command hid chat, a cutscene began). The key-up may
        // never arrive, so the close key is forgotten and the time-bounded held guards (set by Closed) cover it.
        void Dropped(void) { key_ = 0; }

        auto Key(void) const -> uint32_t { return key_; }

        // The close-key facts for Decide.
        void Fill(Facts& f, uint64_t now, bool enterDown, bool escapeDown) const
        {
            f.swallowEnter     = f.lineUsable && key_ == kVkEnter && enterDown;
            f.swallowEscape    = f.lineUsable && key_ == kVkEscape && escapeDown;
            f.withinEnterBlock = now < graceUntil_;
            f.submitHeld       = sentAt_ != 0 && now - sentAt_ < kSentHeldMs && enterDown;
            f.cancelHeld       = cancelAt_ != 0 && now - cancelAt_ < kCancelHeldMs && escapeDown;
        }

    private:
        uint32_t key_{0};        // the close key, until its key-up (0 = none)
        uint64_t sentAt_{0};     // when Enter last sent the line (0 = never; ticks are never 0 on a running PC)
        uint64_t cancelAt_{0};   // when Escape last cancelled the line (0 = never)
        uint64_t graceUntil_{0}; // Enter stays hidden from DirectInput until this tick
    };

    // Keys held for the client's tell-reply chord (Ctrl+R, no Alt, no Shift). The client reads
    // this from DirectInput. The window-message hook can open our line and still leave the
    // client's own tell bar up, and nothing in the SDK closes that bar.
    struct TellChord
    {
        bool ctrl{false};
        bool alt{false};
        bool shift{false};
        bool r{false};
    };

    struct TellHide
    {
        bool r{false};
        bool ctrl{false};
    };

    inline auto HideTellReply(const TellChord& c) -> TellHide
    {
        TellHide h;
        if (c.alt || c.shift || !c.ctrl || !c.r)
            return h;
        h.r    = true;
        h.ctrl = true;
        return h;
    }

    inline auto OpenFlag(void) -> bool&
    {
        static bool open = false;
        return open;
    }

    inline void SetOpen(bool open) { OpenFlag() = open; }
    inline auto Open(void) -> bool { return OpenFlag(); }
}
