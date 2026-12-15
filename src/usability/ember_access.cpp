// usability/src/ember_access.cpp — see ember_access.h
#include "ember_access.h"
#include "ember_edit.h"

#include <cmath>
#include <sstream>

namespace farplaneui::ember::usab::access {
namespace st = farplaneui::ember::style;

namespace {
constexpr ImU32 H(unsigned rgb) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255); }
// Order: hp, hpLow, mp, tp, buff, debuff, enmHigh, enmMed, enmLow, lootRare, lootEx, lootCommon
// Source of truth: usability/tools/palettes.py. min dE of the checked pairs as seen by that viewer:
//   deut 4 -> 26, prot 13 -> 32, trit 23 -> 34 (default palette -> this palette).
const Colors kPal[(int)Palette::Count_] = {
    { H(0xD9773A), H(0xE5533A), H(0x62C3C9), H(0xE8C27A), H(0x7CC9A0), H(0xE5533A), H(0xE5533A), H(0xFFB067), H(0x7CC9A0), H(0xE8C27A), H(0x9C84E6), H(0xF3E9D8) },
    { H(0xE69F00), H(0xB2452A), H(0x56B4E9), H(0xE8C27A), H(0x56B4E9), H(0xF26B1D), H(0xF26B1D), H(0xF0E442), H(0x3C8FD6), H(0xF0E442), H(0xC98BEF), H(0xF3E9D8) },
    { H(0xF0A830), H(0xC05A18), H(0x56B4E9), H(0xE8C27A), H(0x56B4E9), H(0xFF8A2A), H(0xFF8A2A), H(0xF0E442), H(0x3C8FD6), H(0xF0E442), H(0xB79BFF), H(0xF3E9D8) },
    { H(0xF58A5C), H(0xB8123A), H(0x3FC6C0), H(0xF2A7C3), H(0x3FC6C0), H(0xE8604A), H(0xE8604A), H(0xF2A7C3), H(0x3FC6C0), H(0xFF8FA3), H(0x4FB3BF), H(0xF3E9D8) },
};
Palette g_pal = Palette::Default;
int     g_shapes = -1;           // -1 auto
float   g_ui = 1.f, g_text = 1.f;
bool    g_dirty = false;
}

UIcon CueIcon(Cue c) {
    switch (c) {
    case Cue::Buff: return UIcon::ShCircle;      case Cue::Debuff: return UIcon::ShDown;
    case Cue::EnmHigh: return UIcon::ShBars3;    case Cue::EnmMed: return UIcon::ShBars2;   case Cue::EnmLow: return UIcon::ShBars1;
    case Cue::LootRare: return UIcon::ShDiamond; case Cue::LootEx: return UIcon::ShTriangle; default: return UIcon::ShCircle;
    }
}
const Colors& Get() { return kPal[(int)g_pal]; }
const Colors& Of(Palette p) { return kPal[(int)p]; }
Palette Current() { return g_pal; }
const char* Name(Palette p) { static const char* n[] = { "default", "deut", "prot", "trit" }; return n[(int)p]; }
bool ParsePalette(const std::string& s0, Palette& out) {
    const std::string s = Lower(s0);
    if (s == "default" || s == "normal" || s == "off") { out = Palette::Default; return true; }
    if (s.rfind("deut", 0) == 0) { out = Palette::Deuteranopia; return true; }
    if (s.rfind("prot", 0) == 0) { out = Palette::Protanopia; return true; }
    if (s.rfind("trit", 0) == 0) { out = Palette::Tritanopia; return true; }
    return false;
}
bool  Shapes() { return g_shapes < 0 ? g_pal != Palette::Default : g_shapes == 1; }
float UiScale() { return g_ui; }
float TextScale() { return g_text; }
void SetPalette(Palette p) { g_pal = p; g_dirty = true; }
void SetShapes(int v) { g_shapes = v < 0 ? -1 : (v ? 1 : 0); g_dirty = true; }
void SetUiScale(float s) { g_ui = Clamp(std::round(s * 20.f) / 20.f, 0.75f, 1.5f); g_dirty = true; }
void SetTextScale(float s) { g_text = Clamp(s, 0.9f, 1.3f); g_dirty = true; }
bool Dirty() { return g_dirty; }
void ClearDirty() { g_dirty = false; }

void DrawCue(Pen* dl, Cue c, ImVec2 a, ImVec2 b, ImU32 col) {
    if (!Shapes() || !dl) return;
    const float s = std::floor((b.x - a.x) * 0.48f); const ImVec2 p(std::floor(b.x - s * 0.8f), std::floor(a.y - s * 0.2f));
    dl->AddCircleFilled(ImVec2(p.x + s * 0.5f, p.y + s * 0.5f), s * 0.62f, st::RGBA(10, 11, 22, 255));
    DrawIcon(dl, CueIcon(c), p, s, col);
}

std::string CommandPalette(const std::string& args) {
    const auto a = Split(Lower(args)); Palette p;
    if (a.empty()) return std::string("palette: ") + Name(g_pal) + ", shapes " + (Shapes() ? "on" : "off") + (g_shapes < 0 ? " (auto)" : "");
    if (a[0] == "shapes" && a.size() >= 2) {
        bool b; if (a[1] == "auto") SetShapes(-1); else if (ParseOnOff(a[1], b)) SetShapes(b ? 1 : 0); else return "usage: /fpui palette shapes on|off|auto";
        return std::string("palette: shapes ") + (Shapes() ? "on" : "off");
    }
    if (!ParsePalette(a[0], p)) return "usage: /fpui palette default|deut|prot|trit|shapes on|off|auto";
    SetPalette(p); return std::string("palette: ") + Name(p) + (Shapes() ? " + shape cues" : "");
}
std::string CommandScale(const std::string& args, edit::Layout& layout) {
    const auto a = Split(Lower(args)); float f; char b[96];
    if (a.empty()) { std::snprintf(b, sizeof b, "scale: UI %.2fx (per panel: /fpui scale <panel> <x>)", g_ui); return b; }
    if (a[0] == "reset") { SetUiScale(1.f); for (auto& s : layout.Specs()) layout.Get(s.id).scale = 1.f; layout.dirty_ = true; return "scale: all back to 1.00x"; }
    if (a.size() == 1 && ParseFloat(a[0], f)) { SetUiScale(f); std::snprintf(b, sizeof b, "scale: UI %.2fx", g_ui); return b; }
    if (a.size() >= 2 && layout.Spec(a[0]) && ParseFloat(a[1], f)) {
        auto& p = layout.Get(a[0]); p.scale = Clamp(std::round(f * 20.f) / 20.f, 0.75f, 1.5f); layout.dirty_ = true;
        std::snprintf(b, sizeof b, "scale: %s %.2fx", a[0].c_str(), p.scale); return b;
    }
    return "usage: /fpui scale <0.75-1.5> | /fpui scale <panel> <0.75-1.5> | /fpui scale reset";
}
std::string CommandFont(const std::string& args) {
    const auto a = Split(Lower(args)); float f; char b[64];
    if (a.empty()) { std::snprintf(b, sizeof b, "font: text size %.2fx", g_text); return b; }
    if (a[0] == "small") SetTextScale(0.9f); else if (a[0] == "normal") SetTextScale(1.f); else if (a[0] == "large") SetTextScale(1.15f);
    else if (a[0] == "xl" || a[0] == "x-large") SetTextScale(1.3f); else if (ParseFloat(a[0], f)) SetTextScale(f);
    else return "usage: /fpui font small|normal|large|xl|<0.9-1.3>";
    std::snprintf(b, sizeof b, "font: text size %.2fx", g_text); return b;
}
void Save(const Setter& set) {
    char b[16];
    set("display.palette", Name(g_pal));
    set("display.shapes", g_shapes < 0 ? "auto" : (g_shapes ? "1" : "0"));
    std::snprintf(b, sizeof b, "%.2f", g_ui);   set("display.uiScale", b);
    std::snprintf(b, sizeof b, "%.2f", g_text); set("display.textScale", b);
}
void Load(const Getter& get) {
    Palette p; float f; bool b;
    if (const char* v = get("display.palette")) if (ParsePalette(v, p)) g_pal = p;
    if (const char* v = get("display.shapes")) { if (std::string(v) == "auto") g_shapes = -1; else if (ParseOnOff(v, b)) g_shapes = b ? 1 : 0; }
    if (const char* v = get("display.uiScale")) if (ParseFloat(v, f)) SetUiScale(f);
    if (const char* v = get("display.textScale")) if (ParseFloat(v, f)) SetTextScale(f);
}

// ---------------------------------------------------------------- DISPLAY card (see accessibility.png, right)
bool Panel::WantsMouse(const Input& in) const {
    return open_ && in.mouse.x >= a_.x && in.mouse.x < b_.x && in.mouse.y >= a_.y && in.mouse.y < b_.y;
}
void Panel::Draw(Pen* dl, const Input& in, edit::Layout& layout) {
    if (!open_ || !dl) return;
    const float k = in.scale; ImFont* fb = st::BodyFont(true); ImFont* f = st::BodyFont(); ImFont* fn = st::NumFont(true);
    const float W = std::floor(320 * k), H = std::floor(430 * k);
    a_ = ImVec2(std::floor(in.screenW * 0.5f - W * 0.5f), std::floor(110 * k)); b_ = ImVec2(a_.x + W, a_.y + H);
    st::DrawGlass(dl, a_, b_, std::floor(10 * k));
    DrawIcon(dl, UIcon::Eye, ImVec2(a_.x + 14 * k, a_.y + 12 * k), std::floor(16 * k), st::Alloy(0.78f));
    st::DrawText(dl, ImVec2(a_.x + 38 * k, a_.y + 20 * k), "DISPLAY", st::HeaderFont(), 14 * k, st::Alloy(0.72f), "lm", false, 0.09f);
    const ImVec2 xA(b_.x - 28 * k, a_.y + 13 * k), xB(xA.x + 14 * k, xA.y + 14 * k);
    DrawIcon(dl, UIcon::Close, xA, std::floor(14 * k), st::Alloy(0.7f));
    auto hit = [&](ImVec2 p, ImVec2 q) { return in.mouseClicked && in.mouse.x >= p.x && in.mouse.x < q.x && in.mouse.y >= p.y && in.mouse.y < q.y; };
    if (hit(xA, xB)) { open_ = false; return; }
    const float L = a_.x + 16 * k, R = b_.x - 16 * k; float y = a_.y + 58 * k;
    // palette: click cycles (a full dropdown is optional; reuse textures/chrome/dropdown_* if wanted)
    st::DrawText(dl, ImVec2(L, y), "Colour palette", fb, 10.5f * k, st::kIvory, "lm");
    const ImVec2 dA(L, y + 12 * k), dB(R, y + 40 * k);
    dl->AddRectFilled(dA, dB, st::kTrack, 6 * k); dl->AddRect(dA, dB, st::Alloy(0.62f, 0.7f), 6 * k);
    static const char* full[] = { "Default (Ember Glass)", "Deuteranopia  (red-green)", "Protanopia  (red-green)", "Tritanopia  (blue-yellow)" };
    st::DrawText(dl, ImVec2(L + 12 * k, (dA.y + dB.y) * 0.5f), full[(int)g_pal], f, 11 * k, st::kIvory, "lm");
    if (hit(dA, dB)) g_pal = (Palette)(((int)g_pal + 1) % (int)Palette::Count_);
    y += 54 * k;
    const ImVec2 cA(L, y - 8 * k), cB(L + 16 * k, y + 8 * k);
    dl->AddRect(cA, cB, st::Alloy(0.7f), 3 * k); if (Shapes()) dl->AddRectFilled(ImVec2(cA.x + 3 * k, cA.y + 3 * k), ImVec2(cB.x - 3 * k, cB.y - 3 * k), st::kEmber, 2 * k);
    st::DrawText(dl, ImVec2(L + 24 * k, y), "Shape cues on colour marks", f, 10.5f * k, st::kIvory, "lm");
    if (hit(cA, ImVec2(R, cB.y))) SetShapes(Shapes() ? 0 : 1);
    y += 34 * k;
    char buf[32]; std::snprintf(buf, sizeof buf, "%.2fx", g_ui);
    st::DrawText(dl, ImVec2(L, y), "UI scale  (all panels)", fb, 10.5f * k, st::kIvory, "lm"); st::DrawText(dl, ImVec2(R, y), buf, fn, 11 * k, st::kEmberHot, "rm");
    const ImVec2 sA(L, y + 14 * k), sB(R, y + 20 * k); const float frac = (g_ui - 0.75f) / 0.75f;
    st::DrawBar(dl, sA, sB, frac, st::kEmber);
    dl->AddCircleFilled(ImVec2(sA.x + (sB.x - sA.x) * frac, (sA.y + sB.y) * 0.5f), 7 * k, st::Alloy(0.9f));
    if (hit(ImVec2(sA.x - 8 * k, sA.y - 8 * k), ImVec2(sB.x + 8 * k, sB.y + 8 * k))) dragSlider_ = true;
    if (!in.mouseDown) dragSlider_ = false;
    if (dragSlider_) SetUiScale(0.75f + 0.75f * Clamp((in.mouse.x - sA.x) / (sB.x - sA.x), 0.f, 1.f));
    y += 56 * k;
    st::DrawText(dl, ImVec2(L, y), "Text size", fb, 10.5f * k, st::kIvory, "lm"); y += 14 * k;
    static const char* seg[] = { "Small", "Normal", "Large" }; static const float segV[] = { 0.9f, 1.f, 1.15f };
    const float sw = (R - L) / 3.f;
    for (int i = 0; i < 3; ++i) {
        const ImVec2 p(std::floor(L + i * sw + (i ? 2 : 0)), y), q(std::floor(L + (i + 1) * sw - 2), y + std::floor(26 * k)); const bool on = std::fabs(g_text - segV[i]) < 0.01f;
        dl->AddRectFilled(p, q, on ? st::WithAlpha(st::kEmber, 0.18f) : st::RGBA(14, 16, 32, 225), 6 * k);
        dl->AddRect(p, q, on ? st::WithAlpha(st::kEmber, 0.85f) : st::Alloy(0.62f, 0.7f), 6 * k);
        st::DrawText(dl, ImVec2((p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f), seg[i], fb, 11 * k, on ? st::kEmberHot : st::Alloy(0.86f), "mm");
        if (hit(p, q)) g_text = segV[i];
    }
    y += 44 * k;
    st::DrawText(dl, ImVec2(L, y), "Per-panel scale", fb, 10.5f * k, st::kIvory, "lm"); y += 20 * k;
    for (auto& s : layout.Specs()) {
        if ((s.flags & edit::kNoScale) || y > b_.y - 40 * k) continue;
        auto& p = layout.Get(s.id);
        st::DrawText(dl, ImVec2(L, y), s.label.c_str(), f, 10.5f * k, st::kMuted, "lm");
        const ImVec2 mA(R - 108 * k, y - 10 * k), mB(mA.x + 24 * k, y + 10 * k), pA(R - 24 * k, y - 10 * k), pB(R, y + 10 * k);
        dl->AddRect(mA, mB, st::Alloy(0.62f, 0.7f), 5 * k); dl->AddRect(pA, pB, st::Alloy(0.62f, 0.7f), 5 * k);
        st::DrawText(dl, ImVec2((mA.x + mB.x) * 0.5f, y), "-", fb, 12 * k, st::kIvory, "mm"); st::DrawText(dl, ImVec2((pA.x + pB.x) * 0.5f, y), "+", fb, 12 * k, st::kIvory, "mm");
        std::snprintf(buf, sizeof buf, "%d%%", (int)std::lround(p.scale * 100)); st::DrawText(dl, ImVec2(mB.x + 30 * k, y), buf, fn, 10.5f * k, p.scale != 1.f ? st::kEmberHot : st::kIvory, "mm");
        if (hit(mA, mB)) { p.scale = Clamp(p.scale - 0.05f, 0.75f, 1.5f); layout.dirty_ = true; }
        if (hit(pA, pB)) { p.scale = Clamp(p.scale + 0.05f, 0.75f, 1.5f); layout.dirty_ = true; }
        y += 26 * k;
    }
    st::DrawText(dl, ImVec2(L, b_.y - 16 * k), "/fpui palette deut   .   /fpui scale 1.1   .   /fpui font large", f, 9.5f * k, st::kDim, "lm");
}

} // namespace farplaneui::ember::usab::access
