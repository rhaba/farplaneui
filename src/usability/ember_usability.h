// usability/src/ember_usability.h
// Facade for the usability pack (items 3-8). The plugin owns ONE `Usability` next to its rail::Manager and:
//   Init(&rail, railRect)                         once, after the rail panels are registered
//   LoadGlobal(get) / SaveGlobal(set)             [ember_dock.usability] keys in theme_ember_dock.ini
//   Update(in)                                    every frame, before panels draw (after rail.Update)
//   panels draw using layout.PxMin/PxMax (or rail placements)
//   Draw(dl, in)                                  every frame, AFTER rail.Draw (top of z-order)
//   WantsMouse(in)                                OR into the existing Q4 mouse capture
//   OnEscKey()                                    from the keyboard hook (ember_usability_ashita.cpp)
//   Command(sub, args, ctx)                       for /fpui edit|layout|palette|scale|font|display|alerts|help|tour|esc|session
//   OnLogin / OnZoneOut / OnZoneIn / OnUnload     from packets 0x00A / 0x00B and plugin Release
// See usability/USABILITY.md and WIRING.md "Usability pack".
#pragma once

#include "ember_access.h"
#include "ember_alerts.h"
#include "ember_edit.h"
#include "ember_help.h"
#include "ember_profiles.h"
#include "ember_session.h"

namespace farplaneui::ember::usab {

class Usability {
public:
    Usability();

    edit::Layout        layout;
    edit::Editor        editor{ layout, nullptr };
    profiles::Store     profiles;
    access::Panel       display;
    alerts::Center      alerts;
    help::Tour          tour;
    help::Overlay       helpOverlay;
    session::EscStack   esc;
    session::Memory     memory;
    bool                autoTour = true;          // start the tour on a character's first load

    void Init(rail::Manager* rail, std::function<bool(const std::string&, ImVec2&, ImVec2&)> railRect);
    void RegisterDefaultPanels();                // dock modules, top strip, clock, alert anchor, rail panels

    void Update(const Input& in);
    void Draw(Pen* dl, const Input& in);
    bool WantsMouse(const Input& in) const;
    bool WantsEsc() const { return esc.WouldHandle(); }
    bool OnEscKey() { return esc.Handle(); }

    std::vector<std::string> Command(const std::string& sub, const std::string& args, const profiles::Context& ctx, bool* globalChanged = nullptr);
    static bool Handles(const std::string& sub);

    void SaveGlobal(const Setter& set) const;
    void LoadGlobal(const Getter& get);

    void OnLogin(const session::CharKey& c, double now);
    void OnZoneOut(double now) { memory.OnZoneOut(now); SaveProfiles(); }
    void OnZoneIn(double now, const profiles::Context& ctx) { memory.OnZoneIn(now); profiles.OnZoneChange(ctx); }
    void OnJobChange(const profiles::Context& ctx) { profiles.OnJobChange(ctx); }
    void OnUnload() { memory.OnUnload(); SaveProfiles(); }

    // Per-character layouts file: <baseDir><Folder>\layouts.ini (next to session.ini).
    std::string ProfilesPath() const;
    bool LoadProfiles();
    bool SaveProfiles() const;

private:
    rail::Manager* rail_ = nullptr;
    std::function<bool(const std::string&, ImVec2&, ImVec2&)> railRect_;
    double now_ = 0.0;
    float  lastScale_ = 1.f;
    void CaptureLayout(Kv& out) const;           // layout + rail (profiles)
    void ApplyLayout(const Kv& in);
    void CaptureSession(Kv& out) const;          // layout + rail + active layout + tour_done + display
    void ApplySession(const Kv& in);
    Kv   displayDefaults_;                       // [ember_dock.display] captured at LoadGlobal; fallback for new characters
};

} // namespace farplaneui::ember::usab
