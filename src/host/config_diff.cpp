#include "config_diff.hpp"

#if FARPLANEUI_HOST_DIFF

#include <cstdio>
#include <utility>

namespace host
{
    namespace
    {
        auto Text(const char* s) -> const char* { return s != nullptr ? s : ""; }
    } // namespace

    ConfigDiff::ConfigDiff(IConfigurationManager* ashita, std::string installPath)
        : ashita_{ashita}, installPath_{std::move(installPath)}, logPath_{installPath_ + "\\logs\\farplaneui_hostdiff.log"}
    {
        // Start the log now: it is shared with the GUI comparison, which appends to it. The previous
        // session's log is kept as farplaneui_hostdiff.prev.log, so reloading the plugin or
        // restarting the game does not lose what a probe just wrote.
        const std::string previous = installPath_ + "\\logs\\farplaneui_hostdiff.prev.log";
        ::remove(previous.c_str());
        ::rename(logPath_.c_str(), previous.c_str());
        FILE* f = nullptr;
        if (::fopen_s(&f, logPath_.c_str(), "w") == 0 && f != nullptr)
        {
            std::fputs("FarplaneUI host comparison: Ashita (in use) against Tsunagi (checked). One line per difference.\n", f);
            std::fclose(f);
        }
    }

    ConfigDiff::~ConfigDiff(void)
    {
        const std::lock_guard guard(lock_);
        Note("summary: config " + std::to_string(checks_) + " checks, " + std::to_string(mismatches_) + " differences");
    }

    auto ConfigDiff::Mismatches(void) const -> unsigned
    {
        const std::lock_guard guard(lock_);
        return mismatches_;
    }

    // Ashita resolves a config file name under <install>\config\ (settings.cpp relies on the same).
    auto ConfigDiff::PathOf(const char* file) const -> std::string
    {
        std::string path = installPath_ + "\\config\\" + Text(file);
        for (char& c : path)
            if (c == '/')
                c = '\\';
        return path;
    }

    auto ConfigDiff::Store(const char* alias) -> tsunagi::config::IniStore*
    {
        const auto it = stores_.find(Text(alias));
        return it != stores_.end() ? &it->second : nullptr;
    }

    void ConfigDiff::Note(const std::string& line)
    {
        FILE* f = nullptr;
        if (::fopen_s(&f, logPath_.c_str(), "a") != 0 || f == nullptr)
            return;
        std::fputs(line.c_str(), f);
        std::fputc('\n', f);
        std::fclose(f);
    }

    void ConfigDiff::Report(const char* what, const char* alias, const char* section, const char* key, const std::string& ashita, const std::string& tsunagi)
    {
        const std::string id = std::string(what) + '|' + Text(alias) + '|' + Text(section) + '|' + Text(key);
        if (!reported_.insert(id).second)
            return;
        ++mismatches_;
        Note(std::string("config ") + what + " [" + Text(section) + "] " + Text(key) + ": ashita=\"" + ashita + "\" tsunagi=\"" + tsunagi + "\"");
    }

    auto ConfigDiff::Load(const char* alias, const char* file) -> bool
    {
        const bool ok = ashita_->Load(alias, file);
        const std::lock_guard guard(lock_);
        auto mine = tsunagi::config::IniStore::LoadFile(PathOf(file));
        if (ok != mine.has_value())
            Report("Load", alias, "", Text(file), ok ? "loaded" : "failed", mine.has_value() ? "loaded" : "failed");
        if (mine)
            stores_.insert_or_assign(Text(alias), std::move(*mine));
        else
            stores_.erase(Text(alias));
        return ok;
    }

    auto ConfigDiff::Save(const char* alias, const char* file) -> bool
    {
        const bool ok = ashita_->Save(alias, file);
        const std::lock_guard guard(lock_);
        tsunagi::config::IniStore* mine = Store(alias);
        if (!ok || mine == nullptr)
            return ok;

        // Ashita has just written the file. Read it back and check it holds what Tsunagi's copy,
        // which received the same SetValue calls, would have written.
        auto written = tsunagi::config::IniStore::LoadFile(PathOf(file));
        if (!written)
        {
            Report("Save", alias, "", Text(file), "saved", "cannot read the file back");
            return ok;
        }
        for (const auto section : mine->Sections())
        {
            const std::string sec(section);
            for (const auto key : mine->Keys(section))
            {
                const std::string k(key);
                const std::string want(mine->GetString(section, key).value_or(""));
                ++checks_;
                const auto got = written->GetString(section, key);
                if (!got)
                    Report("Save (key missing from file)", alias, sec.c_str(), k.c_str(), "", want);
                else if (*got != want)
                    Report("Save (value in file)", alias, sec.c_str(), k.c_str(), std::string(*got), want);
            }
        }
        for (const auto section : written->Sections())
        {
            const std::string sec(section);
            for (const auto key : written->Keys(section))
                if (!mine->GetString(section, key))
                {
                    const std::string k(key);
                    Report("Save (key only in file)", alias, sec.c_str(), k.c_str(), std::string(written->GetString(section, key).value_or("")), "");
                }
        }
        *mine = std::move(*written); // carry on from what is really on disk
        return ok;
    }

    void ConfigDiff::Delete(const char* alias)
    {
        ashita_->Delete(alias);
        const std::lock_guard guard(lock_);
        stores_.erase(Text(alias));
    }

    auto ConfigDiff::GetSections(const char* alias, char* buffer, const uint32_t bufferSize) -> uint32_t
    {
        return ashita_->GetSections(alias, buffer, bufferSize);
    }

    auto ConfigDiff::GetSectionKeys(const char* alias, const char* section, char* buffer, const uint32_t bufferSize) -> uint32_t
    {
        return ashita_->GetSectionKeys(alias, section, buffer, bufferSize);
    }

    auto ConfigDiff::GetString(const char* alias, const char* section, const char* key) -> const char*
    {
        const char* theirs = ashita_->GetString(alias, section, key);
        const std::lock_guard guard(lock_);
        if (const auto* mine = Store(alias))
        {
            // A missing key and an empty value are the same thing to every caller, so compare text only.
            ++checks_;
            const std::string ours(mine->GetString(Text(section), Text(key)).value_or(""));
            if (ours != Text(theirs))
                Report("GetString", alias, section, key, Text(theirs), ours);
        }
        return theirs;
    }

    void ConfigDiff::SetValue(const char* alias, const char* section, const char* key, const char* value)
    {
        ashita_->SetValue(alias, section, key, value);
        const std::lock_guard guard(lock_);
        if (auto* mine = Store(alias))
            mine->Set(Text(section), Text(key), Text(value));
    }

    auto ConfigDiff::GetBool(const char* alias, const char* section, const char* key, const bool defaultValue) -> bool
    {
        const bool theirs = ashita_->GetBool(alias, section, key, defaultValue);
        const std::lock_guard guard(lock_);
        if (const auto* mine = Store(alias))
        {
            ++checks_;
            const bool ours = mine->GetBool(Text(section), Text(key), defaultValue);
            if (ours != theirs)
                Report("GetBool", alias, section, key, theirs ? "true" : "false", ours ? "true" : "false");
        }
        return theirs;
    }

    auto ConfigDiff::GetInt32(const char* alias, const char* section, const char* key, const int32_t defaultValue) -> int32_t
    {
        const int32_t theirs = ashita_->GetInt32(alias, section, key, defaultValue);
        const std::lock_guard guard(lock_);
        if (const auto* mine = Store(alias))
        {
            ++checks_;
            const int32_t ours = mine->GetInt32(Text(section), Text(key), defaultValue);
            if (ours != theirs)
                Report("GetInt32", alias, section, key, std::to_string(theirs), std::to_string(ours));
        }
        return theirs;
    }

    auto ConfigDiff::GetUInt32(const char* alias, const char* section, const char* key, const uint32_t defaultValue) -> uint32_t
    {
        const uint32_t theirs = ashita_->GetUInt32(alias, section, key, defaultValue);
        const std::lock_guard guard(lock_);
        if (const auto* mine = Store(alias))
        {
            ++checks_;
            const uint32_t ours = mine->GetUInt32(Text(section), Text(key), defaultValue);
            if (ours != theirs)
                Report("GetUInt32", alias, section, key, std::to_string(theirs), std::to_string(ours));
        }
        return theirs;
    }

    auto ConfigDiff::GetFloat(const char* alias, const char* section, const char* key, const float defaultValue) -> float
    {
        const float theirs = ashita_->GetFloat(alias, section, key, defaultValue);
        const std::lock_guard guard(lock_);
        if (const auto* mine = Store(alias))
        {
            ++checks_;
            const float ours = mine->GetFloat(Text(section), Text(key), defaultValue);
            if (ours != theirs)
            {
                char a[48]{}, b[48]{};
                ::sprintf_s(a, "%.9g", static_cast<double>(theirs));
                ::sprintf_s(b, "%.9g", static_cast<double>(ours));
                Report("GetFloat", alias, section, key, a, b);
            }
        }
        return theirs;
    }

    // FarplaneUI does not use these; they go straight to Ashita, uncompared.
    auto ConfigDiff::GetUInt8(const char* a, const char* s, const char* k, const uint8_t d) -> uint8_t { return ashita_->GetUInt8(a, s, k, d); }
    auto ConfigDiff::GetUInt16(const char* a, const char* s, const char* k, const uint16_t d) -> uint16_t { return ashita_->GetUInt16(a, s, k, d); }
    auto ConfigDiff::GetUInt64(const char* a, const char* s, const char* k, const uint64_t d) -> uint64_t { return ashita_->GetUInt64(a, s, k, d); }
    auto ConfigDiff::GetInt8(const char* a, const char* s, const char* k, const int8_t d) -> int8_t { return ashita_->GetInt8(a, s, k, d); }
    auto ConfigDiff::GetInt16(const char* a, const char* s, const char* k, const int16_t d) -> int16_t { return ashita_->GetInt16(a, s, k, d); }
    auto ConfigDiff::GetInt64(const char* a, const char* s, const char* k, const int64_t d) -> int64_t { return ashita_->GetInt64(a, s, k, d); }
    auto ConfigDiff::GetDouble(const char* a, const char* s, const char* k, const double d) -> double { return ashita_->GetDouble(a, s, k, d); }
} // namespace host

#endif // FARPLANEUI_HOST_DIFF
