// ember_glow.h - FarplaneUI "Ember Glow" model-outline math and tokens. Pure C++17, no D3D/Ashita includes, so it
// unit-tests on its own. Original code (clean-room): the outline TECHNIQUE (stencil mark + clip-space-shifted solid
// copies) is described in NAMEPLATE_GLOW.md; no HeadsUp source is used.
#pragma once
#include <cmath>
#include <cstdint>

namespace farplaneui::glow
{
    enum class State : uint8_t { Ambient, SubTarget, Target };

    // One ring of shifted copies. radius in 1080p logical px (scaled by k = screenH/1080 at use), alpha 0..1.
    struct Ring { float radius; float alpha; int taps; };
    struct Tokens { Ring ring[3]; int rings; float textGlow; };

    // Quality: taps of the crisp ring (bloom rings use the same count). Low 8, Medium 12, High 16.
    inline int TapsFor(int quality) { return quality <= 0 ? 8 : quality == 1 ? 12 : 16; }

    inline Tokens TokensFor(State s, int quality, bool bloom)
    {
        const int n = TapsFor(quality);
        switch (s)
        {
        case State::Ambient:   return Tokens{{{1.5f, 0.70f, n}, {}, {}}, 1, 0.30f};
        case State::SubTarget: return Tokens{{{1.5f, 0.95f, n}, {3.5f, 0.22f, n}, {}}, bloom ? 2 : 1, 0.45f};
        default:               return Tokens{{{2.0f, 1.00f, n}, {4.0f, 0.36f, n}, {7.0f, 0.15f, n}}, bloom ? 3 : 1, 0.60f};
        }
    }

    // Screen offset of tap i of n on a circle of radius px, as NDC deltas for a viewport w x h.
    inline void TapOffset(int i, int n, float px, float w, float h, float& dx, float& dy)
    {
        const float a = 6.28318530718f * (static_cast<float>(i) + 0.5f) / static_cast<float>(n); // half-step: no tap on an axis twice
        dx = 2.0f * px * std::cos(a) / w;
        dy = 2.0f * px * std::sin(a) / h;
    }

    // Row-vector projection (D3D: clip = v * P, 4x4 row-major like D3DMATRIX). Returns P' with clip.xy += (dx,dy)*clip.w,
    // i.e. the same screen-pixel shift at every depth.
    inline void ShiftProjection(const float p[16], float dx, float dy, float out[16])
    {
        for (int r = 0; r < 4; ++r)
        {
            out[r * 4 + 0] = p[r * 4 + 0] + dx * p[r * 4 + 3];
            out[r * 4 + 1] = p[r * 4 + 1] + dy * p[r * 4 + 3];
            out[r * 4 + 2] = p[r * 4 + 2];
            out[r * 4 + 3] = p[r * 4 + 3];
        }
    }

    // Skinned character meshes arrive with an identity WORLD matrix (VERIFY on Phoenix with /fpui np glow status).
    inline bool NearIdentity(const float m[16], float tol = 1e-4f)
    {
        for (int i = 0; i < 16; ++i)
            if (std::fabs(m[i] - ((i % 5) == 0 ? 1.0f : 0.0f)) > tol) return false;
        return true;
    }

    // D3DFORMAT values with stencil bits: D3DFMT_D15S1 = 73, D3DFMT_D24S8 = 75, D3DFMT_D24X4S4 = 79.
    inline bool HasStencil(uint32_t fmt) { return fmt == 73u || fmt == 75u || fmt == 79u; }

    // Distance fade: 1 inside nearYalms, smoothstep down to farAlpha at range.
    inline float Fade(float dist, float range, float nearYalms = 10.0f, float farAlpha = 0.15f)
    {
        if (dist <= nearYalms) return 1.0f;
        if (dist >= range) return farAlpha;
        const float t = (dist - nearYalms) / (range - nearYalms), s = t * t * (3.0f - 2.0f * t);
        return 1.0f + (farAlpha - 1.0f) * s;
    }

    // D3DCOLOR (ARGB) for TFACTOR from rgb 0..255 and alpha 0..1.
    inline uint32_t Argb(uint8_t r, uint8_t g, uint8_t b, float a)
    {
        const float c = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
        return (static_cast<uint32_t>(std::floor(c * 255.0f + 0.5f)) << 24) | (uint32_t{r} << 16) | (uint32_t{g} << 8) | b;
    }
}
