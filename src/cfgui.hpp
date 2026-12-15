/**
 * Farplane UI - configuration window widgets (Ember Glass).
 * CFG1 is the layout. CFG2 (ember_dock_wiring) draws the close, reload, toggle, chevron,
 * collapse and −/+ marks from textures instead of text.
 *
 * Settings sit in rounded cards, one setting per row: label (Inter SemiBold) with its description under
 * it on the left, the control on the right (pill toggle, gradient slider with - / +, dropdown or segmented
 * control, pill button). A Section starts a collapsible card ("IMAGE"); rows before the first Section go
 * in an untitled card.
 *
 *   cfg::Grid g(gui, ctx);
 *   ch |= g.Toggle("Enabled", "Show the minimap.", enabled_);
 *   g.Section("Size");
 *   ch |= g.Slider("Zoom", "Map magnification.", zoom_, 0.25f, 8.0f, "%.2f");
 *   g.Free();   // ends the card: free-form ImGui below it until the next row / Section
 */

#ifndef FARPLANEUI_CFGUI_HPP_INCLUDED
#define FARPLANEUI_CFGUI_HPP_INCLUDED

#include "ember.hpp"
#include "module.hpp"

#include <string>

namespace farplaneui::cfg
{
    // Controller navigation of the settings rows (pad.hpp): one row has focus; up / down move it,
    // left / right change it, confirm toggles / presses. The host calls NavFrame once per frame before the
    // page renders (focus moves within last frame's row count) and resets `focus` when the page changes.
    struct NavState
    {
        bool on{false};
        int focus{0}, count{0}, lastCount{0};
        bool moved{false};
    };
    auto Nav(void) -> NavState&;
    void NavFrame(bool on);

    // The config window's fonts (resources\farplaneui\fonts, SIL OFL). Loaded once with the Direct3D
    // device; a font that failed to load falls back to the current font at the asked size.
    enum class Font
    {
        Body,     // Inter Regular: descriptions, unselected nav, footer
        Medium,   // Inter Medium: selected nav, dropdown and pill text
        SemiBold, // Inter SemiBold: setting labels, toggle ON / OFF
        Title,    // Cinzel SemiBold: window title (feed it upper case)
        Caps,     // Cinzel Regular: card and sidebar group headers (upper case)
        Num,      // Oxanium SemiBold: HP, MP, TP, gil, timers
        NumBold,  // Oxanium Bold: low MP, TP at 1000+
    };
    void LoadFonts(Context& ctx);
    void PushFont(host::Gui* gui, Font f, float px);
    void PopFont(host::Gui* gui);
    // Letter-spaced text (ImGui has no tracking): drawn glyph by glyph. Returns the width drawn.
    auto TrackedText(host::Gui* gui, const ImVec2& pos, const Rgba& c, const char* s, float tracking) -> float;
    auto TrackedWidth(host::Gui* gui, const char* s, float tracking) -> float;

    // Rounded rectangle with an optional border.
    void Round(host::Gui* gui, const ImVec2& p, const ImVec2& sz, const Rgba& fill, const Rgba& edge, float r, float border);
    // Segmented pill control (sub-tabs, short choices): one segment per item, `sel` the selected one.
    // `font` px; returns true when the selection changed.
    auto Segmented(host::Gui* gui, const char* id, const char* const* items, int count, int& sel, const ImVec2& size, float px = 12.0f) -> bool;
    // Width a segmented control needs for `items` (each label + padding, at least `minSeg`).
    auto SegmentedWidth(host::Gui* gui, const char* const* items, int count, float minSeg, float px = 12.0f) -> float;

    // Dropdown: rounded track frame, amber chevron; `preview` (nullptr: items[index]) is cut with "..."
    // to fit and shown whole in a tooltip. Returns true when the selection changed.
    auto Dropdown(host::Gui* gui, IDirect3DTexture8* white, const char* id, const char* const* items, int count, int& index, const ImVec2& size,
        const char* preview = nullptr) -> bool;
    // Pill button (amber outline; `primary` = ember fill). The label may carry a "##id".
    auto PillButton(host::Gui* gui, const char* label, bool primary = false, float h = 26.0f) -> bool;
    // Header Reload control. The baked pill when the screen scale keeps that word sharp, otherwise
    // the icon. A text pill if those textures are missing. Width is the control about to be drawn.
    auto ReloadSpan(host::Gui* gui, Context& ctx) -> float;
    auto ReloadButton(host::Gui* gui, Context& ctx) -> bool;

    // The Ember Glass look of a top-level FarplaneUI window (settings, set editor): rounding, glass
    // colours, spacing. Push it before Begin; it pops when it goes out of scope (after End).
    class WindowStyle
    {
    public:
        explicit WindowStyle(host::Gui* gui);
        ~WindowStyle(void);
        WindowStyle(const WindowStyle&)            = delete;
        WindowStyle& operator=(const WindowStyle&) = delete;

    private:
        host::Gui* gui_;
    };
    // A window's header bar (call right after Begin, window padding 0): top sheen, `title` in tracked
    // Cinzel caps, then an optional amber `pill` (e.g. the version) and an optional `sub` line (Inter),
    // a round close button (sets `open` false) and a rule under it. Returns the close button's left x,
    // so the caller can put more header buttons left of it.
    auto Header(host::Gui* gui, Context& ctx, const char* title, const char* pill, const char* sub, bool& open, float hh = 46.0f) -> float;

    // Collapsed cards ("<page>/<card>"), saved in the config file by the host.
    auto LoadCards(const char* collapsed) -> void;
    auto SaveCards(void) -> std::string;

    class Grid
    {
    public:
        // `page` names the cards' collapsed state ("<page>/<card>"). nullptr: the settings page being shown.
        // A window outside the settings window (World Info) passes its own name.
        Grid(host::Gui* gui, Context& ctx, const char* page = nullptr);
        ~Grid(void);
        Grid(const Grid&)            = delete;
        Grid& operator=(const Grid&) = delete;

        // Starts a collapsible card titled `title` (shown in caps).
        void Section(const char* title);
        // Ends the current card so the caller can draw free-form ImGui; the next row starts a new card.
        void Free(void);

        auto Toggle(const char* label, const char* desc, bool& v) -> bool;
        auto Slider(const char* label, const char* desc, float& v, float min, float max, const char* fmt = "%.2f") -> bool;
        auto Slider(const char* label, const char* desc, int& v, int min, int max, const char* fmt = "%d") -> bool;
        // A dropdown; three or fewer short options show as a segmented control instead.
        auto Choice(const char* label, const char* desc, int& index, const char* const* items, int count) -> bool;
        auto Button(const char* label, const char* desc, const char* button) -> bool;
        // A colour of the player's, or the default (`fallback`) while none is set; `resetLabel` ("Default", "Game")
        // goes back to it. True when the setting changed.
        auto Color(const char* label, const char* desc, ember::ColourSetting& v, const Rgba& fallback, const char* resetLabel) -> bool;
        // Read-only value (status lines).
        void Info(const char* label, const char* value);

        auto Gui(void) const -> host::Gui* { return gui_; }
        // True inside a Section whose card is open. Free-form content drawn in a card checks this, so a
        // collapsed card shows only its title.
        auto CardOpen(void) const -> bool { return inCard_ && !collapsed_; }

    private:
        void OpenCard(const char* title);
        void CloseCard(void);
        // Starts a row: label + description on the left, `controlW` x `controlH` kept on the right
        // (controlW < 0: the wide control column). False when the card is collapsed (draw nothing).
        auto BeginRow(const char* label, const char* desc, float controlW, float controlH, bool focusable = true) -> bool;
        void EndRow(void);
        auto WideW(void) const -> float;

        host::Gui* gui_;
        Context& ctx_;
        const char* page_{nullptr};
        bool inCard_{false}, collapsed_{false};
        int cards_{0};
        ImVec2 ctl_{};      // where the row's control goes
        float ctlW_{0};     // its width
        ImVec2 rowStart_{};
        float rowW_{0}, rowH_{0};
        bool focused_{false}; // this row has the controller focus
        float focusY_{-1};    // screen y of the row the controller just moved to (scrolled to once its card ends)
    };
} // namespace farplaneui::cfg

#endif // FARPLANEUI_CFGUI_HPP_INCLUDED
