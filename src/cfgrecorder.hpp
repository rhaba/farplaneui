/**
 * Farplane UI - an IConfigurationManager that passes every call to Ashita's and notes what is set for one alias.
 *
 * plugin::SaveAll hands this to every module's Save. A value Ashita already holds is not passed to it again: a save
 * after one window toggle calls Ashita's SetValue once, not ~680 times. Every value is noted for IniWriter, which drops
 * the ones the file already has and writes the rest in one pass off the render thread. Save itself is not passed on
 * (see iniwrite.hpp). The time spent in Ashita's GetString / SetValue is counted for the perf log, so a slow save
 * shows which part was slow.
 */
#pragma once

#include "iniwrite.hpp"

#include <Ashita.h>

#include <Windows.h>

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

        static auto Now(void) -> double
        {
            LARGE_INTEGER f{}, c{};
            ::QueryPerformanceFrequency(&f);
            ::QueryPerformanceCounter(&c);
            return static_cast<double>(c.QuadPart) / static_cast<double>(f.QuadPart);
        }

    public:
        // For the perf log: Ashita calls made and seconds spent in them, values left alone because they hadn't changed.
        uint32_t getCalls{0}, setCalls{0}, unchanged{0};
        double getSeconds{0}, setSeconds{0};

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
            const char* v = value != nullptr ? value : "";
            noted_.push_back({section, key, v}); // IniWriter decides whether the file needs it
            double t        = Now();
            const char* cur = real_->GetString(alias, section, key);
            getSeconds += Now() - t;
            ++getCalls;
            if (cur != nullptr && std::strcmp(cur, v) == 0)
            {
                ++unchanged;
                return; // Ashita already holds it
            }
            t = Now();
            real_->SetValue(alias, section, key, v);
            setSeconds += Now() - t;
            ++setCalls;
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
