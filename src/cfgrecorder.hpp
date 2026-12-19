/**
 * Farplane UI - an IConfigurationManager that notes what is set for one alias instead of passing it to Ashita.
 *
 * plugin::SaveAll hands this to every module's Save, then queues the noted values for IniWriter, which drops the ones
 * the file already has and writes the rest in one pass off the render thread. Nothing set for our alias reaches
 * Ashita: its SetValue takes ~20 ms a call on some PCs, and the first save after an install or update has hundreds of
 * settings Ashita has never seen, which froze the game for seconds. So Ashita's copy is only what was last read from
 * the file: drop it and Load again (Settings::Refresh) before reading settings back.
 */
#pragma once

#include "iniwrite.hpp"

#include <Ashita.h>

#include <cstring>
#include <string>
#include <vector>

namespace farplaneui
{
    class RecordingConfig final : public IConfigurationManager
    {
        IConfigurationManager* real_;
        const char* alias_;
        std::vector<ini::Update> noted_;

    public:
        RecordingConfig(IConfigurationManager* real, const char* alias) : real_(real), alias_(alias) {}

        auto Take(void) -> std::vector<ini::Update>
        {
            std::vector<ini::Update> v;
            v.swap(noted_);
            return v;
        }

        // Files: Save is noted, not run (the caller queues the noted keys instead).
        bool Load(const char* alias, const char* file) override { return real_->Load(alias, file); }
        bool Save(const char* alias, const char* file) override
        {
            if (alias != nullptr && std::strcmp(alias, alias_) == 0)
                return true;
            return real_->Save(alias, file);
        }
        void Delete(const char* alias) override { real_->Delete(alias); }

        uint32_t GetSections(const char* alias, char* buffer, uint32_t size) override { return real_->GetSections(alias, buffer, size); }
        uint32_t GetSectionKeys(const char* alias, const char* section, char* buffer, uint32_t size) override
        {
            return real_->GetSectionKeys(alias, section, buffer, size);
        }

        const char* GetString(const char* alias, const char* section, const char* key) override { return real_->GetString(alias, section, key); }
        void SetValue(const char* alias, const char* section, const char* key, const char* value) override
        {
            const bool ours = alias != nullptr && section != nullptr && key != nullptr && std::strcmp(alias, alias_) == 0;
            if (!ours)
            {
                real_->SetValue(alias, section, key, value);
                return;
            }
            noted_.push_back({section, key, value != nullptr ? value : ""}); // IniWriter decides whether the file needs it
        }

        bool GetBool(const char* a, const char* s, const char* k, bool d) override { return real_->GetBool(a, s, k, d); }
        uint8_t GetUInt8(const char* a, const char* s, const char* k, uint8_t d) override { return real_->GetUInt8(a, s, k, d); }
        uint16_t GetUInt16(const char* a, const char* s, const char* k, uint16_t d) override { return real_->GetUInt16(a, s, k, d); }
        uint32_t GetUInt32(const char* a, const char* s, const char* k, uint32_t d) override { return real_->GetUInt32(a, s, k, d); }
        uint64_t GetUInt64(const char* a, const char* s, const char* k, uint64_t d) override { return real_->GetUInt64(a, s, k, d); }
        int8_t GetInt8(const char* a, const char* s, const char* k, int8_t d) override { return real_->GetInt8(a, s, k, d); }
        int16_t GetInt16(const char* a, const char* s, const char* k, int16_t d) override { return real_->GetInt16(a, s, k, d); }
        int32_t GetInt32(const char* a, const char* s, const char* k, int32_t d) override { return real_->GetInt32(a, s, k, d); }
        int64_t GetInt64(const char* a, const char* s, const char* k, int64_t d) override { return real_->GetInt64(a, s, k, d); }
        float GetFloat(const char* a, const char* s, const char* k, float d) override { return real_->GetFloat(a, s, k, d); }
        double GetDouble(const char* a, const char* s, const char* k, double d) override { return real_->GetDouble(a, s, k, d); }
    };
} // namespace farplaneui
