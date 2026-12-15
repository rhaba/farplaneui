// Headless checks for src/tracelog.hpp: where a module's trace goes, and what a line looks like.
#include "onoff.hpp"
#include "tracelog.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace farplaneui::tracelog;

static int failures = 0;
static void Check(bool ok, const char* expected)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: expected %s\n", expected);
        ++failures;
    }
}
static auto ReadAll(const std::string& path) -> std::string
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

int main()
{
    Check(PathFor("C:\\Ashita", "chat") == "C:\\Ashita\\logs\\farplaneui_chat_trace.log", "the trace in <install>\\logs, named for the module");
    Check(PathFor("C:\\Ashita\\", "chat") == "C:\\Ashita\\logs\\farplaneui_chat_trace.log", "a trailing backslash on the install path not doubled");

    const auto root = std::filesystem::temp_directory_path() / "fpui_tracelog_test";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const std::string install = root.string();

    Trace t;
    Check(!t.On(), "a trace to start off");
    t.Line(1, "dropped");
    Check(t.Start(install, "chat"), "Start to make the logs folder and the file");
    Check(t.On(), "the trace on after Start");
    t.Line(1000, "redirect: game input bar opened, %d chars", 12);
    t.Line(1050, "redirect: Escape down");
    Check(ReadAll(t.Path()) == "1000  redirect: game input bar opened, 12 chars\r\n1050  redirect: Escape down\r\n",
          "one line per event: the tick, two spaces, the text, CRLF");

    Trace again;
    again.Start(install, "chat");
    Check(ReadAll(again.Path()).empty(), "a new trace to empty the file from the last one");

    Check(again.Dropped() == 0, "no lines dropped while the file can be written");
    std::filesystem::remove_all(root, ec);
    again.Line(1500, "folder gone");
    Check(again.Dropped() == 1, "a line that can't be written counted as dropped");
    std::filesystem::create_directories(std::filesystem::path(again.Path()).parent_path(), ec);

    again.Stop();
    again.Line(2000, "after stop");
    Check(ReadAll(again.Path()).empty(), "no lines after Stop");

    // A named log, kept or emptied, and text past kLineMax written whole.
    const std::string named = LogPath(install, "farplaneui_pet.log");
    Check(named == install + "\\logs\\farplaneui_pet.log", "an older log to keep its own name in <install>\\logs");
    Trace pet;
    Check(pet.StartAt(named) && std::filesystem::exists(named), "StartAt to make the folder and the file");
    pet.Write(10, std::string(600, 'x'));
    Check(ReadAll(named) == "10  " + std::string(600, 'x') + "\r\n", "Write to keep text longer than kLineMax whole");
    Trace kept;
    kept.StartAt(named, true);
    kept.Write(20, "more");
    Check(ReadAll(named) == "10  " + std::string(600, 'x') + "\r\n20  more\r\n", "keep to add to the file instead of emptying it");

    // Switch: the on / off chat lines.
    Trace sw;
    const std::string on = Switch(sw, true, named, "Pet log", "/fpui party petlog off to stop.");
    Check(sw.On() && on == "Pet log on: " + named + ". /fpui party petlog off to stop.", "Switch on to start, name the file and say how to stop");
    Check(ReadAll(named).empty(), "Switch on to empty the file");
    Check(Switch(sw, true, named, "Pet log", "") == "Pet log is on: " + named + ".", "Switch on while on to say so and change nothing");
    Check(Switch(sw, false, named, "Pet log", "") == "Pet log off: " + named, "Switch off to stop and name the file");
    Check(!sw.On() && Switch(sw, false, named, "Pet log", "") == "Pet log is off.", "Switch off while off to say so");

    // A path that can't be opened (here: a folder) leaves the trace off and says why.
    const std::string folder = install + "\\logs";
    Trace blocked;
    const std::string fail = Switch(blocked, true, folder, "Pet log", "");
    Check(!blocked.On() && fail.rfind("Pet log: could not write " + folder, 0) == 0, "Switch to stay off and say it could not write");

    // The on / off / toggle argument.
    Check(farplaneui::ui::OnOff("on", false) && !farplaneui::ui::OnOff("off", true), "on and off to set");
    Check(farplaneui::ui::OnOff("ON", false) && !farplaneui::ui::OnOff("Off", true), "on and off in any case");
    Check(farplaneui::ui::OnOff("", false) && !farplaneui::ui::OnOff("", true), "no argument to flip");
    Check(farplaneui::ui::OnOff("toggle", true) == false, "any other word to flip");

    std::filesystem::remove_all(root, ec);
    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("tracelog: all checks passed\n");
    return EXIT_SUCCESS;
}
