// usability/src/ember_session.h
// Item 8: (a) Esc closes the top FarplaneUI layer, one per press, before the game's own Esc handling.
//         (b) Per-character memory: positions, collapsed state, open rail panels, active layout, tour_done,
//             and display (palette, shapes, UI scale, font); saved debounced / on zone out / on unload,
//             restored on login and on every zone in.
// Mockup: usability/mockups/esc_persist.png
//
// HOW ESC IS INTERCEPTED (see USABILITY.md §8.1): IKeyboard::AddCallback(..., nullptr, nullptr, KeyboardCb).
// On WM_KEYDOWN of VK_ESCAPE, when EscStack::WouldHandle() is true and the chat line is closed, the hook
// queues a Handle() and returns TRUE (the game never sees that press). If none of our layers is open, Esc
// is not swallowed and the game handles it as usual: in FFXI, Esc only clears or closes open game menus,
// it never opens one. When both a FarplaneUI layer and a game menu are open, ours close first (one layer
// per press), then Esc reaches the game. Do not use `/bind escape` and do not filter DirectInput Esc.
#pragma once

#include "ember_usab_common.h"

namespace farplaneui::ember::usab::session {

// ---------------------------------------------------------------- Esc
class EscStack {
public:
    // Layers in priority order (lower number = closed first). Within the same priority the most recently
    // opened one goes first (tracked from isOpen() transitions, or newest() for the rail).
    struct Layer {
        std::string id; int prio = 50;
        std::function<bool()> isOpen;
        std::function<bool()> close;         // returns true if it closed something
        std::function<std::string()> newest; // optional: for multi-item layers (the rail) — for diagnostics
        double openedAt = 0.0; bool wasOpen = false;
    };
    bool enabled = true;

    void Add(const std::string& id, int prio, std::function<bool()> isOpen, std::function<bool()> close);
    void Update(double now);                 // once per frame: records open transitions
    bool WouldHandle() const;                // something of ours is open
    bool Handle();                           // close exactly one layer; false = let the game have Esc
    std::string Describe() const;            // "/fpui esc list"
private:
    std::vector<Layer> v_;
};

// ---------------------------------------------------------------- character
struct CharKey {
    std::string name;      // "Eriwyn"
    uint32_t    serverId = 0;
    bool Valid() const { return !name.empty() && serverId != 0; }
    std::string Folder() const;   // "Eriwyn_0001A2B3"
};

// Flat "key=value" file with '#' comments. Missing file = empty map (first login for that character).
bool ReadKv(const std::string& path, Kv& out);
bool WriteKv(const std::string& path, const Kv& kv, const char* header);
bool EnsureDir(const std::string& dir);    // creates <install>\config\farplaneui\<Folder>\ (VERIFY: CreateDirectoryA chain)

class Memory {
public:
    std::function<void(Kv& out)>      capture;   // layout + rail + collapsed + active layout + tour_done
    std::function<void(const Kv& in)> apply;
    std::function<void(const std::string&)> log; // chat / debug line (quiet by default)
    std::string baseDir;                          // <install>\config\farplaneui\   (VERIFY)
    float debounce = 1.f;                         // seconds after the last change
    float zoneRestoreDelay = 0.5f;                // reopen panels this long after zone-in (the client redraws first)
    bool  enabled = true;

    void OnLogin(const CharKey& c, double now);   // load + apply (once the name is known)
    void OnZoneOut(double now);                   // save now (packet 0x00B)
    void OnZoneIn(double now);                    // schedule a re-apply of open panels (packet 0x00A)
    void OnUnload();                              // save now
    void MarkDirty(double now) { dirtyAt_ = now; dirty_ = true; }
    void Update(double now);                      // debounced save + delayed zone re-apply

    bool Save();
    bool Load();                                  // read + apply
    bool Reset();                                 // delete the character's session values (file kept, emptied)
    std::string Path() const;                     // <baseDir><Folder>\session.ini
    const CharKey& Char() const { return char_; }

    // /fpui session [save|load|reset|where|on|off]
    std::string Command(const std::string& args, bool* changed = nullptr);
private:
    CharKey char_; Kv last_;
    bool dirty_ = false; double dirtyAt_ = 0.0; double reapplyAt_ = -1.0;
};

} // namespace farplaneui::ember::usab::session
