#pragma once

#include "chatowner.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <algorithm>
#include <vector>

namespace farplaneui::chatinput
{
    // The decoded incoming tell format is [optional timestamp] Name>> message.
    // Restrict the recipient to name characters before inserting it into a command.
    inline auto TellSender(std::string_view line) -> std::string
    {
        const auto end = line.find(">>");
        if (end == std::string_view::npos)
            return {};
        auto begin = end;
        while (begin > 0)
        {
            const char c = line[begin - 1];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-'))
                break;
            --begin;
        }
        if (begin == end || (begin != 0 && line[begin - 1] != ' ' && line[begin - 1] != ']'))
            return {};
        return std::string(line.substr(begin, end - begin));
    }

    inline auto ReplyCommand(const std::string& sender) -> std::string
    {
        return sender.empty() ? "/tell " : "/tell " + sender + " ";
    }

    inline auto SameWord(std::string_view a, std::string_view b) -> bool
    {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
            [&](char x, char y) { return lower(x) == lower(y); });
    }

    // Text after the slash command. /tell and /t also drop the recipient word. A draft with no
    // leading slash is kept whole. Spaces between the command and the body are skipped; spaces
    // that follow a tell recipient stay, matching a reply that only changes the name.
    inline auto CommandMessage(std::string_view draft) -> std::string
    {
        if (draft.empty() || draft.front() != '/')
            return std::string(draft);
        const auto commandEnd = draft.find(' ');
        const auto command = commandEnd == std::string_view::npos ? draft : draft.substr(0, commandEnd);
        if (SameWord(command, "/tell") || SameWord(command, "/t"))
        {
            if (commandEnd == std::string_view::npos)
                return {};
            const auto nameStart = draft.find_first_not_of(' ', commandEnd);
            if (nameStart == std::string_view::npos)
                return {};
            const auto nameEnd = draft.find(' ', nameStart);
            if (nameEnd == std::string_view::npos)
                return {};
            return std::string(draft.substr(nameEnd + 1));
        }
        if (commandEnd == std::string_view::npos)
            return {};
        const auto text = draft.find_first_not_of(' ', commandEnd);
        return text == std::string_view::npos ? std::string() : std::string(draft.substr(text));
    }

    inline auto ApplyMode(std::string_view draft, std::string_view prefix) -> std::string
    {
        return std::string(prefix) + CommandMessage(draft);
    }

    class ReplyHistory
    {
        std::vector<std::string> senders_; // most recent first, unique recipients
        std::string selected_;
    public:
        void Observe(const std::string& sender)
        {
            if (sender.empty()) return;
            senders_.erase(std::remove_if(senders_.begin(), senders_.end(),
                [&](const auto& s) { return SameWord(s, sender); }), senders_.end());
            senders_.insert(senders_.begin(), sender);
            if (senders_.size() > 20) senders_.pop_back();
        }
        void ResetCycle() { selected_.clear(); }
        // The sender Next() would pick, without moving the cycle (so a reply that can't be applied,
        // e.g. too long for the field, doesn't skip a sender).
        auto Peek() const -> std::string
        {
            if (senders_.empty()) return {};
            const auto it = std::find_if(senders_.begin(), senders_.end(),
                [&](const auto& s) { return SameWord(s, selected_); });
            return it == senders_.end() || it + 1 == senders_.end() ? senders_.front() : *(it + 1);
        }
        void Select(const std::string& sender) { selected_ = sender; }
        auto Next() -> std::string
        {
            selected_ = Peek();
            return selected_;
        }
        // Change only the recipient of an existing tell; keep the unsent message intact.
        // Another command ("/" from the slash key, "/l hi", "/p ok") becomes the tell and only its
        // text is kept ("/l hi" -> "/tell Bob hi", never "/tell Bob /l hi").
        static auto Retarget(std::string_view draft, const std::string& sender) -> std::string
        {
            if (sender.empty())
                return draft.empty() ? ReplyCommand("") : std::string(draft);
            return ApplyMode(draft, ReplyCommand(sender));
        }
    };

    enum class Open { None, Empty, Slash, Reply, Say, Tell, Party, Linkshell };

    inline auto ModePrefix(Open mode) -> std::string_view
    {
        switch (mode)
        {
        case Open::Say: return "/say ";
        case Open::Tell: return "/tell ";
        case Open::Party: return "/party ";
        case Open::Linkshell: return "/linkshell ";
        default: return {};
        }
    }

    // Windows virtual-key values, kept independent of Ashita for headless tests.
    // Ctrl+Shift stays with the game while the line is closed (shift defaults off for older callers).
    inline auto Opening(unsigned key, bool control, bool alt, bool space, bool slash, bool shift = false) -> Open
    {
        if (alt)
            return Open::None;
        if (control)
        {
            if (shift)
                return Open::None;
            switch (key)
            {
            case 'R': return Open::Reply;
            case 'S': return Open::Say;
            case 'T': return Open::Tell;
            case 'P': return Open::Party;
            case 'L': return Open::Linkshell;
            default: return Open::None;
            }
        }
        if (space && key == 0x20)
            return Open::Empty;
        if (slash && (key == 0xBF || key == 0x6F))
            return Open::Slash;
        return Open::None; // Enter remains available to menus/trades.
    }

    // The keys that switch an open line's chat mode (Ctrl+R / S / T / P / L).
    inline auto IsMode(Open o) -> bool
    {
        return o == Open::Reply || o == Open::Say || o == Open::Tell || o == Open::Party || o == Open::Linkshell;
    }

    using chatowner::kVkEnter;
    using chatowner::kVkEscape;
    constexpr unsigned kVkInsert = 0x2D;

    // The text a new line starts with for each opening (Reply starts empty, then takes its mode).
    inline auto OpenText(Open o) -> std::string_view
    {
        if (o == Open::Slash)
            return "/";
        return ModePrefix(o);
    }

    // WM_KEYDOWN / WM_KEYUP lParam bits.
    constexpr uint32_t kKeyUpBit      = 0x80000000u; // transition state: the key is going up
    constexpr uint32_t kWasDownBit    = 0x40000000u; // previous state: down already (auto-repeat, or any key-up)

    // One key message (WM_KEYDOWN / WM_KEYUP) and the modifiers held with it.
    struct Key
    {
        unsigned vk{0};
        bool up{false};
        bool repeat{false}; // Windows auto-repeat (set on every key-up too)
        bool ctrl{false};
        bool alt{false};
        bool shift{false};
    };

    inline auto KeyOf(unsigned vk, uint32_t lparam, bool ctrl, bool alt, bool shift) -> Key
    {
        return {vk, (lparam & kKeyUpBit) != 0, (lparam & kWasDownBit) != 0, ctrl, alt, shift};
    }

    // Opening, for one key message.
    inline auto Opening(const Key& k, bool space, bool slash) -> Open
    {
        return Opening(k.vk, k.ctrl, k.alt, space, slash, k.shift);
    }

    // The input line is closed. Who else may already have this key, and which opening keys are on.
    struct Gate
    {
        bool addonOwns{false};   // another addon blocked the key first
        bool gameBarOpen{false}; // the game's own input bar is open
        bool textField{false};   // another ImGui text field is being typed into
        bool gameMenu{false};    // a game menu is up: Space and / are its own. The Ctrl chords still open the line,
                                 // since holding Ctrl can itself put up a menu (the macro bar)
        bool space{false};       // Space opens the line (setting)
        bool slash{false};       // / opens the line with a slash (setting)
    };

    // What a key does to a closed line.
    struct Opened
    {
        Open open{Open::None}; // open the line this way (None: leave it closed)
        bool block{false};     // the key is ours, hidden from the game
    };

    // A key while the line is closed (the expanded-log chord is checked first, by the caller). An opening key is ours,
    // up and down; only its first press opens. A held mode key repeats and must not reopen the line.
    inline auto OnClosed(const Key& k, const Gate& g) -> Opened
    {
        Opened r;
        if (g.addonOwns || g.gameBarOpen || g.textField)
            return r;
        const auto o = Opening(k, g.space, g.slash);
        if (o == Open::None || (g.gameMenu && !IsMode(o)))
            return r;
        r.block = true;
        if (!k.up && !(IsMode(o) && k.repeat))
            r.open = o;
        return r;
    }

    // What a key does to an open line.
    struct LineKey
    {
        Open mode{Open::None}; // switch the line to this mode
        bool paste{false};     // read the clipboard into the line
        bool cancel{false};    // Escape: close the line, dropping its text
        bool send{false};      // Enter: ImGui sends the line this frame
        bool block{false};     // the key is ours, hidden from the game
    };

    // A key while the line is open. wantsKeys: the field has (or is taking) the keyboard. A line that never focused stays
    // open for the watchdog and its keys still reach the game; Escape and Enter close it either way.
    inline auto OnOpen(const Key& k, bool wantsKeys) -> LineKey
    {
        LineKey r;
        const bool press = !k.up && !k.repeat;
        if (wantsKeys)
        {
            const auto o = Opening(k, false, false);
            if (IsMode(o))
            {
                if (press) // one step per physical press
                    r.mode = o;
                r.block = true;
                return r;
            }
            // Ctrl+V and Shift+Insert. The hook eats the key, so ImGui may never see it.
            r.paste = press && !k.alt && ((k.ctrl && !k.shift && k.vk == 'V') || (k.shift && !k.ctrl && k.vk == kVkInsert));
        }
        r.cancel  = k.vk == kVkEscape && !k.up;
        r.send    = k.vk == kVkEnter && !k.up;
        r.block   = wantsKeys;
        return r;
    }
}
