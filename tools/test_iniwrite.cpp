// Headless test for src/iniwrite.hpp (one-pass settings file merge).
#include "iniwrite.hpp"

#include <cstdio>
#include <string>

using namespace farplaneui::ini;

namespace
{
    int failures = 0, checks = 0;
    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::printf("FAIL: %s\n", what.c_str());
        }
    }
}

int main(void)
{
    const std::string file = "[settings]\r\nenabled=1\r\nlines=10\r\n[layout]\r\nchatWidth=0.380\r\n[chat]\r\nshow=1\r\n";

    // Nothing to change: the same text back.
    Check(Merge(file, {}) == file, "no updates, same file");

    // A changed key stays where it is.
    Check(Merge(file, {{"settings", "lines", "12"}}) == "[settings]\r\nenabled=1\r\nlines=12\r\n[layout]\r\nchatWidth=0.380\r\n[chat]\r\nshow=1\r\n",
        "change in place");

    // Section and key matched without regard to case; the key keeps the new spelling.
    Check(Merge(file, {{"LAYOUT", "ChatWidth", "0.4"}}) == "[settings]\r\nenabled=1\r\nlines=10\r\n[layout]\r\nChatWidth=0.4\r\n[chat]\r\nshow=1\r\n",
        "case-insensitive");

    // A new key goes after the last key of its section; a new section at the end.
    Check(Merge(file, {{"layout", "dockSize", "200.000"}, {"dps", "kills", "42"}}) ==
              "[settings]\r\nenabled=1\r\nlines=10\r\n[layout]\r\nchatWidth=0.380\r\ndockSize=200.000\r\n[chat]\r\nshow=1\r\n[dps]\r\nkills=42\r\n",
        "new key and new section");

    // The same key twice: the later one wins, and there is still one line.
    Check(Merge(file, {{"chat", "show", "0"}, {"chat", "show", "1"}, {"dps", "a", "1"}, {"dps", "a", "2"}}) ==
              "[settings]\r\nenabled=1\r\nlines=10\r\n[layout]\r\nchatWidth=0.380\r\n[chat]\r\nshow=1\r\n[dps]\r\na=2\r\n",
        "last update wins");

    // LF-only input, blank lines, comments and text before the first header are kept; a blank line before the next
    // header stays below an appended key.
    const std::string lf = "; FarplaneUI\n\n[a]\nx=1\n\n[b]\n# note\ny = 2\n";
    Check(Merge(lf, {{"a", "z", "3"}, {"b", "y", "5"}}) == "; FarplaneUI\r\n\r\n[a]\r\nx=1\r\nz=3\r\n\r\n[b]\r\n# note\r\ny=5\r\n", "comments, blanks, spaces around =");

    // Values may hold '=' and the like; they go in as given.
    Check(Merge("", {{"chat", "tabs", "All=1;Say=0"}}) == "[chat]\r\ntabs=All=1;Say=0\r\n", "empty file, value with '='");

    // Duplicate sections: the first one is changed, as WritePrivateProfileString does.
    Check(Merge("[a]\r\nx=1\r\n[a]\r\nx=2\r\n", {{"a", "x", "9"}}) == "[a]\r\nx=9\r\n[a]\r\nx=2\r\n", "first of a duplicate section");

    // No trailing newline on the last line: it gets one.
    Check(Merge("[a]\r\nx=1", {{"a", "y", "2"}}) == "[a]\r\nx=1\r\ny=2\r\n", "missing final newline");

    // Updates with an empty section or key are ignored.
    Check(Merge(file, {{"", "k", "v"}, {"s", "", "v"}}) == file, "empty names ignored");

    std::printf("iniwrite: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
