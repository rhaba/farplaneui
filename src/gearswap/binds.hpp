/**
 * Farplane UI - GearSwap host: Windower key binds.
 *
 * GearSwap files bind keys through the Windower console: send_command('bind ^f9 gs c cycle HybridMode').
 * This parses that syntax into a DirectInput key code and modifier flags; the plugin registers it
 * with Ashita's host::Keyboard::Bind (mod_gearswap.cpp), running the bound line through the same console
 * emulation as send_command.
 *
 * Windower syntax: bind [modifiers]key command
 *   ^ Ctrl   ! Alt   @ Win   # Apps   ~ Shift
 *   % only while the chat line is closed   $ only while it is open
 *   key: a-z, 0-9, f1-f15, numpad0-numpad9, numpad* numpad- numpad+ numpad. numpad/ numpadenter,
 *        escape, tab, enter, space, backspace, capslock, numlock, scrolllock, pause, sysrq,
 *        insert, delete, home, end, pageup, pagedown, up, down, left, right,
 *        ` - = [ ] \ ; ' , . /, lwin, rwin, apps   (case does not matter; "\\" is a backslash)
 * unbind [modifiers]key
 * A command wrapped in one pair of quotes has them removed. Enter / Escape with no Ctrl / Alt / Win /
 * Apps only fire while the chat line is closed (and can't be chat-open binds), so a bind can't take
 * away the keys used to type an unbind.
 */

#ifndef FARPLANEUI_GEARSWAP_BINDS_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_BINDS_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cstdint>
#include <string>

namespace farplaneui::gearswap
{
    struct KeyBind
    {
        uint32_t dik{0}; // DirectInput key code (DIK_*)
        bool ctrl{false}, alt{false}, shift{false}, win{false}, apps{false};
        bool inputClosed{false}, inputOpen{false}; // % and $
        bool guarded{false};                        // ParseBind made it chat-closed-only (Enter / Escape)
        std::string command;                        // Windower console line to run (bind only)

        // Same key and modifiers (what unbind matches on).
        auto SameKey(const KeyBind& o) const -> bool
        {
            return dik == o.dik && ctrl == o.ctrl && alt == o.alt && shift == o.shift && win == o.win && apps == o.apps &&
                   inputClosed == o.inputClosed && inputOpen == o.inputOpen;
        }
    };

    // "^f9" -> Ctrl + F9. False (with `error` set) for an unknown key or no key.
    auto ParseKey(const std::string& token, KeyBind& out, std::string& error) -> bool;
    // The text after "bind": "^f9 gs c cycle HybridMode". False if the key is bad or there is no command.
    auto ParseBind(const std::string& args, KeyBind& out, std::string& error) -> bool;
    // The Enter / Escape rule above, for a parsed key (bind and unbind both apply it, so they match).
    auto GuardChatKey(KeyBind& key, std::string& error) -> bool;
    // DIK code for a Windower key name (lower case, no modifiers); 0 if unknown.
    auto KeyCode(const std::string& name) -> uint32_t;
} // namespace farplaneui::gearswap

#endif
