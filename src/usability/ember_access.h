// usability/src/ember_access.h
// Item 5: colour-blind palettes (deuteranopia / protanopia / tritanopia) for HP / MP / TP, buffs and debuffs,
// enmity and loot tiers; shape cues so colour is never the only signal; global UI scale, per-panel scale
// (stored in edit::Layout) and a text-size step.  Mockup: usability/mockups/accessibility.png
// Palette values are generated/checked by usability/tools/palettes.py (Machado 2009 CVD simulation, CIE76 dE).
// Keep the two in sync. The DEFAULT palette is exactly the existing style tokens.
#pragma once

#include "ember_usab_common.h"

namespace farplaneui::ember::usab::edit { class Layout; }

namespace farplaneui::ember::usab::access {

enum class Palette { Default = 0, Deuteranopia, Protanopia, Tritanopia, Count_ };

struct Colors {
    ImU32 hp, hpLow, mp, tp;          // party / self bars and the TP number
    ImU32 buff, debuff;               // status icon borders (and the alert banner for "debuff on you")
    ImU32 enmHigh, enmMed, enmLow;    // enmity marks
    ImU32 lootRare, lootEx, lootCommon;
};

// Shape cue per meaning (baked masks in usab_icons: sh_*). Drawn at the icon's top-right corner, 48% of its size.
enum class Cue { Buff, Debuff, EnmHigh, EnmMed, EnmLow, LootRare, LootEx, LootCommon };
UIcon CueIcon(Cue c);

const Colors& Get();                  // active palette. Call sites replace style::kEmber (HP), kAether (MP), etc.
const Colors& Of(Palette p);
Palette Current();
const char* Name(Palette p);          // "default", "deut", "prot", "trit"
bool ParsePalette(const std::string& s, Palette& out);   // default|deut|deuteranopia|prot|protanopia|trit|tritanopia

// Shapes default ON with a colour-blind palette and OFF with the default one, unless the user set them.
bool  Shapes();
float UiScale();                      // 0.75 .. 1.5, multiplies every panel size (positions are not scaled)
float TextScale();                    // 0.9 small, 1.0 normal, 1.15 large, 1.3 x-large. Applied in style::DrawText (see USABILITY.md 5.3)

void SetPalette(Palette p);
void SetShapes(int onOffAuto);        // 1 on, 0 off, -1 auto (follow the palette)
void SetUiScale(float s);
void SetTextScale(float s);

// Draw a shape cue on top of an icon (rect a..b). Dark backing disc + tinted mask. No-op when Shapes() is false.
void DrawCue(Pen* dl, Cue c, ImVec2 iconA, ImVec2 iconB, ImU32 col);

// /fpui palette default|deut|prot|trit|shapes on|off|auto
// /fpui scale <0.75-1.5> | /fpui scale <panel> <0.75-1.5> | /fpui scale reset
// /fpui font small|normal|large|xl|<0.9-1.3>
std::string CommandPalette(const std::string& args);
std::string CommandScale(const std::string& args, edit::Layout& layout);
std::string CommandFont(const std::string& args);

void Save(const Setter& set);         // display.palette, display.shapes, display.uiScale, display.textScale
void Load(const Getter& get);
// Live values are per-character (session.ini). The INI [ember_dock.display] keys are the defaults for a new character.
bool Dirty();
void ClearDirty();

// DISPLAY card (edit toolbar "Display", or /fpui display). Draw-list only. Returns true while open.
class Panel {
public:
    bool Open() const { return open_; }
    void SetOpen(bool o) { open_ = o; }
    void Toggle() { open_ = !open_; }
    bool OnEsc() { if (!open_) return false; open_ = false; return true; }
    void Draw(Pen* dl, const Input& in, edit::Layout& layout);   // handles its own clicks
    bool WantsMouse(const Input& in) const;
private:
    bool open_ = false; ImVec2 a_{0, 0}, b_{0, 0}; bool dragSlider_ = false;
};

} // namespace farplaneui::ember::usab::access
