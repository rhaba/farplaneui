// Test for src/cfgrecorder.hpp: saving FarplaneUI's settings never calls Ashita, however many it has never seen.
#include "cfgrecorder.hpp"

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

    // Ashita's manager with an empty cache, as on a fresh install. Counts every call.
    struct FakeAshita final : IConfigurationManager
    {
        int sets{0}, saves{0}, gets{0};
        bool Load(const char*, const char*) override { return true; }
        bool Save(const char*, const char*) override { ++saves; return true; }
        void Delete(const char*) override {}
        uint32_t GetSections(const char*, char*, uint32_t) override { return 0; }
        uint32_t GetSectionKeys(const char*, const char*, char*, uint32_t) override { return 0; }
        const char* GetString(const char*, const char*, const char*) override { ++gets; return nullptr; }
        void SetValue(const char*, const char*, const char*, const char*) override { ++sets; }
        bool GetBool(const char*, const char*, const char*, bool d) override { return d; }
        uint8_t GetUInt8(const char*, const char*, const char*, uint8_t d) override { return d; }
        uint16_t GetUInt16(const char*, const char*, const char*, uint16_t d) override { return d; }
        uint32_t GetUInt32(const char*, const char*, const char*, uint32_t d) override { return d; }
        uint64_t GetUInt64(const char*, const char*, const char*, uint64_t d) override { return d; }
        int8_t GetInt8(const char*, const char*, const char*, int8_t d) override { return d; }
        int16_t GetInt16(const char*, const char*, const char*, int16_t d) override { return d; }
        int32_t GetInt32(const char*, const char*, const char*, int32_t d) override { return d; }
        int64_t GetInt64(const char*, const char*, const char*, int64_t d) override { return d; }
        float GetFloat(const char*, const char*, const char*, float d) override { return d; }
        double GetDouble(const char*, const char*, const char*, double d) override { return d; }
    };
}

int main(void)
{
    FakeAshita ashita;
    RecordingConfig rec(&ashita, "farplaneui");

    // The first save after an install: ~700 settings Ashita doesn't hold.
    for (int i = 0; i < 700; ++i)
        rec.SetValue("farplaneui", "items", ("key" + std::to_string(i)).c_str(), "1");
    Check(rec.Save("farplaneui", "farplaneui/farplaneui.ini"), "Save is accepted");
    Check(ashita.sets == 0, "no SetValue reaches Ashita: " + std::to_string(ashita.sets));
    Check(ashita.gets == 0, "no GetString either: " + std::to_string(ashita.gets));
    Check(ashita.saves == 0, "Ashita's own Save is not run");

    rec.SetValue("farplaneui", "chat", "font", nullptr);
    const auto noted = rec.Take();
    Check(noted.size() == 701, "every value is noted for the writer: " + std::to_string(noted.size()));
    Check(!noted.empty() && noted.front().section == "items" && noted.front().key == "key0" && noted.front().value == "1", "as it was set");
    Check(!noted.empty() && noted.back().value.empty(), "no value is an empty value");
    Check(rec.Take().empty(), "Take empties it");

    // Another alias is not ours to keep.
    rec.SetValue("other", "a", "b", "c");
    Check(ashita.sets == 1 && rec.Take().empty(), "other aliases pass through");

    std::printf("cfgrecorder: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
