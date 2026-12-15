// src/ember_style.h
// Unified Ember Glass tokens + draw helpers for FarplaneUI (Ashita v4 / ImGui).
// Included by ember.hpp (or farplaneui module headers). All linear sizes are
// pixels at 1080p; multiply by Theme::scale (screenH / 1080.f) before drawing.
//
// The mock-side mirror of these values is styleboard/ember_style.py — keep the
// two in sync. Mockups: styleboard/styleboard.png, before_after.png,
// full_ui_after.png, full_ui_split.png, party_zoom.png, chrome_preview.png.
//
// Rules:
//   - The accent (kEmber: ember in the Ember theme, crystal blue in Modern) is the only decorative one. Semantic
//     colours mean something
//     (aether = MP/magic, shield = defense, arcane = songs, vigor = regen/gains,
//     danger = debuffs / HP < 30% / losses).
//   - One metal (kAlloy: Ember Brass, or Modern's pale brass). Panel rims, slot lips, quest-icon rims,
//     Holtzman brackets/studs, the gil coin, the TP bar, the XP bar.
//   - One bloom: UI selection and world-FX halos share kBloom. World FX also
//     multiply by kWorld.gain and the combat-quiet alphas.
//   - Fonts: Cinzel = headers only, Inter = body, Oxanium = every number.
//     Oxanium figures are tabular by default (ImGui ignores OpenType tnum).
//     Ashita plugins have NO global ImGui:: - fonts load via IGuiManager. See FONT_FIX.md.
//
#pragma once

#include "imgui.h"
#include <cmath>

namespace farplaneui { struct Context; }
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// Round-corners flag: Ashita v4's bundled ImGui is 1.80+ (ImDrawFlags).
// Older forks used ImDrawCornerFlags_All. VERIFY imgui.h in the VS tree and
// keep this alias in one place.
#ifndef FP_ROUND_ALL
#  if defined(ImDrawFlags_RoundCornersAll)
#    define FP_ROUND_ALL ImDrawFlags_RoundCornersAll
#  elif defined(ImDrawCornerFlags_All)
#    define FP_ROUND_ALL ImDrawCornerFlags_All
#  else
#    define FP_ROUND_ALL 0
#  endif
#endif

namespace farplaneui::ember::style {

// ============================================================================
// Colour helpers
// ============================================================================
constexpr ImU32 RGBA(unsigned r, unsigned g, unsigned b, unsigned a = 255) {
    return IM_COL32(r, g, b, a);
}
inline ImU32 WithAlpha(ImU32 c, float a) {
    a = a < 0.f ? 0.f : (a > 1.f ? 1.f : a);
    return (c & 0x00FFFFFF) | (ImU32(a * 255.f + 0.5f) << 24);
}
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline int   LerpI(int a, int b, float t)    { return int(a + (b - a) * t + 0.5f); }
inline ImU32 LerpColor(ImU32 a, ImU32 b, float t) {
    auto ch = [](ImU32 c, int sh) { return int((c >> sh) & 0xFF); };
    return IM_COL32(
        LerpI(ch(a, IM_COL32_R_SHIFT), ch(b, IM_COL32_R_SHIFT), t),
        LerpI(ch(a, IM_COL32_G_SHIFT), ch(b, IM_COL32_G_SHIFT), t),
        LerpI(ch(a, IM_COL32_B_SHIFT), ch(b, IM_COL32_B_SHIFT), t),
        LerpI(ch(a, IM_COL32_A_SHIFT), ch(b, IM_COL32_A_SHIFT), t));
}

// ============================================================================
// Palette: the colours a dock theme sets. Two presets, Ember and Modern; UseDockTheme (ember.hpp) switches the
// current one. The k-names below read the current theme's colours, so every draw follows a switch at run time.
// ============================================================================
struct Palette {
    ImU32 glass, glassTop, glassBot;            // panel body and its gradient (see DrawGlass)
    ImU32 glassDeep, glassDeepTop, glassDeepBot; // cards, wells, slots
    ImU32 track;                                 // bar troughs, inputs
    ImU32 ivory, muted, dim;                     // primary text (the FFXI client's white), secondary text, hints
    ImU32 ember, emberLow, emberHot;             // the accent (selection, focus): pressed, glow core
    ImU32 sheen, shadow;                         // top highlight (apply with sheenA), drop shadow
    // Semantic: only when the colour carries meaning
    ImU32 aether;                                // MP, magic, recast ready
    ImU32 shield;                                // Holtzman, Protect, Phalanx, Blink
    ImU32 arcane;                                // songs, enhancing
    ImU32 vigor;                                 // regen, gains, success, inventory counts
    ImU32 danger;                                // debuffs, HP < 30%, loss
    ImU32 mpText;                                // party MP text (lifted for contrast: not aether on 11 px text)
    ImU32 mpLow;                                 // MP < 25% (use numB); <= 10% uses danger
    ImU32 hp, tp, xp;                            // HP, TP and XP bar fills
    ImU32 alloy[5];                              // the one metal, t = 0, .25, .5, .75, 1
};

// Ember: warm glass, Ember Brass, the ember accent.
inline constexpr Palette kEmberPalette{
    RGBA(0x14, 0x17, 0x29, 0xE0), RGBA(0x19, 0x1D, 0x33, 0xE6), RGBA(0x10, 0x12, 0x2A, 0xE6),
    RGBA(0x0E, 0x10, 0x20, 0xEB), RGBA(0x12, 0x14, 0x2A, 0xEB), RGBA(0x0B, 0x0D, 0x1C, 0xEB),
    RGBA(0x09, 0x0B, 0x16, 0xEB),
    RGBA(0xFF, 0xFF, 0xFF), RGBA(0xB5, 0xA9, 0x94), RGBA(0x8C, 0x82, 0x70),
    RGBA(0xD9, 0x77, 0x3A), RGBA(0xA9, 0x47, 0x1B), RGBA(0xFF, 0xB0, 0x67),
    RGBA(0xFF, 0xF0, 0xDC), RGBA(0x00, 0x00, 0x00, 0x73),
    RGBA(0x62, 0xC3, 0xC9), RGBA(0x5F, 0xA8, 0xE8), RGBA(0x9C, 0x84, 0xE6), RGBA(0x7C, 0xC9, 0xA0), RGBA(0xE5, 0x53, 0x3A),
    RGBA(0xA9, 0xE7, 0xEA), RGBA(0xFF, 0x84, 0x66),
    RGBA(0xD9, 0x77, 0x3A), RGBA(0xEA, 0xC7, 0x81), RGBA(0xE8, 0xC2, 0x7A),
    {RGBA(0x3A, 0x24, 0x10), RGBA(0x7E, 0x54, 0x24), RGBA(0xC0, 0x8A, 0x3E), RGBA(0xE8, 0xC2, 0x7A), RGBA(0xFF, 0xF0, 0xC8)}};

// Modern (the modern UI mockup, #44): deeper blue glass, pale brass, crystal blue accent; HP / MP / TP are the
// mockup's gradients' midpoints (HP #E05A32-#F37346, MP #2573C6-#3E92FF, TP #209590-#35C4BD), XP its gold. The metal
// is Ember Brass through tools/gen_modern_dock.py's brass mapping (#E8C27A -> the mockup's trim, #AEA690).
inline constexpr Palette kModernPalette{
    RGBA(0x0C, 0x15, 0x27, 0xE0), RGBA(0x10, 0x1B, 0x31, 0xE6), RGBA(0x08, 0x0E, 0x20, 0xE6),
    RGBA(0x07, 0x0D, 0x1C, 0xEB), RGBA(0x0B, 0x14, 0x26, 0xEB), RGBA(0x05, 0x0A, 0x17, 0xEB),
    RGBA(0x05, 0x09, 0x14, 0xEB),
    RGBA(0xFF, 0xFF, 0xFF), RGBA(0xA9, 0xB0, 0xBD), RGBA(0x73, 0x7A, 0x88),
    RGBA(0x5D, 0xA4, 0xCE), RGBA(0x2F, 0x6F, 0x99), RGBA(0x9F, 0xD3, 0xF2),
    RGBA(0xEA, 0xF4, 0xFF), RGBA(0x00, 0x00, 0x00, 0x73),
    RGBA(0x32, 0x83, 0xE2), RGBA(0x5F, 0xA8, 0xE8), RGBA(0x9C, 0x84, 0xE6), RGBA(0x7C, 0xC9, 0xA0), RGBA(0xE5, 0x53, 0x3A),
    RGBA(0xA9, 0xCD, 0xFB), RGBA(0xFF, 0x84, 0x66),
    RGBA(0xE9, 0x66, 0x3C), RGBA(0x2B, 0xAD, 0xA7), RGBA(0xF4, 0xB6, 0x56),
    {RGBA(0x2C, 0x29, 0x20), RGBA(0x5E, 0x58, 0x46), RGBA(0x90, 0x87, 0x6D), RGBA(0xAE, 0xA6, 0x90), RGBA(0xBF, 0xBB, 0xB0)}};

inline Palette gPalette = kEmberPalette; // the current dock theme's colours

inline const ImU32& kGlass        = gPalette.glass;
inline const ImU32& kGlassTop     = gPalette.glassTop;
inline const ImU32& kGlassBot     = gPalette.glassBot;
inline const ImU32& kGlassDeep    = gPalette.glassDeep;
inline const ImU32& kGlassDeepTop = gPalette.glassDeepTop;
inline const ImU32& kGlassDeepBot = gPalette.glassDeepBot;
inline const ImU32& kTrack        = gPalette.track;
inline const ImU32& kIvory        = gPalette.ivory;
inline const ImU32& kMuted        = gPalette.muted;
inline const ImU32& kDim          = gPalette.dim;
inline const ImU32& kEmber        = gPalette.ember;
inline const ImU32& kEmberLow     = gPalette.emberLow;
inline const ImU32& kEmberHot     = gPalette.emberHot;
inline const ImU32& kSheen        = gPalette.sheen;
inline const ImU32& kShadow       = gPalette.shadow;
inline const ImU32& kAether       = gPalette.aether;
inline const ImU32& kShield       = gPalette.shield;
inline const ImU32& kArcane       = gPalette.arcane;
inline const ImU32& kVigor        = gPalette.vigor;
inline const ImU32& kDanger       = gPalette.danger;
inline const ImU32& kMpText       = gPalette.mpText;
inline const ImU32& kMpLow        = gPalette.mpLow;
inline const ImU32& kHp           = gPalette.hp;
inline const ImU32& kTp           = gPalette.tp;
inline const ImU32& kXp           = gPalette.xp;
inline const ImU32 (&kAlloy)[5]   = gPalette.alloy;
constexpr float kAlloyPos[5] = { 0.f, 0.25f, 0.50f, 0.75f, 1.f };

inline ImU32 Alloy(float t, float a = 1.f) {
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    int i = 0;
    while (i < 3 && t > kAlloyPos[i + 1]) ++i;
    const float span = kAlloyPos[i + 1] - kAlloyPos[i];
    const float f = span > 0.f ? (t - kAlloyPos[i]) / span : 0.f;
    return WithAlpha(LerpColor(kAlloy[i], kAlloy[i + 1], f), a);
}

// ============================================================================
// Rim / bloom / world / motion
// ============================================================================
struct Rim {
    float radius      = 8.f;
    float radiusSmall = 6.f;   // slots, icons, small chips
    float outline     = 1.f;
    float shadowY     = 3.f;
    float shadowBlur  = 6.f;
    float shadowA     = 0.45f;
    float edgeTopT    = 0.78f, edgeTopA = 0.85f;
    float edgeBotT    = 0.38f, edgeBotA = 0.50f;
    float sheenA      = 0.16f, sheenWashA = 0.06f, sheenWashH = 0.45f;
    float innerPx     = 5.f,   innerA     = 0.38f;
};
inline constexpr Rim kRim{};

struct Bloom { float sigma = 6.f, strength = 0.45f; };
inline constexpr Bloom kBloom{};

struct World {
    float gain          = 0.75f;  // multiplies every world-FX colour/alpha
    float engagedSelf   = 0.60f;
    float engagedParty  = 0.45f;
    float engagedTarget = 0.85f;
    float engagedUi     = 1.00f;  // UI panels are never dimmed
    float fade          = 0.60f;  // seconds, = motion::worldBase
};
inline constexpr World kWorld{};

// Seconds. One-shots use EaseOutCubic; loops use EaseInOutSine.
namespace motion {
constexpr float uiFast    = 0.10f;
constexpr float uiBase    = 0.15f;
constexpr float uiSlow    = 0.25f;
constexpr float worldBase = 0.60f;
constexpr float worldSlow = 1.20f;
constexpr float pulse     = 1.60f;
constexpr float orbit     = 7.00f;
}
inline float EaseOutCubic(float t)  { t = 1.f - t; return 1.f - t * t * t; }
inline float EaseInOutSine(float t) { return 0.5f - 0.5f * cosf(3.14159265f * t); }
// Move `cur` toward `target` by dt/duration (duration in seconds). Clamp.
inline float Approach(float cur, float target, float dtOverDur) {
    if (dtOverDur >= 1.f) return target;
    return cur + (target - cur) * (dtOverDur < 0.f ? 0.f : dtOverDur);
}

// ============================================================================
// Fonts
// ============================================================================
// ASHITA v4 + ImGui 1.92.3 FACTS (see FONT_FIX.md section 1; verified against sdk/imgui.h):
//   * A plugin has NO global ImGui:: namespace. Everything goes through IGuiManager*
//     (core->GetGuiManager()). `ImGui::GetIO()`, `io.Fonts->AddFontFromFileTTF()`,
//     `io.Fonts->Build()` and `ImGui::GetFont()` would touch a PRIVATE, never-rendered
//     ImGui copy (or not link at all). Fonts MUST be added with
//     IGuiManager::AddFontFromFileTTF ("Ashita Custom Helpers").
//   * 1.92 has DYNAMIC fonts: one ImFont per face, any size at draw time.
//     - widgets/windows: gui->PushFont(font, px)  (px <= 0 keeps the current size)
//     - draw lists:      dl->AddText(font, px, pos, col, text)
//     No per-size fonts, no atlas Build(), no glyph-range arrays.
//   * px values below are at 1080p; multiply by Theme::scale yourself.
//     Keep style.FontScaleMain == 1 (it multiplies PushFont sizes but NOT dl->AddText sizes).
// Roles: Cinzel = headers only, Inter = body/chat/labels, Oxanium = EVERY number.
namespace font {
constexpr const char* display = "Cinzel-SemiBold.ttf";   // headers only, caps, +8% tracking
constexpr const char* body    = "Inter-Medium.ttf";      // names, labels, chat
constexpr const char* bodyB   = "Inter-SemiBold.ttf";    // emphasis
constexpr const char* num     = "Oxanium-SemiBold.ttf";  // ALL numbers
constexpr const char* numB    = "Oxanium-Bold.ttf";      // hero numbers
constexpr const char* title   = "Cinzel-SemiBold.ttf";   // same file as display (one ImFont)
constexpr const char* section = "Cinzel-Regular.ttf";
constexpr const char* bodyReg = "Inter-Regular.ttf";
constexpr const char* numMd   = "Oxanium-Medium.ttf";

constexpr float header  = 12.f;
constexpr float titlePx = 17.f;
constexpr float bodyPx  = 12.f;
// Windows rpcndr.h defines `small` as `char`. The size token cannot use that name.
constexpr float smallPx =  9.5f;
constexpr float numPx   = 10.5f;
constexpr float numHero = 19.f;
constexpr float partyMp = 11.f;   // MP/TP column (see DrawPartyMpTp)
constexpr float baseLoadPx = 16.f; // size handed to AddFontFromFileTTF (1.92: only the default size)
}

// Semantic font roles. Use these everywhere instead of raw ImFont*.
enum class EmberFont {
    Header,        // Cinzel-SemiBold  (panel/section titles; feed UPPERCASE)
    Section,       // Cinzel-Regular
    Body,          // Inter-Medium     (default for names, labels, chat)
    BodyBold,      // Inter-SemiBold
    BodyRegular,   // Inter-Regular
    Number,        // Oxanium-SemiBold (HP/MP/TP, XP, gil, timers, DPS, counts)
    NumberBold,    // Oxanium-Bold     (hero numbers)
    NumberMedium,  // Oxanium-Medium
    Count_
};

struct FontLoadEntry {
    EmberFont   role = EmberFont::Body;
    std::string file;       // e.g. "Inter-Medium.ttf"
    std::string path;       // full path that was tried / used (empty = not found anywhere)
    bool        found  = false;   // file exists on disk
    bool        loaded = false;   // AddFontFromFileTTF returned non-null and the font is attached
    bool        inIoAtlas = false;// font->ContainerAtlas == gui->GetIO().Fonts  (false = WRONG context!)
    ImFont*     font = nullptr;
    std::string note;       // failure reason
};

// ImFont* handles. Legacy field names kept so existing call sites keep compiling.
struct Fonts {
    ImFont* display = nullptr; // Cinzel-SemiBold  (header)
    ImFont* body    = nullptr; // Inter-Medium
    ImFont* bodyB   = nullptr; // Inter-SemiBold
    ImFont* bodyReg = nullptr; // Inter-Regular
    ImFont* num     = nullptr; // Oxanium-SemiBold
    ImFont* numB    = nullptr; // Oxanium-Bold
    ImFont* numMd   = nullptr; // Oxanium-Medium
    ImFont* title   = nullptr; // == display (single ImFont, size chosen at use)
    ImFont* section = nullptr; // Cinzel-Regular
    bool    loaded  = false;   // body + num + display all loaded
    bool    defaultSet = false;// io.FontDefault was pointed at Inter
    std::string loadedFrom;    // directory of the Body face (diagnostics)
    std::string logFile;       // where the loader also wrote its log (may be empty)
    std::vector<FontLoadEntry> entries;
};
Fonts& GetFonts();

using LogFn = void (*)(void* user, const char* line);

struct FontLoadOptions {
    const char* resourceDir  = nullptr; // <Ashita>\resources\farplaneui\  (Context::resourceDir)
    const char* installPath  = nullptr; // core->GetInstallPath() - optional, adds absolute fallbacks + log file
    LogFn       log          = nullptr; // e.g. a lambda wrapper around Context::Print
    void*       logUser      = nullptr;
    bool        setDefault   = true;    // io.FontDefault = Inter. NOTE: this is Ashita-wide, it also
                                        // restyles other plugins'/addons' ImGui windows. Set false and use
                                        // PushBase()/ScopedFont in every panel if that is unwanted.
    bool        force        = false;   // reload even if already loaded (adds duplicates to the atlas!)
};

// Call from plugin::Direct3DInitialize (after core->GetGuiManager() is valid), once.
// Searches, per face and in this order:
//   1. <resourceDir>ember_dock\fonts   2. <resourceDir>fonts   (folder names, no trailing slash)
//   3. <install>\resources\farplaneui\ember_dock\fonts   4. <install>\resources\farplaneui\fonts
// Logs every face (OK/FAIL + path + reason) to the callback, OutputDebugString and
// <install>\logs\farplaneui_fonts.log. Returns Fonts::loaded.
bool LoadFonts(IGuiManager* gui, const FontLoadOptions& opt);

// The gui pointer LoadFonts() stored (used by ScopedFont / MeasureText). Refresh it each frame
// with SetGui(gui) from Direct3DPresent if you ever see it dangling after a plugin reload.
void SetGui(IGuiManager* gui);
IGuiManager* Gui();

// Role -> ImFont*. nullptr when that face is not loaded (callers then get the CURRENT font).
ImFont* FontPtr(EmberFont role);
// Already-loaded ImFont for a bundled file name (case-insensitive), e.g. "Inter-Medium.ttf". nullptr if not one of ours.
// Lets other modules (chat's `fontFile` setting) reuse the shared fonts instead of adding duplicates.
ImFont* FontByFile(const char* file);
inline ImFont* NumFont(bool bold = false)  { return FontPtr(bold ? EmberFont::NumberBold : EmberFont::Number); }
inline ImFont* BodyFont(bool bold = false) { return FontPtr(bold ? EmberFont::BodyBold   : EmberFont::Body); }
inline ImFont* HeaderFont()                { return FontPtr(EmberFont::Header); }

// RAII: push a role at `px` (px <= 0 keeps the current size) and pop on scope exit.
// Never pushes unless the role is loaded, so it is always balanced and safe to nest.
//   { style::ScopedFont f(gui, style::EmberFont::Number, 11.f * scale); gui->Text("%d", hp); }
class ScopedFont {
public:
    ScopedFont(IGuiManager* gui, EmberFont role, float px = 0.f);
    explicit ScopedFont(EmberFont role, float px = 0.f) : ScopedFont(Gui(), role, px) {}
    ~ScopedFont();
    ScopedFont(const ScopedFont&) = delete;
    ScopedFont& operator=(const ScopedFont&) = delete;
    bool pushed() const { return gui_ != nullptr; }
private:
    IGuiManager* gui_ = nullptr;
};

// Shared per-panel base font: call right AFTER gui->Begin(...) and PopBase() right BEFORE gui->End().
// This is the belt-and-braces fix that makes every panel Inter even if io.FontDefault is ignored.
bool PushBase(IGuiManager* gui, float scale = 1.f);   // Inter-Medium @ bodyPx*scale
void PopBase(IGuiManager* gui, bool pushed);

// Text metrics that work through IGuiManager only (ImFont::CalcTextSizeA is a non-exported member).
// TextScaleNow() is 1 until the usability pack installs a per-character font size.
using TextScaleFn = float (*)();
void SetTextScaleFn(TextScaleFn fn);
float TextScaleNow();
ImVec2 MeasureText(ImFont* font, float px, const char* text, const char* textEnd = nullptr);

// ---- diagnostics: /fpui fonts ----------------------------------------------------------------
// Print the loader results + live state (io.FontDefault, current font, atlas match, TexIsBuilt).
void PrintFontReport(IGuiManager* gui, LogFn log, void* user);
// Draw the test window (Cinzel / Inter / Oxanium samples, default font, draw-list text,
// glyph check). Call every frame from Direct3DPresent; it draws only while open.
void RenderFontTestWindow(IGuiManager* gui);
bool& FontTestOpen();
// Handles the argument string after "/fpui fonts":
//   ""|"test" -> report + toggle window   "report" -> report only   "default on|off" -> io.FontDefault
// Returns true if handled.
bool FontsCommand(IGuiManager* gui, const char* args, LogFn log, void* user);

// ============================================================================
// Optional baked textures (ImTextureID is ImU64 in Ashita 1.92: store (ImTextureID)(uintptr_t)IDirect3DTexture8*, 0 = none)
// Fill from TextureCache::File after startup. Null = vector fallback.
// ============================================================================
struct StyleTextures {
    ImTextureID panel9     = 0;  // textures/glass_panel_9slice.png      32x32 slice 11
    ImTextureID panelDeep9 = 0;  // textures/glass_panel_deep_9slice.png
    ImTextureID pill9      = 0;  // textures/glass_pill_9slice.png       32x26 slice 13
    ImTextureID rim9       = 0;  // textures/rim_9slice.png              32x32 slice 11 (no body)
    ImTextureID slotEmpty  = 0;  // textures/slot_empty.png              36x36
    ImTextureID slotFilled = 0;  // textures/slot_filled.png
    ImTextureID glowSoft   = 0;  // textures/glow_soft.png               64x64, σ=6, white
    ImTextureID track16    = 0;  // textures/pill_track_16.png
    ImTextureID fill16     = 0;  // textures/pill_fill_white_16.png      tint in AddImage
    ImTextureID fill8      = 0;
    ImTextureID fillBrass8 = 0;  // textures/pill_fill_brass_8.png       XP bar
    ImTextureID input9     = 0;  // textures/chrome/input_9slice.png     64x28 slice 14
    ImTextureID tooltip9   = 0;  // textures/chrome/tooltip_9slice.png   48x48 slice 12
    ImTextureID tabIdle    = 0;  // textures/chrome/tab_idle.png
    ImTextureID tabActive  = 0;  // textures/chrome/tab_active.png       add DrawGlow around it
    ImTextureID edgeTabL   = 0;  // textures/chrome/edge_tab_l.png       20x256, vertical slice 20
    ImTextureID edgeTabR   = 0;
    ImTextureID zoneSep    = 0;  // textures/chrome/zone_sep.png         4x22
    ImTextureID dividerV   = 0;  // textures/chrome/divider_v.png        4x128
    ImTextureID scrollTrack= 0;
    ImTextureID scrollThumb= 0;
    ImTextureID sliderTrack= 0;
    ImTextureID sliderFill = 0;
    ImTextureID sliderGrab = 0;
    int panelW = 32, panelH = 32, panelSlice = 11;
    int pillW  = 32, pillH  = 26, pillSlice  = 13;
    int inputW = 64, inputH = 28, inputSlice = 14;
};
StyleTextures& GetTextures();

// ============================================================================
// Draw helpers  (declarations; bodies in ember_style.cpp)
// ============================================================================

// 9-slice a texture into `a`..`b`. `texW`/`texH` are the texture's pixel size;
// `slice` is the corner inset in those pixels. UVs are 0..1.
void DrawNineSlice(ImDrawList* dl, ImTextureID tex, ImVec2 a, ImVec2 b,
                   int texW, int texH, int slice, ImU32 tint = IM_COL32_WHITE);

// Brass rim: top half Alloy(edgeTopT, edgeTopA), bottom half Alloy(edgeBotT, edgeBotA).
void DrawBrassRim(ImDrawList* dl, ImVec2 a, ImVec2 b, float r,
                  float thickness = 1.f, float alpha = 1.f);

// Glass panel: drop shadow, body gradient (9-slice if bound, else filled+clip),
// inner shadow, top sheen, brass rim. `deep` uses the deeper well colours.
// `alpha` scales every layer. UI panels are never combat-quiet dimmed.
void DrawGlass(ImDrawList* dl, ImVec2 a, ImVec2 b, float r = kRim.radius,
               bool shadow = true, bool sheen = true, float alpha = 1.f, bool deep = false);

// Soft bloom around a rect (selected row, active tab, expiring buff).
// Uses glow_soft.png if bound, otherwise 3 expanding filled rects.
void DrawGlow(ImDrawList* dl, ImVec2 a, ImVec2 b, float r,
              ImU32 color = kEmberHot, float strength = kBloom.strength);

// Recessed slot well. `filled` = brass lip; empty = dim lip. Optional hover glow.
void DrawSlot(ImDrawList* dl, ImVec2 a, ImVec2 b, bool filled = true,
              bool hover = false, float r = kRim.radiusSmall);

// Pill / bar. `frac` 0..1; fill is never narrower than its height (keeps the cap round).
// `col` is the fill (kEmber, kAether, Alloy(.78) for TP, …). `brass=true` paints an
// alloy gradient (XP bar) and a small ember spark at the leading edge.
void DrawBar(ImDrawList* dl, ImVec2 a, ImVec2 b, float frac, ImU32 col,
             bool track = true, bool gloss = true, bool brass = false);

// Vertical hairline, faded at both ends (dock module dividers, zone-pill seps).
void DrawHairlineV(ImDrawList* dl, float x, float y0, float y1,
                   ImU32 col = 0, float alpha = 0.55f);

// Screen-edge DOCK peek tabs (20x256, ember grip pip, textures/chrome/edge_tab_l.png).
// `left=true` sits on the left screen edge. Do not use this for loot, tracker, or quests.
void DrawEdgeTab(ImDrawList* dl, ImVec2 a, ImVec2 b, bool left = true);

// Shared pop-out collapse tab (treasure pool, tracker, quests). Not the dock peek tab.
// Outer corners are rounded, the panel-facing edge is square, and the body overlaps
// the panel by 1 px so there is no seam. See EDGE_TAB_FIX.md.
enum class EdgeTabSide  { Left, Right };   // edge of the PANEL the tab attaches to
enum class EdgeTabState { Idle, Hover, Pressed };

struct EdgeTab {
    static constexpr float kW         = 16.f;  // logical px at 1080p
    static constexpr float kH         = 56.f;
    static constexpr float kHeaderGap = 8.f;   // tab.y = floor(panel.y + headerH + 8)
    static constexpr float kOverlap   = 1.f;
    static constexpr float kRadius    = 8.f;
    static constexpr float kIcon      = 10.f;
    static constexpr int   kSliceY    = 10;    // vertical 3-slice cap, texture pixels
};

struct EdgeTabGeom {
    ImVec2 a{0.f, 0.f}, b{0.f, 0.f};
    float  w = 0.f, h = 0.f;
};

// panelA/B, headerH, and the screen bounds are already scaled. Pass the panel's
// current animated rect. X is clamped into [screenMinX, screenMaxX].
inline EdgeTabGeom LayoutEdgeTab(ImVec2 panelA, ImVec2 panelB, float headerH,
                                 EdgeTabSide side, float scale,
                                 float screenMinX, float screenMaxX) {
    EdgeTabGeom g;
    const float s = scale > 0.f ? scale : 1.f;
    g.w = floorf(EdgeTab::kW * s);
    g.h = floorf(EdgeTab::kH * s);
    const float overlap = floorf(EdgeTab::kOverlap * s);
    const float gap     = floorf(EdgeTab::kHeaderGap * s);
    const float y = floorf(panelA.y + headerH + gap);
    float x;
    if (side == EdgeTabSide::Right) {
        x = floorf(panelB.x - overlap);
        if (x < screenMinX)       x = floorf(screenMinX);
        if (x + g.w > screenMaxX) x = floorf(screenMaxX - g.w);
    } else {
        x = floorf(panelA.x + overlap - g.w);
        if (x + g.w > screenMaxX) x = floorf(screenMaxX - g.w);
        if (x < screenMinX)       x = floorf(screenMinX);
    }
    g.a = ImVec2(x, y);
    g.b = ImVec2(x + g.w, y + g.h);
    return g;
}

// Baked body (vertical 3-slice) plus a tinted 10 px chevron. `collapsed` is true
// once the panel is fully off-screen (e <= 0). The chevron points the way a click
// will move the panel. Drawn with IGuiManager; the ImDrawList overload is the dock tab.
void DrawEdgeTab(::farplaneui::Context& ctx, IGuiManager* gui, ImVec2 a, ImVec2 b,
                 EdgeTabSide side, EdgeTabState state, bool collapsed);

// Zone-pill separator at x, spanning y0..y1.
void DrawZoneSep(ImDrawList* dl, float x, float y0, float y1);

// ============================================================================
// Type
// ============================================================================
// `anchor` is a two-char Pillow-style code: l|m|r + a|m|s  (e.g. "lm", "rm", "la").
// Shadow: draw once at +0.8 px y in black α210, then the colour. Numbers must use
// Oxanium (NumFont) so tabular figures don't jitter.
void DrawText(ImDrawList* dl, ImVec2 pos, const char* text, ImFont* font, float px,
              ImU32 col, const char* anchor = "la", bool shadow = false, float tracking = 0.f);
void DrawNumber(ImDrawList* dl, ImVec2 pos, const char* text, float px, ImU32 col,
                const char* anchor = "la", bool bold = false, bool shadow = true);
void DrawNumberGrad(ImDrawList* dl, ImVec2 pos, const char* text, float px,
                    ImU32 c0, ImU32 c1, const char* anchor = "la", bool bold = false);
// Right-aligned, vertically centred (party MP/TP columns, inventory counts, gil).
void NumRight(ImDrawList* dl, ImFont* font, float px, ImVec2 rightMid,
              const char* text, ImU32 col, bool shadow = true);

// Format an integer with thousands separators into `buf`. Returns buf.
const char* Fmt(char* buf, int bufN, int value);

// ============================================================================
// Party / alliance frame. Canonical entry point: DrawPartyRow.
// Geometry is PARTY_FIX.md (2 lines: HP on line 1, MP | TP on line 2).
// Six rows must fit the dock. Height 33 overflowed the sixth member.
// The draw-list overloads below are the zip's contract. This plugin draws with
// IGuiManager (Ashita does not export ImDrawList methods), so the lists call
// DrawPartyRow(IGuiManager*, ...).
// ============================================================================
inline ImU32 MpTextColor(float frac) {
    if (frac <= 0.10f) return kDanger;
    if (frac <  0.25f) return kMpLow;
    return kMpText;
}
inline ImU32 TpTextColor(int tp) { return tp >= 1000 ? Alloy(0.97f) : Alloy(0.86f); }

// 1x metrics at 1080p. Horizontal lengths and number fonts use screenH / 1080.
// Vertical positions follow the row height from FitPartyRowHeight (rowH / height).
namespace partyRow {
constexpr int   membersMax    =  6;    // slots 0..5 inclusive (0 = self)
constexpr float areaH         =185.f;  // 1x inner height measured on the 1440p dock (247 / (4/3))
constexpr float padY          =  4.f;  // top and bottom pad assumed when fitting 6 rows
constexpr float minHeight     = 26.f;  // still fits name, job, HP, and the MP/TP line
constexpr float height        = 29.f;  // floor((areaH - 2*padY) / 6); was 33
constexpr float pad           =  6.f;
constexpr float buffSize      = 15.f;
constexpr float buffGap       =  2.f;
constexpr int   buffMax       =  5;
constexpr float buffLaneExtra =  4.f;
constexpr float overflowPx    =  8.f;
constexpr float nameGap       =  6.f;
constexpr float nameCol       =100.f;
constexpr float nameY         =  3.f;
constexpr float jobY          = 15.5f;
constexpr float namePx        = 11.f;
constexpr float jobPx         =  8.5f;
constexpr float hpY0          =  2.5f;
constexpr float hpY1          = 13.5f; // 11 px bar
constexpr float hpNumPx       = 10.f;
constexpr float hpPctPx       =  9.f;
constexpr float hpTextPad     =  6.f;
constexpr float line2Y        = 21.2f;
constexpr float mpTpHalfH     =  1.5f; // 3 px bar
constexpr float mpTpNumPx     = 10.f;
constexpr float mpShare       =  0.58f;
constexpr float tpGap         =  6.f;
constexpr float colPad        =  3.f;
constexpr float minBarW       =110.f;
constexpr float selInsetX     =  4.f;
constexpr float selY0         = -1.f;
constexpr float selY1off      =  2.f;
constexpr float selRadius     =  5.f;
}

// floor((areaH - 2*padY*scale) / 6). Not below minHeight*scale unless that
// itself would overflow, in which case the tighter floor wins so 6 rows fit.
inline float FitPartyRowHeight(float areaH_px, float scale) {
    const float S   = (scale > 0.f) ? scale : 1.f;
    const float pad = partyRow::padY * S * 2.f;
    const float inner = areaH_px - pad;
    const float h = (inner > 0.f) ? std::floor(inner / float(partyRow::membersMax) + 1e-4f) : 0.f;
    const float mn = partyRow::minHeight * S;
    if (h >= mn) return h;
    const float tight = std::floor(areaH_px / float(partyRow::membersMax) + 1e-4f);
    return tight > 0.f ? tight : h;
}

// Jobs with no MP: WAR MNK THF BST RNG SAM NIN DRG COR PUP DNC. Runtime test is
// max MP == 0. A subjob with MP (NIN/RDM, and BRD) still shows the MP block.
struct PartyResource {
    int   hp = 0, hpMax = 0;
    int   mp = 0, mpMax = 0;   // mpMax == 0 and mpFrac < 0 → hide MP; TP takes the line
    int   tp = 0;              // 0..3000
    float mpFrac = -1.f;       // >= 0 and mpMax == 0 → show "NN%" (absolute MP unknown)
};

// IParty stores HP/MP and a percent, not a max. hpPct/mpPct are 0..100.
// hasMp false forces the no-MP layout. A drained MP job (hasMp, both values 0)
// still shows 0. A known percent with no absolute MP shows "NN%".
inline PartyResource PartyResourceFrom(int hp, int hpPct, int mp, int mpPct, int tp, bool hasMp) {
    PartyResource r;
    r.hp = hp < 0 ? 0 : hp;
    r.tp = tp < 0 ? 0 : tp;
    if (hpPct > 0) {
        const int maxv = static_cast<int>((static_cast<long long>(r.hp) * 100 + hpPct / 2) / hpPct);
        r.hpMax = maxv < r.hp ? r.hp : maxv;
    } else {
        r.hpMax = r.hp > 0 ? r.hp : 0;
    }
    r.mpFrac = -1.f;
    if (!hasMp) {
        r.mp = 0;
        r.mpMax = 0;
        return r;
    }
    r.mp = mp < 0 ? 0 : mp;
    if (mpPct > 0 && r.mp > 0) {
        const int maxv = static_cast<int>((static_cast<long long>(r.mp) * 100 + mpPct / 2) / mpPct);
        r.mpMax = maxv < r.mp ? r.mp : maxv;
    } else if (r.mp > 0) {
        r.mpMax = r.mp;
    } else if (mpPct > 0) {
        r.mp = 0;
        r.mpMax = 0;
        r.mpFrac = static_cast<float>(mpPct) / 100.f;
    } else {
        r.mpMax = 1;
    }
    return r;
}

enum class PartyRowKind { Party, Alliance };

struct PartyMemberDraw {
    const char*  name = "";
    const char*  job  = "";
    PartyResource res;
    bool         inZone          = true;
    const char*  zone            = nullptr; // !inZone: the zone they're in, shown in place of "other zone"
    bool         selected        = false;
    bool         leader          = false;
    PartyRowKind kind            = PartyRowKind::Party;
    bool         reserveBuffLane = true;
};

struct PartyRowGeom {
    ImVec2 rowA, rowB;
    float  scale     = 1.f;
    float  rowH      = 0.f;
    float  nameX     = 0.f, nameY = 0.f, jobY = 0.f;
    float  namePx    = 0.f, jobPx = 0.f;
    float  barX      = 0.f, barW  = 0.f;
    float  hpY0      = 0.f, hpY1  = 0.f, line2Y = 0.f;
    // Icons flow left from buffRight and stop at buffLeft (x0 + pad).
    float  buffLeft  = 0.f, buffRight = 0.f, buffY = 0.f, buffSize = 0.f, buffGap = 0.f;
    float  buffLaneW = 0.f;
    float  leaderX   = 0.f;
};

// Six equal rows inside the dock party module, top-anchored. `moduleA/B` is the
// inner rect (the party window). Fewer than six members keep this row height;
// the empty space stays at the bottom.
struct PartyAreaLayout {
    ImVec2 moduleA, moduleB;
    float  scale = 1.f;
    float  areaH = 0.f;
    float  padY  = 0.f;
    float  rowH  = 0.f;
    int    capacity = partyRow::membersMax;
    float  RowTop(int i) const { return moduleA.y + padY + float(i) * rowH; }
    ImVec2 RowA(int i)   const { return ImVec2(moduleA.x, RowTop(i)); }
    ImVec2 RowB(int i)   const { return ImVec2(moduleB.x, RowTop(i) + rowH); }
};
PartyAreaLayout LayoutPartyArea(ImVec2 moduleA, ImVec2 moduleB, float scale);

// `visible` icons, flowing left from `right`. When `overflow` > 0 the leftmost
// slot is the "+n" chip and `visible` is buffMax - 1. IconRight(0) is the
// right edge of the icon nearest the name.
struct PartyBuffStrip {
    float left = 0.f, right = 0.f, y = 0.f, size = 0.f, gap = 0.f;
    int   visible  = 0;
    int   overflow = 0;
    float overflowX = 0.f;
    float IconRight(int i) const { return right - float(i) * (size + gap); }
};
PartyBuffStrip LayoutPartyBuffs(const PartyRowGeom& g, int buffCount);
void DrawPartyBuffOverflow(IGuiManager* gui, const PartyBuffStrip& s, float scale);

PartyRowGeom LayoutPartyRow(ImVec2 rowA, ImVec2 rowB, float scale, bool reserveBuffLane = true);
// Draws name, job, HP, MP and TP. The name starts after the buff lane only when
// reserveBuffLane is set. Size the rect with LayoutPartyArea so 6 rows fit.
PartyRowGeom DrawPartyRow(IGuiManager* gui, ImVec2 rowA, ImVec2 rowB,
                          const PartyMemberDraw& m, float scale, bool firstRow = false);

void DrawPartyHp(ImDrawList* dl, ImVec2 barA, ImVec2 barB, const PartyResource& m, float scale);
void DrawPartyMpTp(ImDrawList* dl, float bx, float bw, float ly, const PartyResource& m, float scale);

// ============================================================================
// Combat-quiet  (world FX only; never dim the UI)
// ============================================================================
struct CombatQuiet {
    float quiet   = 0.f;   // 0 idle .. 1 engaged, smoothed
    float aSelf   = 1.f;
    float aParty  = 1.f;
    float aTarget = 1.f;
};
// `engaged` — player->GetStatus() == 1 is "engaged" (VERIFY Ashita status enum).
// Call once per frame before any world FX and multiply aSelf / aParty / aTarget
// into the existing per-subject fadeAll (KJ6 / W8 / DS6).
void UpdateCombatQuiet(CombatQuiet& q, bool engaged, float dt);

// ============================================================================
// Config / commands (implemented by the plugin; declared here as the contract)
// ============================================================================
// Settings:  [ember_dock.style]
//   combatQuiet=true  worldGain=0.75  engagedSelf=0.60  engagedParty=0.45
//   engagedTarget=0.85  wispsVariant=ember  kanjiVariant=unified  holtzmanTint=shield
// Commands:  /fpui style quiet on|off
//            /fpui style gain <0.3-1.0>
//            /fpui style wisps ember|violet|teal|white|custom|rainbow
//            /fpui style kanji unified|ember|indigo|native
//            /fpui style holtzman shield|amber|white     (VERIFY command parser)

} // namespace farplaneui::ember::style
