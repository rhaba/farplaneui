// usability/src/ember_session.cpp — see ember_session.h
#include "ember_session.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace farplaneui::ember::usab::session {

// ---------------------------------------------------------------- Esc
void EscStack::Add(const std::string& id, int prio, std::function<bool()> isOpen, std::function<bool()> close) {
    Layer l; l.id = id; l.prio = prio; l.isOpen = std::move(isOpen); l.close = std::move(close); v_.push_back(std::move(l));
    std::stable_sort(v_.begin(), v_.end(), [](const Layer& a, const Layer& b) { return a.prio < b.prio; });
}
void EscStack::Update(double now) {
    for (auto& l : v_) { const bool o = l.isOpen && l.isOpen(); if (o && !l.wasOpen) l.openedAt = now; l.wasOpen = o; }
}
bool EscStack::WouldHandle() const {
    if (!enabled) return false;
    for (auto& l : v_) if (l.isOpen && l.isOpen()) return true;
    return false;
}
bool EscStack::Handle() {
    if (!enabled) return false;
    Layer* best = nullptr;
    for (auto& l : v_) {
        if (!(l.isOpen && l.isOpen())) continue;
        if (!best || l.prio < best->prio || (l.prio == best->prio && l.openedAt > best->openedAt)) best = &l;
    }
    return best && best->close && best->close();
}
std::string EscStack::Describe() const {
    std::ostringstream o; o << "esc: " << (enabled ? "on" : "off") << "  (top first)";
    for (auto& l : v_) o << "\n  " << l.prio << "  " << l.id << ((l.isOpen && l.isOpen()) ? "  [open]" : "");
    return o.str();
}

// ---------------------------------------------------------------- files
std::string CharKey::Folder() const { char b[16]; std::snprintf(b, sizeof b, "_%08X", serverId); return name + b; }

bool ReadKv(const std::string& path, Kv& out) {
    std::ifstream f(path); if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const size_t eq = line.find('='); if (eq == std::string::npos) continue;
        out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return true;
}
bool WriteKv(const std::string& path, const Kv& kv, const char* header) {
    const std::string tmp = path + ".tmp";
    { std::ofstream f(tmp, std::ios::trunc); if (!f) return false;
      if (header) f << "# " << header << "\n";
      for (auto& e : kv) f << e.first << "=" << e.second << "\n"; }
#ifdef _WIN32
    return MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;   // atomic-ish: never a half-written file
#else
    std::remove(path.c_str()); return std::rename(tmp.c_str(), path.c_str()) == 0;
#endif
}
bool EnsureDir(const std::string& dir) {
#ifdef _WIN32
    std::string cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur += dir[i];
        if ((dir[i] == '\\' || dir[i] == '/') && cur.size() > 3) CreateDirectoryA(cur.c_str(), nullptr);   // ignore "already exists"
    }
    CreateDirectoryA(dir.c_str(), nullptr);
    const DWORD a = GetFileAttributesA(dir.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    (void)dir; return true;
#endif
}

// ---------------------------------------------------------------- memory
std::string Memory::Path() const { return baseDir + char_.Folder() + "\\session.ini"; }
bool Memory::Save() {
    if (!enabled || !char_.Valid() || !capture) return false;
    Kv kv; capture(kv); if (kv == last_) { dirty_ = false; return true; }
    if (!EnsureDir(baseDir + char_.Folder())) { if (log) log("session: cannot create " + baseDir + char_.Folder()); return false; }
    const bool ok = WriteKv(Path(), kv, "FarplaneUI per-character session (written by the plugin; safe to delete)");
    if (ok) { last_ = kv; dirty_ = false; }
    return ok;
}
bool Memory::Load() {
    if (!char_.Valid() || !apply) return false;
    Kv kv; if (!ReadKv(Path(), kv)) return false;   // first login: keep the defaults
    apply(kv); last_ = kv; return true;
}
bool Memory::Reset() {
    if (!char_.Valid()) return false;
    last_.clear();
    if (apply) apply(Kv{});                                            // layout defaults + global display defaults
    return WriteKv(Path(), Kv{}, "FarplaneUI per-character session (reset)");
}
void Memory::OnLogin(const CharKey& c, double now) {
    if (c.name == char_.name && c.serverId == char_.serverId) return;   // same character (zone, reload)
    if (char_.Valid()) Save();                                         // character switch: save the old one first
    char_ = c; last_.clear();
    if (enabled) {
        if (Load()) { if (log) log("session: restored layout for " + c.name); }
        else if (apply) apply(Kv{});                                   // no file yet: global display defaults, stock layout
    }
    reapplyAt_ = now + zoneRestoreDelay;
}
void Memory::OnZoneOut(double) { Save(); }
void Memory::OnZoneIn(double now) { reapplyAt_ = now + zoneRestoreDelay; }
void Memory::OnUnload() { Save(); }
void Memory::Update(double now) {
    if (dirty_ && now - dirtyAt_ >= debounce) Save();
    if (reapplyAt_ >= 0.0 && now >= reapplyAt_) { reapplyAt_ = -1.0; if (enabled && apply && !last_.empty()) apply(last_); }   // re-open panels after zoning
}
std::string Memory::Command(const std::string& args, bool* changed) {
    const auto a = Split(Lower(args)); const std::string c = a.empty() ? "where" : a[0]; bool b;
    if (c == "save") return Save() ? "session: saved " + Path() : "session: not saved (character not known yet?)";
    if (c == "load") return Load() ? "session: loaded " + Path() : "session: nothing saved for this character yet";
    if (c == "reset") return Reset() ? "session: cleared for " + char_.name + " (defaults apply after /fpui edit reset all)" : "session: no character yet";
    if (c == "where") return char_.Valid() ? "session: " + Path() : "session: waiting for the character name";
    if (ParseOnOff(c, b)) { enabled = b; if (changed != nullptr) *changed = true; return std::string("session: per-character memory ") + (b ? "on" : "off"); }
    return "usage: /fpui session [where|save|load|reset|on|off]";
}

} // namespace farplaneui::ember::usab::session
