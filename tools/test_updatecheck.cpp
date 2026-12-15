// Tests for src/updatecheck.hpp: reading the site's answer, comparing versions, when a check is due.
#include "updatecheck.hpp"

#include <cstdio>

namespace
{
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
} // namespace

int main()
{
    namespace u = farplaneui::update;

    const std::string body = R"({"version":"1.1","released":"2026-12-20","page":"https:\/\/farplane.org\/portal\/#farplaneui"})";
    Check(u::JsonString(body, "version") == "1.1", "reads version");
    Check(u::JsonString(body, "released") == "2026-12-20", "reads released");
    Check(u::JsonString(body, "page") == "https://farplane.org/portal/#farplaneui", "unescapes \\/");
    Check(u::JsonString(R"({ "version" : "2.0" })", "version") == "2.0", "spaces around the colon");
    Check(u::JsonString(R"({"version":1.1})", "version").empty(), "a number is not a string");
    Check(u::JsonString(R"({"version":"1.1)", "version").empty(), "no closing quote");
    Check(u::JsonString(R"({"other":"x"})", "version").empty(), "missing key");
    Check(u::JsonString("<html>502 Bad Gateway</html>", "version").empty(), "an error page");
    Check(u::JsonString(R"({"sub":"a \"q\" b"})", "sub") == "a \"q\" b", "escaped quotes");

    Check(u::Hundredths("1.1") == 110, "1.1 is 110");
    Check(u::Hundredths("1.10") == 110, "1.10 is 110");
    Check(u::Hundredths("1.05") == 105, "1.05 is 105");
    Check(u::Hundredths("0.12") == 12, "0.12 is 12");
    Check(u::Hundredths("1") == 100, "1 is 100");
    Check(u::Hundredths("") < 0 && u::Hundredths("1.") < 0 && u::Hundredths(".5") < 0 && u::Hundredths("1.2.3") < 0, "malformed");
    Check(u::Hundredths("v1.1") < 0 && u::Hundredths("-1") < 0 && u::Hundredths("1e3") < 0 && u::Hundredths("1000") < 0, "not versions");
    Check(u::Hundredths(1.0) == 100 && u::Hundredths(0.12) == 12, "doubles");

    Check(u::IsNewer("1.1", 1.0), "1.1 > 1.00");
    Check(u::IsNewer("1.01", 1.0), "1.01 > 1.00");
    Check(!u::IsNewer("1.0", 1.0), "same version");
    Check(!u::IsNewer("1.00", 1.0), "same version, other spelling");
    Check(!u::IsNewer("0.12", 1.0), "older");
    Check(!u::IsNewer("1.1", 1.1), "1.1 == 1.10");
    Check(!u::IsNewer("garbage", 1.0), "garbage is never newer");

    Check(u::Due(0.0, 1000.0), "never checked");
    Check(!u::Due(1000.0, 1000.0 + 3600.0), "an hour later");
    Check(u::Due(1000.0, 1000.0 + u::kInterval), "a day later");
    Check(u::Due(5000.0, 1000.0), "clock went backwards");
    Check(u::Due(1000.0, 1000.0 + u::kRetry, u::kRetry), "retry interval");

    if (failures == 0)
        std::printf("updatecheck: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
