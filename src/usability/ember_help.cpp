// usability/src/ember_help.cpp — see ember_help.h
#include "ember_help.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace farplaneui::ember::usab::help {
namespace st = farplaneui::ember::style;

const std::vector<Cmd>& Commands() {
    static const std::vector<Cmd> c = {
        { "PANELS",  "/fpui rail open|close|toggle <panel>", "loot, dps, tracker, quests, craft" },
        { "PANELS",  "/fpui rail closeall",                  "close every pop-out" },
        { "PANELS",  "/fpui edit, then drag a rail tab",    "reorder, or drop on the other edge" },
        { "PANELS",  "/fpui esc",                            "same as pressing Esc" },
        { "LAYOUT",  "/fpui edit",                           "move / resize panels (Esc = done)" },
        { "LAYOUT",  "/fpui layout <name>",                  "load solo, party, crafting ..." },
        { "LAYOUT",  "/fpui layout save <name>",             "save what you see now" },
        { "DISPLAY", "/fpui palette default|deut|prot|trit", "colour-blind palettes" },
        { "DISPLAY", "/fpui scale <0.75-1.5> [panel]",       "UI or one panel" },
        { "DISPLAY", "/fpui font small|normal|large",        "text size" },
        { "ALERTS",  "/fpui, then Alerts",                    "party death and the other banners" },
        { "ALERTS",  "/fpui alerts on|off",                  "all banners" },
        { "ALERTS",  "/fpui alerts <type> on|off",           "ko, debuff, loot, tell, craft" },
        { "ALERTS",  "/fpui alerts test <type>",             "preview a banner" },
        { "CRAFT",   "/fpui craft",                          "open the Craft Guide" },
        { "CRAFT",   "/fpui craft status",                   "guide status" },
        { "HELP",    "/fpui help [topic]",                   "this sheet, or one topic in chat" },
        { "HELP",    "/fpui tour",                           "replay the 5-step tour" },
    };
    return c;
}
std::vector<std::string> ChatHelp(const std::string& topic0) {
    const std::string topic = Lower(topic0); std::vector<std::string> out;
    if (topic.empty()) { out.push_back("fpui help topics: panels, layout, display, alerts, craft, help   (/fpui help <topic>)"); return out; }
    for (auto& c : Commands()) if (Lower(c.section) == topic) out.push_back(std::string(c.cmd) + "  -  " + c.desc);
    if (out.empty()) out.push_back("fpui help: no topic '" + topic0 + "'");
    return out;
}

// ---------------------------------------------------------------- tour
void Tour::SkipHidden(int dir) {
    ImVec2 a, b;
    while (i_ >= 0 && i_ < (int)steps.size() && steps[i_].target && !steps[i_].target(a, b)) i_ += dir;
    if (i_ < 0) i_ = 0;
    if (i_ >= (int)steps.size()) Skip();
    t_ = 0.f;
}
void Tour::Update(const Input& in) {
    if (!on_) return;
    t_ += in.dt;
    for (auto& b : btns_) if (in.mouseClicked && in.mouse.x >= b.a.x && in.mouse.x < b.b.x && in.mouse.y >= b.a.y && in.mouse.y < b.b.y) {
        if (b.id == 0) Skip(); else if (b.id == 1) Back(); else Next(); return;
    }
    if (in.chatOpen) return;
    if (in.keyRight || in.keyEnter) Next(); else if (in.keyLeft) Back();
}
bool Tour::WantsMouse(const Input& in) const {
    return on_ && in.mouse.x >= card_a_.x && in.mouse.x < card_b_.x && in.mouse.y >= card_a_.y && in.mouse.y < card_b_.y;   // the veil is draw-only
}
void Tour::Draw(Pen* dl, const Input& in) {
    if (!on_ || !dl || i_ >= (int)steps.size()) return;
    const Step& s = steps[i_]; const float k = in.scale; const Textures& t = GetTextures();
    const float e = style::EaseOutCubic(std::min(1.f, t_ / style::motion::uiSlow));
    ImVec2 ta(0, 0), tb(0, 0); const bool hasT = s.target && s.target(ta, tb) && s.anchor != Step::Anchor::None;
    // veil with a spotlight hole (4 rects around the target; rounded hole is drawn as a brass outline)
    const ImU32 veil = st::RGBA(4, 5, 12, (unsigned)(158 * e));
    if (hasT) {
        const float p = 10 * k; const ImVec2 ha(ta.x - p, ta.y - p), hb(tb.x + p, tb.y + p);
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(in.screenW, ha.y), veil); dl->AddRectFilled(ImVec2(0, hb.y), ImVec2(in.screenW, in.screenH), veil);
        dl->AddRectFilled(ImVec2(0, ha.y), ImVec2(ha.x, hb.y), veil);    dl->AddRectFilled(ImVec2(hb.x, ha.y), ImVec2(in.screenW, hb.y), veil);
        dl->AddRect(ha, hb, st::Alloy(0.85f, 0.8f * e), 10 * k, 0, std::max(1.f, std::floor(k)));
        if (t.tourRing) {   // pulse ring on the target centre
            const float ph = style::EaseInOutSine(std::fmod(t_, style::motion::pulse) / style::motion::pulse), d = std::floor((64 + 16 * ph) * k);
            const ImVec2 c((ta.x + tb.x) * 0.5f, (ta.y + tb.y) * 0.5f);
            if (tb.x - ta.x < 120 * k) dl->AddImage(t.tourRing, ImVec2(c.x - d * 0.5f, c.y - d * 0.5f), ImVec2(c.x + d * 0.5f, c.y + d * 0.5f), ImVec2(0, 0), ImVec2(1, 1), st::WithAlpha(st::kEmberHot, 0.9f * e));
        }
    } else dl->AddRectFilled(ImVec2(0, 0), ImVec2(in.screenW, in.screenH), veil);
    // card
    ImFont* fh = st::HeaderFont(); ImFont* f = st::BodyFont(); ImFont* fb = st::BodyFont(true); ImFont* fn = st::NumFont(true);
    const float W = std::floor(310 * k), lineH = std::floor(17 * k);
    // simple greedy wrap
    std::vector<std::string> lines; { std::string cur, word; const std::string body = s.body;
        for (size_t i = 0; i <= body.size(); ++i) { char c = i < body.size() ? body[i] : ' ';
            if (c == ' ') { std::string tryS = cur.empty() ? word : cur + " " + word; if (st::MeasureText(f, 11.5f * k, tryS.c_str()).x > W - 32 * k && !cur.empty()) { lines.push_back(cur); cur = word; } else cur = tryS; word.clear(); }
            else word += c; }
        if (!cur.empty()) lines.push_back(cur); }
    const float H = std::floor(92 * k + lines.size() * lineH);
    ImVec2 a;
    switch (hasT ? s.anchor : Step::Anchor::None) {
    case Step::Anchor::Right: a = ImVec2(tb.x + 40 * k, ta.y + 4 * k); break;
    case Step::Anchor::Above: a = ImVec2(std::floor((ta.x + tb.x) * 0.5f - W * 0.5f), ta.y - H - 26 * k); break;
    case Step::Anchor::Below: a = ImVec2(std::floor((ta.x + tb.x) * 0.5f - W * 0.5f), tb.y + 26 * k); break;
    default: a = ImVec2(std::floor(in.screenW * 0.5f - W * 0.5f), std::floor(in.screenH * 0.42f - H * 0.5f)); break;
    }
    a.x = Clamp(a.x, 8 * k, in.screenW - W - 8 * k); a.y = Clamp(a.y, 8 * k, in.screenH - H - 8 * k); a = Floor(a);
    const ImVec2 b(a.x + W, a.y + H); card_a_ = a; card_b_ = b;
    st::DrawGlass(dl, a, b, std::floor(10 * k), true, true, e);
    if (hasT) {   // pointer
        const ImU32 pc = st::Alloy(0.78f, e);
        if (s.anchor == Step::Anchor::Right && t.tourArrow[2]) { const float cy = std::floor((ta.y + tb.y) * 0.5f); dl->AddImage(t.tourArrow[2], ImVec2(a.x - 9 * k, cy - 8 * k), ImVec2(a.x + 1 * k, cy + 8 * k), ImVec2(0, 0), ImVec2(1, 1), pc); }
        if (s.anchor == Step::Anchor::Above && t.tourArrow[1]) { const float cx = std::floor((ta.x + tb.x) * 0.5f); dl->AddImage(t.tourArrow[1], ImVec2(cx - 8 * k, b.y - 1), ImVec2(cx + 8 * k, b.y + 9 * k), ImVec2(0, 0), ImVec2(1, 1), pc); }
        if (s.anchor == Step::Anchor::Below && t.tourArrow[0]) { const float cx = std::floor((ta.x + tb.x) * 0.5f); dl->AddImage(t.tourArrow[0], ImVec2(cx - 8 * k, a.y - 9 * k), ImVec2(cx + 8 * k, a.y + 1), ImVec2(0, 0), ImVec2(1, 1), pc); }
    }
    const float L = a.x + 16 * k; char n[16]; std::snprintf(n, sizeof n, "%d / %d", i_ + 1, (int)steps.size());
    st::DrawText(dl, ImVec2(L, a.y + 20 * k), n, fn, 10 * k, st::kEmberHot, "lm");
    st::DrawText(dl, ImVec2(L, a.y + 42 * k), s.title, fh, 14 * k, st::Alloy(0.82f), "lm", false, 0.09f);
    float y = a.y + 62 * k; for (auto& l : lines) { st::DrawText(dl, ImVec2(L, y), l.c_str(), f, 11.5f * k, st::RGBA(0xE6, 0xDC, 0xCB), "lm"); y += lineH; }
    const float by = b.y - 34 * k;
    for (int i = 0; i < (int)steps.size(); ++i) {
        ImTextureID d = i == i_ ? t.tourDotOn : t.tourDotOff; const ImVec2 p(L + i * 11 * k, by + 10 * k);
        if (d) dl->AddImage(d, p, ImVec2(p.x + 6 * k, p.y + 6 * k), ImVec2(0, 0), ImVec2(1, 1), i == i_ ? st::kEmberHot : st::Alloy(0.6f));
        else dl->AddCircleFilled(ImVec2(p.x + 3 * k, p.y + 3 * k), 3 * k, i == i_ ? st::kEmberHot : st::Alloy(0.6f, 0.5f));
    }
    btns_.clear();
    const ImVec2 sk(b.x - 200 * k, by), skB(b.x - 134 * k, by + 26 * k);
    st::DrawText(dl, ImVec2((sk.x + skB.x) * 0.5f, (sk.y + skB.y) * 0.5f), "Skip tour", fb, 10.5f * k, st::kMuted, "mm"); btns_.push_back({ sk, skB, 0 });
    const ImVec2 bk(b.x - 128 * k, by), bkB(b.x - 76 * k, by + 26 * k);
    dl->AddRect(bk, bkB, st::Alloy(0.62f, 0.7f), 6 * k); st::DrawText(dl, ImVec2((bk.x + bkB.x) * 0.5f, (bk.y + bkB.y) * 0.5f), "Back", fb, 11 * k, st::Alloy(0.86f), "mm"); btns_.push_back({ bk, bkB, 1 });
    const ImVec2 nx(b.x - 70 * k, by), nxB(b.x - 14 * k, by + 26 * k);
    dl->AddRectFilled(nx, nxB, st::WithAlpha(st::kEmber, 0.95f), 6 * k);
    st::DrawText(dl, ImVec2((nx.x + nxB.x) * 0.5f, (nx.y + nxB.y) * 0.5f), i_ + 1 < (int)steps.size() ? "Next" : "Finish", fb, 11 * k, st::RGBA(0x2A, 0x14, 0x08), "mm"); btns_.push_back({ nx, nxB, 2 });
}

// ---------------------------------------------------------------- overlay (help_overlay_ingame.png)
void Overlay::Draw(Pen* dl, const Input& in) {
    if (!on_ || !dl) return;
    t_ += in.dt; const float e = style::EaseOutCubic(std::min(1.f, t_ / style::motion::uiBase)), k = in.scale;
    if (in.mouseClicked && !(in.mouse.x >= a_.x && in.mouse.x < b_.x && in.mouse.y >= a_.y && in.mouse.y < b_.y) && t_ > 0.1f) { on_ = false; return; }
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(in.screenW, in.screenH), st::RGBA(4, 5, 12, (unsigned)(128 * e)));
    ImFont* fh = st::HeaderFont(); ImFont* f = st::BodyFont(); ImFont* fb = st::BodyFont(true); const Textures& t = GetTextures();
    // sections in table order, split into two columns alternately
    std::vector<std::string> secs; for (auto& c : Commands()) if (std::find(secs.begin(), secs.end(), c.section) == secs.end()) secs.push_back(c.section);
    auto count = [&](const std::string& s) { int n = 0; for (auto& c : Commands()) n += s == c.section; return n; };
    const float W = std::floor(800 * k), colW = (W - 48 * k) * 0.5f, rowH = std::floor(21 * k);
    float colH[2] = { 0, 0 }; for (size_t i = 0; i < secs.size(); ++i) colH[i % 2] += 34 * k + count(secs[i]) * rowH;
    const float H = std::floor(64 * k + std::max(colH[0], colH[1]) + 64 * k);
    a_ = ImVec2(std::floor(in.screenW * 0.5f - W * 0.5f), std::floor(in.screenH * 0.43f - H * 0.5f)); b_ = ImVec2(a_.x + W, a_.y + H);
    st::DrawGlass(dl, a_, b_, std::floor(12 * k), true, true, e);
    DrawIcon(dl, UIcon::Help, ImVec2(a_.x + 18 * k, a_.y + 16 * k), std::floor(18 * k), st::Alloy(0.8f, e));
    st::DrawText(dl, ImVec2(a_.x + 46 * k, a_.y + 25 * k), "FARPLANEUI  .  COMMANDS", fh, 16 * k, st::Alloy(0.82f, e), "lm", false, 0.09f);
    auto keycap = [&](float x, float y, const char* s) {
        const float w = std::max(std::floor(22 * k), std::floor(st::MeasureText(fb, 10 * k, s).x + 14 * k)), h = std::floor(22 * k);
        if (t.keycap) st::DrawNineSlice(dl, t.keycap, ImVec2(x, y), ImVec2(x + w, y + h), 24, 24, 7, st::WithAlpha(IM_COL32_WHITE, e));
        else { dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), st::kGlassDeep, 5 * k); dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), st::Alloy(0.72f, 0.8f), 5 * k); }
        st::DrawText(dl, ImVec2(x + w * 0.5f, y + h * 0.5f - k), s, fb, 10 * k, st::WithAlpha(st::kIvory, e), "mm"); return w;
    };
    const float kx = b_.x - 150 * k, kw = keycap(kx, a_.y + 14 * k, "Esc");
    st::DrawText(dl, ImVec2(kx + kw + 8 * k, a_.y + 25 * k), "to close", f, 10.5f * k, st::WithAlpha(st::kMuted, e), "lm");
    dl->AddLine(ImVec2(a_.x + 16 * k, a_.y + 48 * k), ImVec2(b_.x - 16 * k, a_.y + 48 * k), st::Alloy(0.6f, 0.4f * e));
    float y[2] = { a_.y + 64 * k, a_.y + 64 * k };
    for (size_t i = 0; i < secs.size(); ++i) {
        const int ci = (int)(i % 2); const float x = a_.x + 18 * k + ci * (colW + 12 * k);
        st::DrawText(dl, ImVec2(x, y[ci] + 8 * k), secs[i].c_str(), fh, 11 * k, st::Alloy(0.72f, e), "lm", false, 0.1f); y[ci] += 28 * k;
        for (auto& c : Commands()) if (secs[i] == c.section) {
            st::DrawText(dl, ImVec2(x, y[ci] + 6 * k), c.cmd, fb, 10.5f * k, st::WithAlpha(st::kIvory, e), "lm");
            st::DrawText(dl, ImVec2(x + colW - 8 * k, y[ci] + 6 * k), c.desc, f, 9.5f * k, st::WithAlpha(st::kMuted, e), "rm"); y[ci] += rowH;
        }
        y[ci] += 6 * k;
    }
    const float fy = b_.y - 38 * k; float fx = a_.x + 18 * k;
    dl->AddLine(ImVec2(a_.x + 16 * k, fy - 10 * k), ImVec2(b_.x - 16 * k, fy - 10 * k), st::Alloy(0.6f, 0.3f * e));
    const char* keys[][2] = { { "Esc", "close top panel" }, { "Shift", "drag without snap (edit)" }, { "Ctrl+Wheel", "panel scale (edit)" } };
    for (auto& kk : keys) { fx += keycap(fx, fy, kk[0]) + 8 * k; st::DrawText(dl, ImVec2(fx, fy + 11 * k), kk[1], f, 10 * k, st::WithAlpha(st::kMuted, e), "lm"); fx += st::MeasureText(f, 10 * k, kk[1]).x + 22 * k; }
    st::DrawText(dl, ImVec2(b_.x - 18 * k, fy + 11 * k), "/fpui help <topic> prints to chat", f, 9.5f * k, st::WithAlpha(st::kDim, e), "rm");
}

std::vector<std::string> CommandHelp(Overlay& ov, const std::string& args) {
    const auto a = Split(args);
    if (a.empty()) { ov.Toggle(); return {}; }
    if (Lower(a[0]) == "close") { ov.Close(); return {}; }
    return ChatHelp(a[0]);
}
std::string CommandTour(Tour& t, const std::string& args) {
    const auto a = Split(Lower(args)); const std::string c = a.empty() ? "restart" : a[0];
    if (c == "restart" || c == "start") { t.Start(); return "tour: started (Esc to skip)"; }
    if (c == "skip" || c == "off") { t.Skip(); return "tour: skipped"; }
    if (c == "next") { t.Next(); return ""; }
    if (c == "back") { t.Back(); return ""; }
    return "usage: /fpui tour [restart|skip|next|back]";
}

} // namespace farplaneui::ember::usab::help
