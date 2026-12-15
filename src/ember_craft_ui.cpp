// src/ember_craft_ui.cpp - Craft Guide pop-out. See ember_craft_ui.h and CRAFT_GUIDE.md.
// Layout is in logical px (1080p). Colours / fonts / glass come only from ember_style.h. No ImGui:: globals.
#include "ember_craft_ui.h"
#include "ember_craft_pen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace farplaneui::ember::craft::ui {
using namespace farplaneui::ember::style;
using data::Recipe; using data::kCraftCount;

Atlas& GetAtlas() { static Atlas a; return a; }
Textures& GetTex() { static Textures t; return t; }

namespace {
constexpr float kHeaderH = 40.f, kPad = 10.f;
inline ImU32 Gold() { return Alloy(0.80f); }               // gil: read when drawn, so it follows the dock theme
const ImU32 kOnEmber = RGBA(0x2A, 0x14, 0x08);            // text on an Ember button
const char* kTabName[10] = { "Woodworking", "Smithing", "Goldsmithing", "Clothcraft", "Leathercraft", "Bonecraft", "Alchemy", "Cooking", "Fishing", "Settings" };
const char* kRankName[11] = { "Amateur", "Recruit", "Initiate", "Novice", "Apprentice", "Journeyman", "Craftsman", "Artisan", "Adept", "Veteran", "Expert" };

inline float Fl(float v) { return floorf(v); }
inline bool In(ImVec2 p, ImVec2 a, ImVec2 b) { return p.x >= a.x && p.x < b.x && p.y >= a.y && p.y < b.y; }
// Rows whose content y overlaps [scroll, scroll + view]. The rest stay in the height so the wheel can reach them.
inline void RowSpan(float scroll, float viewH, float y0, float rowH, int n, int* i0, int* i1) {
    if (i0 == nullptr || i1 == nullptr)
        return;
    if (n <= 0 || rowH <= 0.f) { *i0 = *i1 = 0; return; }
    int a = (int)std::floor((scroll - y0) / rowH);
    int b = (int)std::ceil((scroll + (viewH > 0.f ? viewH : 0.f) - y0) / rowH) + 1;
    if (a < 0) a = 0;
    if (b > n) b = n;
    if (a > b) a = b;
    *i0 = a; *i1 = b;
}

// ---- immediate-mode graphics context --------------------------------------------------------------
struct G {
    Pen* dl; const Input& in; float sc; ImVec2 o;
    float yoff = 0.f;                          // logical y offset (scrolling)
    float visY0 = -1e9f, visY1 = 1e9f;         // px rows that take input
    std::string* tip; ImVec2* tipAt;
    ImVec2 P(float x, float y) const { return ImVec2(Fl(o.x + x * sc), Fl(o.y + (y + yoff) * sc)); }
    float S(float v) const { return Fl(v * sc); }
    bool Hover(float x0, float y0, float x1, float y1) const {
        if (in.blocked) return false; const ImVec2 a = P(x0, y0), b = P(x1, y1);
        return In(in.mouse, a, b) && in.mouse.y >= visY0 && in.mouse.y < visY1;
    }
    bool Click(float x0, float y0, float x1, float y1) const { return in.clicked && Hover(x0, y0, x1, y1); }
    void Tip(float x0, float y0, float x1, float y1, const std::string& s) const { if (Hover(x0, y0, x1, y1)) { *tip = s; *tipAt = in.mouse; } }
    // text: font role, logical px, anchor "lm" etc., positioned at logical (x,y)
    void Text(float x, float y, const char* s, EmberFont f, float px, ImU32 col, const char* anchor = "lm", bool shadow = true, float tracking = 0.f) const {
        DrawText(dl, P(x, y), s, FontPtr(f), px * sc, col, anchor, shadow, tracking);
    }
    void Num(float x, float y, const char* s, float px, ImU32 col, const char* anchor = "lm", bool bold = false) const { DrawNumber(dl, P(x, y), s, px * sc, col, anchor, bold, true); }
    float Width(const char* s, EmberFont f, float px) const { return MeasureText(FontPtr(f), px * sc, s).x / sc; }
    void Icon(Ico i, float x, float y, float size, ImU32 tint) const {                 // (x,y) top-left
        const Atlas& A = GetAtlas(); IDirect3DTexture8* tex = sc >= 1.5f && A.tex2x ? A.tex2x : A.tex1x; if (!tex) return;
        const int k = (int)i, cx = k % Atlas::kCols, cy = k / Atlas::kCols;
        const float u0 = (float)cx / Atlas::kCols, v0 = (float)cy / Atlas::kRows;
        dl->AddImage(tex, P(x, y), P(x + size, y + size), ImVec2(u0, v0), ImVec2(u0 + 1.f / Atlas::kCols, v0 + 1.f / Atlas::kRows), tint);
    }
    void Rect(float x0, float y0, float x1, float y1, ImU32 col, float r = 4.f) const { dl->AddRectFilled(P(x0, y0), P(x1, y1), col, S(r)); }
    void Line(float x0, float y0, float x1, float y1, ImU32 col) const { dl->AddRectFilled(P(x0, y0), P(x1, y0 + 1.f <= y1 ? y1 : y0 + 1.f), col); (void)x1; }
    void Hair(float x0, float x1, float y, float a = 0.55f) const { dl->AddRectFilled(P(x0, y), ImVec2(P(x1, y).x, P(x1, y).y + std::max(1.f, Fl(sc))), WithAlpha(Alloy(0.30f), a)); }
};

// Item icon inside a slot (x,y = slot top-left, `size` logical). Uses the game's icon when the plugin can supply it, else the craft glyph.
void ItemIcon(const G& g, uint16_t id, float x, float y, float size, Ico fallback) {
    IDirect3DTexture8* t = g.in.itemIcon ? g.in.itemIcon(id) : nullptr;
    if (t) g.dl->AddImage(t, g.P(x, y), g.P(x + size, y + size)); else g.Icon(fallback, x + (size - 16.f) * 0.5f, y + (size - 16.f) * 0.5f, 16.f, kAlloy[3]);
}
// 3-slice horizontally (baked 48x26 buttons, 28x14 tags): caps keep their pixel size, the middle stretches.
void ThreeSliceH(const G& g, const Tex& t, ImVec2 a, ImVec2 b, ImU32 tint = IM_COL32_WHITE) {
    const float cap = std::min(Fl(t.slice * g.sc * (b.y - a.y) / (t.h * g.sc)), Fl((b.x - a.x) * 0.5f));
    const float u = (float)t.slice / t.w;
    g.dl->AddImage(t.id, a, ImVec2(a.x + cap, b.y), ImVec2(0, 0), ImVec2(u, 1), tint);
    g.dl->AddImage(t.id, ImVec2(a.x + cap, a.y), ImVec2(b.x - cap, b.y), ImVec2(u, 0), ImVec2(1 - u, 1), tint);
    g.dl->AddImage(t.id, ImVec2(b.x - cap, a.y), b, ImVec2(1 - u, 0), ImVec2(1, 1), tint);
}
enum class Btn { Primary, Secondary, Danger, Ghost };
// 26 px high button. Returns true on click. `ico` is drawn left of the label when != Count_.
bool Button(const G& g, float x, float y, float w, float h, const char* label, Btn kind, bool enabled, Ico ico = Ico::Count_, const char* tip = nullptr) {
    const bool hov = enabled && g.Hover(x, y, x + w, y + h), down = hov && g.in.down;
    const ImVec2 a = g.P(x, y), b = g.P(x + w, y + h); const float r = g.S(6.f);
    float al = enabled ? 1.f : 0.40f; ImU32 txt = kIvory;
    const int bk = kind == Btn::Primary ? 0 : (kind == Btn::Danger ? 2 : (kind == Btn::Secondary ? 1 : -1));
    const Tex& bt = GetTex().btn[bk < 0 ? 0 : bk][!enabled ? 3 : (down ? 2 : (hov ? 1 : 0))];
    if (bk >= 0 && bt.id) {                                                 // baked: textures/loot/btn_*, textures/craft/btn_danger_*
        ThreeSliceH(g, bt, a, b);
        txt = kind == Btn::Primary ? (hov ? RGBA(255, 255, 255) : kIvory) : (kind == Btn::Danger ? RGBA(0xFF, 0xC2, 0xB4) : (hov ? Alloy(0.92f) : Alloy(0.78f)));
        al = enabled ? 1.f : 0.55f;
    } else switch (kind) {
        case Btn::Primary: {
            g.dl->AddRectFilled(a, b, WithAlpha(down ? kEmberLow : (hov ? kEmberHot : kEmber), al), r);
            g.dl->AddRectFilled(a, ImVec2(b.x, a.y + (b.y - a.y) * 0.5f), WithAlpha(kSheen, 0.16f * al), r, FP_ROUND_ALL);
            g.dl->AddRect(a, b, WithAlpha(kEmberHot, 0.55f * al), r);
            txt = kOnEmber; break; }
        case Btn::Danger:
            g.dl->AddRectFilled(a, b, WithAlpha(kDanger, (hov ? 0.34f : 0.22f) * al), r);
            g.dl->AddRect(a, b, WithAlpha(kDanger, 0.75f * al), r); txt = RGBA(0xFF, 0xC2, 0xB4); break;
        case Btn::Secondary:
            DrawGlass(g.dl, a, b, r, false, true, al, true);
            if (hov) g.dl->AddRectFilled(a, b, WithAlpha(kEmberHot, 0.10f), r);
            DrawBrassRim(g.dl, a, b, r, 1.f, (hov ? 0.9f : 0.55f) * al); break;
        case Btn::Ghost:
            if (hov) g.dl->AddRectFilled(a, b, WithAlpha(kIvory, 0.07f), r);
            txt = hov ? kIvory : kMuted; break;
    }
    const float px = 11.5f, iw = ico != Ico::Count_ ? 14.f + 5.f : 0.f;
    const float tw = g.Width(label, EmberFont::BodyBold, px), x0 = x + (w - (tw + iw)) * 0.5f;
    if (ico != Ico::Count_) g.Icon(ico, x0, y + (h - 14.f) * 0.5f, 14.f, WithAlpha(txt, al));
    g.Text(x0 + iw, y + h * 0.5f, label, EmberFont::BodyBold, px, WithAlpha(txt, al), "lm", kind != Btn::Primary);
    if (tip) g.Tip(x, y, x + w, y + h, tip);
    return enabled && g.Click(x, y, x + w, y + h);
}
void Pill(const G& g, float x, float y, float w, float h, const char* s, ImU32 col, bool fill = true, EmberFont f = EmberFont::Number, float px = 10.5f) {
    const ImVec2 a = g.P(x, y), b = g.P(x + w, y + h);
    if (fill) g.dl->AddRectFilled(a, b, WithAlpha(col, 0.16f), g.S(h * 0.5f));
    g.dl->AddRect(a, b, WithAlpha(col, 0.50f), g.S(h * 0.5f));
    g.Text(x + w * 0.5f, y + h * 0.5f, s, f, px, col, "mm", true);
}
float PillW(const G& g, const char* s, EmberFont f = EmberFont::Number, float px = 10.5f) { return g.Width(s, f, px) + 14.f; }
bool Chip(const G& g, float x, float y, const char* s, bool on, Ico ico = Ico::Count_) {
    const float h = 20.f, w = g.Width(s, EmberFont::Body, 10.5f) + 18.f + (ico != Ico::Count_ ? 14.f : 0.f);
    const bool hov = g.Hover(x, y, x + w, y + h); const ImVec2 a = g.P(x, y), b = g.P(x + w, y + h);
    g.dl->AddRectFilled(a, b, on ? WithAlpha(kEmber, 0.22f) : (hov ? WithAlpha(kIvory, 0.08f) : kTrack), g.S(10.f));
    g.dl->AddRect(a, b, on ? WithAlpha(kEmberHot, 0.8f) : WithAlpha(kAlloy[1], 0.8f), g.S(10.f));
    float tx = x + 9.f;
    if (ico != Ico::Count_) { g.Icon(ico, tx - 1.f, y + 3.f, 14.f, on ? kEmberHot : kMuted); tx += 14.f; }
    g.Text(tx, y + h * 0.5f, s, EmberFont::Body, 10.5f, on ? kEmberHot : kMuted, "lm", false);
    return g.Click(x, y, x + w, y + h);
}
float ChipW(const G& g, const char* s, bool ico) { return g.Width(s, EmberFont::Body, 10.5f) + 18.f + (ico ? 14.f : 0.f); }

void Toggle(const G& g, float x, float y, bool on, bool* flip) {                          // 52 x 22, baked textures/config/buttons/toggle_{on,off}_normal
    const float w = 52.f, h = 22.f; const bool hov = g.Hover(x, y, x + w, y + h);
    const ImVec2 a = g.P(x, y), b = g.P(x + w, y + h); const Tex& t = on ? GetTex().toggleOn : GetTex().toggleOff;
    if (t.id) g.dl->AddImage(t.id, a, b, ImVec2(0, 0), ImVec2(1, 1), hov ? RGBA(255, 255, 255) : RGBA(236, 232, 226));
    else {
        g.dl->AddRectFilled(a, b, on ? WithAlpha(kEmber, 0.85f) : kTrack, g.S(11.f)); g.dl->AddRect(a, b, on ? WithAlpha(kEmberHot, 0.7f) : WithAlpha(kAlloy[1], 0.9f), g.S(11.f));
        g.dl->AddCircleFilled(g.P(on ? x + w - 11.f : x + 11.f, y + 11.f), g.S(7.f), on ? kIvory : (hov ? kMuted : kDim));
    }
    if (flip && g.Click(x, y, x + w, y + h)) *flip = true;
}
// - [ value ] +  (22 | w | 22). Returns -1 / 0 / +1.
int Stepper(const G& g, float x, float y, float w, const char* val, bool enabled = true, bool showValue = true) {
    int r = 0; const float h = 22.f;
    for (int s = 0; s < 2; ++s) {
        const float bx = s == 0 ? x : x + w - 22.f; const bool hov = enabled && g.Hover(bx, y, bx + 22.f, y + h);
        const ImVec2 a = g.P(bx, y), b = g.P(bx + 22.f, y + h);
        const Tex& t = (s == 0 ? GetTex().minus : GetTex().plus)[!enabled ? 3 : (hov && g.in.down ? 2 : (hov ? 1 : 0))];
        if (t.id) g.dl->AddImage(t.id, a, b);                                          // baked textures/config/buttons/{minus,plus}_*
        else { g.dl->AddRectFilled(a, b, hov ? WithAlpha(kEmber, 0.25f) : kTrack, g.S(5.f)); g.dl->AddRect(a, b, WithAlpha(kAlloy[1], enabled ? 0.9f : 0.4f), g.S(5.f));
               g.Icon(s == 0 ? Ico::Minus : Ico::Plus, bx + 4.f, y + 4.f, 14.f, enabled ? kIvory : kDim); }
        if (enabled && g.Click(bx, y, bx + 22.f, y + h)) r = s == 0 ? -1 : 1;
    }
    const ImVec2 a = g.P(x + 24.f, y), b = g.P(x + w - 24.f, y + h);
    g.dl->AddRectFilled(a, b, kTrack, g.S(5.f)); g.dl->AddRect(a, b, WithAlpha(kAlloy[0], 0.9f), g.S(5.f));
    if (showValue) g.Num(x + w * 0.5f, y + h * 0.5f, val, 12.5f, enabled ? kIvory : kDim, "mm", true);
    return r;
}

// ---- cards ---------------------------------------------------------------------------------------------
struct Card { float y0 = 0; };
// Header 24 px: chevron, Cinzel title, right-side summary text. Returns clicked.
bool CardHeader(const G& g, float x0, float x1, float y, const char* title, const char* right, bool open, ImU32 rightCol = kMuted, Ico ico = Ico::Count_) {
    const bool hov = g.Hover(x0, y, x1, y + 24.f);
    if (hov) g.dl->AddRectFilled(g.P(x0 + 1.f, y), g.P(x1 - 1.f, y + 24.f), WithAlpha(kIvory, 0.04f), g.S(6.f));
    { const Tex& ch = open ? GetTex().collapseD : GetTex().collapseR;
      if (ch.id) g.dl->AddImage(ch.id, g.P(x0 + 4.f, y + 4.f), g.P(x0 + 20.f, y + 20.f)); else g.Icon(open ? Ico::ChevD : Ico::ChevR, x0 + 6.f, y + 7.f, 10.f, hov ? kEmberHot : kMuted); }
    float tx = x0 + 24.f;
    if (ico != Ico::Count_) { g.Icon(ico, tx, y + 4.f, 16.f, kAlloy[3]); tx += 22.f; }
    g.Text(tx, y + 12.f, title, EmberFont::Header, 10.5f, kIvory, "lm", true, 0.8f);
    if (right && *right) g.Text(x1 - 8.f, y + 12.f, right, EmberFont::Body, 10.5f, rightCol, "rm", false);
    return g.Click(x0, y, x1, y + 24.f);
}
void CardBegin(const G& g, Card& c, float y) { c.y0 = y; if (g.dl) g.dl->defer = true; }
void CardEnd(const G& g, Card& c, float x0, float x1, float y1) {                   // y1 = bottom of the card
    if (!g.dl) return;
    g.dl->defer = false;
    DrawGlass(g.dl, g.P(x0, c.y0), g.P(x1, y1), g.S(8.f), false, true, 1.f, true);
    g.dl->Flush();
}

// Tile (stat): label caps small, value number.
void Tile(const G& g, float x, float y, float w, float h, const char* label, const char* val, ImU32 col) {
    DrawGlass(g.dl, g.P(x, y), g.P(x + w, y + h), g.S(6.f), false, false, 1.f, true);
    g.Text(x + 9.f, y + 11.f, label, EmberFont::BodyBold, 9.f, kDim, "lm", false, 0.6f);
    g.Num(x + 9.f, y + h - 12.f, val, 13.f, col, "lm", true);
}
void BarFrac(const G& g, float x0, float y, float x1, float h, float f, ImU32 col) { DrawBar(g.dl, g.P(x0, y), g.P(x1, y + h), f, col, true, true, false); }

// ---- text helpers -------------------------------------------------------------------------------------------
std::string Short(const G& g, const std::string& s, float maxW, EmberFont f, float px) {
    if (g.Width(s.c_str(), f, px) <= maxW) return s;
    std::string t = s; while (t.size() > 3 && g.Width((t + "...").c_str(), f, px) > maxW) t.pop_back();
    return t + "...";
}
std::string Clock(double s) { int t = (int)std::ceil(std::max(0.0, s)); char b[24]; if (t >= 3600) std::snprintf(b, sizeof b, "%d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60); else std::snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60); return b; }
int RecipeLevel(const Recipe& r) { int l = 0; for (int c = 0; c < kCraftCount; ++c) if (r.skillMask & (1u << c)) l = std::max<int>(l, r.skill[c]); return l; }
uint64_t Mix(uint64_t h, uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); return h; }
} // namespace

// ============================================================================ Impl: everything that needs Panel privates
struct Panel::Impl {
    Panel& p; Controller& c; G& g; float W = 0, H = 0; PlayerState ps; int craft = 0;
    // Same G Draw scrolls. A copy kept yoff at 0, so the thumb moved and the cards stayed put.
    Impl(Panel& pp, G& gg) : p(pp), c(pp.c_), g(gg) {}

    const Inventory& Inv() { return p.inv_; }
    MakeInfo Make(const Recipe& r) const { return ComputeMake(r, p.inv_, c.env.item, c.cfg.opt.reserveSlots); }
    bool CanSend() const {
#if EMBER_CRAFT_ALLOW_SEND
        return c.cfg.opt.allowSend;
#else
        return false;
#endif
    }
    engine::Player Pl() const { engine::Player e; for (int i = 0; i < kCraftCount; ++i) { e.skill[i] = ps.skill[i]; e.rank[i] = ps.rank[i]; } e.tenths = c.cfg.tenths[craft]; return e; }

    // ---- run card (pinned) -------------------------------------------------------------------------------
    float RunCard(float y0) {
        const Crafter& k = c.crafter; if (k.phase() == Phase::Idle || !k.recipe()) return 0.f;
        const float x0 = kPad, x1 = W - kPad; const bool running = k.Running(), done = k.phase() == Phase::Done;
        const ImU32 accent = running ? kEmber : (done ? kVigor : kDanger);
        const float h = running ? 98.f : (done ? 118.f : 108.f);
        DrawGlass(g.dl, g.P(x0, y0), g.P(x1, y0 + h), g.S(8.f), false, true, 1.f, true);
        g.dl->AddRectFilled(g.P(x0, y0 + 8.f), g.P(x0 + 2.f, y0 + h - 8.f), accent);                        // status stripe (row_warn language)
        g.Icon(running ? Ico::Hammer : (done ? Ico::Check : Ico::Warn), x0 + 10.f, y0 + 8.f, 16.f, accent);
        const char* head = running ? "CRAFT ALL" : (done ? "CRAFT ALL  DONE" : "CRAFT ALL  STOPPED");
        g.Text(x0 + 32.f, y0 + 16.f, head, EmberFont::Header, 10.f, accent, "lm", true, 0.8f);
        g.Text(x0 + 32.f + g.Width(head, EmberFont::Header, 10.f) + 8.f, y0 + 16.f, Short(g, k.recipe()->name, 170.f, EmberFont::BodyBold, 12.f).c_str(), EmberFont::BodyBold, 12.f, kIvory, "lm", true);
        char b[48]; std::snprintf(b, sizeof b, "%d / %d", k.done(), k.total()); g.Num(x1 - 10.f, y0 + 16.f, b, 13.5f, kIvory, "rm", true);
        const float frac = k.total() > 0 ? std::min(1.f, (float)k.done() / k.total()) : 0.f;
        BarFrac(g, x0 + 12.f, y0 + 30.f, x1 - 12.f, 8.f, frac, accent);
        // tally chips
        const Tally& t = k.tally(); float cx = x0 + 12.f;
        const int hq = t.hq[0] + t.hq[1] + t.hq[2];
        struct Ch { char s[24]; ImU32 col; Ico ico; } chs[4] = {};
        std::snprintf(chs[0].s, 24, "NQ %d", t.nq);   chs[0].col = kMuted;  chs[0].ico = Ico::Check;
        std::snprintf(chs[1].s, 24, "HQ %d", hq);     chs[1].col = kAether; chs[1].ico = Ico::Star;
        std::snprintf(chs[2].s, 24, "Lost %d", t.lost); chs[2].col = t.lost ? kDanger : kDim; chs[2].ico = Ico::Close;
        std::snprintf(chs[3].s, 24, "+%d.%d skill", t.skillTenths / 10, t.skillTenths % 10); chs[3].col = t.skillTenths ? kVigor : kDim; chs[3].ico = Ico::Rank;
        for (const Ch& ch : chs) { const float w = g.Width(ch.s, EmberFont::Number, 10.5f) + 14.f + 18.f; Pill(g, cx, y0 + 44.f, w, 18.f, "", ch.col); g.Icon(ch.ico, cx + 5.f, y0 + 46.f, 14.f, ch.col); g.Text(cx + 22.f, y0 + 53.f, ch.s, EmberFont::Number, 10.5f, ch.col, "lm", true); cx += w + 5.f; }
        if (running) {
            char st[64]; k.StatusLine(st, sizeof st);
            const float pulse = 0.55f + 0.45f * (0.5f + 0.5f * std::sin(g.in.time * 6.2831853f / motion::pulse));
            g.dl->AddCircleFilled(g.P(x0 + 18.f, y0 + 80.f), g.S(3.f), WithAlpha(kEmberHot, pulse));
            g.Text(x0 + 28.f, y0 + 80.f, st, EmberFont::Body, 11.f, kIvory, "lm", true);
            const std::string eta = "ETA " + Clock(k.etaSeconds()); g.Num(x0 + 28.f + g.Width(st, EmberFont::Body, 11.f) + 12.f, y0 + 80.f, eta.c_str(), 10.5f, kMuted, "lm");
            if (Button(g, x1 - 12.f - 70.f, y0 + 68.f, 70.f, 24.f, "Stop", Btn::Danger, true, Ico::Stop, "Stops sending right away. A synth already in flight still finishes. /fpui craft stop")) c.crafter.Stop();
            if (Button(g, x1 - 12.f - 70.f - 4.f - 52.f, y0 + 68.f, 52.f, 24.f, k.stopAfterPending() ? "..." : "Last", Btn::Secondary, !k.stopAfterPending(), Ico::Count_, "Finish the synth in flight, then stop. /fpui craft stop after")) c.crafter.StopAfterCurrent();
        } else if (done) {
            char s1[96]; std::snprintf(s1, sizeof s1, "%d items in %s", t.items, Clock(t.seconds).c_str()); g.Text(x0 + 12.f, y0 + 80.f, s1, EmberFont::Body, 11.f, kIvory, "lm", true);
            if (Button(g, x1 - 12.f - 60.f, y0 + 72.f, 60.f, 24.f, "Close", Btn::Secondary, true)) c.crafter.Dismiss();
#if EMBER_CRAFT_ALLOW_SEND
            const Recipe* rr = k.recipe(); const MakeInfo m = Make(*rr);
            char again[40]; std::snprintf(again, sizeof again, "Again (%d)", m.n);
            if (Button(g, x1 - 12.f - 60.f - 4.f - 86.f, y0 + 72.f, 86.f, 24.f, again, Btn::Primary, m.n > 0 && CanSend(), Ico::Play)) { std::string w; c.crafter.Dismiss(); c.crafter.Start(*rr, 0, &w); }
#endif
            g.Text(x0 + 12.f, y0 + 108.f, Short(g, AbortText(k.abort()), x1 - x0 - 24.f, EmberFont::Body, 9.5f).c_str(), EmberFont::Body, 9.5f, kDim, "lm", false);
        } else {
            g.Text(x0 + 12.f, y0 + 78.f, AbortText(k.abort()), EmberFont::BodyBold, 11.5f, RGBA(0xFF, 0xC2, 0xB4), "lm", true);
            g.Text(x0 + 12.f, y0 + 92.f, Short(g, AbortHint(k.abort()), x1 - x0 - 150.f, EmberFont::Body, 9.5f).c_str(), EmberFont::Body, 9.5f, kMuted, "lm", false);
            if (Button(g, x1 - 12.f - 60.f, y0 + 76.f, 60.f, 24.f, "Close", Btn::Secondary, true)) c.crafter.Dismiss();
#if EMBER_CRAFT_ALLOW_SEND
            if (Button(g, x1 - 12.f - 60.f - 4.f - 70.f, y0 + 76.f, 70.f, 24.f, "Resume", Btn::Primary, Recoverable(k.abort()) && CanSend(), Ico::Play)) { std::string w; c.crafter.Resume(&w); }
#endif
        }
        return h + 6.f;
    }

    // ---- craft / fishing / settings tab strip ----------------------------------------------------------------------
    void Tabs(float y0) {
        const float x0 = kPad, x1 = W - kPad, w = (x1 - x0) / 10.f;
        g.dl->AddRectFilled(g.P(x0, y0), g.P(x1, y0 + 30.f), kTrack, g.S(8.f));
        for (int i = 0; i < 10; ++i) {
            const float x = x0 + w * i; const bool sel = p.tab == i, hov = g.Hover(x, y0, x + w, y0 + 30.f);
            const ImVec2 a = g.P(x + 1.f, y0 + 1.f), b = g.P(x + w - 1.f, y0 + 29.f);
            if (sel) { DrawGlow(g.dl, a, b, g.S(6.f), kEmberHot, 0.25f); g.dl->AddRectFilled(a, b, WithAlpha(kEmber, 0.20f), g.S(6.f)); DrawBrassRim(g.dl, a, b, g.S(6.f), 1.f, 0.9f); }
            else if (hov) g.dl->AddRectFilled(a, b, WithAlpha(kIvory, 0.07f), g.S(6.f));
            const Ico ico = i < 8 ? (Ico)i : (i == 8 ? Ico::Fish : Ico::Gear);
            g.Icon(ico, x + (w - 16.f) * 0.5f, y0 + 7.f, 16.f, sel ? kEmberHot : (hov ? kIvory : WithAlpha(kIvory, 0.72f)));
            g.Tip(x, y0, x + w, y0 + 30.f, kTabName[i]);
            if (g.Click(x, y0, x + w, y0 + 30.f)) { p.tab = i; c.cfg.lastTab = i; p.scroll_ = 0; p.rowScroll_ = 0; p.rowLive_ = false; p.detail_ = false; p.shown_ = 8; }
        }
    }

    // ---- stats + target -----------------------------------------------------------------------------------------
    float Stats(float y0) {
        const int sk = ps.skill[craft], rk = ps.rank[craft]; const int cap = (rk + 1) * 10;
        char skb[24]; const int tn = c.cfg.tenths[craft]; if (tn >= 0) std::snprintf(skb, sizeof skb, "%d.%d", sk, tn); else std::snprintf(skb, sizeof skb, "%d.x", sk);
        char cb[16]; std::snprintf(cb, sizeof cb, "%d", cap);
        const bool capped = ps.capped[craft]; const bool testNear = sk >= cap - 2 && rk < 10;
        const char* st = capped ? "Capped: take the test" : (testNear ? "Rank test ready" : "Leveling");
        const ImU32 sc = capped ? kDanger : (testNear ? kEmberHot : kVigor);
        const float x0 = kPad, w = (W - 2 * kPad - 3 * 5.f) / 4.f;
        Tile(g, x0, y0, w, 38.f, "SKILL", skb, kAether);
        Tile(g, x0 + (w + 5.f), y0, w, 38.f, "RANK", kRankName[std::min(10, rk)], kIvory);
        Tile(g, x0 + (w + 5.f) * 2, y0, w, 38.f, "CAP", cb, kIvory);
        Tile(g, x0 + (w + 5.f) * 3, y0, w, 38.f, "STATUS", st, sc);
        if (g.Click(x0, y0, x0 + w, y0 + 38.f)) { c.cfg.tenths[craft] = (tn + 1) % 10; p.planRev_++; }         // click SKILL: cycle the decimal (his `tenths`)
        g.Tip(x0, y0, x0 + w, y0 + 38.f, "Click to set the decimal you see in the craft menu.\nThe client does not send it.");
        // target level slider
        const float ty = y0 + 46.f, sx0 = x0 + 62.f, sx1 = W - kPad - 48.f;
        g.Text(x0 + 2.f, ty + 8.f, "TARGET", EmberFont::BodyBold, 9.f, kDim, "lm", false, 0.6f);
        int& tl = c.cfg.targetLevel[craft]; if (tl <= 0) tl = std::min(100, ((sk / 10) + 1) * 10);
        const ImVec2 ta = g.P(sx0, ty + 5.f), tb = g.P(sx1, ty + 11.f);
        g.dl->AddRectFilled(ta, tb, kTrack, g.S(3.f));
        const float f = tl / 100.f; g.dl->AddRectFilled(ta, ImVec2(ta.x + (tb.x - ta.x) * f, tb.y), kEmber, g.S(3.f));
        const float kx = sx0 + (sx1 - sx0) * f; g.dl->AddCircleFilled(g.P(kx, ty + 8.f), g.S(7.f), kAlloy[3]); g.dl->AddCircleFilled(g.P(kx, ty + 8.f), g.S(4.f), kAlloy[1]);
        if (g.in.clicked && g.Hover(sx0 - 6.f, ty, sx1 + 6.f, ty + 16.f)) p.drag_ = 1;
        if (!g.in.down) p.drag_ = 0;
        if (p.drag_) { const float t = std::max(0.f, std::min(1.f, ((g.in.mouse.x - g.o.x) / g.sc - sx0) / (sx1 - sx0))); const int nv = std::max(1, (int)std::lround(t * 100.f)); if (nv != tl) { tl = nv; p.planRev_++; } }
        char tb2[16]; std::snprintf(tb2, sizeof tb2, "%d", tl); g.Num(W - kPad - 2.f, ty + 8.f, tb2, 13.f, kIvory, "rm", true);
        return 38.f + 8.f + 22.f;
    }

    // ---- recipe row + list --------------------------------------------------------------------------------------
    // 32 px row: slot icon, name, ingredient summary, right: Can make pill / level tag. Returns clicked.
    bool RecipeRow(const Recipe& r, float x0, float x1, float y0, bool sel) {
        const bool hov = g.Hover(x0, y0, x1, y0 + 32.f); const MakeInfo m = Make(r); const int lvl = RecipeLevel(r), d = lvl - ps.skill[r.home];
        const ImVec2 a = g.P(x0, y0), b = g.P(x1, y0 + 32.f);
        { const int rk = m.n > 0 ? 1 : (m.byIngredients > 0 ? 2 : 3);             // lead (green bar) = can make now, warn = have some, dim = none
          const Tex& rt = (hov || sel) ? GetTex().row[4] : GetTex().row[rk == 1 ? 1 : (rk == 2 ? 2 : 3)];
          if (rt.id) { DrawNineSlice(g.dl, rt.id, a, b, rt.w, rt.h, rt.slice); if (hov || sel) { const Tex& st = GetTex().row[rk == 1 ? 1 : (rk == 2 ? 2 : 3)]; if (st.id && sel) DrawNineSlice(g.dl, st.id, a, b, st.w, st.h, st.slice, WithAlpha(IM_COL32_WHITE, 0.85f)); } }
          else { if (sel) { g.dl->AddRectFilled(a, b, WithAlpha(kEmber, 0.14f), g.S(6.f)); g.dl->AddRectFilled(g.P(x0, y0 + 5.f), g.P(x0 + 2.f, y0 + 27.f), kEmber); } else if (hov) g.dl->AddRectFilled(a, b, WithAlpha(kIvory, 0.06f), g.S(6.f)); } }
        DrawSlot(g.dl, g.P(x0 + 6.f, y0 + 4.f), g.P(x0 + 30.f, y0 + 28.f), true, hov);
        ItemIcon(g, r.result, x0 + 6.f, y0 + 4.f, 24.f, (Ico)std::min<int>(r.home, 7));
        g.Text(x0 + 38.f, y0 + 10.f, Short(g, r.name, x1 - x0 - 38.f - 92.f, EmberFont::BodyBold, 12.f).c_str(), EmberFont::BodyBold, 12.f, d > 15 ? RGBA(0xF2, 0x90, 0x7C) : kIvory, "lm", true);   // coral = the server cancels it (15+ above your skill)
        std::string sub = "Lv " + std::to_string(lvl) + "  " + ItemName(r.ing[0].id); if (r.ing[0].n > 1) sub += " x" + std::to_string(r.ing[0].n); if (r.nIng > 1) sub += " +" + std::to_string(r.nIng - 1);
        if (r.keyItem) g.Icon(Ico::Lock, x1 - 8.f - 14.f, y0 + 17.f, 12.f, kEmberHot);
        g.Text(x0 + 38.f, y0 + 23.f, Short(g, sub, x1 - x0 - 38.f - 92.f, EmberFont::Body, 10.f).c_str(), EmberFont::Body, 10.f, kMuted, "lm", false);
        char pb[24];
        if (m.byIngredients > 0) { std::snprintf(pb, sizeof pb, "x%d", m.n > 0 ? m.n : m.byIngredients); const float pw = PillW(g, pb, EmberFont::NumberBold, 11.5f); Pill(g, x1 - 8.f - pw, y0 + 6.f, pw, 18.f, pb, m.n > 0 ? kVigor : kDanger, true, EmberFont::NumberBold, 11.5f); }
        else g.Text(x1 - 12.f, y0 + 15.f, "none", EmberFont::Body, 10.f, kDim, "rm", false);
        return g.Click(x0, y0, x1, y0 + 32.f);
    }

    void RefreshList() {
        const std::string q = p.query_;
        uint64_t key = Mix(Mix(Mix(Mix(craft, p.fCan_), p.fGain_), p.sort_), std::hash<std::string>()(q));
        key = Mix(key, ps.skill[craft]); key = Mix(key, c.cfg.plan.allowKeyItems ? 1u : 0u); key = Mix(key, c.cfg.plan.modern ? 1u : 0u);
        key = Mix(key, (uint64_t)(p.invAt_ * 2));
        // An empty cache must not stick. Cooking has hundreds of recipes; a zero key used to skip the fill.
        const bool narrowed = !q.empty() || p.fCan_ || p.fGain_;
        if (key == p.listKey_ && (!p.list_.empty() || narrowed)) return;
        p.listKey_ = key; p.rowScroll_ = 0;
        p.list_.clear();
        std::vector<const Recipe*> base;
        if (!q.empty()) base = FindRecipes(q, craft, &p.inv_, 400);
        else for (const Recipe* r : engine::ByCraft(craft)) base.push_back(r);
        for (const Recipe* r : base) {
            if (r->keyItem && !c.cfg.plan.allowKeyItems) continue;                     // same switch as the planner (Settings > Plan)
            if (p.fCan_ && Make(*r).n <= 0) continue;
            if (p.fGain_ && engine::ExpectedGain(RecipeLevel(*r) - ps.skill[craft], ps.skill[craft], c.cfg.plan.modern) <= 0) continue;
            p.list_.push_back(r);
        }
        if (q.empty() || p.sort_ != 0) {
            std::stable_sort(p.list_.begin(), p.list_.end(), [&](const Recipe* a, const Recipe* b) {
                if (p.sort_ == 1) return std::strcmp(a->name, b->name) < 0;
                if (p.sort_ == 2) { const int ma = Make(*a).byIngredients, mb = Make(*b).byIngredients; if (ma != mb) return ma > mb; }
                return RecipeLevel(*a) < RecipeLevel(*b); });
        }
    }

    // ---- recipe detail with "Can make N" and Craft 1 / Craft All -----------------------------------------------------
    float Detail(const Recipe& r, float x0, float x1, float y) {
        const float y00 = y; const MakeInfo m = Make(r); const int lvl = RecipeLevel(r), d = lvl - ps.skill[r.home];
        // result row
        DrawSlot(g.dl, g.P(x0 + 8.f, y), g.P(x0 + 44.f, y + 36.f), true, false);
        ItemIcon(g, r.result, x0 + 10.f, y + 2.f, 32.f, (Ico)std::min<int>(r.home, 7));
        g.Text(x0 + 54.f, y + 11.f, Short(g, std::string(ItemName(r.result)) + (r.qty > 1 ? " x" + std::to_string(r.qty) : ""), x1 - x0 - 54.f - 100.f, EmberFont::BodyBold, 12.5f).c_str(), EmberFont::BodyBold, 12.5f, kIvory, "lm", true);
        const double sr = engine::SuccessRate(d); char sb[64]; std::snprintf(sb, sizeof sb, "Lv %d  success ~%d%%", lvl, (int)std::lround(sr * 100.0));
        g.Text(x0 + 54.f, y + 26.f, sb, EmberFont::Body, 10.f, d > 15 ? kDanger : kMuted, "lm", false);
        char fb[40]; std::snprintf(fb, sizeof fb, "%d free", m.freeSlots); const float fw = PillW(g, fb) + 16.f;
        Pill(g, x1 - 8.f - fw, y + 4.f, fw, 18.f, "", m.bySpace > 0 ? kMuted : kDanger, false); g.Icon(Ico::Bag, x1 - 8.f - fw + 5.f, y + 6.f, 14.f, m.bySpace > 0 ? kMuted : kDanger); g.Text(x1 - 8.f - 7.f, y + 13.f, fb, EmberFont::Number, 10.5f, m.bySpace > 0 ? kMuted : kDanger, "rm", true);
        y += 44.f;
        // ingredient rows: crystal first
        for (const Need& n : m.needs) {
            const bool lim = n.canMake == m.byIngredients && m.byIngredients <= m.bySpace; const bool ok = n.have >= n.per;
            if (lim && m.n >= 0) g.dl->AddRectFilled(g.P(x0 + 4.f, y), g.P(x1 - 4.f, y + 26.f), WithAlpha(ok ? kEmber : kDanger, 0.10f), g.S(5.f));
            DrawSlot(g.dl, g.P(x0 + 8.f, y + 3.f), g.P(x0 + 28.f, y + 23.f), true, false);
            ItemIcon(g, n.id, x0 + 10.f, y + 5.f, 16.f, n.crystal ? Ico::Star : Ico::Bag);
            g.Text(x0 + 36.f, y + 13.f, Short(g, ItemName(n.id), 200.f, EmberFont::Body, 11.5f).c_str(), EmberFont::Body, 11.5f, n.crystal ? kAether : kIvory, "lm", true);
            char hb[40]; std::snprintf(hb, sizeof hb, "%d", n.have); char nb[16]; std::snprintf(nb, sizeof nb, "/ %d", n.per);
            g.Num(x1 - 72.f, y + 13.f, hb, 12.f, ok ? kVigor : kDanger, "rm", true); g.Num(x1 - 66.f, y + 13.f, nb, 10.5f, kMuted, "lm");
            char cb[16]; std::snprintf(cb, sizeof cb, "%d", n.canMake); g.Num(x1 - 10.f, y + 13.f, cb, 11.5f, lim ? kEmberHot : kDim, "rm", lim);
            y += 28.f;
        }
        g.Text(x1 - 10.f, y + 1.f, "synths", EmberFont::Body, 9.f, kDim, "rm", false);
        if (r.keyItem) { g.Icon(Ico::Lock, x0 + 10.f, y - 2.f, 14.f, kEmberHot); g.Text(x0 + 28.f, y + 5.f, "Needs a Key Item (not checked here)", EmberFont::Body, 10.f, kEmberHot, "lm", false); }
        y += 12.f;
        // hero tile
        const float hx1 = x1 - 8.f; DrawGlass(g.dl, g.P(x0 + 8.f, y), g.P(hx1, y + 50.f), g.S(6.f), false, false, 1.f, false);
        g.Text(x0 + 20.f, y + 13.f, "CAN MAKE", EmberFont::BodyBold, 9.f, kDim, "lm", false, 0.6f);
        char mb[16]; std::snprintf(mb, sizeof mb, "%d", m.n); g.Num(x0 + 20.f, y + 35.f, mb, 24.f, m.n > 0 ? kVigor : kDanger, "lm", true);
        std::string why;
        if (m.n <= 0) why = std::string("Missing ") + (m.limit == Limit::Space ? "inventory space" : ItemName(m.limitItem));
        else if (m.limit == Limit::Space) why = "Limited by inventory space";
        else if (m.limit == Limit::Rare) why = "Rare result: one at a time";
        else { for (const Need& n : m.needs) if (n.id == m.limitItem) { why = "Limited by " + ItemName(n.id) + " (" + std::to_string(n.have) + " / " + std::to_string(n.per) + ")"; break; } }
        g.Text(x0 + 84.f, y + 20.f, Short(g, why, hx1 - x0 - 96.f, EmberFont::BodyBold, 11.f).c_str(), EmberFont::BodyBold, 11.f, kIvory, "lm", true);
        const double per = c.cfg.opt.cooldown + (c.cfg.opt.jitterMin + c.cfg.opt.jitterMax) / 2.0;
        char eb[80]; if (m.n > 0) std::snprintf(eb, sizeof eb, "~%d s per synth  ETA %s", (int)std::lround(per), Clock(m.n * per).c_str()); else std::snprintf(eb, sizeof eb, "~%d s per synth", (int)std::lround(per)); g.Text(x0 + 84.f, y + 36.f, eb, EmberFont::Body, 10.f, kMuted, "lm", false);
        y += 58.f;
#if EMBER_CRAFT_ALLOW_SEND
        // controls
        p.count_ = std::max(1, std::min(std::max(1, m.n), p.count_));
        char cb2[16]; std::snprintf(cb2, sizeof cb2, "%d", p.count_);
        const int st = Stepper(g, x0 + 8.f, y, 92.f, cb2, m.n > 1); if (st) { p.count_ = std::max(1, std::min(m.n, p.count_ + st * (g.in.down ? 1 : 1))); }
        if (g.Click(x0 + 8.f + 24.f, y, x0 + 8.f + 68.f, y + 22.f)) p.count_ = m.n;
        g.Tip(x0 + 32.f, y, x0 + 76.f, y + 22.f, "Click the number for the maximum");
        const bool can = CanSend() && m.n > 0 && !c.crafter.Running();
        const char* tip1 = CanSend() ? "Craft 1. /fpui craft one" : "Craft All is off. Turn it on in Settings > Craft All";
        const char* tipAll = CanSend() ? "Crafts the amount shown, waits out the 15 s timer, stops on zone / combat / low stock. /fpui craft all" : tip1;
        if (Button(g, x0 + 106.f, y - 2.f, 64.f, 26.f, "Craft 1", Btn::Secondary, can, Ico::Hammer, tip1)) { std::string w; c.selected = &r; c.crafter.Craft1(r, &w); }
        char ab[40]; const bool armed = g.in.time - p.armedAt_ < 3.0; std::snprintf(ab, sizeof ab, armed ? "Click again (%d)" : "Craft All (%d)", p.count_ == m.n ? m.n : p.count_);
        if (Button(g, x0 + 176.f, y - 2.f, x1 - x0 - 176.f - 8.f, 26.f, ab, Btn::Primary, can, Ico::Play, tipAll)) {
            if (c.cfg.opt.confirmAll && !armed) p.armedAt_ = g.in.time; else { std::string w; p.armedAt_ = -10; c.selected = &r; c.crafter.Start(r, p.count_ >= m.n ? 0 : p.count_, &w); }
        }
        y += 32.f;
        if (!CanSend()) {
            g.Icon(Ico::Lock, x0 + 10.f, y + 1.f, 14.f, kEmberHot);
            g.Text(x0 + 28.f, y + 8.f, "Craft All is off. Guide and Can make still work.", EmberFont::Body, 10.f, kEmberHot, "lm", false);
            if (g.Click(x0 + 8.f, y, x1 - 8.f, y + 16.f)) { p.tab = 9; }
            y += 20.f;
        }
#endif
        if (m.n <= 0 && m.byIngredients == 0) {                                              // where to get the missing item
            const uint16_t want = m.limitItem; const auto& offs = engine::OffersFor(want);
            if (!offs.empty()) { const data::Offer& o = *offs[0]; std::string s = std::string(o.npc) + ", " + o.zone; char gb[24]; Fmt(gb, sizeof gb, engine::fame::BuyPrice(c.cfg.plan.fame, o));
                g.Text(x0 + 10.f, y + 8.f, Short(g, "Buy " + ItemName(want) + ": " + s + "  " + gb + "g", x1 - x0 - 20.f, EmberFont::Body, 10.f).c_str(), EmberFont::Body, 10.f, kMuted, "lm", false); y += 18.f; }
        }
        (void)y00; return y + 6.f;
    }

    // ---- RECIPES card ---------------------------------------------------------------------------------------------------
    float RecipesCard(float y0) {
        const float x0 = kPad, x1 = W - kPad; Card cd; CardBegin(g, cd, y0);
        const Recipe* sel = c.selected && c.selected->home == craft ? c.selected : nullptr;
        int catalog = 0;
        for (const Recipe* r : engine::ByCraft(craft))
            if (!r->keyItem || c.cfg.plan.allowKeyItems) ++catalog;
        RefreshList();
        char rb[48];
        const bool narrowed = p.query_[0] != '\0' || p.fCan_ || p.fGain_;
        if (narrowed) std::snprintf(rb, sizeof rb, "%d of %d", (int)p.list_.size(), catalog);
        else std::snprintf(rb, sizeof rb, "%d recipes", catalog);
        if (CardHeader(g, x0, x1, y0, p.detail_ && sel ? "RECIPE" : "RECIPES", p.detail_ && sel ? "" : rb, p.open_[2], kMuted, Ico::Book)) p.open_[2] = !p.open_[2];
        float y = y0 + 24.f;
        p.rowLive_ = false;
        if (p.open_[2]) {
            if (p.detail_ && sel) {
                if (Button(g, x1 - 8.f - 62.f, y0 + 1.f, 62.f, 22.f, "Back", Btn::Ghost, true, Ico::ChevL)) { p.detail_ = false; p.scroll_ = 0; }
                y = Detail(*sel, x0, x1, y + 4.f);
            } else {
                // search + chips
                const ImVec2 sa = g.P(x0 + 8.f, y + 4.f), sb = g.P(x1 - 8.f, y + 28.f);
                if (GetTex().input.id) DrawNineSlice(g.dl, GetTex().input.id, sa, sb, GetTex().input.w, GetTex().input.h, GetTex().input.slice);
                g.Icon(Ico::Search, x0 + 14.f, y + 10.f, 14.f, kMuted);
                if (g.in.textInput) { const ImVec2 ia = g.P(x0 + 32.f, y + 6.f), ib = g.P(x1 - 30.f, y + 26.f); auto fn = g.in.textInput; char* buf = p.query_; const size_t n = sizeof p.query_; g.dl->Later([fn, ia, ib, buf, n] { fn(ia, ib, buf, n, "Search recipes"); }); }
                else g.Text(x0 + 34.f, y + 16.f, p.query_[0] ? p.query_ : "Search recipes", EmberFont::Body, 11.f, p.query_[0] ? kIvory : kDim, "lm", false);
                if (p.query_[0] && g.Click(x1 - 28.f, y + 6.f, x1 - 10.f, y + 26.f)) p.query_[0] = 0;
                if (p.query_[0]) g.Icon(Ico::Close, x1 - 26.f, y + 9.f, 14.f, kMuted);
                y += 34.f; float cx = x0 + 8.f;
                if (Chip(g, cx, y, "Can make", p.fCan_, Ico::Bag)) p.fCan_ = !p.fCan_; cx += ChipW(g, "Can make", true) + 5.f;
                if (Chip(g, cx, y, "Skill-ups", p.fGain_, Ico::Rank)) p.fGain_ = !p.fGain_; cx += ChipW(g, "Skill-ups", true) + 5.f;
                const char* sn[3] = { "Level", "A-Z", "Most" }; char sl[24]; std::snprintf(sl, sizeof sl, "Sort: %s", sn[p.sort_]);
                const float sw = ChipW(g, sl, false); if (Chip(g, x1 - 8.f - sw, y, sl, false)) p.sort_ = (p.sort_ + 1) % 3;
                y += 28.f;
                if (p.list_.empty()) {
                    const char* msg = p.query_[0] ? "No recipe matches." : (p.fCan_ ? "None you can make right now." : "Nothing here gives skill.");
                    g.Text((x0 + x1) * 0.5f, y + 20.f, msg, EmberFont::Body, 11.f, kDim, "mm", false); y += 40.f;
                }
                const float rowH = 34.f;
                const int n = (int)p.list_.size();
                const int visRows = std::min(n, 8);
                const float yList = y;
                const float listH = visRows * rowH;
                p.rowMax_ = std::max(0.f, n * rowH - listH);
                p.rowScroll_ = std::max(0.f, std::min(p.rowScroll_, p.rowMax_));
                p.rowLive_ = false;
                if (visRows > 0 && p.rowMax_ > 0.f) {
                    p.rowA_ = g.P(x0, yList); p.rowB_ = g.P(x1, yList + listH); p.rowLive_ = true;
                }
                const float v0 = g.visY0, v1 = g.visY1;
                const ImVec2 la = g.P(x0, yList), lb = g.P(x1, yList + listH);
                g.visY0 = std::max(v0, la.y); g.visY1 = std::min(v1, lb.y);
                g.dl->PushClipRect(la, lb, true);
                int i0 = 0, i1 = 0;
                RowSpan(p.rowScroll_, listH, 0.f, rowH, n, &i0, &i1);
                for (int i = i0; i < i1; ++i) {
                    const Recipe* r = p.list_[i];
                    const float ry = yList + i * rowH - p.rowScroll_;
#pragma warning(suppress : 6011) // /analyze: list_ holds only recipes RefreshList already read through
                    if (RecipeRow(*r, x0 + 4.f, x1 - 4.f, ry, sel == r)) { c.selected = r; p.detail_ = true; p.count_ = 1; p.scroll_ = 0; p.rowLive_ = false; }
                }
                g.dl->PopClipRect();
                g.visY0 = v0; g.visY1 = v1;
                y = yList + listH + 4.f;
            }
        }
        CardEnd(g, cd, x0, x1, y + 2.f); return (y + 2.f) - y0 + 6.f;
    }

    // ---- CHEAPEST PATH card (his core feature) -------------------------------------------------------------------
    void RebuildPlan() {
        const engine::Config& pc = c.cfg.plan;
        uint64_t k = Mix(Mix(Mix(Mix(craft, c.cfg.targetLevel[craft]), ps.skill[craft]), c.cfg.tenths[craft] + 2), p.planRev_); k = Mix(k, ps.rank[craft]);
        k = Mix(k, (pc.useRegional ? 1ull : 0ull) | (pc.sellResults ? 2ull : 0ull) | (pc.allowKeyItems ? 4ull : 0ull) | (pc.modern ? 8ull : 0ull) | (static_cast<uint64_t>(pc.priceMode) << 4));
        k = Mix(k, pc.fame.sandoria | pc.fame.bastok << 4 | pc.fame.windurst << 8 | pc.fame.norg << 12);
        for (int i = 0; i < kCraftCount; ++i) k = Mix(k, (uint64_t)pc.crystalPrice[i]);
        if (k == p.planKey_) return; p.planKey_ = k;
        p.plan_ = engine::MakePlan(c.cfg.plan, Pl(), craft, c.cfg.targetLevel[craft]);
    }
    float PathCard(float y0) {
        const float x0 = kPad, x1 = W - kPad; Card cd; CardBegin(g, cd, y0); RebuildPlan();
        char hb[96], tg[24]; Fmt(tg, sizeof tg, (int)std::lround(p.plan_.total));
        std::snprintf(hb, sizeof hb, "%d to %d   ~%sg", ps.skill[craft], c.cfg.targetLevel[craft], tg);
        if (CardHeader(g, x0, x1, y0, "CHEAPEST PATH", hb, p.open_[1], Gold(), Ico::Path)) p.open_[1] = !p.open_[1];
        float y = y0 + 24.f;
        if (p.open_[1]) {
            if (p.plan_.segments.empty()) { g.Text((x0 + x1) * 0.5f, y + 22.f, "Nothing to plan: raise the target level.", EmberFont::Body, 11.f, kDim, "mm", false); y += 44.f; }
            for (size_t i = 0; i < p.plan_.segments.size(); ++i) {
                const engine::Segment& s = p.plan_.segments[i]; const bool op = std::find(p.openSeg_.begin(), p.openSeg_.end(), (int)i) != p.openSeg_.end();
                const Recipe* r = s.option.recipe; const bool hov = g.Hover(x0, y, x1, y + 30.f);
                if (hov) g.dl->AddRectFilled(g.P(x0 + 3.f, y), g.P(x1 - 3.f, y + 30.f), WithAlpha(kIvory, 0.05f), g.S(6.f));
                g.Icon(op ? Ico::ChevD : Ico::ChevR, x0 + 8.f, y + 10.f, 10.f, hov ? kEmberHot : kMuted);
                char rg[24]; std::snprintf(rg, sizeof rg, "%d-%d", s.from, s.to); Pill(g, x0 + 22.f, y + 6.f, 46.f, 18.f, rg, kAlloy[3], false, EmberFont::NumberBold, 10.5f);
                if (s.gap || !r) { g.Text(x0 + 76.f, y + 15.f, "no recipe on file for this stretch", EmberFont::Body, 11.f, kDanger, "lm", false); y += 32.f; continue; }
                std::string nm = std::string(r->name) + "  (Lv " + std::to_string(s.option.level) + ")";
                g.Text(x0 + 76.f, y + 15.f, Short(g, nm, 150.f, EmberFont::BodyBold, 11.5f).c_str(), EmberFont::BodyBold, 11.5f, kIvory, "lm", true);
                char sy[40], co[32]; Fmt(co, sizeof co, (int)std::lround(s.cost)); std::snprintf(sy, sizeof sy, "~%d", (int)std::lround(s.synths));
                std::string cs = std::string(co) + "g"; g.Num(x1 - 10.f, y + 15.f, cs.c_str(), 11.5f, s.cost < 0 ? kVigor : Gold(), "rm", true);
                g.Num(x1 - 10.f - g.Width(cs.c_str(), EmberFont::Number, 11.5f) - 14.f, y + 15.f, (std::string(sy) + " synths").c_str(), 10.5f, kMuted, "rm");
                const MakeInfo m = Make(*r);
                if (m.n > 0) { char mb[16]; std::snprintf(mb, sizeof mb, "x%d", m.n); const float pw = PillW(g, mb); Pill(g, x0 + 76.f + 150.f + 6.f, y + 6.f, pw, 18.f, mb, kVigor); }
                if (g.Click(x0, y, x1, y + 30.f)) { auto it = std::find(p.openSeg_.begin(), p.openSeg_.end(), (int)i); if (it != p.openSeg_.end()) p.openSeg_.erase(it); else p.openSeg_.push_back((int)i); }
                y += 32.f;
                if (op) {
                    char d1[160]; std::snprintf(d1, sizeof d1, "success ~%d%%   ~%dg per synth   result: %s x%d%s", (int)std::lround(s.option.success * 100.0), (int)std::lround(s.option.attemptCost), ItemName(r->result).c_str(), r->qty, "");
                    g.Text(x0 + 24.f, y + 6.f, Short(g, d1, x1 - x0 - 34.f, EmberFont::Body, 10.f).c_str(), EmberFont::Body, 10.f, kMuted, "lm", false); y += 16.f;
                    for (const engine::ShopLine& l : engine::Shopping(s)) {
                        g.Text(x0 + 24.f, y + 9.f, Short(g, ItemName(l.id), 128.f, EmberFont::Body, 10.5f).c_str(), EmberFont::Body, 10.5f, kIvory, "lm", false);
                        const int have = Inv().Have(l.id); char q[24]; std::snprintf(q, sizeof q, "%d", l.qty);
                        g.Num(x0 + 190.f, y + 9.f, q, 10.5f, have >= l.qty ? kVigor : kIvory, "rm"); if (have > 0) { char hv[24]; std::snprintf(hv, sizeof hv, "have %d", have); g.Text(x0 + 196.f, y + 9.f, hv, EmberFont::Body, 9.f, kVigor, "lm", false); }
                        char eb[24]; Fmt(eb, sizeof eb, (int)std::lround(l.each)); std::string e = l.priced ? std::string(eb) + "g" : "?";
                        g.Num(x1 - 10.f, y + 9.f, e.c_str(), 10.5f, Gold(), "rm");
                        const std::string where = engine::DescribeSource(l.src, true);
                        g.Text(x0 + 252.f, y + 9.f, Short(g, where, x1 - x0 - 252.f - 52.f, EmberFont::Body, 9.5f).c_str(), EmberFont::Body, 9.5f, kDim, "lm", false);
                        g.Tip(x0 + 24.f, y, x1, y + 18.f, where);
                        y += 18.f;
                    }
                    if (Button(g, x0 + 24.f, y + 2.f, 90.f, 24.f, "Open recipe", Btn::Secondary, true, Ico::Book)) { c.selected = r; p.detail_ = true; p.open_[2] = true; p.tab = craft; p.count_ = 1; }
#if EMBER_CRAFT_ALLOW_SEND
                    const bool can = CanSend() && m.n > 0 && !c.crafter.Running();
                    char cab[40]; std::snprintf(cab, sizeof cab, "Craft All (%d)", m.n);
                    const char* craftTip = CanSend() ? "/fpui craft all" : "Craft All is off (Settings)";
                    if (Button(g, x0 + 120.f, y + 2.f, 130.f, 24.f, cab, Btn::Primary, can, Ico::Play, craftTip)) { std::string w; c.selected = r; c.crafter.Start(*r, 0, &w); }
#endif
                    y += 34.f;
                }
            }
            y += 4.f;
        }
        CardEnd(g, cd, x0, x1, y + 2.f); return (y + 2.f) - y0 + 6.f;
    }

    // ---- RANK TESTS ------------------------------------------------------------------------------------------------------------------
    float RanksCard(float y0) {
        const float x0 = kPad, x1 = W - kPad; Card cd; CardBegin(g, cd, y0); char rb[32]; std::snprintf(rb, sizeof rb, "rank %d of 10", ps.rank[craft]);
        if (CardHeader(g, x0, x1, y0, "RANK TESTS", rb, p.open_[0], kMuted, Ico::Rank)) p.open_[0] = !p.open_[0];
        float y = y0 + 24.f;
        if (p.open_[0]) {
            for (int i = 0; i < 10; ++i) {
                const data::RankTest& t = data::kRanks[craft][i]; const bool passed = ps.rank[craft] >= t.rank; bool& done = c.cfg.ranksDone[craft][i];
                const bool box = g.Hover(x0 + 6.f, y, x0 + 26.f, y + 26.f); const bool on = passed || done;
                { const Tex& ct = on ? GetTex().checkOn : GetTex().checkOff; const ImVec2 a = g.P(x0 + 8.f, y + 4.f), b = g.P(x0 + 26.f, y + 22.f);
                  if (ct.id) g.dl->AddImage(ct.id, a, b);
                  else { g.dl->AddRectFilled(a, b, on ? WithAlpha(kVigor, 0.20f) : kTrack, g.S(3.f)); g.dl->AddRect(a, b, on ? kVigor : WithAlpha(kAlloy[1], 0.9f), g.S(3.f)); if (on) g.Icon(Ico::Check, x0 + 10.f, y + 6.f, 14.f, kVigor); } }
                if (box && g.in.clicked && !passed) done = !done;
                char nm[64]; std::snprintf(nm, sizeof nm, "%s", t.name); g.Text(x0 + 32.f, y + 13.f, nm, EmberFont::Body, 11.5f, passed ? kDim : kIvory, "lm", false);
                char cp[24]; std::snprintf(cp, sizeof cp, "cap %d", (t.rank + 1) * 10); g.Num(x0 + 120.f, y + 13.f, cp, 10.5f, kMuted, "lm");
                const Recipe* tr = engine::TurnInRecipe(craft, t.item);
                g.Text(x0 + 170.f, y + 13.f, Short(g, ItemName(t.item), x1 - x0 - 170.f - (tr ? 64.f : 8.f), EmberFont::Body, 10.5f).c_str(), EmberFont::Body, 10.5f, kMuted, "lm", false);
                if (tr) { const MakeInfo m = Make(*tr); if (Button(g, x1 - 60.f, y + 3.f, 54.f, 20.f, m.n > 0 ? ("x" + std::to_string(m.n)).c_str() : "Open", m.n > 0 ? Btn::Primary : Btn::Ghost, true)) { c.selected = tr; p.detail_ = true; p.open_[2] = true; p.count_ = 1; } }
                y += 26.f;
            }
            y += 4.f;
        }
        CardEnd(g, cd, x0, x1, y + 2.f); return (y + 2.f) - y0 + 6.f;
    }

    // ---- ALTERNATIVES AT A LEVEL --------------------------------------------------------------------------------------------------
    float AltCard(float y0) {
        const float x0 = kPad, x1 = W - kPad; Card cd; CardBegin(g, cd, y0);
        if (CardHeader(g, x0, x1, y0, "ALTERNATIVES AT A LEVEL", "", p.open_[3], kMuted, Ico::Skip)) p.open_[3] = !p.open_[3];
        float y = y0 + 24.f;
        if (p.open_[3]) {
            if (p.altLevel_ < 0) p.altLevel_ = ps.skill[craft];
            char lb[16]; std::snprintf(lb, sizeof lb, "%d", p.altLevel_); g.Text(x0 + 12.f, y + 17.f, "At level", EmberFont::Body, 11.f, kMuted, "lm", false);
            const int st = Stepper(g, x0 + 66.f, y + 6.f, 92.f, lb); if (st) p.altLevel_ = std::max(0, std::min(110, p.altLevel_ + st));
            y += 34.f;
            engine::Opts base = engine::MakeBase(c.cfg.plan); const engine::Opts o = engine::At(base, Pl(), craft, p.altLevel_); engine::Pricer pr(o);
            std::vector<engine::Eval> pri, unp; engine::OptionsAt(craft, p.altLevel_, pr, o, &pri, &unp);
            const int show = std::min<int>(8, (int)pri.size());
            for (int i = 0; i < show; ++i) {
                const engine::Eval& e = pri[i]; const bool hov = g.Hover(x0, y, x1, y + 24.f); if (hov) g.dl->AddRectFilled(g.P(x0 + 3.f, y), g.P(x1 - 3.f, y + 24.f), WithAlpha(kIvory, 0.05f), g.S(5.f));
                char nm[96]; std::snprintf(nm, sizeof nm, "%s (Lv %d)", e.recipe->name, e.level); g.Text(x0 + 12.f, y + 12.f, Short(g, nm, 190.f, EmberFont::Body, 11.f).c_str(), EmberFont::Body, 11.f, i == 0 ? kIvory : kMuted, "lm", i == 0);
                char sc[24], cpt[32]; std::snprintf(sc, sizeof sc, "%d%%", (int)std::lround(e.success * 100.0)); Fmt(cpt, sizeof cpt, (int)std::lround(e.costPerTenth));
                g.Num(x1 - 10.f, y + 12.f, (std::string(cpt) + "g /0.1").c_str(), 10.5f, i == 0 ? kVigor : Gold(), "rm"); g.Num(x1 - 100.f, y + 12.f, sc, 10.5f, kMuted, "rm");
                if (g.Click(x0, y, x1, y + 24.f)) { c.selected = e.recipe; p.detail_ = true; p.open_[2] = true; p.count_ = 1; }
                y += 24.f;
            }
            if (pri.empty()) { g.Text((x0 + x1) * 0.5f, y + 12.f, "Nothing priced skills up at this level.", EmberFont::Body, 11.f, kDim, "mm", false); y += 28.f; }
            if (!unp.empty()) { char ub[64]; std::snprintf(ub, sizeof ub, "+%d more with an unpriced ingredient (set prices in Settings)", (int)unp.size()); g.Text(x0 + 12.f, y + 9.f, ub, EmberFont::Body, 9.5f, kDim, "lm", false); y += 18.f; }
            y += 4.f;
        }
        CardEnd(g, cd, x0, x1, y + 2.f); return (y + 2.f) - y0 + 6.f;
    }

    // ---- FISHING tab -------------------------------------------------------------------------------------------------------------------------------------
    float Fishing(float y) {
        const float x0 = kPad, x1 = W - kPad; const float y0 = y; Card cd; CardBegin(g, cd, y);
        g.Icon(Ico::Fish, x0 + 8.f, y + 5.f, 16.f, kAlloy[3]); g.Text(x0 + 30.f, y + 13.f, "FISH", EmberFont::Header, 10.5f, kIvory, "lm", true, 0.8f);
        g.Text(x1 - 8.f, y + 13.f, "skill = where a fish stops being hard to land", EmberFont::Body, 9.5f, kDim, "rm", false);
        y += 28.f;
        const ImVec2 sa = g.P(x0 + 8.f, y), sb = g.P(x1 - 8.f, y + 24.f);
        if (GetTex().input.id) DrawNineSlice(g.dl, GetTex().input.id, sa, sb, GetTex().input.w, GetTex().input.h, GetTex().input.slice);
        g.Icon(Ico::Search, x0 + 14.f, y + 5.f, 14.f, kMuted);
        if (g.in.textInput) { const ImVec2 ia = g.P(x0 + 32.f, y + 2.f), ib = g.P(x1 - 12.f, y + 22.f); auto fn = g.in.textInput; char* buf = p.fishQuery_; const size_t n = sizeof p.fishQuery_; g.dl->Later([fn, ia, ib, buf, n] { fn(ia, ib, buf, n, "Search fish, zone or bait"); }); }
        else g.Text(x0 + 34.f, y + 12.f, p.fishQuery_[0] ? p.fishQuery_ : "Search fish, zone or bait", EmberFont::Body, 11.f, p.fishQuery_[0] ? kIvory : kDim, "lm", false);
        y += 30.f; float cx = x0 + 8.f;
        if (Chip(g, cx, y, "Up to my skill + 10", p.fishSkill_)) p.fishSkill_ = !p.fishSkill_; cx += ChipW(g, "Up to my skill + 10", false) + 5.f;
        if (Chip(g, cx, y, "Hide junk", p.fishJunk_)) p.fishJunk_ = !p.fishJunk_;
        const char* fs[3] = { "Skill", "Price", "Name" }; char sl[24]; std::snprintf(sl, sizeof sl, "Sort: %s", fs[p.fishSort_]); const float sw = ChipW(g, sl, false);
        if (Chip(g, x1 - 8.f - sw, y, sl, false)) p.fishSort_ = (p.fishSort_ + 1) % 3;
        y += 28.f;
        const int sellRank = engine::fame::BestSellRank(c.cfg.plan.fame);
        std::vector<const data::Fish*> rows; const std::string q = [&] { std::string s = p.fishQuery_; for (char& ch : s) ch = (char)std::tolower((unsigned char)ch); return s; }();
        for (size_t i = 0; i < data::kFishCount; ++i) {
            const data::Fish& f = data::kFish[i]; if (p.fishJunk_ && (f.flags & 2)) continue; if (p.fishSkill_ && f.skill > ps.skill[craft] + 10 && ps.skill[craft] > 0) continue;
            if (!q.empty()) { std::string hay = f.name; for (uint16_t k = 0; k < f.nWhere; ++k) { hay += ' '; hay += f.where[k]; } for (uint8_t k = 0; k < f.nBaits; ++k) { hay += ' '; hay += f.baits[k]; } for (char& ch : hay) ch = (char)std::tolower((unsigned char)ch); if (hay.find(q) == std::string::npos) continue; }
            rows.push_back(&f);
        }
        std::stable_sort(rows.begin(), rows.end(), [&](const data::Fish* a, const data::Fish* b) { if (p.fishSort_ == 1) return a->base > b->base; if (p.fishSort_ == 2) return std::strcmp(a->name, b->name) < 0; return a->skill < b->skill; });
        const float rowH = 36.f;
        const float yList = y;
        const int n = (int)rows.size();
        int i0 = 0, i1 = 0;
        RowSpan(p.scroll_, (g.visY1 - g.visY0) / std::max(g.sc, 0.01f), yList, rowH, n, &i0, &i1);
        y = yList + i0 * rowH;
        for (int i = i0; i < i1; ++i) {
            const data::Fish& f = *rows[i]; const bool hov = g.Hover(x0, y, x1, y + 34.f); if (hov) g.dl->AddRectFilled(g.P(x0 + 3.f, y), g.P(x1 - 3.f, y + 34.f), WithAlpha(kIvory, 0.05f), g.S(6.f));
            const bool easy = f.skill <= ps.skill[craft];
            g.Text(x0 + 12.f, y + 11.f, Short(g, f.name, 170.f, EmberFont::BodyBold, 11.5f).c_str(), EmberFont::BodyBold, 11.5f, easy ? kVigor : kEmberHot, "lm", true);
            char sk[16]; std::snprintf(sk, sizeof sk, "%d", f.skill); g.Num(x0 + 200.f, y + 11.f, sk, 11.f, kIvory, "rm");
            if (f.base >= 0) { const int pr = engine::fame::SellPrice(f.base, sellRank); char pb[24]; Fmt(pb, sizeof pb, pr); g.Num(x1 - 10.f, y + 11.f, (std::string(pb) + "g").c_str(), 11.f, Gold(), "rm", true); }
            else g.Text(x1 - 10.f, y + 11.f, "no NPC buys", EmberFont::Body, 9.5f, kDim, "rm", false);
            std::string where = f.nWhere ? f.where[0] : ""; if (f.nWhere > 1) where += "  +" + std::to_string(f.nWhere - 1);
            std::string bait = f.nBaits ? std::string("  |  ") + f.baits[0] : "";
            g.Text(x0 + 12.f, y + 25.f, Short(g, where + bait, x1 - x0 - 24.f, EmberFont::Body, 9.5f).c_str(), EmberFont::Body, 9.5f, kMuted, "lm", false);
            if (hov) { std::string t; for (uint16_t k = 0; k < f.nWhere && k < 12; ++k) t += std::string(f.where[k]) + "\n"; if (f.nBaits) { t += "Bait: "; for (uint8_t k = 0; k < f.nBaits; ++k) t += std::string(k ? ", " : "") + f.baits[k]; } *g.tip = t; *g.tipAt = g.in.mouse; }
            y += rowH;
        }
        y = yList + n * rowH + 6.f; CardEnd(g, cd, x0, x1, y); return y - y0 + 6.f;
    }

    // ---- SETTINGS tab --------------------------------------------------------------------------------------------------------------------------------------------------
    float Row(float y, const char* label, bool* v, const char* tip) { const float x0 = kPad + 12.f, x1 = W - kPad - 10.f; bool flip = false; g.Text(x0, y + 11.f, label, EmberFont::Body, 11.5f, kIvory, "lm", true); Toggle(g, x1 - 52.f, y, *v, &flip); if (flip) *v = !*v; g.Tip(kPad, y, W - kPad, y + 22.f, tip); return y + 26.f; }
    float StepRow(float y, const char* label, double* v, double lo, double hi, double step, const char* fmt, const char* tip) {
        const float x1 = W - kPad - 10.f; g.Text(kPad + 12.f, y + 11.f, label, EmberFont::Body, 11.5f, kIvory, "lm", true); char b[24]; std::snprintf(b, sizeof b, fmt, *v);
        const int s = Stepper(g, x1 - 100.f, y, 100.f, b); if (s) *v = std::max(lo, std::min(hi, *v + s * step)); g.Tip(kPad, y, W - kPad, y + 22.f, tip); return y + 26.f; }
    float IntRow(float y, const char* label, int* v, int lo, int hi, int step, const char* tip) { double d = *v; const float r = StepRow(y, label, &d, lo, hi, step, "%.0f", tip); *v = (int)d; return r; }
    // Crystal price: +/- step 1, Shift 5, Ctrl 10; the middle is a text field when the plugin supplies numberInput.
    float PriceRow(float y, int i, const char* label, int* v) {
        const float bx = W - kPad - 10.f - 100.f; g.Text(kPad + 12.f, y + 11.f, label, EmberFont::Body, 11.5f, kIvory, "lm", true);
        const bool typed = static_cast<bool>(g.in.numberInput);
        char b[16]; std::snprintf(b, sizeof b, "%d", *v);
        const int s = Stepper(g, bx, y, 100.f, b, true, !typed);
        if (s) *v = std::max(0, std::min(kCrystalPriceMax, *v + s * PriceStep(g.in.shift, g.in.ctrl)));
        if (typed) {
            char* buf = p.priceBuf_[i]; const size_t n = sizeof p.priceBuf_[i];
            if (!p.priceActive_[i] || s) std::snprintf(buf, n, "%d", *v);                  // show the stored price unless the field is being typed in
            const ImVec2 ia = g.P(bx + 28.f, y + 2.f), ib = g.P(bx + 100.f - 28.f, y + 20.f);
            if (ia.y >= g.visY0 && ib.y <= g.visY1) {                                    // only while the row is inside the scrolled view
                auto fn = g.in.numberInput; bool* act = &p.priceActive_[i]; const std::string id = "##crystal_price_" + std::to_string(i);
                g.dl->Later([fn, ia, ib, buf, n, act, v, id] { if (fn(ia, ib, buf, n, id.c_str(), act)) { int t = 0; if (ParsePrice(buf, &t)) *v = t; } });
            } else p.priceActive_[i] = false;
        }
        g.Tip(kPad, y, W - kPad, y + 22.f, "What you pay for one crystal. Type a price, or click - / + (Shift: 5, Ctrl: 10)"); return y + 26.f; }
    float SectionHead(float y, const char* t, Ico ico) { g.Icon(ico, kPad + 8.f, y + 3.f, 14.f, kAlloy[3]); g.Text(kPad + 28.f, y + 10.f, t, EmberFont::Header, 10.5f, kIvory, "lm", true, 0.8f); g.Hair(kPad + 4.f, W - kPad - 4.f, y + 22.f, 0.5f); return y + 28.f; }
    float Settings(float y) {
        const float x0 = kPad, x1 = W - kPad; const float y0 = y; Card cd; CardBegin(g, cd, y); Config& cf = c.cfg;
#if EMBER_CRAFT_ALLOW_SEND
        y = SectionHead(y + 2.f, "CRAFT ALL", Ico::Hammer);
        // the warning: plain words, once
        g.dl->AddRectFilled(g.P(x0 + 8.f, y), g.P(x1 - 8.f, y + 50.f), WithAlpha(kEmber, 0.10f), g.S(6.f)); g.dl->AddRectFilled(g.P(x0 + 8.f, y + 5.f), g.P(x0 + 10.f, y + 45.f), kEmber);
        g.Icon(Ico::Warn, x0 + 16.f, y + 6.f, 14.f, kEmberHot);
        g.Text(x0 + 36.f, y + 13.f, "Crafting for you can break server rules.", EmberFont::BodyBold, 11.f, kEmberHot, "lm", true);
        g.Text(x0 + 36.f, y + 28.f, "Your Craft Guide was approved as display only. Sending synths", EmberFont::Body, 9.5f, kMuted, "lm", false);
        g.Text(x0 + 36.f, y + 40.f, "goes beyond that. Off by default. Your call, your risk.", EmberFont::Body, 9.5f, kMuted, "lm", false);
        y += 58.f;
        bool allow = cf.opt.allowSend; y = Row(y, "Allow Craft 1 / Craft All", &allow, "Master switch. Off until you turn it on. Sends synth packets."); if (allow != cf.opt.allowSend) { cf.opt.allowSend = allow; c.Sync(); }
        y = Row(y, "Click twice to start Craft All", &cf.opt.confirmAll, "Arms for 3 s on the first click");
        y = StepRow(y, "Seconds between synths", &cf.opt.cooldown, 15.0, 30.0, 0.5, "%.1f", "The server refuses synths closer than 15 s");
        y = StepRow(y, "Random extra wait: min (s)", &cf.opt.jitterMin, 0.0, 10.0, 0.2, "%.1f", "Added before each send so timing is not machine-regular");
        y = StepRow(y, "Random extra wait: max (s)", &cf.opt.jitterMax, 0.0, 15.0, 0.2, "%.1f", ""); if (cf.opt.jitterMax < cf.opt.jitterMin) cf.opt.jitterMax = cf.opt.jitterMin;
        y = IntRow(y, "Keep free slots", &cf.opt.reserveSlots, 0, 10, 1, "Stops before the bag gets this full");
        y = Row(y, "Stop at skill cap", &cf.opt.stopAtCap, "When the craft is capped for its rank");
        y = Row(y, "Stop when no skill-ups left", &cf.opt.stopAtNoGain, "Recipe too easy to give skill");
        y = Row(y, "Stop on any HP loss", &cf.opt.abortOnHpDrop, "Aggro / damage while crafting");
        y = Row(y, "Send the 0x0059 end-synth packet", &cf.opt.sendEndSynth, "The stock client sends it after each result");
        g.Text(x0 + 12.f, y + 8.f, "Commands: /fpui craft all|one|stop|next|resume|status", EmberFont::Body, 9.5f, kDim, "lm", false); y += 16.f;
        g.Text(x0 + 12.f, y + 8.f, "Keys are not bound. F9 all .    F10 stop    F11 next", EmberFont::Body, 9.5f, kDim, "lm", false); y += 22.f;
#endif
        y = SectionHead(y, "PLAN", Ico::Path);
        y = Row(y, "Use regional vendors", &cf.plan.useRegional, "Nation shops for items guild shops lack"); y = Row(y, "Count the sale of results", &cf.plan.sellResults, "Net cost = ingredients - NPC resale");
        y = Row(y, "Allow Key Item recipes", &cf.plan.allowKeyItems, ""); y = Row(y, "Modern skill-up rules", &cf.plan.modern, "");
        const char* pm[3] = { "NPC + AH", "NPC only", "AH only" }; g.Text(kPad + 12.f, y + 11.f, "Price source", EmberFont::Body, 11.5f, kIvory, "lm", true);
        if (Button(g, x1 - 10.f - 100.f, y, 100.f, 22.f, pm[(int)cf.plan.priceMode], Btn::Secondary, true)) cf.plan.priceMode = (engine::PriceMode)(((int)cf.plan.priceMode + 1) % 3); y += 26.f;
        y = SectionHead(y + 4.f, "FAME", Ico::Rank);
        int* fm[4] = { &cf.plan.fame.sandoria, &cf.plan.fame.bastok, &cf.plan.fame.windurst, &cf.plan.fame.norg }; const char* fn[4] = { "San d'Oria", "Bastok", "Windurst", "Norg" };
        for (int i = 0; i < 4; ++i) { char l[48]; std::snprintf(l, sizeof l, "%s fame level", fn[i]); y = IntRow(y, l, fm[i], 1, 10, 1, "10 = 9 (maxed)"); }
        y = SectionHead(y + 4.f, "CRYSTAL PRICES", Ico::Coin);
        for (int i = 0; i < kCraftCount; ++i) {                                              // index i = crystal item 4096 + i (Fire, Ice, Wind, Earth, Lightning, Water, Light, Dark)
            static const char* kCrys[kCraftCount] = { "Fire", "Ice", "Wind", "Earth", "Lightning", "Water", "Light", "Dark" };
            char l[48]; std::snprintf(l, sizeof l, "%s crystal (gil)", kCrys[i]);
            y = PriceRow(y, i, l, &cf.plan.crystalPrice[i]); }
        y += 8.f; CardEnd(g, cd, x0, x1, y); return y - y0 + 6.f;
    }
};

void Panel::RailBadge(rail::Badge* b, std::string* sub) const {
    const Crafter& k = c_.crafter; b->kind = rail::BadgeKind::None; b->count = 0;
    if (k.Running()) { b->kind = rail::BadgeKind::Count; b->count = std::max(0, k.total() - k.done()); char s[64]; std::snprintf(s, sizeof s, "crafting %d/%d  ETA %s", k.done(), k.total(), Clock(k.etaSeconds()).c_str()); *sub = s; }
    else if (k.phase() == Phase::Aborted) { b->kind = rail::BadgeKind::DotUrgent; *sub = std::string("stopped: ") + AbortText(k.abort()); }
    else if (k.phase() == Phase::Done) { b->kind = rail::BadgeKind::Dot; *sub = "craft run finished"; }
}

void Panel::Draw(Pen* dl, ImVec2 a, ImVec2 b, ImVec2 clipA, ImVec2 clipB, const Input& in) {
    if (dl == nullptr || in.scale < 0.01f)
        return;
    G g{ dl, in, in.scale, a, 0.f, -1e9f, 1e9f, &tip_, &tipAt_ }; tip_.clear();
    Impl m(*this, g); m.W = (b.x - a.x) / in.scale; m.H = (b.y - a.y) / in.scale;
    m.ps = c_.env.player ? c_.env.player() : PlayerState{}; tab = std::max(0, std::min(9, tab)); m.craft = std::min(7, tab);
    if (in.time - invAt_ > 0.5 && c_.env.inventory) { inv_ = c_.env.inventory(); invAt_ = in.time; }
    dl->PushClipRect(clipA, clipB, true);
    DrawGlass(dl, a, b, Fl(8.f * in.scale), true, true, 1.f, false);
    // header
    g.Text(14.f, 20.f, "CRAFT GUIDE", EmberFont::Header, 12.f, kIvory, "lm", true, 1.0f);
    if (tab < 8) { char hb[64]; std::snprintf(hb, sizeof hb, "%s  %d", data::kCraftNames[tab], m.ps.skill[tab]); g.Text(m.W - 16.f, 20.f, hb, EmberFont::Body, 11.f, kMuted, "rm", false); }
    g.Hair(10.f, m.W - 10.f, kHeaderH - 1.f, 0.6f);
    // pinned: run card + tabs
    float y = kHeaderH + 6.f; y += m.RunCard(y); m.Tabs(y); y += 36.f;
    // Skill, rank, cap, and the target stay under the tabs. The scroll clip below was hiding them.
    if (tab < 8) y += m.Stats(y + 2.f) + 6.f;
    const float bodyTop = y; const float bodyBot = m.H - 6.f;
    const float viewH = std::max(0.f, bodyBot - bodyTop);
    const ImVec2 ca = g.P(0.f, bodyTop), cb = g.P(m.W, bodyBot);
    dl->PushClipRect(ImVec2(std::max(ca.x, clipA.x), std::max(ca.y, clipA.y)), ImVec2(std::min(cb.x, clipB.x), std::min(cb.y, clipB.y)), true);
    g.visY0 = ca.y; g.visY1 = cb.y;
    // Anywhere on the panel. The recipe rows keep their own offset so ranks stay put under an open list.
    if (tab >= 8)
        rowLive_ = false;
    const bool over = !in.blocked && (In(in.mouse, a, b) || (dl->gui != nullptr && dl->gui->IsWindowHovered()));
    const bool overRows = over && rowLive_ && rowMax_ > 0.f && In(in.mouse, rowA_, rowB_);
    if (over && dl->gui != nullptr)
        dl->gui->SetNextFrameWantCaptureMouse(true);
    if (overRows)
        rowScroll_ = std::max(0.f, std::min(rowMax_, rowScroll_ - in.wheel * 40.f));
    else if (over)
        scroll_ -= in.wheel * 40.f;
    scroll_ = std::max(0.f, std::min(scroll_, std::max(0.f, contentH_ - viewH)));
    g.yoff = bodyTop - scroll_; y = 0.f;
    if (tab < 8) {
        y += m.RecipesCard(y); y += m.PathCard(y); y += m.RanksCard(y); y += m.AltCard(y);
    } else if (tab == 8) y += m.Fishing(y + 2.f);
    else y += m.Settings(y + 2.f);
    contentH_ = y + 6.f;
    scroll_ = std::max(0.f, std::min(scroll_, std::max(0.f, contentH_ - viewH)));
    dl->PopClipRect();
    // scrollbar. P() adds yoff, so park that while the thumb is placed in the viewport.
    if (contentH_ > viewH && viewH > 1.f) {
        const float yoff = g.yoff; g.yoff = 0.f;
        const float th = std::max(24.f, viewH * viewH / contentH_);
        const float span = std::max(0.f, viewH - th);
        const float tp = (scroll_ / (contentH_ - viewH)) * span;
        dl->AddRectFilled(g.P(m.W - 6.f, bodyTop + tp), g.P(m.W - 3.f, bodyTop + tp + th), WithAlpha(kAlloy[2], 0.55f), g.S(1.5f));
        g.yoff = yoff;
    }
    wanted_ = std::min(bodyTop + contentH_ + 6.f, 760.f);
    // tooltip (outside the clip)
    dl->PopClipRect();
    if (!tip_.empty()) {
        int lines = 1; for (char ch : tip_) if (ch == '\n') ++lines; float w = 0; { size_t s0 = 0; for (size_t i = 0; i <= tip_.size(); ++i) if (i == tip_.size() || tip_[i] == '\n') { w = std::max(w, g.Width(tip_.substr(s0, i - s0).c_str(), EmberFont::Body, 10.5f)); s0 = i + 1; } }
        const ImVec2 sz(Fl((w + 20.f) * in.scale), Fl((lines * 14.f + 12.f) * in.scale)); ImVec2 pos(tipAt_.x - sz.x - 14.f * in.scale, tipAt_.y + 18.f * in.scale);
        if (in.tooltipPos) pos = in.tooltipPos(tipAt_, sz);
        DrawGlass(dl, pos, ImVec2(pos.x + sz.x, pos.y + sz.y), Fl(6.f * in.scale), true, false, 1.f, true); DrawBrassRim(dl, pos, ImVec2(pos.x + sz.x, pos.y + sz.y), Fl(6.f * in.scale), 1.f, 0.6f);
        size_t s0 = 0; int li = 0; for (size_t i = 0; i <= tip_.size(); ++i) if (i == tip_.size() || tip_[i] == '\n') { const std::string ln = tip_.substr(s0, i - s0); DrawText(dl, ImVec2(pos.x + 10.f * in.scale, pos.y + (12.f + li * 14.f) * in.scale), ln.c_str(), FontPtr(EmberFont::Body), 10.5f * in.scale, kIvory, "lm", true); s0 = i + 1; ++li; }
    }
    if (tab < 8) {
        const int skill = m.ps.skill[m.craft];
        c_.env.suggestNext = [this, skill]() -> const Recipe* {
            const Recipe* first = nullptr;
            for (const engine::Segment& seg : plan_.segments) {
                if (seg.option.recipe == nullptr)
                    continue;
                if (first == nullptr)
                    first = seg.option.recipe;
                if (seg.from <= skill && skill < seg.to)
                    return seg.option.recipe;
            }
            return first;
        };
    }
    dl->Flush();
}

} // namespace
