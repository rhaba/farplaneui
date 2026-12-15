// usability/src/ember_alerts.cpp — see ember_alerts.h
#include "ember_alerts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace farplaneui::ember::usab::alerts {
namespace st = farplaneui::ember::style;

namespace {
// Logical px at 1080p, per priority (Normal, High, Critical). Matches gen_alerts.py PR.
constexpr float kH[3]     = { 40.f, 48.f, 56.f };
constexpr float kTitle[3] = { 13.f, 15.5f, 18.f };
constexpr float kSub[3]   = { 10.5f, 11.f, 12.f };
constexpr float kIcon[3]  = { 18.f, 22.f, 26.f };
constexpr float kMinW = 360.f, kMaxW = 560.f, kPad = 14.f, kSlide = 8.f;
ImU32 PrioCol(Prio p) { return p == Prio::Critical ? st::kDanger : (p == Prio::High ? st::kEmberHot : st::Alloy(0.82f)); }
ImU32 TitleCol(Prio p) { return p == Prio::Critical ? st::kIvory : (p == Prio::High ? st::kEmberHot : st::Alloy(0.82f)); }
ImU32 SubCol(Prio p) { return p == Prio::Critical ? st::RGBA(0xFF, 0xC2, 0xB4) : st::kMuted; }
int   IconIndex(Cat c) { switch (c) { case Cat::Loot: return 0; case Cat::Debuff: return 1; case Cat::Ko: return 2; case Cat::Tell: return 3; default: return 4; } }
}

std::string Center::Upper(std::string s) { for (auto& c : s) c = (char)std::toupper((unsigned char)c); return s; }
const char* Center::CatName(Cat c) { static const char* n[] = { "ko", "debuff", "loot", "tell", "craft", "update" }; return n[(int)c]; }
bool Center::ParseCat(const std::string& s0, Cat& out) {
    const std::string s = Lower(s0);
    for (int i = 0; i < (int)Cat::Count_; ++i) if (s == CatName((Cat)i)) { out = (Cat)i; return true; }
    if (s == "death" || s == "dead") { out = Cat::Ko; return true; }
    if (s == "rare" || s == "drop") { out = Cat::Loot; return true; }
    return false;
}

void Center::OnRareLoot(const std::string& item, bool ex, int poolSeconds) {
    char t[16]; std::snprintf(t, sizeof t, "%d:%02d", poolSeconds / 60, poolSeconds % 60);
    Push(Cat::Loot, ex ? "EX DROP" : "RARE DROP", item + "  .  pool " + t, "loot:" + item);
}

void Center::Push(Cat c, const std::string& title, const std::string& sub, const std::string& key, double now) {
    const CatCfg& cfg = settings.cat[(int)c];
    if (!settings.enabled || !cfg.on) return;
    if (now < 0) now = now_;
    const std::string k = key.empty() ? title : key;
    // merge: same key on screen or queued within the window -> bump the count, refresh the timer
    if (cur_.has && cur_.a.key == k && now - cur_.a.created <= settings.mergeWindow + cur_.a.shown) { cur_.a.count++; cur_.a.remaining = std::max(cur_.a.remaining, cfg.duration * 0.6f); return; }
    for (auto& q : q_) if (q.key == k) { q.count++; return; }
    Alert a; a.cat = c; a.prio = cfg.prio; a.title = title; a.sub = sub; a.key = k; a.duration = a.remaining = std::max(cfg.duration, settings.minShow); a.created = now;
    if (cfg.sound && playSound) playSound(c);
    // higher priority than the one showing: show now, the current one goes back to the front of the queue
    if (cur_.has && (int)a.prio > (int)cur_.a.prio && cur_.a.shown >= settings.minShow) { q_.push_front(cur_.a); cur_.has = false; }
    // queue in priority order (stable)
    auto it = std::find_if(q_.begin(), q_.end(), [&](const Alert& x) { return (int)x.prio < (int)a.prio; });
    q_.insert(it, a);
    while ((int)q_.size() > settings.maxQueue) {   // drop the oldest Normal first, else the oldest
        auto victim = std::find_if(q_.rbegin(), q_.rend(), [](const Alert& x) { return x.prio == Prio::Normal; });
        if (victim != q_.rend()) q_.erase(std::next(victim).base()); else q_.pop_back();
    }
    if (!cur_.has) Promote();
}
void Center::Promote() {
    if (q_.empty()) { cur_.has = false; return; }
    cur_.a = q_.front(); q_.pop_front(); cur_.has = true; cur_.in = 0.f; cur_.out = -1.f;
}
bool Center::Dismiss() {
    if (!cur_.has) return false;
    if (cur_.out < 0.f) cur_.out = 0.f;
    return true;
}
void Center::Update(const Input& in) {
    now_ = in.now;
    if (!cur_.has) { if (!q_.empty()) Promote(); return; }
    cur_.in = std::min(1.f, cur_.in + in.dt / style::motion::uiSlow);
    if (cur_.out >= 0.f) { cur_.out += in.dt / style::motion::uiBase; if (cur_.out >= 1.f) { cur_.has = false; Promote(); } return; }
    cur_.a.shown += in.dt;
    if (!hover_) cur_.a.remaining -= in.dt;                        // hover pauses
    // a waiting higher-priority alert takes over once minShow has passed
    if (!q_.empty() && (int)q_.front().prio > (int)cur_.a.prio && cur_.a.shown >= settings.minShow) { q_.push_front(cur_.a); Promote(); return; }
    if (cur_.a.remaining <= 0.f && cur_.a.shown >= settings.minShow) cur_.out = 0.f;
    if (in.mouseClicked && WantsMouse(in)) Dismiss();
}
bool Center::WantsMouse(const Input& in) const {
    return cur_.has && in.mouse.x >= closeA_.x && in.mouse.x < closeB_.x && in.mouse.y >= closeA_.y && in.mouse.y < closeB_.y;
}

void Center::Draw(Pen* dl, const Input& in) {
    if (!cur_.has || !dl) return;
    const Alert& a = cur_.a; const int p = (int)a.prio; const float k = in.scale; const Textures& t = GetTextures();
    const float eIn = style::EaseOutCubic(cur_.in), alpha = eIn * (cur_.out >= 0.f ? 1.f - cur_.out : 1.f);
    if (alpha <= 0.f) return;
    ImFont* fh = st::HeaderFont(); ImFont* fb = st::BodyFont(); ImFont* fn = st::NumFont(true);
    std::string title = a.title; if (a.count > 1) title += "  x" + std::to_string(a.count);
    const float h = std::floor(kH[p] * k), is = std::floor(kIcon[p] * k), pad = std::floor(kPad * k);
    const float tw1 = st::MeasureText(fh, kTitle[p] * k, title.c_str()).x * 1.09f, tw2 = a.sub.empty() ? 0.f : st::MeasureText(fb, kSub[p] * k, a.sub.c_str()).x;
    const int queued = (int)q_.size();
    const float w = Clamp(std::floor(2 * pad + 10 * k + is + 12 * k + std::max(tw1, tw2) + (queued ? 48 * k : 0)), std::floor(kMinW * k), std::floor(kMaxW * k));
    const float top = anchorY >= 0.f ? anchorY : settings.topY;
    const float cy = settings.pos == Pos::Top ? std::floor(top * k) : std::floor(in.screenH * settings.centreY - h * 0.5f);
    const float y = std::floor(cy - (1.f - eIn) * kSlide * k), x = std::floor(in.screenW * 0.5f - w * 0.5f);
    a_ = ImVec2(x, y); b_ = ImVec2(x + w, y + h);
    hover_ = in.mouse.x >= a_.x && in.mouse.x < b_.x && in.mouse.y >= a_.y && in.mouse.y < b_.y;
    const ImU32 col = PrioCol(a.prio);
    if (a.prio == Prio::Critical) st::DrawGlow(dl, a_, b_, std::floor(10 * k), col, 0.45f * alpha);
    st::DrawGlass(dl, a_, b_, std::floor(10 * k), true, true, alpha);
    if (t.bannerRim[p]) st::DrawNineSlice(dl, t.bannerRim[p], ImVec2(a_.x - 3 * k, a_.y - 3 * k), ImVec2(b_.x + 3 * k, b_.y + 3 * k), 32, 32, 11, st::WithAlpha(IM_COL32_WHITE, alpha));
    else dl->AddRect(a_, b_, st::WithAlpha(col, 0.9f * alpha), std::floor(10 * k));
    if (t.bannerAccent[p]) st::DrawThreeSliceV(dl, t.bannerAccent[p], ImVec2(x + 6 * k, y + 4 * k), ImVec2(x + 12 * k, b_.y - 4 * k), 6, 48, 8, st::WithAlpha(IM_COL32_WHITE, alpha));
    const ImVec2 ip(x + pad + 6 * k, std::floor(y + (h - is) * 0.5f));
    if (ImTextureID ic = t.alertIcon[IconIndex(a.cat)]) dl->AddImage(ic, ip, ImVec2(ip.x + is, ip.y + is), ImVec2(0, 0), ImVec2(1, 1), st::WithAlpha(col, alpha));
    const float tx = ip.x + is + 12 * k;
    if (!a.sub.empty()) {
        st::DrawText(dl, ImVec2(tx, y + h * 0.36f), title.c_str(), fh, kTitle[p] * k, st::WithAlpha(TitleCol(a.prio), alpha), "lm", true, 0.09f);
        st::DrawText(dl, ImVec2(tx, y + h * 0.71f), a.sub.c_str(), fb, kSub[p] * k, st::WithAlpha(SubCol(a.prio), alpha), "lm");
    } else st::DrawText(dl, ImVec2(tx, y + h * 0.5f), title.c_str(), fh, kTitle[p] * k, st::WithAlpha(TitleCol(a.prio), alpha), "lm", true, 0.09f);
    // queue count chip (right) doubles as the close area
    closeA_ = ImVec2(b_.x - 44 * k, y + h * 0.5f - 10 * k); closeB_ = ImVec2(b_.x - 14 * k, y + h * 0.5f + 10 * k);
    if (queued) {
        dl->AddRectFilled(closeA_, closeB_, st::RGBA(14, 16, 32, (unsigned)(235 * alpha)), 10 * k); dl->AddRect(closeA_, closeB_, st::Alloy(0.7f, 0.7f * alpha), 10 * k);
        char q[8]; std::snprintf(q, sizeof q, "+%d", queued); st::DrawText(dl, ImVec2((closeA_.x + closeB_.x) * 0.5f, (closeA_.y + closeB_.y) * 0.5f), q, fn, 10 * k, st::Alloy(0.9f, alpha), "mm");
    } else if (hover_) DrawIcon(dl, UIcon::Close, ImVec2(closeB_.x - 14 * k, closeA_.y + 3 * k), std::floor(14 * k), st::Alloy(0.7f, alpha));
    // time-left hairline
    const float lx0 = x + 16 * k, lx1 = b_.x - 16 * k, ly = b_.y - std::floor(4 * k), fr = Clamp(a.remaining / a.duration, 0.f, 1.f);
    dl->AddLine(ImVec2(lx0, ly), ImVec2(lx1, ly), st::Alloy(0.5f, 0.35f * alpha), std::max(1.f, std::floor(k)));
    dl->AddLine(ImVec2(lx0, ly), ImVec2(lx0 + (lx1 - lx0) * fr, ly), st::WithAlpha(col, 0.85f * alpha), std::max(1.f, std::floor(k)));
    // queued pills (first 2)
    if (settings.queuePills) {
        float py = b_.y + 8 * k; int n = 0;
        for (auto& qa : q_) {
            if (n++ >= 2) break;
            const std::string s = qa.title + (qa.sub.empty() ? "" : "  .  " + qa.sub);
            const float pw = std::floor(st::MeasureText(st::BodyFont(true), 10 * k, s.c_str()).x + 44 * k), ph = std::floor(22 * k), px = std::floor(in.screenW * 0.5f - pw * 0.5f);
            dl->AddRectFilled(ImVec2(px, py), ImVec2(px + pw, py + ph), st::RGBA(14, 16, 32, (unsigned)(200 * alpha)), ph * 0.5f);
            dl->AddRect(ImVec2(px, py), ImVec2(px + pw, py + ph), st::WithAlpha(PrioCol(qa.prio), 0.55f * alpha), ph * 0.5f);
            if (ImTextureID ic = t.alertIcon[IconIndex(qa.cat)]) dl->AddImage(ic, ImVec2(px + 9 * k, py + 4 * k), ImVec2(px + 23 * k, py + 18 * k), ImVec2(0, 0), ImVec2(1, 1), st::WithAlpha(PrioCol(qa.prio), alpha));
            st::DrawText(dl, ImVec2(px + 28 * k, py + ph * 0.5f), s.c_str(), st::BodyFont(true), 10 * k, st::WithAlpha(st::kMuted, alpha), "lm");
            py += ph + 4 * k;
        }
    }
}

std::string Center::Command(const std::string& args, double now, bool* changed) {
    const auto a = Split(Lower(args)); std::ostringstream o; bool b; float f; Cat c;
    const std::string cmd = a.empty() ? "list" : a[0];
    auto touch = [&] { if (changed != nullptr) *changed = true; };
    if (cmd == "list") {
        o << "alerts: " << (settings.enabled ? "on" : "off") << ", " << (settings.pos == Pos::Top ? "top" : "centre") << ", min " << settings.minShow << " s\n";
        for (int i = 0; i < (int)Cat::Count_; ++i) { auto& k = settings.cat[i]; o << "  " << CatName((Cat)i) << ": " << (k.on ? "on" : "off") << (k.sound ? " +sound" : "") << "\n"; }
    } else if (ParseOnOff(cmd, b)) { settings.enabled = b; touch(); o << "alerts: " << (b ? "on" : "off"); }
    else if (cmd == "clear") { Clear(); o << "alerts: cleared"; }
    else if (cmd == "test") {
        c = Cat::Ko; if (a.size() >= 2 && !ParseCat(a[1], c)) return "usage: /fpui alerts test [ko|debuff|loot|tell|craft|update]";
        switch (c) {
        case Cat::Ko: Push(c, "TECHLAR IS DOWN", "KO  .  Raise or Arise needed", "test:ko", now); break;
        case Cat::Debuff: Push(c, "PETRIFIED", "On you  .  Stona or Remedy", "test:debuff", now); break;
        case Cat::Loot: Push(c, "RARE DROP", "Rem's Tale Chapter 7  .  pool 4:42", "test:loot", now); break;
        case Cat::Tell: Push(c, "TELL  .  WINDY", "Can I have it? 1k ty", "test:tell", now); break;
        case Cat::Update: Push(c, "FARPLANEUI 9.9 IS OUT", "You have 1.0  .  /fpui update to download", "test:update", now); break;
        default: Push(c, "CRAFT ALL FINISHED", "12 made  .  out of crystals", "test:craft", now); break;
        }
        o << "alerts: test " << CatName(c);
    } else if (cmd == "pos" && a.size() >= 2) { settings.pos = (a[1] == "centre" || a[1] == "center") ? Pos::Centre : Pos::Top; touch(); o << "alerts: position " << (settings.pos == Pos::Top ? "top" : "centre"); }
    else if (cmd == "min" && a.size() >= 2 && ParseFloat(a[1], f)) { settings.minShow = Clamp(f, 1.f, 6.f); touch(); o << "alerts: minimum " << settings.minShow << " s"; }
    else if (cmd == "sound" && a.size() >= 2 && ParseOnOff(a[1], b)) { for (auto& k : settings.cat) k.sound = b; touch(); o << "alerts: all sounds " << (b ? "on" : "off"); }
    else if (cmd == "esc" && a.size() >= 2 && ParseOnOff(a[1], b)) { settings.escDismiss = b; touch(); o << "alerts: Esc dismiss " << (b ? "on" : "off"); }
    else if (ParseCat(cmd, c) && a.size() >= 2) {
        auto& k = settings.cat[(int)c];
        if (a[1] == "sound" && a.size() >= 3 && ParseOnOff(a[2], b)) { k.sound = b; touch(); o << "alerts: " << CatName(c) << " sound " << (b ? "on" : "off"); }
        else if (ParseOnOff(a[1], b)) { k.on = b; touch(); o << "alerts: " << CatName(c) << " " << (b ? "on" : "off"); }
        else return "usage: /fpui alerts <cat> on|off | <cat> sound on|off";
    } else return "usage: /fpui alerts [on|off|list|test [cat]|clear|pos top|centre|min <s>|sound on|off|esc on|off|<cat> on|off|<cat> sound on|off]";
    return o.str();
}
void Center::Preview(Cat c) {
    const bool enabled = settings.enabled;
    const bool on = settings.cat[(int)c].on;
    settings.enabled = true;
    settings.cat[(int)c].on = true;
    Command(std::string("test ") + CatName(c), -1.0);
    settings.cat[(int)c].on = on;
    settings.enabled = enabled;
}
void Center::Save(const Setter& set) const {
    char b[16];
    set("alerts.enabled", settings.enabled ? "1" : "0");
    set("alerts.pos", settings.pos == Pos::Top ? "top" : "centre");
    std::snprintf(b, sizeof b, "%.0f", settings.topY); set("alerts.topY", b);
    std::snprintf(b, sizeof b, "%.1f", settings.minShow); set("alerts.minShow", b);
    set("alerts.queuePills", settings.queuePills ? "1" : "0");
    set("alerts.escDismiss", settings.escDismiss ? "1" : "0");
    for (int i = 0; i < (int)Cat::Count_; ++i) {
        const std::string k = std::string("alerts.") + CatName((Cat)i);
        set(k.c_str(), settings.cat[i].on ? "1" : "0"); set((k + ".sound").c_str(), settings.cat[i].sound ? "1" : "0");
        std::snprintf(b, sizeof b, "%.1f", settings.cat[i].duration); set((k + ".duration").c_str(), b);
    }
}
void Center::Load(const Getter& get) {
    bool b; float f;
    if (const char* v = get("alerts.enabled"))    if (ParseOnOff(v, b)) settings.enabled = b;
    if (const char* v = get("alerts.pos"))        settings.pos = (std::string(v) == "top") ? Pos::Top : Pos::Centre;
    if (const char* v = get("alerts.topY"))       if (ParseFloat(v, f)) settings.topY = Clamp(f, 0.f, 1000.f);
    if (const char* v = get("alerts.minShow"))    if (ParseFloat(v, f)) settings.minShow = Clamp(f, 1.f, 6.f);
    if (const char* v = get("alerts.queuePills")) if (ParseOnOff(v, b)) settings.queuePills = b;
    if (const char* v = get("alerts.escDismiss")) if (ParseOnOff(v, b)) settings.escDismiss = b;
    for (int i = 0; i < (int)Cat::Count_; ++i) {
        const std::string k = std::string("alerts.") + CatName((Cat)i);
        if (const char* v = get(k.c_str()))                    if (ParseOnOff(v, b)) settings.cat[i].on = b;
        if (const char* v = get((k + ".sound").c_str()))       if (ParseOnOff(v, b)) settings.cat[i].sound = b;
        if (const char* v = get((k + ".duration").c_str()))    if (ParseFloat(v, f)) settings.cat[i].duration = Clamp(f, 1.f, 15.f);
    }
}

} // namespace farplaneui::ember::usab::alerts
