/**
 * Farplane UI - GearSwap host: the Lua runtime that runs Windower's GearSwap unmodified.
 *
 * Owns one Lua 5.1 state with a `windower` table backed by a Backend (backend.hpp), runs every event
 * handler in its own coroutine like Windower does (so coroutine.sleep works), and emulates the parts
 * of the Windower console that GearSwap and user files send through windower.send_command
 * (wait, input, lua invoke / command, gs, echo).
 *
 * Layout on disk (both paths end with a backslash):
 *   windowerPath  resources\farplaneui\gearswap\   addons\GearSwap\*.lua, addons\libs\*.lua, res\*.lua
 *   addonPath     config\farplaneui\gearswap\      data\<Name>_<JOB>.lua, libs\ (Mote-Include ...)
 *
 * Not thread safe: call everything from the game thread.
 */

#ifndef FARPLANEUI_GEARSWAP_RUNTIME_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_RUNTIME_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "backend.hpp"
#include "textfmt.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct lua_State;

namespace farplaneui::gearswap
{
    class Runtime
    {
    public:
        Runtime(Backend& backend, std::string windowerPath, std::string addonPath);
        ~Runtime(void);
        Runtime(const Runtime&)            = delete;
        Runtime& operator=(const Runtime&) = delete;

        // Creates the Lua state, loads GearSwap and fires 'load'. False if GearSwap failed to load
        // (the error is in LastError() and the log).
        auto Start(void) -> bool;
        // Fires 'unload' and closes the state.
        void Stop(void);
        // False once stopped, or after Lua hit an unrecoverable error (panic): then every entry point
        // is a no-op until Start() again.
        auto Running(void) const -> bool { return L_ != nullptr && !broken_; }
        auto LastError(void) const -> const std::string& { return lastError_; }

        // /gs <args...>
        void AddonCommand(const std::vector<std::string>& args);
        // Packets as Windower passes them: the whole packet including its 4-byte header.
        // Return true when a handler asked to block the packet (Windower semantics).
        auto IncomingChunk(uint16_t id, const uint8_t* data, uint32_t size, bool injected, bool blocked) -> bool;
        auto OutgoingChunk(uint16_t id, const uint8_t* data, uint32_t size, bool injected, bool blocked) -> bool;
        // A command typed or sent by a macro ("/ma "Cure" <t>"), as Windower's 'outgoing text'.
        // GearSwap blocks action commands it handles itself (it sends the action packet at midcast).
        enum class TextResult
        {
            Pass,    // let the command through unchanged
            Block,   // drop it
            Replace, // send `replacement` instead
        };
        auto OutgoingText(const std::string& text, std::string& replacement) -> TextResult;
        // Whether a global of GearSwap's is set and not false (raw read, runs no Lua). Used for
        // st_flag: GearSwap is waiting for a subtarget pick.
        auto GlobalTruthy(const char* name) const -> bool;
        // A string global of GearSwap's ("" if unset), raw read: current_file is the loaded file's name.
        auto GlobalString(const char* name) const -> std::string;
        // Once per frame: wakes sleeping coroutines, runs delayed console commands, fires
        // 'status change' and 'login' / 'logout' when they happen.
        void Tick(void);
        // One line of the Windower console, run now. (windower.send_command from Lua goes through
        // QueueConsole instead, like Windower: it runs on the next Tick.)
        void Console(const std::string& line);

        // Calls fired / errors seen, for /gs status and tests.
        struct Stats
        {
            uint32_t events{0}, errors{0}, missing{0};
        };
        auto GetStats(void) const -> const Stats& { return stats_; }
        // windower.* names GearSwap asked for that we don't provide (logged once each).
        auto Missing(void) const -> const std::set<std::string>& { return missing_; }

        // The loaded file's gear sets (user_env.sets), for the Gear Sets window: every table under
        // `sets` that names at least one slot, with its item per slot (Windower slot order, "" = none).
        // Sorted by path. False when no file is loaded.
        struct GearSet
        {
            std::string path; // "sets.precast.FC", "sets.midcast['Cure']"
            std::array<std::string, kSlotCount> items{};
            uint32_t children{0}; // nested sets under it
            bool equippable{true}; // /gs equip can name it (a key with both quote kinds and ']' can't be)
            const void* table{nullptr}; // the Lua table's identity: aliases (sets.a = sets.b) share it
        };
        auto ReadSets(std::vector<GearSet>& out) const -> bool;

        // What the General settings page shows. `file` is GearSwap's current_file (the name only).
        // `set` is the named sets.* tables in the last equip() for this file; empty when that call
        // passed only an inline table. `equipped` is false until an equip() for the current sets
        // table. `modes` are user_env.state entries built like Mote / Sel modes (list, boolean, string).
        struct ModeLine
        {
            std::string label;
            std::string value;
        };
        struct GearStatus
        {
            std::string file;
            std::string set;
            bool equipped{false};
            std::vector<ModeLine> modes;
        };
        auto ReadGearStatus(void) const -> GearStatus;

        // On-screen text objects (windower.text.*), in creation order, for the plugin to draw.
        auto Texts(void) const -> const std::vector<TextObject>& { return texts_; }
        // The plugin reports each object's drawn size (windower.text.get_extents).
        void SetTextExtent(const std::string& name, float w, float h);

        // --- used by the Lua C functions (runtime.cpp); not for callers -------------------------
        auto GetBackend(void) -> Backend& { return be_; }
        auto WindowerPath(void) const -> const std::string& { return windowerPath_; }
        auto AddonPath(void) const -> const std::string& { return addonPath_; }
        // id 0 = a new id; pass an id to add another event name to the same registration.
        auto RegisterEvent(const std::string& name, int ref, int id = 0) -> int;
        void UnregisterEvent(int id);
        void QueueConsole(const std::string& line);
        void MarkBroken(const std::string& why);
        auto FindText(const std::string& name) -> TextObject*;
        void CreateText(const std::string& name);
        void DeleteText(const std::string& name);
        void NoteMissing(const std::string& name);
        // equip() was called. setsTable is user_env.sets; args are the table arguments, in order.
        void NoteEquip(const void* setsTable, const std::vector<const void*>& args);
        // A new coroutine (anchored by ref) to start after `seconds` (coroutine.schedule).
        void AddSleeper(lua_State* co, int ref, double seconds);
        void Cancel(lua_State* thread);
        void ReportError(const std::string& where, const std::string& message);

    private:
        struct Handler
        {
            int id{0};
            int ref{0}; // LUA_REGISTRYINDEX ref to the function
        };
        struct Sleeper
        {
            lua_State* thread{nullptr};
            int threadRef{0}; // keeps the coroutine alive
            double wakeAt{0};
        };
        struct Delayed
        {
            double at{0};
            std::string commands; // rest of a send_command line after a `wait`
        };

        // Runs fn (on top of L_'s stack, with nargs arguments above it) in a new coroutine.
        // Returns the first result when the coroutine finished without yielding (as a block flag).
        // text: receives a string result (handlers of 'outgoing text' return the new text).
        auto RunInCoroutine(int nargs, const char* where, std::string* text = nullptr) -> bool;
        auto Resume(lua_State* co, int nargs, const char* where) -> bool;
        auto Fire(const char* name, int nargs) -> bool; // args on L_'s stack; pops them
        void RunConsoleCommand(const std::string& command);
        void Anchor(lua_State* thread, int ref);
        void InvokeGlobal(const std::vector<std::string>& tokens, size_t from);
        void BuildWindowerTable(void);
        void WatchEquip(void); // wrap the global equip() so the settings page can name the last set
        auto HandlerLive(const std::string& name, int id) const -> bool;
        void ResetState(void); // forget handlers, sleepers and queued commands (the state is closed)

        Backend& be_;
        std::string windowerPath_, addonPath_;
        lua_State* L_{nullptr};
        std::map<std::string, std::vector<Handler>> events_;
        int nextEventId_{1};
        std::vector<Sleeper> sleepers_;
        std::vector<Delayed> delayed_;
        std::vector<std::string> queued_; // send_command lines waiting for the next Tick
        std::vector<TextObject> texts_;
        bool broken_{false};
        std::set<std::string> missing_;
        std::set<std::string> reported_; // error messages already shown in chat
        std::string lastError_;
        Stats stats_{};
        int lastStatus_{-1};
        bool lastLoggedIn_{false};
        std::string lastName_;
        const void* equipSets_{nullptr}; // user_env.sets when equip() last ran
        std::vector<const void*> equipArgs_;
        bool equipSeen_{false};
    };

    // Shift-JIS <-> UTF-8 (CP932), as windower.from_shift_jis / to_shift_jis.
    auto SjisToUtf8(const std::string& s) -> std::string;
    auto Utf8ToSjis(const std::string& s) -> std::string;
    // Windower's windower.wc_match: '*' any run, '?' one character, case-insensitive.
    auto WildcardMatch(const char* text, const char* pattern) -> bool;
    // Splits a Windower console line on ';' outside double quotes; trims each part.
    auto SplitCommands(const std::string& line) -> std::vector<std::string>;
    // Splits on whitespace, keeping "quoted words" together (quotes removed).
    auto SplitWords(const std::string& line) -> std::vector<std::string>;
} // namespace farplaneui::gearswap

#endif
