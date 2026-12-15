// Tests for src/panelkeys.hpp: parsing and showing panel keys, and keyboard cycling through the panels.
#include "panelkeys.hpp"

#include <cstdio>

namespace
{
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
} // namespace

int main()
{
    namespace pk = farplaneui::panelkeys;
    std::string err;

    pk::Key k = pk::Parse("ctrl+shift+q", &err);
    Check(k.Valid() && k.ctrl && k.shift && !k.alt && k.dik == 0x10, "ctrl+shift+q");
    Check(pk::Format(k) == "Ctrl+Shift+Q", "formats back");
    Check(pk::Parse("Ctrl + Shift + Q") == k, "spaces and case");
    Check(pk::Parse("shift-ctrl-q") == k, "dashes, any order");
    Check(pk::Parse("ctrl+i").dik == 0x17 && pk::Parse("ctrl+e").dik == 0x12, "matches the Items keys' codes");
    Check(pk::Parse("alt+1").dik == 0x02 && pk::Parse("alt+0").dik == 0x0B, "digits");
    k = pk::Parse("f9");
    Check(k.Valid() && !k.ctrl && k.dik == 0x43 && pk::Format(k) == "F9", "bare F9 is fine");
    Check(pk::Parse("f11").dik == 0x57 && pk::Parse("f12").dik == 0x58, "F11 and F12 aren't after F10");
    Check(pk::Format(pk::Parse("ctrl+alt+shift+f12")) == "Ctrl+Alt+Shift+F12", "all three modifiers");

    Check(!pk::Parse("q", &err).Valid() && !err.empty(), "a bare letter is refused");
    Check(!pk::Parse("shift+q").Valid(), "shift alone doesn't protect a letter");
    Check(!pk::Parse("ctrl+").Valid(), "no key");
    Check(!pk::Parse("ctrl+tab").Valid(), "unknown key");
    Check(!pk::Parse("meta+q").Valid(), "unknown modifier");
    Check(!pk::Parse("").Valid() && pk::Format(pk::Key{}) == "none", "empty");

    // Cycling: loot, dps on the left; tracker, quests, craft on the right; dps's tab hidden.
    const std::vector<std::string> order{"loot", "dps", "tracker", "quests", "craft"};
    const std::vector<bool> usable{true, false, true, true, true};
    Check(pk::Cycle(order, usable, "", true) == "loot", "nothing open: first");
    Check(pk::Cycle(order, usable, "loot", true) == "tracker", "skips a hidden tab");
    Check(pk::Cycle(order, usable, "craft", true).empty(), "past the last: close");
    Check(pk::Cycle(order, usable, "", false) == "craft", "backward from nothing: last");
    Check(pk::Cycle(order, usable, "tracker", false) == "loot", "backward skips the hidden tab");
    Check(pk::Cycle(order, usable, "loot", false).empty(), "backward past the first: close");
    Check(pk::Cycle(order, usable, "dps", true) == "loot", "open but hidden counts as nothing open");
    Check(pk::Cycle(order, {false, false, false, false, false}, "", true).empty(), "no panels at all");
    Check(pk::Cycle(order, {true, true}, "dps", true).empty(), "usable shorter than order");

    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
