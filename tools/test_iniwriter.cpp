// Test for src/iniwriter.cpp on real files: the background writer, what it skips, and that Stop leaves it all on disk.
#include "iniwriter.hpp"

#include <Windows.h>

#include <cstdio>
#include <string>

using namespace farplaneui;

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
    auto Read(const std::string& path) -> std::string
    {
        std::string out;
        FILE* f = nullptr;
        if (::fopen_s(&f, path.c_str(), "rb") == 0 && f != nullptr)
        {
            char buf[4096];
            size_t n = 0;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                out.append(buf, n);
            std::fclose(f);
        }
        return out;
    }
    void Write(const std::string& path, const std::string& text)
    {
        FILE* f = nullptr;
        if (::fopen_s(&f, path.c_str(), "wb") == 0 && f != nullptr)
        {
            std::fwrite(text.data(), 1, text.size(), f);
            std::fclose(f);
        }
    }
}

int main(void)
{
    char dir[MAX_PATH]{};
    ::GetTempPathA(MAX_PATH, dir);
    const std::string path = std::string(dir) + "fpui_test_iniwriter.ini";
    const std::string start = "[settings]\r\nenabled=1\r\nlines=10\r\n[items]\r\nshow=0\r\n";
    Write(path, start);

    {
        IniWriter w;
        w.SetPath(path);

        // A full save that changes nothing: no write at all.
        w.Queue({{"settings", "enabled", "1"}, {"settings", "lines", "10"}, {"ITEMS", "Show", "0"}});
        Check(w.Drain(5000), "drains");
        Check(w.TakeStats().writes == 0, "unchanged values: no write");
        Check(Read(path) == start, "file untouched");

        // Ctrl+I: one value changes; it's written, in place.
        w.Queue({{"settings", "enabled", "1"}, {"items", "show", "1"}});
        Check(w.Drain(5000), "drains after a change");
        const auto s = w.TakeStats();
        Check(s.writes == 1, "one write for one change: " + std::to_string(s.writes));
        Check(Read(path) == "[settings]\r\nenabled=1\r\nlines=10\r\n[items]\r\nshow=1\r\n", "the change is in the file");
        Check(::GetFileAttributesA((path + ".tmp").c_str()) == INVALID_FILE_ATTRIBUTES, "no temporary file left");

        // The same value again: skipped; toggled back: written.
        w.Queue({{"items", "show", "1"}});
        Check(w.Drain(5000) && w.TakeStats().writes == 0, "same value again: no write");
        w.Queue({{"items", "show", "0"}, {"dps", "kills", "5"}});
        // Stop (unload) waits for it.
        w.Stop();
        Check(Read(path) == "[settings]\r\nenabled=1\r\nlines=10\r\n[items]\r\nshow=0\r\n[dps]\r\nkills=5\r\n", "Stop leaves everything on disk");
        w.Queue({{"items", "show", "1"}}); // after Stop: ignored, no thread started
        Check(Read(path).find("show=0") != std::string::npos, "nothing written after Stop");
    }

    // A file that doesn't exist yet is created.
    ::DeleteFileA(path.c_str());
    {
        IniWriter w;
        w.SetPath(path);
        w.Queue({{"settings", "enabled", "1"}});
        w.Stop();
        Check(Read(path) == "[settings]\r\nenabled=1\r\n", "creates the file");
    }
    ::DeleteFileA(path.c_str());

    std::printf("iniwriter: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
