#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace farplaneui::renderprobe
{
    enum Phase : size_t { Hook, Driver, Create, Capture, Setup, Target, Cast, Shadows, Restore, Front, Count };
    inline constexpr const char* Names[] = {"hook-work", "driver-SetRenderTarget", "state-create", "state-capture", "state-setup",
        "target", "cast", "shadows", "state-restore", "front"};
    struct Sample
    {
        uint64_t calls{0};
        double total{0}, peak{0};
        uint32_t peakFrame{0};
        void Add(double seconds, uint32_t frame)
        {
            ++calls;
            total += seconds;
            if (seconds > peak) { peak = seconds; peakFrame = frame; }
        }
    };
    struct Stats
    {
        std::array<Sample, Count> phases{};
        void Reset() { phases = {}; }
    };
    constexpr auto Active(bool enabled, bool faulted, bool installed) -> bool { return enabled && !faulted && installed; }

    // Plugins that copy the 3D scene for their own post-processing before our scene pass draws into it, so what we
    // draw there never reaches the screen (Phoenix Lighting on dgVoodoo: nameplates and the target ring vanished).
    // While one is loaded the scene extras step aside and nameplates and the target ring use their screen-space path.
    inline constexpr const char* SceneCopiers[] = {"phoenixlighting.dll"};
    constexpr auto SceneShown(bool active, bool sceneCopied) -> bool { return active && !sceneCopied; }
}
