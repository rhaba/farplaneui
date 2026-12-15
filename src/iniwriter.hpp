/**
 * Farplane UI - writes farplaneui.ini on a background thread.
 *
 * Saving used to call IConfigurationManager::Save on the render thread, which rewrote the file once per key: 12.9 s
 * frozen on a tester's PC (see iniwrite.hpp). Now the settings go to Ashita in memory as before (SetValue, so Get*
 * reads see them at once) and the changed keys are queued here. A worker thread reads the file, merges every queued
 * change in one pass (ini::Merge), writes a temporary file beside it and swaps it in. The game never waits on the
 * disk, except at unload, where Drain waits so nothing is lost.
 */
#pragma once

#include "iniwrite.hpp"

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace farplaneui
{
    class IniWriter
    {
    public:
        IniWriter() = default;
        IniWriter(const IniWriter&) = delete;
        auto operator=(const IniWriter&) -> IniWriter& = delete;
        ~IniWriter() { Stop(); }

        // The file to keep: <Ashita>\config\farplaneui\farplaneui.ini. Set once, before the first Queue. Reads the file
        // (once, at load) to know what it holds.
        void SetPath(const std::string& path);
        // Keys to keep. Ones the file already has with the same value are dropped; the rest are written soon on the
        // worker thread. Never blocks on the disk.
        void Queue(std::vector<ini::Update> updates);
        // Waits until everything queued is on disk (or `timeoutMs` passes). For unload.
        auto Drain(unsigned timeoutMs) -> bool;
        // Drains, then ends the worker thread. Safe to call twice.
        void Stop(void);
        // The last write's error, or "" (for /fpui status and the debug log). Clears it.
        auto TakeError(void) -> std::string;
        // Background file writes since the last call: count, total and longest seconds. Clears them (perf log).
        struct WriteStats
        {
            uint32_t writes{0};
            double total{0}, peak{0};
        };
        auto TakeStats(void) -> WriteStats;

    private:
        void Run(void);
        auto WriteNow(const std::vector<ini::Update>& updates) -> bool;

        std::mutex mutex_;
        std::condition_variable wake_, idle_;
        std::thread thread_;
        std::string path_, error_;
        std::vector<ini::Update> pending_;
        std::unordered_map<std::string, std::string> held_; // "section\x1fkey" (lower case) -> value, as the file has it
        bool busy_{false}, stop_{false};
        WriteStats stats_;
    };

    // The one writer for farplaneui.ini: plugin::SaveAll and ember::rail::WriteKey both queue here.
    auto SharedIniWriter(void) -> IniWriter&;
} // namespace farplaneui
