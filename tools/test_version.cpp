#include "version.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Ashita prints the plugin version with two decimal places. Formatting must
// round-trip that value, so 0.118 (meant as 0.11.8) fails: %.2f shows "0.12".
// A later bump to 0.13 passes without editing this file.
int main()
{
    char shown[8]{};
    farplaneui::FormatPluginVersion(shown, sizeof shown);

    const char* dot = std::strchr(shown, '.');
    if (dot == nullptr || dot == shown || std::strlen(dot) != 3 ||
        dot[1] < '0' || dot[1] > '9' || dot[2] < '0' || dot[2] > '9')
    {
        std::fprintf(stderr, "Ashita would show '%s', expected two digits after the decimal\n", shown);
        return EXIT_FAILURE;
    }

    char* end = nullptr;
    const double parsed = std::strtod(shown, &end);
    if (end == shown || *end != '\0' || std::fabs(parsed - farplaneui::kPluginVersion) > 1e-9)
    {
        std::fprintf(stderr, "Ashita would show '%s', which is not kPluginVersion\n", shown);
        return EXIT_FAILURE;
    }

    // Plugin Manager calls plugin::GetVersion(), which lives in the Ashita plugin
    // and is not linked here. The body has to be the constant, or this stays green
    // while the loader prints a different number.
    FILE* plugin = nullptr;
    if (::fopen_s(&plugin, FARPLANE_SOURCE_DIR "/src/farplaneui.cpp", "r") != 0 || plugin == nullptr)
    {
        std::fprintf(stderr, "could not read " FARPLANE_SOURCE_DIR "/src/farplaneui.cpp\n");
        return EXIT_FAILURE;
    }
    const char* body = "auto plugin::GetVersion(void) const -> double { return kPluginVersion; }";
    int bodies = 0;
    char line[512];
    while (std::fgets(line, static_cast<int>(sizeof line), plugin) != nullptr)
        if (std::strstr(line, body) != nullptr)
            ++bodies;
    std::fclose(plugin);
    if (bodies != 1)
    {
        std::fprintf(stderr, "GetVersion() must return kPluginVersion exactly once (found %d)\n", bodies);
        return EXIT_FAILURE;
    }

    std::puts("plugin version tests passed");
    return EXIT_SUCCESS;
}
