// usability/src/ember_usab_common.h
// Shared bits for the usability pack (items 3-8): input frame, key/value store, baked textures, small parsers.
// Like ember_rail.h this uses ImDrawList + plain structs only; it never calls ImGui:: (Ashita plugins have no global ImGui).
// The plugin fills `Input` once per frame from IGuiManager / ImGuiIO and its own key hook.
#pragma once

#include "ember_style.h"
#include "usab_pen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace farplaneui::ember::usab {

// ---------------------------------------------------------------- input (pixels, not logical)
struct Input {
    float  screenW = 1920.f, screenH = 1080.f;
    float  scale   = 1.f;          // Theme::scale = screenH / 1080 (already includes nothing else)
    float  dt      = 0.016f;
    double now     = 0.0;          // seconds, monotonic
    ImVec2 mouse{-1.f, -1.f};
    bool   mouseDown = false, mouseClicked = false, mouseReleased = false;
    float  wheel = 0.f;            // +1 per notch up
    bool   shift = false, ctrl = false, alt = false;
    // keys pressed THIS frame (edge), filled by the plugin's key hook. Only the ones the pack uses.
    bool   keyLeft = false, keyRight = false, keyUp = false, keyDown = false, keyEnter = false;
    bool   chatOpen = false;       // the chat input line is open (typing): never act on keys. VERIFY source.
};

// ---------------------------------------------------------------- key/value (INI section or per-character file)
using Kv     = std::map<std::string, std::string>;
using Getter = std::function<const char*(const char* key)>;                       // nullptr = missing
using Setter = std::function<void(const char* key, const std::string& value)>;
inline Getter KvGetter(const Kv& kv) {
    return [&kv](const char* k) -> const char* { auto it = kv.find(k); return it == kv.end() ? nullptr : it->second.c_str(); };
}
inline Setter KvSetter(Kv& kv) { return [&kv](const char* k, const std::string& v) { kv[k] = v; }; }

// ---------------------------------------------------------------- baked textures (textures/usability/, @2x when scale >= 1.5)
// Icon sheet usab_icons.png: 16x16 white masks, 8 per row (usab_icons.json has the order). Tint in code.
enum class UIcon : int {
    Move = 0, Grid, Snap, Lock, Unlock, Reset, Done, Undo,
    Resize, Layers, Bookmark, Eye, Scale, Font, Save, Pin,
    Loot, Debuff, Ko, Tell, Bell, Sound, Mute, Help,
    Flag, Key, Close, Chev, User, Sword, Auto, Zone,
    ShCircle, ShTriangle, ShSquare, ShDiamond, ShDown, ShBars1, ShBars2, ShBars3,
    Count_
};
enum class Prio : int { Normal = 0, High, Critical, Count_ };

struct Textures {
    ImTextureID icons = 0;  int iconsW = 128, iconsH = 80;           // 8 x 5 cells of 16 (256 x 160 @2x)
    ImTextureID alertIcon[5] = {};                                    // alert_icon_{loot,debuff,ko,tell,bell}  24x24
    ImTextureID editFrame = 0;     // edit_frame_9slice      24x24 slice 8  (corner brackets, white mask)
    ImTextureID editChip = 0;      // edit_chip_9slice       24x20 slice 9  (ember, selected)
    ImTextureID editChipIdle = 0;  // edit_chip_idle_9slice  24x20 slice 9
    ImTextureID keycap = 0;        // keycap_9slice          24x24 slice 7
    ImTextureID resizeGrip = 0;    // resize_grip            12x12 (white mask; rotate via UVs)
    ImTextureID tourArrow[4] = {}; // up, down, left, right  16x10 / 10x16 (white mask)
    ImTextureID tourRing = 0;      // 48x48 (white mask)
    ImTextureID tourDotOn = 0, tourDotOff = 0;   // 6x6
    ImTextureID queuePip = 0;      // 8x8
    ImTextureID bannerAccent[3] = {};   // [Prio] 6x48, vertical 3-slice cap 8 (coloured)
    ImTextureID bannerRim[3] = {};      // [Prio] 32x32, 9-slice 11 (coloured), drawn over DrawGlass
};
Textures& GetTextures();

// Draw one 16 px icon from the sheet into a (size x size) square, tinted.
void DrawIcon(Pen* dl, UIcon icon, ImVec2 topLeft, float size, ImU32 tint);

// ---------------------------------------------------------------- helpers
std::vector<std::string> Split(const std::string& s);            // whitespace split, quotes keep spaces
std::string Lower(std::string s);
std::string Join(const std::vector<std::string>& a, size_t from, const char* sep = " ");
bool  ParseOnOff(const std::string& s, bool& out);                // on/off/1/0/true/false/yes/no
bool  ParseFloat(const std::string& s, float& out);
inline float Snap(float v, float step) { return step > 0.f ? std::floor(v / step + 0.5f) * step : v; }
inline float Clamp(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline ImVec2 Floor(ImVec2 p) { return ImVec2(std::floor(p.x), std::floor(p.y)); }

// Logical rect (1080p px). Multiply by Input::scale (and the panel scale) and floor to draw.
struct RectL { float x = 0, y = 0, w = 0, h = 0; };

} // namespace farplaneui::ember::usab
