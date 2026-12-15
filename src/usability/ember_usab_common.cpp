// usability/src/ember_usab_common.cpp
#include "ember_usab_common.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace farplaneui::ember::usab {

Textures& GetTextures() { static Textures t; return t; }

void DrawIcon(Pen* dl, UIcon icon, ImVec2 p, float size, ImU32 tint) {
    const Textures& t = GetTextures();
    if (!t.icons || !dl) return;
    const int i = (int)icon, cx = i % 8, cy = i / 8;
    const float cw = 16.f / (float)t.iconsW, ch = 16.f / (float)t.iconsH;   // UVs are resolution independent
    p = Floor(p); const float s = std::floor(size);
    dl->AddImage(t.icons, p, ImVec2(p.x + s, p.y + s), ImVec2(cx * cw, cy * ch), ImVec2((cx + 1) * cw, (cy + 1) * ch), tint);
}

std::vector<std::string> Split(const std::string& s) {
    std::vector<std::string> out; std::string cur; bool q = false;
    for (char c : s) {
        if (c == '"') { q = !q; continue; }
        if (!q && std::isspace((unsigned char)c)) { if (!cur.empty()) { out.push_back(cur); cur.clear(); } continue; }
        cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
std::string Lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string Join(const std::vector<std::string>& a, size_t from, const char* sep) {
    std::string o; for (size_t i = from; i < a.size(); ++i) { if (i > from) o += sep; o += a[i]; } return o;
}
bool ParseOnOff(const std::string& s0, bool& out) {
    const std::string s = Lower(s0);
    if (s == "on" || s == "1" || s == "true" || s == "yes")  { out = true;  return true; }
    if (s == "off" || s == "0" || s == "false" || s == "no") { out = false; return true; }
    return false;
}
bool ParseFloat(const std::string& s, float& out) {
    if (s.empty()) return false; char* e = nullptr; std::string t = s;
    if (!t.empty() && t.back() == '%') { t.pop_back(); float v = std::strtof(t.c_str(), &e); if (e == t.c_str()) return false; out = v / 100.f; return true; }
    if (!t.empty() && (t.back() == 'x' || t.back() == 'X')) t.pop_back();
    float v = std::strtof(t.c_str(), &e); if (e == t.c_str()) return false; out = v; return true;
}

} // namespace farplaneui::ember::usab
