// Tests for src/ember_glow.h: the Ember Glow outline's projection shift, tap circle, tokens and helpers. Checks rather
// than assert, so the test still checks something in a Release build (NDEBUG).
#include "ember_glow.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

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
    using namespace farplaneui::glow;

    // The shifted projection moves a point by exactly (dx, dy) in NDC at any depth.
    const float P[16] = {1.2f, 0, 0, 0, 0, 1.6f, 0, 0, 0, 0, 1.001f, 1, 0, 0, -0.1f, 0};
    float Q[16];
    ShiftProjection(P, 0.01f, -0.02f, Q);
    for (const float vz : {2.0f, 10.0f, 300.0f})
    {
        const float v[4] = {1.5f, -0.5f, vz, 1.0f};
        auto clip        = [&](const float* M, int c) { return v[0] * M[c] + v[1] * M[4 + c] + v[2] * M[8 + c] + v[3] * M[12 + c]; };
        Check(std::fabs(clip(Q, 0) / clip(Q, 3) - (clip(P, 0) / clip(P, 3) + 0.01f)) < 1e-5f, "x shift is the same at every depth");
        Check(std::fabs(clip(Q, 1) / clip(Q, 3) - (clip(P, 1) / clip(P, 3) - 0.02f)) < 1e-5f, "y shift is the same at every depth");
        Check(std::fabs(clip(Q, 2) - clip(P, 2)) < 1e-6f, "depth untouched");
    }

    // Taps sit on a circle of the asked radius in pixels, and balance out.
    double sx = 0, sy = 0;
    for (int i = 0; i < 12; ++i)
    {
        float dx = 0, dy = 0;
        TapOffset(i, 12, 2.0f, 1920, 1080, dx, dy);
        sx += dx, sy += dy;
        Check(std::fabs(std::hypot(dx * 960.0f, dy * 540.0f) - 2.0f) < 1e-4f, "tap on the 2 px circle");
    }
    Check(std::fabs(sx) < 1e-6 && std::fabs(sy) < 1e-6, "taps balance");

    float I[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Check(NearIdentity(I), "identity");
    I[12] = 5;
    Check(!NearIdentity(I), "translated is not identity");
    Check(HasStencil(75) && HasStencil(73) && HasStencil(79) && !HasStencil(77) && !HasStencil(80), "stencil formats");
    Check(Fade(5, 50) == 1.0f && std::fabs(Fade(50, 50) - 0.15f) < 1e-6f && Fade(30, 50) < 1.0f && Fade(30, 50) > 0.15f, "fade");
    Check(Argb(229, 96, 74, 1.0f) == 0xFFE5604Au && (Argb(0, 0, 0, 0.5f) >> 24) == 128u && (Argb(0, 0, 0, 2.0f) >> 24) == 255u, "argb");

    const Tokens t = TokensFor(State::Target, 1, true);
    Check(t.rings == 3 && t.ring[0].taps == 12 && t.ring[2].radius > t.ring[1].radius, "target: three rings, inner to outer");
    Check(TokensFor(State::Target, 1, false).rings == 1 && TokensFor(State::Ambient, 0, true).rings == 1, "bloom off / ambient: one ring");
    Check(TokensFor(State::SubTarget, 2, true).rings == 2 && TapsFor(2) == 16 && TapsFor(0) == 8, "sub-target bloom, taps");

    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
