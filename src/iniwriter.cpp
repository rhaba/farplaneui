/**
 * Farplane UI - background writer for farplaneui.ini (see iniwriter.hpp).
 */
#include "iniwriter.hpp"

#include <Windows.h>

#include <chrono>
#include <cstdio>

namespace farplaneui
{
    namespace
    {
        auto ReadAll(const std::string& path, std::string& out) -> bool
        {
            out.clear();
            FILE* f = nullptr;
            if (::fopen_s(&f, path.c_str(), "rb") != 0 || f == nullptr)
                return ::GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES; // missing is fine: start empty
            char buf[16384];
            size_t n = 0;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                out.append(buf, n);
            const bool ok = std::ferror(f) == 0;
            std::fclose(f);
            return ok;
        }
    } // namespace

    auto SharedIniWriter(void) -> IniWriter&
    {
        static IniWriter writer; // plugin::Release stops it, so its thread is gone before the DLL unloads
        return writer;
    }

    namespace
    {
        auto HeldKey(const std::string& section, const std::string& key) -> std::string
        {
            return ini::detail::Lower(section) + '\x1f' + ini::detail::Lower(key);
        }
    } // namespace

    void IniWriter::SetPath(const std::string& path)
    {
        // What the file holds now, so Queue can drop values it already has (first value of a key, as Merge changes).
        std::string text;
        std::unordered_map<std::string, std::string> held;
        if (ReadAll(path, text))
        {
            std::string section, line;
            size_t at = 0;
            while (at <= text.size())
            {
                size_t nl = text.find('\n', at);
                line      = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                std::string name;
                if (ini::detail::SectionName(line, name))
                    section = name;
                else if (std::string key; !section.empty() && ini::detail::KeyName(line, key))
                    held.emplace(HeldKey(section, key), line.substr(line.find('=') + 1));
                if (nl == std::string::npos)
                    break;
                at = nl + 1;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        path_ = path;
        held_.swap(held);
    }

    void IniWriter::Queue(std::vector<ini::Update> updates)
    {
        if (updates.empty())
            return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stop_ || path_.empty())
                return;
            bool any = false;
            for (auto& u : updates)
            {
                if (u.section.empty() || u.key.empty())
                    continue;
                auto [it, added] = held_.try_emplace(HeldKey(u.section, u.key), u.value);
                if (!added)
                {
                    if (it->second == u.value)
                        continue; // the file has it already
                    it->second = u.value;
                }
                pending_.push_back(std::move(u));
                any = true;
            }
            if (!any)
                return;
            if (!thread_.joinable())
                thread_ = std::thread([this] { Run(); });
        }
        wake_.notify_one();
    }

    auto IniWriter::Drain(unsigned timeoutMs) -> bool
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return idle_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return pending_.empty() && !busy_; });
    }

    void IniWriter::Stop(void)
    {
        Drain(15000);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        wake_.notify_one();
        if (thread_.joinable())
            thread_.join();
    }

    auto IniWriter::TakeStats(void) -> WriteStats
    {
        std::lock_guard<std::mutex> lock(mutex_);
        WriteStats s = stats_;
        stats_       = {};
        return s;
    }

    auto IniWriter::TakeError(void) -> std::string
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::string e;
        e.swap(error_);
        return e;
    }

    void IniWriter::Run(void)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;)
        {
            wake_.wait(lock, [this] { return stop_ || !pending_.empty(); });
            if (pending_.empty())
                break; // stop, nothing left
            std::vector<ini::Update> batch;
            batch.swap(pending_);
            busy_ = true;
            lock.unlock();
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok = WriteNow(batch);
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            lock.lock();
            busy_ = false;
            ++stats_.writes;
            stats_.total += took;
            if (took > stats_.peak)
                stats_.peak = took;
            if (!ok && !stop_)
            {
                // Put them back ahead of anything newer and try again shortly (antivirus or a sync client can hold
                // the file for a moment).
                batch.insert(batch.end(), std::make_move_iterator(pending_.begin()), std::make_move_iterator(pending_.end()));
                pending_.swap(batch);
                lock.unlock();
                ::Sleep(500);
                lock.lock();
                continue;
            }
            if (pending_.empty())
                idle_.notify_all();
        }
        idle_.notify_all();
    }

    auto IniWriter::WriteNow(const std::vector<ini::Update>& updates) -> bool
    {
        std::string path;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            path = path_;
        }
        std::string text;
        if (!ReadAll(path, text))
        {
            std::lock_guard<std::mutex> lock(mutex_);
            error_ = "could not read " + path;
            return false;
        }
        const std::string merged = ini::Merge(text, updates);
        if (merged == text)
            return true;
        // A temporary file beside it, then swap it in, so a crash mid-write never leaves half a file.
        const std::string tmp = path + ".tmp";
        FILE* f               = nullptr;
        bool ok               = ::fopen_s(&f, tmp.c_str(), "wb") == 0 && f != nullptr;
        if (ok)
        {
            ok = std::fwrite(merged.data(), 1, merged.size(), f) == merged.size();
            ok = std::fclose(f) == 0 && ok;
        }
        if (ok)
            ok = ::MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        if (!ok)
        {
            ::DeleteFileA(tmp.c_str());
            std::lock_guard<std::mutex> lock(mutex_);
            char code[32]{};
            ::sprintf_s(code, " (error %lu)", ::GetLastError());
            error_ = "could not write " + path + code;
        }
        return ok;
    }
} // namespace farplaneui
