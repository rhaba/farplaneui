#pragma once

// A module's trace file: what it saw and decided, one line per event with a millisecond tick, for in-game bugs an
// agent cannot reproduce. It lives at <Ashita>\logs\farplaneui_<module>_trace.log (older logs keep their own
// name in that folder) and is emptied when a trace starts, so the file holds one session's events. The module
// prints its path once in chat (/fpui <module> trace, or Switch for any on / off log command).
//
// Never write typed chat text or anything else private into a trace: lengths and kinds, not contents.
//
// No Ashita and no Windows headers: tools/test_tracelog.cpp runs it headless; the caller passes the install path and
// the tick.

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace farplaneui::tracelog
{
    // <install>\logs\<file>
    inline auto LogPath(const std::string& install, std::string_view file) -> std::string
    {
        std::string dir = install;
        if (!dir.empty() && dir.back() != '\\' && dir.back() != '/')
            dir += '\\';
        return dir + "logs\\" + std::string(file);
    }

    // <install>\logs\farplaneui_<module>_trace.log
    inline auto PathFor(const std::string& install, std::string_view module) -> std::string
    {
        return LogPath(install, "farplaneui_" + std::string(module) + "_trace.log");
    }

    constexpr size_t kLineMax = 512; // longest event text; longer is cut

    class Trace
    {
    public:
        // Starts a trace: makes the logs folder if needed and empties the file. Returns false (and stays off) when
        // the file can't be written; Path() then says where it tried.
        auto Start(const std::string& install, std::string_view module) -> bool { return StartAt(PathFor(install, module)); }
        // The same at a full path. keep: add to what the file holds instead of emptying it (an always-on log).
        auto StartAt(const std::string& path, bool keep = false) -> bool
        {
            path_    = path;
            dropped_ = 0;
            std::error_code ec; // a folder that can't be made shows up as the file failing to open below
            std::filesystem::create_directories(std::filesystem::path(path_).parent_path(), ec);
            FILE* f = nullptr;
            on_ = ::fopen_s(&f, path_.c_str(), keep ? "ab" : "wb") == 0 && f != nullptr;
            if (f != nullptr)
                ::fclose(f);
            return on_;
        }
        void Stop(void) { on_ = false; }
        auto On(void) const -> bool { return on_; }
        auto Path(void) const -> const std::string& { return path_; }
        // Lines lost since Start because the file could not be opened (locked, deleted folder): the module says so
        // when the trace stops, so a short file is never mistaken for a full one.
        auto Dropped(void) const -> uint32_t { return dropped_; }

        // One event: "<tick>  <text>". Opened and closed per line, so the file is complete if the game crashes.
        // Writing doesn't change the trace's state, so a const member can log.
        void Line(uint64_t tick, const char* fmt, ...) const
        {
            va_list ap;
            va_start(ap, fmt);
            LineV(tick, fmt, ap);
            va_end(ap);
        }
        void LineV(uint64_t tick, const char* fmt, va_list ap) const
        {
            if (!on_)
                return;
            char msg[kLineMax]{};
            ::vsnprintf_s(msg, sizeof(msg), _TRUNCATE, fmt, ap);
            Write(tick, msg);
        }
        // One event from text already built, whole (a memory dump may run past kLineMax).
        void Write(uint64_t tick, std::string_view text) const
        {
            if (!on_)
                return;
            FILE* f = nullptr;
            if (::fopen_s(&f, path_.c_str(), "ab") == 0 && f != nullptr)
            {
                ::fprintf(f, "%llu  %.*s\r\n", static_cast<unsigned long long>(tick), static_cast<int>(text.size()), text.data());
                ::fclose(f);
            }
            else
                ++dropped_;
        }

    private:
        std::string path_;
        mutable uint32_t dropped_{0};
        bool on_{false};
    };

    // /fpui <module> <log> [on|off]: turns t on (at path, emptied) or off and returns the chat line saying so. name is
    // what the player sees ("Chat trace"); what says what it records and how to stop, printed when it starts.
    inline auto Switch(Trace& t, bool want, const std::string& path, std::string_view name, std::string_view what) -> std::string
    {
        const std::string n(name);
        if (want && !t.On())
        {
            if (t.StartAt(path))
                return n + " on: " + t.Path() + ". " + std::string(what);
            return n + ": could not write " + t.Path() + ". Check that the Ashita folder isn't read-only and the file isn't open elsewhere.";
        }
        if (!want && t.On())
        {
            t.Stop();
            return n + " off: " + t.Path() +
                   (t.Dropped() != 0 ? " (" + std::to_string(t.Dropped()) + " lines could not be written: the file was locked or its folder removed)" : std::string());
        }
        return n + (t.On() ? " is on: " + t.Path() + "." : std::string(" is off."));
    }
}
