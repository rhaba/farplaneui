/**
 * Farplane UI - GearSwap host: Windower key bind parsing. See binds.hpp.
 */

#include "binds.hpp"

#include <cctype>
#include <cstring>

namespace farplaneui::gearswap
{
    namespace
    {
        // Windower key names -> DirectInput codes (dinput.h DIK_*).
        struct Name
        {
            const char* name;
            uint32_t dik;
        };
        constexpr Name kNames[] = {
            {"escape", 0x01}, {"esc", 0x01}, {"1", 0x02}, {"2", 0x03}, {"3", 0x04}, {"4", 0x05}, {"5", 0x06}, {"6", 0x07}, {"7", 0x08},
            {"8", 0x09}, {"9", 0x0A}, {"0", 0x0B}, {"-", 0x0C}, {"minus", 0x0C}, {"=", 0x0D}, {"equals", 0x0D}, {"backspace", 0x0E},
            {"back", 0x0E}, {"tab", 0x0F}, {"q", 0x10}, {"w", 0x11}, {"e", 0x12}, {"r", 0x13}, {"t", 0x14}, {"y", 0x15}, {"u", 0x16},
            {"i", 0x17}, {"o", 0x18}, {"p", 0x19}, {"[", 0x1A}, {"]", 0x1B}, {"enter", 0x1C}, {"return", 0x1C}, {"a", 0x1E},
            {"s", 0x1F}, {"d", 0x20}, {"f", 0x21}, {"g", 0x22}, {"h", 0x23}, {"j", 0x24}, {"k", 0x25}, {"l", 0x26}, {";", 0x27},
            {"'", 0x28}, {"`", 0x29}, {"\\", 0x2B}, {"z", 0x2C}, {"x", 0x2D}, {"c", 0x2E}, {"v", 0x2F}, {"b", 0x30}, {"n", 0x31},
            {"m", 0x32}, {",", 0x33}, {".", 0x34}, {"/", 0x35}, {"numpad*", 0x37}, {"space", 0x39}, {"capslock", 0x3A}, {"f1", 0x3B},
            {"f2", 0x3C}, {"f3", 0x3D}, {"f4", 0x3E}, {"f5", 0x3F}, {"f6", 0x40}, {"f7", 0x41}, {"f8", 0x42}, {"f9", 0x43},
            {"f10", 0x44}, {"numlock", 0x45}, {"scrolllock", 0x46}, {"numpad7", 0x47}, {"numpad8", 0x48}, {"numpad9", 0x49},
            {"numpad-", 0x4A}, {"numpad4", 0x4B}, {"numpad5", 0x4C}, {"numpad6", 0x4D}, {"numpad+", 0x4E}, {"numpad1", 0x4F},
            {"numpad2", 0x50}, {"numpad3", 0x51}, {"numpad0", 0x52}, {"numpad.", 0x53}, {"f11", 0x57}, {"f12", 0x58},
            {"f13", 0x64}, {"f14", 0x65}, {"f15", 0x66}, {"numpadenter", 0x9C}, {"numpad/", 0xB5}, {"sysrq", 0xB7},
            {"pause", 0xC5}, {"home", 0xC7}, {"up", 0xC8}, {"pageup", 0xC9}, {"left", 0xCB}, {"right", 0xCD}, {"end", 0xCF},
            {"down", 0xD0}, {"pagedown", 0xD1}, {"insert", 0xD2}, {"delete", 0xD3}, {"lwin", 0xDB}, {"rwin", 0xDC},
            {"apps", 0xDD},
        };

        auto Lower(std::string s) -> std::string
        {
            for (auto& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
    } // namespace

    auto KeyCode(const std::string& name) -> uint32_t
    {
        std::string n = Lower(name);
        if (n == "\\\\") // written escaped in the console line: one backslash
            n = "\\";
        for (const auto& k : kNames)
            if (n == k.name)
                return k.dik;
        return 0;
    }

    auto ParseKey(const std::string& token, KeyBind& out, std::string& error) -> bool
    {
        size_t i = 0;
        // Modifiers come first. A modifier character can also be a key on its own ("bind ~ ..." is
        // not valid Windower, but "bind ^` ..." is), so stop before the last character.
        for (; i + 1 < token.size(); ++i)
        {
            const char c = token[i];
            if (c == '^')
                out.ctrl = true;
            else if (c == '!')
                out.alt = true;
            else if (c == '@')
                out.win = true;
            else if (c == '#')
                out.apps = true;
            else if (c == '~')
                out.shift = true;
            else if (c == '%')
                out.inputClosed = true;
            else if (c == '$')
                out.inputOpen = true;
            else
                break;
        }
        const std::string key = token.substr(i);
        out.dik               = KeyCode(key);
        if (out.dik == 0)
        {
            error = "unknown key '" + key + "'";
            return false;
        }
        return true;
    }

    auto ParseBind(const std::string& args, KeyBind& out, std::string& error) -> bool
    {
        size_t a = 0;
        while (a < args.size() && std::isspace(static_cast<unsigned char>(args[a])))
            ++a;
        size_t b = a;
        while (b < args.size() && !std::isspace(static_cast<unsigned char>(args[b])))
            ++b;
        if (b == a)
        {
            error = "no key";
            return false;
        }
        if (!ParseKey(args.substr(a, b - a), out, error))
            return false;
        while (b < args.size() && std::isspace(static_cast<unsigned char>(args[b])))
            ++b;
        size_t e = args.size();
        while (e > b && std::isspace(static_cast<unsigned char>(args[e - 1])))
            --e;
        out.command = args.substr(b, e - b);
        // bind f9 "gs c a; gs c b": the whole command quoted (so its ';' stays in the bind).
        if (out.command.size() >= 2 && out.command.front() == '"' && out.command.back() == '"')
            out.command = out.command.substr(1, out.command.size() - 2);
        if (out.command.empty())
        {
            error = "no command";
            return false;
        }
        return GuardChatKey(out, error);
    }

    auto GuardChatKey(KeyBind& key, std::string& error) -> bool
    {
        // Enter and Escape without Ctrl / Alt / Win / Apps would take over the keys that open, send and
        // close the chat line, possibly with no way left to type an unbind. They only fire while the
        // chat line is closed, and never as chat-open-only binds.
        const bool chatKey = key.dik == 0x1C || key.dik == 0x9C || key.dik == 0x01;
        if (!chatKey || key.ctrl || key.alt || key.win || key.apps)
            return true;
        if (key.inputOpen)
        {
            error = "Enter / Escape can't be bound while the chat line is open";
            return false;
        }
        if (!key.inputClosed)
        {
            key.inputClosed = true;
            key.guarded     = true;
        }
        return true;
    }
} // namespace farplaneui::gearswap
