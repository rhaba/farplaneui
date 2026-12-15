/**
 * Differential config: answers every settings call from Ashita, asks Tsunagi's store the same
 * question, and logs any difference. Only built when FARPLANEUI_HOST_DIFF is on.
 *
 * Ashita stays the only writer of the settings file. Tsunagi's copy is read from the same file
 * and kept in memory, so the two can be compared without two writers on one file.
 */
#pragma once

#if FARPLANEUI_HOST_DIFF

#include "host.hpp"

#include "config/ini_store.hpp" // Tsunagi

#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace host
{
    class ConfigDiff final : public IConfigurationManager
    {
    public:
        ConfigDiff(IConfigurationManager* ashita, std::string installPath);
        // Writes one summary line (checks made, differences found), so a clean session leaves
        // proof that the comparison ran rather than no file at all.
        ~ConfigDiff(void);

        // Mismatches seen so far, and where they are written.
        auto Mismatches(void) const -> unsigned;
        auto LogPath(void) const -> const std::string& { return logPath_; }

        auto Load(const char* alias, const char* file) -> bool override;
        auto Save(const char* alias, const char* file) -> bool override;
        void Delete(const char* alias) override;

        auto GetSections(const char* alias, char* buffer, uint32_t bufferSize) -> uint32_t override;
        auto GetSectionKeys(const char* alias, const char* section, char* buffer, uint32_t bufferSize) -> uint32_t override;

        auto GetString(const char* alias, const char* section, const char* key) -> const char* override;
        void SetValue(const char* alias, const char* section, const char* key, const char* value) override;

        auto GetBool(const char* alias, const char* section, const char* key, bool defaultValue) -> bool override;
        auto GetUInt8(const char* alias, const char* section, const char* key, uint8_t defaultValue) -> uint8_t override;
        auto GetUInt16(const char* alias, const char* section, const char* key, uint16_t defaultValue) -> uint16_t override;
        auto GetUInt32(const char* alias, const char* section, const char* key, uint32_t defaultValue) -> uint32_t override;
        auto GetUInt64(const char* alias, const char* section, const char* key, uint64_t defaultValue) -> uint64_t override;
        auto GetInt8(const char* alias, const char* section, const char* key, int8_t defaultValue) -> int8_t override;
        auto GetInt16(const char* alias, const char* section, const char* key, int16_t defaultValue) -> int16_t override;
        auto GetInt32(const char* alias, const char* section, const char* key, int32_t defaultValue) -> int32_t override;
        auto GetInt64(const char* alias, const char* section, const char* key, int64_t defaultValue) -> int64_t override;
        auto GetFloat(const char* alias, const char* section, const char* key, float defaultValue) -> float override;
        auto GetDouble(const char* alias, const char* section, const char* key, double defaultValue) -> double override;

    private:
        auto Store(const char* alias) -> tsunagi::config::IniStore*;
        auto PathOf(const char* file) const -> std::string;
        // One line per distinct (what, alias, section, key): a value read every frame is logged once.
        void Report(const char* what, const char* alias, const char* section, const char* key, const std::string& ashita, const std::string& tsunagi);
        void Note(const std::string& line);

        IConfigurationManager* ashita_;
        std::string installPath_;
        std::string logPath_;
        mutable std::mutex lock_;
        std::unordered_map<std::string, tsunagi::config::IniStore> stores_; // by alias
        std::unordered_set<std::string> reported_;
        unsigned mismatches_{0};
        unsigned checks_{0}; // values compared, whether or not they agreed
    };
} // namespace host

#endif // FARPLANEUI_HOST_DIFF
