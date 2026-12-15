// FarplaneUI - panel keys: keyboard shortcuts for the side panels (pure, tested headless by tools/test_panelkeys.cpp;
// the Ashita binds are in modules/mod_panelkeys.cpp).
//
// A key is written the way players type it in settings and chat: "ctrl+shift+q", "alt+t", "f9". Letters and digits
// need Ctrl or Alt, so a bare W or 1 can never take a movement or macro key from the game.
#pragma once

#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace farplaneui::panelkeys
{
    struct Key
    {
        uint32_t dik{0}; // DirectInput scan code; 0 = no key
        bool ctrl{false}, alt{false}, shift{false};
        auto Valid(void) const -> bool { return dik != 0; }
        auto operator==(const Key& o) const -> bool { return dik == o.dik && ctrl == o.ctrl && alt == o.alt && shift == o.shift; }
        auto operator!=(const Key& o) const -> bool { return !(*this == o); }
    };

    namespace detail
    {
        struct Name
        {
            const char* name;
            uint32_t dik;
        };
        // Letters and digits (DirectInput DIK_* codes), then F1-F12.
        inline constexpr Name kNames[] = {
            {"a", 0x1E}, {"b", 0x30}, {"c", 0x2E}, {"d", 0x20}, {"e", 0x12}, {"f", 0x21}, {"g", 0x22}, {"h", 0x23}, {"i", 0x17},
            {"j", 0x24}, {"k", 0x25}, {"l", 0x26}, {"m", 0x32}, {"n", 0x31}, {"o", 0x18}, {"p", 0x19}, {"q", 0x10}, {"r", 0x13},
            {"s", 0x1F}, {"t", 0x14}, {"u", 0x16}, {"v", 0x2F}, {"w", 0x11}, {"x", 0x2D}, {"y", 0x15}, {"z", 0x2C},
            {"1", 0x02}, {"2", 0x03}, {"3", 0x04}, {"4", 0x05}, {"5", 0x06}, {"6", 0x07}, {"7", 0x08}, {"8", 0x09}, {"9", 0x0A},
            {"0", 0x0B},
            {"f1", 0x3B}, {"f2", 0x3C}, {"f3", 0x3D}, {"f4", 0x3E}, {"f5", 0x3F}, {"f6", 0x40}, {"f7", 0x41}, {"f8", 0x42},
            {"f9", 0x43}, {"f10", 0x44}, {"f11", 0x57}, {"f12", 0x58},
        };
        inline auto IsFunctionKey(uint32_t dik) -> bool { return (dik >= 0x3B && dik <= 0x44) || dik == 0x57 || dik == 0x58; }
        inline auto Lower(std::string s) -> std::string
        {
            for (char& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    } // namespace detail

    // "ctrl+shift+q" -> the key. On a mistake the key is invalid and *error says why (for chat).
    inline auto Parse(const std::string& text, std::string* error = nullptr) -> Key
    {
        auto fail = [&](const std::string& why) {
            if (error != nullptr)
                *error = why;
            return Key{};
        };
        Key k{};
        std::string s = detail::Lower(text), part;
        std::vector<std::string> parts;
        for (char c : s)
        {
            if (c == '+' || c == '-')
                parts.push_back(part), part.clear();
            else if (c != ' ')
                part += c;
        }
        parts.push_back(part);
        for (size_t i = 0; i + 1 < parts.size(); ++i)
        {
            const std::string& m = parts[i];
            if (m == "ctrl" || m == "control" || m == "ctl")
                k.ctrl = true;
            else if (m == "alt")
                k.alt = true;
            else if (m == "shift")
                k.shift = true;
            else
                return fail("'" + m + "' isn't Ctrl, Alt or Shift.");
        }
        const std::string& last = parts.back();
        if (last.empty())
            return fail("No key after the modifiers.");
        for (const auto& n : detail::kNames)
            if (last == n.name)
                k.dik = n.dik;
        if (k.dik == 0)
            return fail("'" + last + "' isn't a key I can bind: use a letter, a digit or F1-F12.");
        if (!detail::IsFunctionKey(k.dik) && !k.ctrl && !k.alt)
            return fail("A letter or digit needs Ctrl or Alt, so it can't take a game key.");
        return k;
    }

    // The key as settings show it: "Ctrl+Shift+Q".
    inline auto Format(const Key& k) -> std::string
    {
        if (!k.Valid())
            return "none";
        std::string s;
        if (k.ctrl)
            s += "Ctrl+";
        if (k.alt)
            s += "Alt+";
        if (k.shift)
            s += "Shift+";
        for (const auto& n : detail::kNames)
            if (n.dik == k.dik)
            {
                std::string name = n.name;
                for (char& c : name)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                return s + name;
            }
        return s + "?";
    }

    // Keyboard cycling through the panels. `order` is every panel in rail order (left top to bottom, then right),
    // `usable` whether its tab is showing, `current` the open one ("" if none). Forward from nothing opens the first;
    // past the last comes back to nothing, so one key steps through them all and then closes. Backward mirrors it.
    inline auto Cycle(const std::vector<std::string>& order, const std::vector<bool>& usable, const std::string& current, bool forward)
        -> std::string
    {
        std::vector<std::string> list;
        for (size_t i = 0; i < order.size() && i < usable.size(); ++i)
            if (usable[i])
                list.push_back(order[i]);
        if (list.empty())
            return "";
        int at = -1; // -1 = nothing open, the slot before the first and after the last
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i] == current)
                at = static_cast<int>(i);
        const int n    = static_cast<int>(list.size());
        int next       = forward ? at + 1 : (at < 0 ? n - 1 : at - 1);
        if (next >= n)
            next = -1;
        return next < 0 ? std::string() : list[static_cast<size_t>(next)];
    }
} // namespace farplaneui::panelkeys
