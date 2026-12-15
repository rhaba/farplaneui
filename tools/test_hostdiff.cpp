/**
 * Offline test for host::ConfigDiff (src/host/config_diff.cpp): no game, no Ashita.
 *
 * A stand-in for Ashita's configuration manager answers the calls; ConfigDiff must always return
 * the stand-in's answer, stay silent when Tsunagi agrees, and log one line per difference when it
 * does not.
 *
 * Build and run from the repo root (x86 developer prompt), with Tsunagi checked out beside it:
 *   cl /nologo /std:c++latest /EHa /W4 /DNOMINMAX /DFARPLANEUI_HOST_DIFF=1 /Isrc /IAshita\plugins\sdk /I..\tsunagi\src ^
 *      tools\test_hostdiff.cpp src\host\config_diff.cpp ..\tsunagi\src\config\ini_store.cpp /Fe:out\test_hostdiff.exe && out\test_hostdiff.exe
 */
#include "host/config_diff.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

static int g_failed = 0;

#define CHECK(cond)                                                      \
    do                                                                   \
    {                                                                    \
        if (!(cond))                                                     \
        {                                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failed;                                                  \
        }                                                                \
    } while (0)

namespace
{
    // Stand-in for Ashita: keeps values in memory, reads and writes "key=value" files under root\config.
    // `lieAbout` makes it give a wrong answer for one key, to prove differences are caught.
    struct FakeAshita final : IConfigurationManager
    {
        std::string root;
        std::map<std::string, std::map<std::string, std::string>> data; // section -> key -> value
        std::string lieAbout;
        bool dropOnSave{false}; // leave one key out of the saved file

        auto Path(const char* file) const -> std::string { return root + "\\config\\" + file; }

        auto Load(const char*, const char* file) -> bool override
        {
            std::ifstream in(Path(file));
            if (!in)
                return false;
            data.clear();
            std::string line, section;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.size() >= 2 && line.front() == '[')
                    section = line.substr(1, line.size() - 2);
                else if (const auto eq = line.find('='); eq != std::string::npos)
                    data[section][line.substr(0, eq)] = line.substr(eq + 1);
            }
            return true;
        }

        auto Save(const char*, const char* file) -> bool override
        {
            std::ofstream out(Path(file), std::ios::binary | std::ios::trunc);
            if (!out)
                return false;
            for (const auto& [section, keys] : data)
            {
                out << '[' << section << "]\r\n";
                for (const auto& [key, value] : keys)
                    if (!(dropOnSave && key == "dropped"))
                        out << key << '=' << value << "\r\n";
            }
            return true;
        }

        void Delete(const char*) override { data.clear(); }
        auto GetSections(const char*, char*, uint32_t) -> uint32_t override { return 0; }
        auto GetSectionKeys(const char*, const char*, char*, uint32_t) -> uint32_t override { return 0; }

        auto Find(const char* section, const char* key) const -> const std::string*
        {
            const auto s = data.find(section);
            if (s == data.end())
                return nullptr;
            const auto k = s->second.find(key);
            return k != s->second.end() ? &k->second : nullptr;
        }

        auto GetString(const char*, const char* section, const char* key) -> const char* override
        {
            if (lieAbout == key)
                return "a lie";
            const std::string* v = Find(section, key);
            return v != nullptr ? v->c_str() : nullptr;
        }

        void SetValue(const char*, const char* section, const char* key, const char* value) override { data[section][key] = value; }

        auto GetBool(const char*, const char* section, const char* key, bool d) -> bool override
        {
            const std::string* v = Find(section, key);
            const bool real      = v == nullptr ? d : (*v == "1" || *v == "true");
            return lieAbout == key ? !real : real;
        }
        auto GetInt32(const char*, const char* section, const char* key, int32_t d) -> int32_t override
        {
            const std::string* v = Find(section, key);
            const int32_t real   = v == nullptr ? d : std::atoi(v->c_str());
            return lieAbout == key ? real + 1 : real;
        }
        auto GetUInt32(const char*, const char* section, const char* key, uint32_t d) -> uint32_t override
        {
            const std::string* v = Find(section, key);
            return v == nullptr ? d : static_cast<uint32_t>(std::strtoul(v->c_str(), nullptr, 10));
        }
        auto GetFloat(const char*, const char* section, const char* key, float d) -> float override
        {
            const std::string* v = Find(section, key);
            const float real     = v == nullptr ? d : std::strtof(v->c_str(), nullptr);
            return lieAbout == key ? real + 0.5f : real;
        }

        auto GetUInt8(const char*, const char*, const char*, uint8_t d) -> uint8_t override { return d; }
        auto GetUInt16(const char*, const char*, const char*, uint16_t d) -> uint16_t override { return d; }
        auto GetUInt64(const char*, const char*, const char*, uint64_t d) -> uint64_t override { return d; }
        auto GetInt8(const char*, const char*, const char*, int8_t d) -> int8_t override { return d; }
        auto GetInt16(const char*, const char*, const char*, int16_t d) -> int16_t override { return d; }
        auto GetInt64(const char*, const char*, const char*, int64_t d) -> int64_t override { return d; }
        auto GetDouble(const char*, const char*, const char*, double d) -> double override { return d; }
    };

    auto ReadAll(const std::string& path) -> std::string
    {
        std::ifstream in(path, std::ios::binary);
        std::stringstream s;
        s << in.rdbuf();
        return s.str();
    }

    auto Count(const std::string& text, const std::string& needle) -> int
    {
        int n = 0;
        for (auto at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1))
            ++n;
        return n;
    }
} // namespace

int main()
{
    const auto rootPath = std::filesystem::temp_directory_path() / "farplaneui_hostdiff_test";
    std::error_code ec;
    std::filesystem::remove_all(rootPath, ec);
    std::filesystem::create_directories(rootPath / "config" / "farplaneui", ec);
    std::filesystem::create_directories(rootPath / "logs", ec);
    const std::string root = rootPath.string();
    const char* alias      = "farplaneui";
    const char* file       = "farplaneui/farplaneui.ini";
    {
        std::ofstream out(root + "\\config\\farplaneui\\farplaneui.ini", std::ios::binary);
        out << "[settings]\r\nenabled=1\r\nlines=10\r\nopacity=0.88\r\ntheme=Farplane9\r\nrev=5\r\n[layout]\r\nemberDock=0\r\n";
    }

    FakeAshita ashita;
    ashita.root = root;
    std::string log;
    {
    host::ConfigDiff diff(&ashita, root);
    log = diff.LogPath();

    // Before Load there is nothing to compare with: answers still come from Ashita, nothing is logged.
    CHECK(diff.GetInt32(alias, "settings", "lines", 3) == 3);
    CHECK(diff.Mismatches() == 0);

    // Agreement: every answer is Ashita's and nothing is added to the log.
    CHECK(diff.Load(alias, file));
    CHECK(diff.GetBool(alias, "settings", "enabled", false) == true);
    CHECK(diff.GetBool(alias, "layout", "emberDock", true) == false);
    CHECK(diff.GetInt32(alias, "settings", "lines", 0) == 10);
    CHECK(diff.GetUInt32(alias, "settings", "rev", 0) == 5u);
    CHECK(diff.GetFloat(alias, "settings", "opacity", 0.0f) == 0.88f);
    CHECK(std::string(diff.GetString(alias, "settings", "theme")) == "Farplane9");
    CHECK(diff.GetString(alias, "settings", "missing") == nullptr); // missing: both sides agree
    CHECK(diff.GetInt32(alias, "settings", "missing", 42) == 42);
    CHECK(diff.Mismatches() == 0);
    CHECK(Count(ReadAll(log), "\n") == 1); // the header only

    // SetValue reaches both sides, and a save that writes what was set is clean.
    diff.SetValue(alias, "settings", "lines", "14");
    diff.SetValue(alias, "newsection", "added", "yes");
    CHECK(diff.GetInt32(alias, "settings", "lines", 0) == 14);
    CHECK(diff.Save(alias, file));
    CHECK(diff.Mismatches() == 0);
    CHECK(diff.GetBool(alias, "newsection", "added", false) == false); // "yes": Ashita stand-in says false, Tsunagi says true
    CHECK(diff.Mismatches() == 1);                                      // ...which is exactly the kind of difference to catch

    // Differences: Ashita's answer is still what the caller gets; each is logged once, however often asked.
    ashita.lieAbout = "lines";
    for (int i = 0; i < 5; ++i)
        CHECK(diff.GetInt32(alias, "settings", "lines", 0) == 15);
    CHECK(diff.Mismatches() == 2);
    ashita.lieAbout = "enabled";
    CHECK(diff.GetBool(alias, "settings", "enabled", false) == false);
    ashita.lieAbout = "opacity";
    CHECK(diff.GetFloat(alias, "settings", "opacity", 0.0f) == 0.88f + 0.5f);
    ashita.lieAbout = "theme";
    CHECK(std::string(diff.GetString(alias, "settings", "theme")) == "a lie");
    ashita.lieAbout.clear();
    CHECK(diff.Mismatches() == 5);

    // A save that loses a key is reported.
    diff.SetValue(alias, "settings", "dropped", "1");
    ashita.dropOnSave = true;
    CHECK(diff.Save(alias, file));
    CHECK(diff.Mismatches() == 6);

    // A load that Ashita accepts but Tsunagi cannot read (or the reverse) is reported.
    CHECK(!diff.Load(alias, "farplaneui/nope.ini"));
    CHECK(diff.Mismatches() == 6); // both failed: agreement

    const std::string text = ReadAll(log);
    CHECK(Count(text, "\n") == 7); // header + 6 differences
    CHECK(Count(text, "config GetInt32 [settings] lines: ashita=\"15\" tsunagi=\"14\"") == 1);
    CHECK(Count(text, "config GetBool [newsection] added: ashita=\"false\" tsunagi=\"true\"") == 1);
    CHECK(Count(text, "config GetString [settings] theme: ashita=\"a lie\" tsunagi=\"Farplane9\"") == 1);
    CHECK(Count(text, "Save (key missing from file)") == 1);

    } // comparer destroyed: the summary line is written

    const std::string finalText = ReadAll(log);
    CHECK(Count(finalText, "\n") == 8);
    CHECK(Count(finalText, "summary: config ") == 1);
    CHECK(Count(finalText, ", 6 differences") == 1);

    // A session with no differences still leaves a log: header and summary only.
    {
        std::filesystem::remove(log, ec);
        FakeAshita clean;
        clean.root = root;
        {
            host::ConfigDiff quiet(&clean, root);
            CHECK(quiet.Load(alias, file));
            CHECK(quiet.GetInt32(alias, "settings", "lines", 0) == 14);
            CHECK(quiet.Mismatches() == 0);
        }
        const std::string quietText = ReadAll(log);
        CHECK(Count(quietText, "\n") == 2);
        CHECK(Count(quietText, "summary: config 1 checks, 0 differences") == 1);
    }

    std::filesystem::remove_all(rootPath, ec);
    std::printf(g_failed == 0 ? "test_hostdiff: all passed\n" : "test_hostdiff: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
