// usability/src/ember_profiles.cpp — see ember_profiles.h
#include "ember_profiles.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace farplaneui::ember::usab::profiles {
namespace st = farplaneui::ember::style;

bool Store::ValidName(const std::string& n) {
    if (n.empty() || n.size() > 24) return false;
    for (char c : n) if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
    return true;
}
bool Store::Save(const std::string& name0) {
    const std::string name = Lower(name0); if (!ValidName(name)) return false;
    Kv k; capture_(k); p_[name] = std::move(k); active_ = name; return true;
}
bool Store::Load(const std::string& name0, bool manual) {
    const std::string name = Lower(name0); auto it = p_.find(name); if (it == p_.end()) return false;
    before_.clear(); capture_(before_); haveBefore_ = true;
    apply_(it->second); active_ = name; if (manual) pinned_ = true;
    if (onLoaded) onLoaded(name, KeyCount(name));
    return true;
}
bool Store::Remove(const std::string& name) { const bool ok = p_.erase(Lower(name)) > 0; if (ok && active_ == Lower(name)) active_.clear(); return ok; }
bool Store::Rename(const std::string& a, const std::string& b) {
    auto it = p_.find(Lower(a)); if (it == p_.end() || !ValidName(Lower(b)) || p_.count(Lower(b))) return false;
    p_[Lower(b)] = std::move(it->second); p_.erase(it); if (active_ == Lower(a)) active_ = Lower(b);
    for (auto& r : rules) if (r.layout == Lower(a)) r.layout = Lower(b);
    return true;
}
bool Store::Undo() { if (!haveBefore_) return false; apply_(before_); haveBefore_ = false; active_.clear(); return true; }
std::vector<std::string> Store::Names() const { std::vector<std::string> n; for (auto& kv : p_) n.push_back(kv.first); return n; }
size_t Store::KeyCount(const std::string& name) const {
    auto it = p_.find(name); if (it == p_.end()) return 0;
    size_t n = 0; for (auto& kv : it->second) if (kv.first.size() > 2 && kv.first.compare(kv.first.size() - 2, 2, ".x") == 0) ++n;   // panels = keys ending in ".x"
    return n;
}

bool Store::AutoPick(const Context& ctx, bool zoneChanged) {
    if (!autoEnabled) return false;
    if (zoneChanged) pinned_ = false;
    if (pinned_) return false;
    const std::string zid = std::to_string(ctx.zoneId);
    for (auto& r : rules) if (r.kind == Rule::Kind::Zone && (r.match == zid || (r.match == "mog" && ctx.inMogHouse))) { if (r.layout != active_) Load(r.layout, false); return true; }
    for (auto& r : rules) if (r.kind == Rule::Kind::Job && (r.match == ctx.job || r.match == "*")) { if (r.layout != active_) Load(r.layout, false); return true; }
    return false;
}
void Store::OnJobChange(const Context& ctx) { AutoPick(ctx, false); }
void Store::OnZoneChange(const Context& ctx) { AutoPick(ctx, true); }

std::string Store::Command(const std::string& args, const Context& ctx) {
    const auto a = Split(args); std::ostringstream o; bool b;
    const std::string c = a.empty() ? "list" : Lower(a[0]);
    auto need = [&](size_t n) { return a.size() >= n; };
    if (c == "list") {
        o << "layouts:"; for (auto& n : Names()) o << " " << n << (n == active_ ? "*" : ""); if (p_.empty()) o << " (none yet: /fpui layout save <name>)";
        o << "  | auto " << (autoEnabled ? "on" : "off");
    } else if (c == "open") { popover = true; o << "layouts: popover open"; }
    else if (c == "save" && need(2)) { if (!Save(a[1])) return "layouts: names are 1-24 letters, digits, - or _"; o << "layouts: saved '" << Lower(a[1]) << "'"; }
    else if (c == "load" && need(2)) { if (!Load(a[1])) return "layouts: no layout '" + a[1] + "' (/fpui layout list)"; o << "layouts: loaded '" << Lower(a[1]) << "'"; }
    else if ((c == "delete" || c == "remove") && need(2)) { if (!Remove(a[1])) return "layouts: no layout '" + a[1] + "'"; o << "layouts: deleted '" << Lower(a[1]) << "'"; }
    else if (c == "rename" && need(3)) { if (!Rename(a[1], a[2])) return "layouts: rename failed (missing, bad name or already exists)"; o << "layouts: renamed to '" << Lower(a[2]) << "'"; }
    else if (c == "undo") { if (!Undo()) return "layouts: nothing to undo"; o << "layouts: back to the previous layout"; }
    else if (c == "auto") {
        const std::string s = need(2) ? Lower(a[1]) : "list";
        if (ParseOnOff(s, b)) { autoEnabled = b; o << "layouts: auto-switch " << (b ? "on" : "off"); if (b) AutoPick(ctx, true); }
        else if (s == "clear") { rules.clear(); o << "layouts: auto rules cleared"; }
        else if (s == "job" && need(4)) {
            std::string j = a[2]; for (auto& ch : j) ch = (char)std::toupper((unsigned char)ch);
            if (j == "HERE") j = ctx.job;
            rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const Rule& r) { return r.kind == Rule::Kind::Job && r.match == j; }), rules.end());
            rules.push_back({ Rule::Kind::Job, j, Lower(a[3]) }); o << "layouts: job " << j << " -> " << Lower(a[3]);
        } else if (s == "zone" && need(4)) {
            std::string z = Lower(a[2]); if (z == "here") z = std::to_string(ctx.zoneId);
            rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const Rule& r) { return r.kind == Rule::Kind::Zone && r.match == z; }), rules.end());
            rules.push_back({ Rule::Kind::Zone, z, Lower(a[3]) }); o << "layouts: zone " << (z == std::to_string(ctx.zoneId) && !ctx.zoneName.empty() ? ctx.zoneName : z) << " -> " << Lower(a[3]);
        } else {
            o << "layouts: auto " << (autoEnabled ? "on" : "off") << "\n";
            for (auto& r : rules) o << "  " << (r.kind == Rule::Kind::Zone ? "zone " : "job  ") << r.match << " -> " << r.layout << "\n";
        }
    }
    else if (a.size() == 1 && p_.count(c)) { Load(c); o << "layouts: loaded '" << c << "'"; }
    else return "usage: /fpui layout [list|<name>|load|save|delete <name>|rename <a> <b>|undo|open|auto on|off|auto job <JOB> <name>|auto zone <id|here|mog> <name>|auto clear]";
    return o.str();
}

void Store::SaveFile(const Setter& set) const {
    std::string names; for (auto& kv : p_) { if (!names.empty()) names += ","; names += kv.first; }
    set("profiles", names);
    set("active", active_);
    for (auto& kv : p_) for (auto& e : kv.second) set(("profile." + kv.first + "." + e.first).c_str(), e.second);
    set("auto.enabled", autoEnabled ? "1" : "0");
    for (size_t i = 0; i < rules.size(); ++i)
        set(("auto.rule." + std::to_string(i)).c_str(), std::string(rules[i].kind == Rule::Kind::Zone ? "zone|" : "job|") + rules[i].match + "|" + rules[i].layout);
}
void Store::LoadFile(const Getter& get, const std::vector<std::string>& allKeys) {
    p_.clear(); rules.clear();
    for (auto& k : allKeys) {
        if (k.rfind("profile.", 0) != 0) continue;
        const size_t dot = k.find('.', 8); if (dot == std::string::npos) continue;
        const char* v = get(k.c_str()); if (v) p_[k.substr(8, dot - 8)][k.substr(dot + 1)] = v;
    }
    if (const char* v = get("active")) active_ = v;
    bool b; if (const char* v = get("auto.enabled")) if (ParseOnOff(v, b)) autoEnabled = b;
    for (int i = 0; i < 64; ++i) {
        const char* v = get(("auto.rule." + std::to_string(i)).c_str()); if (!v) break;
        std::string s = v; const size_t p1 = s.find('|'), p2 = s.find('|', p1 + 1); if (p1 == std::string::npos || p2 == std::string::npos) continue;
        rules.push_back({ s.substr(0, p1) == "zone" ? Rule::Kind::Zone : Rule::Kind::Job, s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1) });
    }
}

bool Store::WantsMouse(const Input& in) const { return popover && in.mouse.x >= a_.x && in.mouse.x < b_.x && in.mouse.y >= a_.y && in.mouse.y < b_.y; }

// Popover: see profiles.png left. Rows: name (Cinzel), "N panels", rule chip, Load / Active. Footer: name + Save current, auto toggle.
void Store::DrawPopover(Pen* dl, const Input& in) {
    if (!popover || !dl) return;
    const float k = in.scale; ImFont* fh = st::HeaderFont(); ImFont* fb = st::BodyFont(true); ImFont* f = st::BodyFont();
    const auto names = Names(); const float W = std::floor(340 * k), rowH = std::floor(46 * k), hh = std::floor(40 * k);
    const float H = hh + std::max<size_t>(names.size(), 1) * (rowH + 4 * k) + std::floor(118 * k);
    a_ = ImVec2(std::floor(in.screenW * 0.5f + 180 * k), std::floor(110 * k)); b_ = ImVec2(a_.x + W, a_.y + H);
    auto hit = [&](ImVec2 p, ImVec2 q) { return in.mouseClicked && in.mouse.x >= p.x && in.mouse.x < q.x && in.mouse.y >= p.y && in.mouse.y < q.y; };
    st::DrawGlass(dl, a_, b_, std::floor(10 * k));
    DrawIcon(dl, UIcon::Layers, ImVec2(a_.x + 14 * k, a_.y + hh * 0.5f - 8 * k), std::floor(16 * k), st::Alloy(0.78f));
    st::DrawText(dl, ImVec2(a_.x + 38 * k, a_.y + hh * 0.5f), "LAYOUTS", fh, 14 * k, st::Alloy(0.72f), "lm", false, 0.09f);
    const ImVec2 xA(b_.x - 28 * k, a_.y + hh * 0.5f - 7 * k); DrawIcon(dl, UIcon::Close, xA, std::floor(14 * k), st::Alloy(0.7f));
    if (hit(xA, ImVec2(xA.x + 14 * k, xA.y + 14 * k))) { popover = false; return; }
    float y = a_.y + hh + 8 * k;
    std::string loadMe;
    for (auto& n : names) {
        const ImVec2 ra(a_.x + 10 * k, y), rb(b_.x - 10 * k, y + rowH); const bool act = n == active_;
        if (act) st::DrawGlow(dl, ra, rb, 8 * k, st::kEmberHot, 0.25f);
        dl->AddRectFilled(ra, rb, act ? st::WithAlpha(st::kEmber, 0.16f) : st::RGBA(11, 13, 28, 215), 8 * k);
        dl->AddRect(ra, rb, act ? st::WithAlpha(st::kEmber, 0.9f) : st::Alloy(0.5f, 0.35f), 8 * k);
        std::string up = n; for (auto& ch : up) ch = (char)std::toupper((unsigned char)ch);
        st::DrawText(dl, ImVec2(ra.x + 12 * k, y + 15 * k), up.c_str(), fh, 12.5f * k, act ? st::kEmberHot : st::kIvory, "lm", false, 0.09f);
        char sub[48]; std::snprintf(sub, sizeof sub, "%zu panels", KeyCount(n)); st::DrawText(dl, ImVec2(ra.x + 12 * k, y + 33 * k), sub, f, 9.5f * k, st::kMuted, "lm");
        const ImVec2 bA(rb.x - 86 * k, y + 11 * k), bB(rb.x - 10 * k, rb.y - 11 * k);
        if (act) { dl->AddRectFilled(bA, bB, st::WithAlpha(st::kEmber, 0.95f), 6 * k); st::DrawText(dl, ImVec2((bA.x + bB.x) * 0.5f, (bA.y + bB.y) * 0.5f), "Active", fb, 10.5f * k, st::RGBA(0x2A, 0x14, 0x08), "mm"); }
        else { dl->AddRect(bA, bB, st::Alloy(0.62f, 0.7f), 6 * k); st::DrawText(dl, ImVec2((bA.x + bB.x) * 0.5f, (bA.y + bB.y) * 0.5f), "Load", fb, 11 * k, st::Alloy(0.86f), "mm"); if (hit(bA, bB)) loadMe = n; }
        y += rowH + 4 * k;
    }
    if (!loadMe.empty()) Load(loadMe);
    y += 18 * k;
    const ImVec2 iA(a_.x + 12 * k, y), iB(b_.x - 150 * k, y + 30 * k), sA(b_.x - 142 * k, y), sB(b_.x - 12 * k, y + 30 * k);
    dl->AddRectFilled(iA, iB, st::kTrack, 6 * k); dl->AddRect(iA, iB, st::Alloy(0.62f, 0.7f), 6 * k);
    st::DrawText(dl, ImVec2(iA.x + 12 * k, (iA.y + iB.y) * 0.5f), nameBuf_.c_str(), f, 11 * k, st::kIvory, "lm");
    dl->AddRectFilled(sA, sB, st::WithAlpha(st::kEmber, 0.95f), 6 * k);
    DrawIcon(dl, UIcon::Save, ImVec2(sA.x + 12 * k, sA.y + 8 * k), std::floor(14 * k), st::RGBA(0x2A, 0x14, 0x08));
    st::DrawText(dl, ImVec2(sA.x + 32 * k, (sA.y + sB.y) * 0.5f), "Save current", fb, 11 * k, st::RGBA(0x2A, 0x14, 0x08), "lm");
    if (hit(sA, sB)) Save(nameBuf_);
    y += 42 * k;
    const ImVec2 cA(a_.x + 14 * k, y), cB(cA.x + 16 * k, y + 16 * k);
    dl->AddRect(cA, cB, st::Alloy(0.7f), 3 * k); if (autoEnabled) dl->AddRectFilled(ImVec2(cA.x + 3 * k, cA.y + 3 * k), ImVec2(cB.x - 3 * k, cB.y - 3 * k), st::kEmber, 2 * k);
    st::DrawText(dl, ImVec2(a_.x + 38 * k, y + 8 * k), "Switch automatically by job / zone", f, 10.5f * k, st::kIvory, "lm");
    if (hit(cA, ImVec2(b_.x, cB.y))) autoEnabled = !autoEnabled;
}

} // namespace farplaneui::ember::usab::profiles
