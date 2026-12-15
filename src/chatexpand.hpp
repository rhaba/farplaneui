#pragma once

// The chat window's expanded log and the keys around it: which keys scroll it, how far, how it grows out of the
// chat window, where it sits, and the two F taps that F, F gives the game. No Ashita and no Windows headers,
// so tools/test_chatexpand.cpp can run it headless; mod_chat.cpp feeds it keys, times and sizes.

#include "chatowner.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace farplaneui::chatexpand
{
    // DirectInput scan codes (DIK_*).
    constexpr uint8_t kDikF         = 0x21;
    constexpr uint8_t kDikNumpadAdd = 0x4E;
    // The arrow keys, Page Up / Down, Home and End of the separate block (the keypad's move the character).
    constexpr uint8_t kScrollDik[] = {0xC8, 0xD0, 0xC9, 0xD1, 0xC7, 0xCF};

    // Window-message virtual keys (VK_*).
    constexpr uint32_t kVkEnter     = 0x0D;
    constexpr uint32_t kVkPageUp    = 0x21;
    constexpr uint32_t kVkPageDown  = 0x22;
    constexpr uint32_t kVkEnd       = 0x23;
    constexpr uint32_t kVkHome      = 0x24;
    constexpr uint32_t kVkUp        = 0x26;
    constexpr uint32_t kVkDown      = 0x28;
    constexpr uint32_t kVkF         = 'F';
    constexpr uint32_t kVkNumpadAdd = 0x6B;
    using chatowner::kVkEscape;
    // WM_KEYDOWN lParam bit 24: the key is in the extended block. The keypad sends the same virtual keys with
    // Num Lock off, without it.
    constexpr uint32_t kExtendedKey = 0x01000000u;

    // How long F (or numpad +) waits for Enter, and how long F then passes to the game while F, F taps it.
    constexpr uint64_t kLogArmMs = 1500;
    // The game's menu while its cursor is on the status icons.
    constexpr std::string_view kStatusIconMenu = "menu    buff";

    // F and numpad + open the log; Enter is what /fpui chat enterlog was made to trace. Every other key is left
    // out of the trace, so the file never holds what was typed.
    inline auto TracedKey(uint32_t vk) -> bool
    {
        return vk == kVkF || vk == kVkNumpadAdd || vk == kVkEnter;
    }

    enum class ScrollKey
    {
        None,
        LineUp,
        LineDown,
        PageUp,
        PageDown,
        Top,
        Latest,
    };

    // A window-message key as an expanded-log scroll key; None for any other key and for the keypad.
    inline auto ScrollKeyOf(uint32_t vk, uint32_t lparam) -> ScrollKey
    {
        if ((lparam & kExtendedKey) == 0)
            return ScrollKey::None;
        switch (vk)
        {
        case kVkUp: return ScrollKey::LineUp;
        case kVkDown: return ScrollKey::LineDown;
        case kVkPageUp: return ScrollKey::PageUp;
        case kVkPageDown: return ScrollKey::PageDown;
        case kVkHome: return ScrollKey::Top;
        case kVkEnd: return ScrollKey::Latest;
        default: return ScrollKey::None;
        }
    }

    // Scrolling the keys asked for, applied the next frame the expanded log draws.
    struct ScrollQueue
    {
        int lines{0}; // negative: up
        int pages{0};
        bool top{false};

        // Queues one key. Returns true for Latest, which the caller turns into its jump to the latest line.
        auto Add(ScrollKey key) -> bool
        {
            switch (key)
            {
            case ScrollKey::LineUp: --lines; break;
            case ScrollKey::LineDown: ++lines; break;
            case ScrollKey::PageUp: --pages; break;
            case ScrollKey::PageDown: ++pages; break;
            case ScrollKey::Top: Clear(), top = true; break;
            case ScrollKey::Latest: Clear(); return true;
            case ScrollKey::None: break;
            }
            return false;
        }
        auto Pending(void) const -> bool { return top || lines != 0 || pages != 0; }
        void Clear(void) { lines = pages = 0, top = false; }

        // The scroll position after the queued keys (a page is the view less one line, so a line stays in sight),
        // kept inside the content. Empties the queue.
        auto Apply(float scrollY, float lineH, float viewH, float total) -> float
        {
            const float page = std::max(lineH, viewH - lineH);
            const float next = scrollY + static_cast<float>(lines) * lineH + static_cast<float>(pages) * page;
            const float out  = top ? 0.0f : std::clamp(next, 0.0f, std::max(0.0f, total - viewH));
            Clear();
            return out;
        }
    };

    // The grow / fold animation.
    constexpr float kExpandSeconds = 0.22f;

    // One frame of it: progress (0 docked, 1 open) moves towards want so the whole run takes kExpandSeconds at any
    // frame rate. A frame longer than the run (a hitch) just finishes it.
    inline auto StepExpand(float progress, bool want, float dtSeconds, bool animate) -> float
    {
        if (!animate)
            return want ? 1.0f : 0.0f;
        const float step = std::clamp(dtSeconds, 0.0f, kExpandSeconds) / kExpandSeconds;
        return want ? std::min(1.0f, progress + step) : std::max(0.0f, progress - step);
    }

    // Ease-out (cubic): quick at first, settling into place.
    inline auto EaseOut(float progress) -> float
    {
        const float a = 1.0f - std::clamp(progress, 0.0f, 1.0f);
        return 1.0f - a * a * a;
    }

    struct Rect
    {
        float x{0}, y{0}, w{0}, h{0};
    };

    constexpr float kExpandedMinH = 200.0f; // the full-height log is never shorter than this
    constexpr float kPanelMinSize = 40.0f;  // nor, while it grows or makes room for the chat window, than this
    constexpr float kScreenMargin = 8.0f;

    // Where the expanded log sits on a sw x sh screen: the left side, full height. With the input line open the
    // chat window stays up, so the log takes the larger room beside it: above it, or below it when the docked
    // window is near the top.
    inline auto ExpandedRect(float sw, float sh, bool inputOpen, const Rect& dock) -> Rect
    {
        Rect r;
        r.x = 4.0f;
        r.y = std::max(kScreenMargin, sh * 0.02f);
        r.w = std::max(420.0f, sw * 0.46f);
        r.h = std::max(kExpandedMinH, sh - r.y - kScreenMargin);
        if (!inputOpen || dock.h <= 1.0f)
            return r;
        const float above    = dock.y - kScreenMargin - r.y;
        const float belowTop = dock.y + dock.h + kScreenMargin;
        const float below    = sh - kScreenMargin - belowTop;
        if (above >= kExpandedMinH || above >= below)
            r.h = std::max(kPanelMinSize, above);
        else
            r.y = belowTop, r.h = std::max(kPanelMinSize, below);
        return r;
    }

    // The panel at eased progress e, from the chat window (or, before it has drawn, a low band at the bottom of
    // the screen) to its open place. Pixel-aligned.
    inline auto GrowRect(const Rect& dock, const Rect& open, float sh, float e) -> Rect
    {
        Rect from{open.x, sh - kScreenMargin - open.h * 0.3f, open.w, open.h * 0.3f};
        if (dock.w > 1.0f && dock.h > 1.0f)
            from = dock;
        const auto mix = [e](float p, float q) { return std::floor(p + (q - p) * e); };
        return Rect{mix(from.x, open.x), mix(from.y, open.y), std::max(kPanelMinSize, mix(from.w, open.w)),
                    std::max(kPanelMinSize, mix(from.h, open.h))};
    }

    // F, F: neither real press reached the game, so the game is given two F taps (down, up, down, up, a few frames
    // apart so its polled key state sees each), which put its cursor on the status icons. F passes to the game
    // while they are sent.
    enum class TapStep
    {
        Idle,
        WaitRelease, // the real F is still held
        FirstDown,
        FirstUp,
        SecondDown,
        SecondUp,
    };
    enum class KeyEvent
    {
        None,
        Down,
        Up,
    };

    constexpr uint64_t kTapHoldMs   = 50;   // a tap's down to its up
    constexpr uint64_t kTapGapMs    = 80;   // a tap's up to the next step
    constexpr uint64_t kTapGiveUpMs = 3000; // a step that waits longer than this (F held down) ends the taps

    // Whether the player has any status icon: the game's icon slots, where 255 and below 1 are empty.
    inline auto AnyStatusIcon(const int16_t* icons, int count) -> bool
    {
        for (int i = 0; icons != nullptr && i < count; ++i)
            if (icons[i] > 0 && icons[i] != 255)
                return true;
        return false;
    }

    // Whether this press is the second log key of F, F (or numpad +, +) in the log key window, with no taps
    // running. With no status icons there is nothing for the game's cursor to select, and the taps would only
    // wake the game log, so they don't start.
    inline auto StartsStatusTaps(uint32_t vk, uint64_t now, uint64_t logArmUntil, bool tapping, bool statusIcons) -> bool
    {
        return (vk == kVkF || vk == kVkNumpadAdd) && logArmUntil != 0 && now <= logArmUntil && !tapping && statusIcons;
    }

    struct StatusTaps
    {
        TapStep step{TapStep::Idle};
        uint64_t at{0};        // when the current step began
        uint64_t passUntil{0}; // F goes to the game until then
        uint32_t key{kVkF};    // the key that started the taps: they wait for its release

        auto Active(void) const -> bool { return step != TapStep::Idle; }
        auto PassesF(uint64_t now) const -> bool { return passUntil != 0 && now < passUntil; }
        void Start(uint64_t now, uint32_t vk) { step = TapStep::WaitRelease, at = now, passUntil = 0, key = vk; }
        void Stop(void) { step = TapStep::Idle, passUntil = 0; }

        // One frame. focused: the game window has the keyboard. inputOpen: a chat line took it. fHeld: the key
        // that started the taps (key) is still down. buffMenuOpen: the game's cursor is already on the status icons. Returns the F event to send.
        auto Step(uint64_t now, bool focused, bool inputOpen, bool fHeld, bool buffMenuOpen) -> KeyEvent
        {
            if (step == TapStep::Idle)
                return KeyEvent::None;
            if (!focused || inputOpen || now - at > kTapGiveUpMs)
            {
                const bool down = step == TapStep::FirstDown || step == TapStep::SecondDown;
                Stop();
                return down ? KeyEvent::Up : KeyEvent::None; // never leave F down
            }
            switch (step)
            {
            case TapStep::WaitRelease:
                if (fHeld)
                    return KeyEvent::None;
                passUntil = now + kLogArmMs;
                step = TapStep::FirstDown, at = now;
                return KeyEvent::Down;
            case TapStep::FirstDown:
            case TapStep::SecondDown:
                if (now - at < kTapHoldMs)
                    return KeyEvent::None;
                step = step == TapStep::FirstDown ? TapStep::FirstUp : TapStep::SecondUp, at = now;
                return KeyEvent::Up;
            case TapStep::FirstUp:
                if (now - at < kTapGapMs)
                    return KeyEvent::None;
                if (buffMenuOpen)
                {
                    Stop(); // one tap was enough
                    return KeyEvent::None;
                }
                step = TapStep::SecondDown, at = now;
                return KeyEvent::Down;
            case TapStep::SecondUp:
                if (now - at >= kTapGapMs)
                    Stop(); // the game has read the last release
                return KeyEvent::None;
            case TapStep::Idle: break;
            }
            return KeyEvent::None;
        }
    };

    // What a key does to the expanded log: F (or numpad +) arms it, Enter inside kLogArmMs toggles it, Escape closes it.
    enum class LogStep
    {
        Pass,      // not a log key: the key goes on to the input line's rules
        Swallow,   // ours, nothing to do (a log key's release or repeat, a held Enter)
        Arm,       // F: wait for Enter (ours)
        StartTaps, // F, F: the game's status icons (ours; StatusTaps sends the game its two F presses)
        Toggle,    // Enter after F: open or close the expanded log (ours)
        Close,     // Escape: close the expanded log (ours)
    };

    struct LogAnswer
    {
        LogStep step{LogStep::Pass};
        uint64_t armUntil{0}; // the arm window after this key (0: disarmed)
    };

    // The facts around a log key, read by the caller.
    struct LogFacts
    {
        bool ownsLogKey{false};  // F is ours right now (our log on, nothing else typing, no menu, no modifier)
        bool blockF{false};      // setting: F opens this window's expanded log, not the game's
        bool menuOpen{false};    // a game menu is up
        bool forced{false};      // this window's expanded log is open
        bool inputOpen{false};   // the input line is open
        bool tapping{false};     // F, F taps are going
        bool statusIcons{false}; // you have status icons for F, F to reach
    };

    // In order: a log key we own (arms, or starts the F, F taps); Enter while armed (toggles; a held Enter is only
    // swallowed); any other key press disarms; then Escape closes an open expanded log.
    inline auto OnLogKey(uint32_t vk, bool up, bool repeat, uint64_t now, uint64_t armUntil, const LogFacts& f) -> LogAnswer
    {
        LogAnswer r{LogStep::Pass, armUntil};
        const bool logKey = vk == kVkF || vk == kVkNumpadAdd;
        if (f.ownsLogKey || (!logKey && armUntil != 0 && f.blockF))
        {
            if (logKey && f.ownsLogKey)
            {
                r.step = LogStep::Swallow;
                if (!up && !repeat)
                {
                    if (StartsStatusTaps(vk, now, armUntil, f.tapping, f.statusIcons))
                        r.step = LogStep::StartTaps, r.armUntil = 0;
                    else
                        r.step = LogStep::Arm, r.armUntil = now + kLogArmMs;
                }
                return r;
            }
            if (vk == kVkEnter && !up && armUntil != 0 && now <= armUntil && !f.menuOpen)
            {
                r.armUntil = 0;
                r.step     = repeat ? LogStep::Swallow : LogStep::Toggle;
                return r;
            }
            if (!up && !logKey)
                r.armUntil = 0;
        }
        if (vk == kVkEscape && f.blockF && f.forced && !f.inputOpen && !f.menuOpen && !up && !repeat)
            r.step = LogStep::Close;
        return r;
    }

    // The facts for the fallback chord, read by the caller.
    struct ChordFacts
    {
        bool blocked{false};     // another addon took the key
        bool modifier{false};    // Ctrl, Alt or Shift held
        bool gameBarOpen{false}; // the game's input bar is open
        bool textField{false};   // another text field is being typed into
        bool menuOpen{false};    // a game menu is up
        bool expanded{false};    // the expanded log is open
    };

    // Until the client's fulllog slot is known: F passes to the game and arms; Enter while armed toggles the expanded log
    // (ours); Escape closes it (ours). Every other press disarms and passes.
    inline auto OnFallbackChord(uint32_t vk, bool up, bool repeat, uint64_t now, uint64_t armUntil, const ChordFacts& f) -> LogAnswer
    {
        LogAnswer r{LogStep::Pass, armUntil};
        if (up)
            return r;
        r.armUntil = 0;
        if (f.blocked || f.modifier || f.gameBarOpen || f.textField)
            return r;
        if (vk == kVkF)
        {
            r.armUntil = f.menuOpen ? 0 : now + kLogArmMs; // F itself still reaches the game
            return r;
        }
        if (vk == kVkEnter && !f.menuOpen && armUntil != 0 && now <= armUntil)
            r.step = repeat ? LogStep::Swallow : LogStep::Toggle;
        else if (vk == kVkEscape && f.expanded && !f.menuOpen && !repeat)
            r.step = LogStep::Close;
        return r;
    }
}
