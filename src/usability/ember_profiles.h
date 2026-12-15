// usability/src/ember_profiles.h
// Item 4: named layout profiles. A profile is a snapshot of every LAYOUT key: edit::Layout (position, size,
// per-panel scale, collapsed), rail side / order / width / open. Display settings (palette, scale, font) and
// alert settings are NOT part of a layout. Save and load by command so a macro or /bind switches them.
// Optional auto-switch by job or zone (off by default). Mockup: usability/mockups/profiles.png
//
// Storage: per character, next to the session file (ember_session):  <charDir>\layouts.ini
//   profiles=solo,party,crafting
//   profile.party.layout.party.x=...   (every captured key, prefixed "profile.<name>.")
//   auto.enabled=0   auto.rule.0=zone|235|crafting   auto.rule.1=job|WHM|party
#pragma once

#include "ember_usab_common.h"

namespace farplaneui::ember::usab::profiles {

struct Rule {
    enum class Kind { Job, Zone } kind = Kind::Job;
    std::string match;      // job: "WHM" (main job abbreviation, upper case). zone: numeric id as text, or "mog" (any Mog House)
    std::string layout;     // profile name
};

struct Context {             // filled by the plugin when it routes a command (for "here" / "job" shorthands)
    std::string job;         // "WHM"
    uint16_t    zoneId = 0;
    std::string zoneName;    // "Bastok Markets"
    bool        inMogHouse = false;   // VERIFY: IPlayer / zone flags
};

class Store {
public:
    using Capture = std::function<void(Kv& out)>;          // fill with the current layout keys
    using Apply   = std::function<void(const Kv& in)>;     // apply layout keys (animate panels that move)
    Store(Capture c, Apply a) : capture_(std::move(c)), apply_(std::move(a)) {}

    bool Save(const std::string& name);                    // overwrite allowed (the popover confirms first)
    bool Load(const std::string& name, bool manual = true);
    bool Remove(const std::string& name);
    bool Rename(const std::string& from, const std::string& to);
    bool Undo();                                           // back to the layout before the last Load
    std::vector<std::string> Names() const;
    const std::string& Active() const { return active_; }
    size_t KeyCount(const std::string& name) const;

    // Auto-switch. Zone rules win over job rules. A manual Load pins that layout until the next zone change.
    bool autoEnabled = false;
    std::vector<Rule> rules;
    void OnJobChange(const Context& ctx);
    void OnZoneChange(const Context& ctx);

    // /fpui layout [list|<name>|load <name>|save <name>|delete <name>|rename <a> <b>|undo|auto on|off|auto job <JOB> <name>|auto zone <id|here|mog> <name>|auto clear|auto list]
    std::string Command(const std::string& args, const Context& ctx);

    void SaveFile(const Setter& set) const;                // the whole store (profiles + rules)
    void LoadFile(const Getter& get, const std::vector<std::string>& allKeys);   // allKeys: every key present in the file

    std::function<void(const std::string& name, size_t panels)> onLoaded;   // e.g. a small Normal toast via alerts

    // Popover (edit toolbar "Layouts" or /fpui layout open). Draw-list only.
    bool popover = false;
    void DrawPopover(Pen* dl, const Input& in);
    bool OnEsc() { if (!popover) return false; popover = false; return true; }
    bool WantsMouse(const Input& in) const;

private:
    Capture capture_; Apply apply_;
    std::map<std::string, Kv> p_;
    std::string active_;
    Kv before_; bool haveBefore_ = false;
    bool pinned_ = false;
    ImVec2 a_{0, 0}, b_{0, 0};
    std::string nameBuf_ = "new";   // VERIFY: text entry needs the plugin's char input (IGuiManager InputText or the key hook)
    static bool ValidName(const std::string& n);
    bool AutoPick(const Context& ctx, bool zoneChanged);
};

} // namespace farplaneui::ember::usab::profiles
