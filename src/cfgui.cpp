/**
 * Farplane UI - configuration window widgets (see cfgui.hpp), Ember Glass config polish
 * (incoming/ember_dock_wiring11 WIRING.md CFG1; mockup config/config_polished.png):
 *   - rounded cards (Cinzel caps header with a collapse arrow, hairline under it), one setting per row:
 *     Inter SemiBold label + dim description wrapped on the left, the control right-aligned;
 *   - pill toggle 52 x 22 with ON / OFF inside and a sliding knob;
 *   - slider: round [-], 8 px track with an ember -> amber gradient fill, value pill, round [+];
 *     - and + repeat while held, Shift = x10, Ctrl+click the track (or click the value pill) to type;
 *   - choices: a dropdown with an amber chevron, or a segmented control for up to three short options;
 *   - pill buttons with an amber outline.
 * Every control keeps a real ImGui item underneath (InvisibleButton / Slider / Combo), so mouse repeat,
 * keyboard and the controller row focus keep working; only the chrome is drawn by hand.
 */

#include "cfgui.hpp"
#include "ember.hpp"
#include "ember_style.h"
#include "pad.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace farplaneui::cfg
{
    namespace
    {
        constexpr Rgba Hex(uint32_t v) { return Rgba{((v >> 24) & 0xff) / 255.0f, ((v >> 16) & 0xff) / 255.0f, ((v >> 8) & 0xff) / 255.0f, (v & 0xff) / 255.0f}; }
        // The dock theme's colours (ember::T(), switched with the theme and the player's text colours).
        const Rgba& kIvory = ember::T().ivory;
        const Rgba& kAmber = ember::T().amber;
        const Rgba& kEmber = ember::T().ember;
        const Rgba& kDim   = ember::T().dim;
        const Rgba& kMuted = ember::T().muted;
        constexpr Rgba kCream = Hex(0xd9cdb8ff);
        constexpr Rgba kTrack = Hex(0x0a0c18e6), kAmberDim = Hex(0xe6b4793c), kHover = Hex(0xf3e9d81c), kNone{0, 0, 0, 0};
        constexpr float kTogW = 52.0f, kTogH = 22.0f, kCtlH = 22.0f, kRowPad = 7.0f;
        constexpr float kLabelPx = 14.5f, kDescPx = 11.5f;

        ImFont* g_fonts[7]{};
        bool g_fontsLoaded = false;

        // Small round button (-, +) that repeats while held.
        auto RoundButton(host::Gui* gui, const char* id, const char* glyph, float size) -> bool
        {
            gui->PushStyleVar(ImGuiStyleVar_FrameRounding, size * 0.5f);
            gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
            gui->PushStyleColor(ImGuiCol_Button, ToVec4(kTrack));
            gui->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.33f}));
            gui->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.66f}));
            gui->PushStyleColor(ImGuiCol_Border, ToVec4(kAmber));
            gui->PushStyleColor(ImGuiCol_Text, ToVec4(kAmber));
            gui->PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
            PushFont(gui, Font::SemiBold, 15.0f);
            const bool hit = gui->Button((std::string(glyph) + id).c_str(), ImVec2(size, size));
            PopFont(gui);
            gui->PopItemFlag();
            gui->PopStyleColor(5);
            gui->PopStyleVar(3);
            return hit;
        }
        // Step from the display format: "%.2f" -> 0.01, "%.0f" -> 1.
        auto StepFor(const char* fmt) -> float
        {
            const char* dot    = fmt != nullptr ? std::strchr(fmt, '.') : nullptr;
            const int decimals = dot != nullptr && std::isdigit(static_cast<unsigned char>(dot[1])) ? dot[1] - '0' : 2;
            return std::pow(10.0f, -static_cast<float>(decimals));
        }
        // Toggle knob animation, keyed by the toggle's ImGui id (not the bound bool's address: several
        // toggles bind to temporaries or to one field reused across pages, and drove each other's knob).
        struct Knob
        {
            float k{0};
            int frame{-2};
        };
        auto Knobs(void) -> std::unordered_map<ImGuiID, Knob>&
        {
            static std::unordered_map<ImGuiID, Knob> knobs;
            return knobs;
        }
        auto Collapsed(void) -> std::set<std::string>&
        {
            static std::set<std::string> c;
            return c;
        }
        // A small filled triangle from 1 px rows / columns of the white texture (no draw lists here).
        void Triangle(host::Gui* gui, IDirect3DTexture8* white, const ImVec2& p, float size, bool down, const Rgba& c)
        {
            if (white == nullptr)
                return;
            const int n = static_cast<int>(std::ceil(size * 0.5f));
            for (int i = 0; i < n; ++i)
            {
                const float len = size - 2.0f * static_cast<float>(i);
                if (down) // rows, widest at the top
                    ui::ImageAt(gui, white, ImVec2(p.x + static_cast<float>(i), p.y + static_cast<float>(i)), ImVec2(len, 1), ImVec2(0, 0), ImVec2(1, 1), c);
                else // columns, tallest on the left
                    ui::ImageAt(gui, white, ImVec2(p.x + static_cast<float>(i), p.y + static_cast<float>(i)), ImVec2(1, len), ImVec2(0, 0), ImVec2(1, 1), c);
            }
        }
        auto Upper(const char* s) -> std::string
        {
            std::string u = s != nullptr ? s : "";
            for (char& ch : u)
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            return u;
        }

        // CFG2 button images (ember_dock_wiring). Logical sizes are the @1x canvas; the config
        // window is laid out in those pixels, so a @2x texture is drawn into the same box.
        enum class Btn : int
        {
            Close, Minus, Plus, Reload, ReloadIcon, Chevron, CollapseDown, CollapseRight, ToggleOn, ToggleOff, SliderPill, Badge, Count
        };
        struct BtnTex
        {
            IDirect3DTexture8* tex[4]{}; // normal, hover, pressed, disabled
            int lw{0}, lh{0};
            UINT pw{0}, ph{0};
        };
        struct BtnBank
        {
            bool ready{false};
            bool hi{false};
            std::string root;
            BtnTex b[static_cast<int>(Btn::Count)]{};
        };
        auto Buttons(void) -> BtnBank&
        {
            static BtnBank bank;
            return bank;
        }
        void EnsureButtons(Context& ctx)
        {
            if (ctx.textures == nullptr)
                return;
            const bool hi = ctx.layout.screenH >= 1620.0f;
            BtnBank& bank  = Buttons();
            if (bank.ready && bank.hi == hi && bank.root == ctx.resourceDir)
                return;
            bank       = {};
            bank.ready = true;
            bank.hi    = hi;
            bank.root  = ctx.resourceDir;
            static const char* const kState[] = {"normal", "hover", "pressed", "disabled"};
            struct Spec
            {
                Btn id;
                const char* stem;
                int w, h;
            };
            const Spec specs[] = {
                {Btn::Close, "close", 22, 22}, {Btn::Minus, "minus", 22, 22}, {Btn::Plus, "plus", 22, 22}, {Btn::Reload, "reload", 62, 22},
                {Btn::ReloadIcon, "reload_icon", 22, 22}, {Btn::Chevron, "chevron", 16, 16}, {Btn::CollapseDown, "collapse_down", 16, 16},
                {Btn::CollapseRight, "collapse_right", 16, 16}, {Btn::ToggleOn, "toggle_on", 52, 22}, {Btn::ToggleOff, "toggle_off", 52, 22},
                {Btn::SliderPill, "slider_pill", 48, 22}, {Btn::Badge, "tsunagi_badge", 22, 22},
            };
            for (const Spec& s : specs)
            {
                BtnTex& t = bank.b[static_cast<int>(s.id)];
                t.lw = s.w;
                t.lh = s.h;
                for (int i = 0; i < 4; ++i)
                {
                    UINT w = 0, h = 0;
                    const std::string name = std::string(s.stem) + "_" + kState[i] + (hi ? "@2x" : "");
                    t.tex[i] = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\config\\buttons\\", name, &w, &h);
                    if (i == 0)
                        t.pw = w, t.ph = h;
                }
            }
        }
        auto FindBtn(Btn id) -> const BtnTex*
        {
            const BtnTex& t = Buttons().b[static_cast<int>(id)];
            return t.tex[0] != nullptr ? &t : nullptr;
        }
        void PaintBtn(host::Gui* gui, const BtnTex& t, ImVec2 p, int which)
        {
            IDirect3DTexture8* tex = t.tex[which] != nullptr ? t.tex[which] : t.tex[0];
            if (tex == nullptr)
                return;
            p.x = std::floor(p.x);
            p.y = std::floor(p.y);
            ui::ImageAt(gui, tex, p, ImVec2(static_cast<float>(t.lw), static_cast<float>(t.lh)), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
        }
        auto ImageBtn(host::Gui* gui, const char* id, const BtnTex& t, bool enabled, bool repeat, const char* tooltip = nullptr) -> bool
        {
            ImVec2 p = gui->GetCursorScreenPos();
            p.x = std::floor(p.x);
            p.y = std::floor(p.y);
            gui->SetCursorScreenPos(p);
            const ImVec2 size(static_cast<float>(t.lw), static_cast<float>(t.lh));
            if (!enabled)
                gui->BeginDisabled();
            if (repeat && enabled)
                gui->PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
            const bool pressed = gui->InvisibleButton(id, size);
            const bool active  = gui->IsItemActive();
            const bool hover   = gui->IsItemHovered();
            if (repeat && enabled)
                gui->PopItemFlag();
            if (!enabled)
                gui->EndDisabled();
            const int which = !enabled ? 3 : active ? 2 : hover ? 1 : 0;
            IDirect3DTexture8* tex = t.tex[which] != nullptr ? t.tex[which] : t.tex[0];
            if (tex != nullptr)
            {
                ImVec2 a = gui->GetItemRectMin();
                a.x = std::floor(a.x);
                a.y = std::floor(a.y);
                ui::ImageAt(gui, tex, a, size, ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            }
            if (tooltip != nullptr && enabled && hover)
                gui->SetTooltip("%s", tooltip);
            return enabled && pressed;
        }
        auto CrispReloadWord(const Context& ctx) -> bool
        {
            const float scale = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
            return std::fabs(scale - 1.0f) < 0.1f || std::fabs(scale - 2.0f) < 0.1f;
        }
        // Bytes in the UTF-8 sequence that starts with `c`.
        auto Utf8Len(unsigned char c) -> size_t { return c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xe ? 3 : (c >> 3) == 0x1e ? 4 : 1; }
    } // namespace

    // ---- fonts ------------------------------------------------------------------------------------

    void LoadFonts(Context& ctx)
    {
        if (g_fontsLoaded || ctx.core == nullptr)
            return;
        // ember::style::LoadFonts already added these faces to Ashita's atlas. Reuse the handles.
        using ember::style::EmberFont;
        g_fonts[static_cast<int>(Font::Body)]     = ember::style::FontPtr(EmberFont::BodyRegular);
        g_fonts[static_cast<int>(Font::Medium)]   = ember::style::FontPtr(EmberFont::Body);
        g_fonts[static_cast<int>(Font::SemiBold)] = ember::style::FontPtr(EmberFont::BodyBold);
        g_fonts[static_cast<int>(Font::Title)]    = ember::style::FontPtr(EmberFont::Header);
        g_fonts[static_cast<int>(Font::Caps)]     = ember::style::FontPtr(EmberFont::Section);
        g_fonts[static_cast<int>(Font::Num)]      = ember::style::FontPtr(EmberFont::Number);
        g_fonts[static_cast<int>(Font::NumBold)]  = ember::style::FontPtr(EmberFont::NumberBold);
        g_fontsLoaded = ember::style::GetFonts().loaded;
        (void)ctx;
    }
    void PushFont(host::Gui* gui, Font f, float px) { gui->PushFont(g_fonts[static_cast<int>(f)], px); } // nullptr: current font at px
    void PopFont(host::Gui* gui) { gui->PopFont(); }

    auto TrackedWidth(host::Gui* gui, const char* s, float tracking) -> float
    {
        float w = 0.0f;
        for (const char* p = s; p != nullptr && *p != '\0';)
        {
            const size_t n = Utf8Len(static_cast<unsigned char>(*p));
            w += gui->CalcTextSize(p, p + n).x + tracking;
            p += n;
        }
        return w > 0.0f ? w - tracking : 0.0f;
    }
    auto TrackedText(host::Gui* gui, const ImVec2& pos, const Rgba& c, const char* s, float tracking) -> float
    {
        float x = pos.x;
        char glyph[8]{};
        for (const char* p = s; p != nullptr && *p != '\0';)
        {
            const size_t n = std::min<size_t>(Utf8Len(static_cast<unsigned char>(*p)), sizeof(glyph) - 1);
            std::memcpy(glyph, p, n);
            glyph[n] = '\0';
            ember::Text(gui, ImVec2(x, pos.y), c, glyph);
            x += gui->CalcTextSize(glyph).x + tracking;
            p += n;
        }
        return x > pos.x ? x - pos.x - tracking : 0.0f;
    }

    // ---- shared controls --------------------------------------------------------------------------

    void Round(host::Gui* gui, const ImVec2& p, const ImVec2& sz, const Rgba& fill, const Rgba& edge, float r, float border)
    {
        ember::RoundRect(gui, p, sz, fill, edge, r, border);
    }

    auto SegmentedWidth(host::Gui* gui, const char* const* items, int count, float minSeg, float px) -> float
    {
        PushFont(gui, Font::SemiBold, px);
        float seg = minSeg;
        for (int i = 0; i < count; ++i)
            seg = std::max(seg, gui->CalcTextSize(items[i]).x + 36.0f);
        PopFont(gui);
        return seg * static_cast<float>(count);
    }

    auto Segmented(host::Gui* gui, const char* id, const char* const* items, int count, int& sel, const ImVec2& size, float px) -> bool
    {
        if (count <= 0)
            return false;
        const ImVec2 p(std::floor(gui->GetCursorScreenPos().x), std::floor(gui->GetCursorScreenPos().y));
        // Whole-pixel segments (the last takes the remainder), so hit and paint share edges at any scale.
        const float segW = std::max(1.0f, std::floor(size.x / static_cast<float>(count))); // InvisibleButton asserts on 0
        bool changed     = false;
        Round(gui, p, size, kTrack, Hex(0xe6b47978), 8.0f, 1.0f);
        gui->PushID(id);
        for (int i = 0; i < count; ++i)
        {
            const ImVec2 sp(p.x + segW * static_cast<float>(i), p.y);
            const float w = i == count - 1 ? std::max(1.0f, std::floor(size.x) - segW * static_cast<float>(count - 1)) : segW;
            gui->SetCursorScreenPos(sp);
            gui->PushID(i);
            const bool hit     = gui->InvisibleButton("##seg", ImVec2(w, std::floor(size.y)));
            const bool hovered = gui->IsItemHovered();
            gui->PopID();
            if (hit && sel != i)
                sel = i, changed = true;
            const bool on = i == sel;
            if (on)
                Round(gui, ImVec2(sp.x + 2, sp.y + 2), ImVec2(w - 4, size.y - 4), Hex(0xcf733eaf), Hex(0xe6b47978), 6.0f, 1.0f);
            else if (hovered)
                Round(gui, ImVec2(sp.x + 2, sp.y + 2), ImVec2(w - 4, size.y - 4), kHover, kNone, 6.0f, 0.0f);
            PushFont(gui, on ? Font::SemiBold : Font::Body, px);
            ember::TextCenter(gui, std::floor(sp.x + w * 0.5f), p.y + std::floor((size.y - gui->GetTextLineHeight()) * 0.5f), on ? kIvory : kMuted, items[i]);
            PopFont(gui);
        }
        gui->PopID();
        gui->SetCursorScreenPos(ImVec2(p.x, p.y + size.y));
        gui->Dummy(ImVec2(size.x, 0)); // ImGui 1.92: an item must follow SetCursorScreenPos
        return changed;
    }

    auto Dropdown(host::Gui* gui, IDirect3DTexture8* white, const char* id, const char* const* items, int count, int& index, const ImVec2& size,
        const char* preview) -> bool
    {
        if (count <= 0)
            return false;
        index              = std::clamp(index, 0, count - 1);
        const char* full   = preview != nullptr ? preview : items[index];
        const ImVec2 p     = gui->GetCursorScreenPos();
        bool changed       = false;
        PushFont(gui, Font::Medium, 13.0f);
        std::string text  = full;
        const float textW = size.x - 44.0f;
        if (gui->CalcTextSize(text.c_str()).x > textW)
        {
            while (!text.empty() && gui->CalcTextSize((text + "...").c_str()).x > textW)
                text.pop_back();
            text += "...";
        }
        gui->PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
        gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f, std::max(0.0f, (size.y - gui->GetFontSize()) * 0.5f)));
        gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(kTrack));
        gui->PushStyleColor(ImGuiCol_FrameBgHovered, ToVec4(Hex(0x20263fff)));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(Hex(0xe6b479a0)));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(kIvory));
        gui->SetNextItemWidth(size.x);
        const bool open = gui->BeginCombo(id, text.c_str(), ImGuiComboFlags_NoArrowButton | ImGuiComboFlags_HeightLarge);
        gui->PopStyleColor(4);
        gui->PopStyleVar(3);
        if (open)
        {
            for (int i = 0; i < count; ++i)
            {
                const bool selected = i == index;
                gui->PushID(i);
                if (gui->Selectable(items[i], selected))
                    index = i, changed = true;
                gui->PopID();
                if (selected)
                    gui->SetItemDefaultFocus();
            }
            gui->EndCombo();
        }
        PopFont(gui);
        if (text != full && !open && gui->IsMouseHoveringRect(p, ImVec2(p.x + size.x, p.y + size.y)))
            gui->SetTooltip("%s", full);
        // Chevron image (CFG2). The combo has no arrow of its own; an open combo draws into its popup.
        if (const BtnTex* ch = FindBtn(Btn::Chevron))
        {
            const bool over = gui->IsMouseHoveringRect(p, ImVec2(p.x + size.x, p.y + size.y));
            PaintBtn(gui, *ch, ImVec2(p.x + size.x - 8.0f - static_cast<float>(ch->lw), p.y + (size.y - static_cast<float>(ch->lh)) * 0.5f), open ? 2 : over ? 1 : 0);
        }
        else
            Triangle(gui, white, ImVec2(p.x + size.x - 22.0f, p.y + (size.y - 5.0f) * 0.5f), 9.0f, true, kAmber);
        gui->SetCursorScreenPos(ImVec2(p.x, p.y + size.y));
        gui->Dummy(ImVec2(size.x, 0));
        return changed;
    }

    auto PillButton(host::Gui* gui, const char* label, bool primary, float h) -> bool
    {
        const char* hash = std::strstr(label, "##");
        const std::string shown(label, hash != nullptr ? hash : label + std::strlen(label));
        PushFont(gui, Font::Medium, 12.5f);
        const float w  = gui->CalcTextSize(shown.c_str()).x + 30.0f;
        // Chrome first, the button last: it stays the last item, so IsItemHovered / tooltips refer to it.
        const ImVec2 p  = gui->GetCursorScreenPos();
        const bool hov  = gui->IsMouseHoveringRect(p, ImVec2(p.x + w, p.y + h));
        const bool held = hov && gui->IsMouseDown(0);
        const Rgba fill = primary ? (held ? Hex(0xe08a4af0) : hov ? Hex(0xcf733ef0) : Hex(0xcf733ed0)) : (held ? Hex(0xcf733e70) : hov ? Hex(0xcf733e40) : kTrack);
        Round(gui, p, ImVec2(w, h), fill, primary ? Hex(0xe6b479a0) : Hex(0xe6b479c0), h * 0.5f, 1.0f);
        ember::TextCenter(gui, p.x + w * 0.5f, p.y + (h - gui->GetTextLineHeight()) * 0.5f, primary ? kIvory : kAmber, shown.c_str());
        PopFont(gui);
        gui->SetCursorScreenPos(p);
        return gui->InvisibleButton(label, ImVec2(w, h));
    }

    auto ReloadSpan(host::Gui* gui, Context& ctx) -> float
    {
        EnsureButtons(ctx);
        const Btn want = CrispReloadWord(ctx) || FindBtn(Btn::ReloadIcon) == nullptr ? Btn::Reload : Btn::ReloadIcon;
        if (const BtnTex* t = FindBtn(want))
            return static_cast<float>(t->lw);
        PushFont(gui, Font::Medium, 12.5f);
        const float w = gui->CalcTextSize("Reload").x + 30.0f;
        PopFont(gui);
        return w;
    }
    auto ReloadButton(host::Gui* gui, Context& ctx) -> bool
    {
        EnsureButtons(ctx);
        const Btn want = CrispReloadWord(ctx) || FindBtn(Btn::ReloadIcon) == nullptr ? Btn::Reload : Btn::ReloadIcon;
        if (const BtnTex* t = FindBtn(want))
            return ImageBtn(gui, "##fpui_reload", *t, true, false, "Read the settings again from the config file (changes not yet saved are dropped).");
        return PillButton(gui, "Reload##fpui_reload", false, 22.0f);
    }

    namespace
    {
        struct VarF
        {
            ImGuiStyleVar v;
            float f;
        };
        struct VarV
        {
            ImGuiStyleVar v;
            ImVec2 x;
        };
        struct Col
        {
            ImGuiCol c;
            uint32_t hex;
        };
        // CFG1 window style: 8-10 px rounding everywhere, glass colours, no hard selection blocks.
        constexpr VarF kVarF[] = {{ImGuiStyleVar_WindowRounding, 10}, {ImGuiStyleVar_ChildRounding, 8}, {ImGuiStyleVar_FrameRounding, 8},
            {ImGuiStyleVar_PopupRounding, 8}, {ImGuiStyleVar_GrabRounding, 8}, {ImGuiStyleVar_ScrollbarRounding, 8}, {ImGuiStyleVar_WindowBorderSize, 1},
            {ImGuiStyleVar_ChildBorderSize, 1}, {ImGuiStyleVar_FrameBorderSize, 1}, {ImGuiStyleVar_IndentSpacing, 16}, {ImGuiStyleVar_ScrollbarSize, 8},
            {ImGuiStyleVar_GrabMinSize, 12}};
        const VarV kVarV[] = {{ImGuiStyleVar_FramePadding, {10, 6}}, {ImGuiStyleVar_ItemSpacing, {10, 8}}, {ImGuiStyleVar_ItemInnerSpacing, {8, 6}}};
        constexpr Col kCols[] = {{ImGuiCol_WindowBg, 0x161a30da}, {ImGuiCol_ChildBg, 0x00000000}, {ImGuiCol_PopupBg, 0x161a30f4},
            {ImGuiCol_Border, 0xe6b47996}, {ImGuiCol_Separator, 0xe6b4793c}, {ImGuiCol_Text, 0xf3e9d8ff}, {ImGuiCol_TextDisabled, 0x9a8f80ff},
            {ImGuiCol_FrameBg, 0x0a0c18e6}, {ImGuiCol_FrameBgHovered, 0x20263fff}, {ImGuiCol_FrameBgActive, 0x2a2f4aff}, {ImGuiCol_SliderGrab, 0xe6b479ff},
            {ImGuiCol_SliderGrabActive, 0xfff3e0ff}, {ImGuiCol_Button, 0x0a0c18e6}, {ImGuiCol_ButtonHovered, 0xcf733e55}, {ImGuiCol_ButtonActive, 0xcf733eaa},
            {ImGuiCol_Header, 0xcf733e80}, {ImGuiCol_HeaderHovered, 0xf3e9d81c}, {ImGuiCol_HeaderActive, 0xcf733eaa}, {ImGuiCol_CheckMark, 0xe6b479ff},
            {ImGuiCol_ScrollbarBg, 0x00000000}, {ImGuiCol_ScrollbarGrab, 0xe6b4795a}, {ImGuiCol_ScrollbarGrabHovered, 0xe6b47990},
            {ImGuiCol_ScrollbarGrabActive, 0xe6b479c0}, {ImGuiCol_TitleBg, 0x161a30e1}, {ImGuiCol_TitleBgActive, 0x161a30e1},
            {ImGuiCol_TextSelectedBg, 0xcf733e66}};
    } // namespace

    WindowStyle::WindowStyle(host::Gui* gui) : gui_{gui}
    {
        for (const auto& v : kVarF)
            gui_->PushStyleVar(v.v, v.f);
        for (const auto& v : kVarV)
            gui_->PushStyleVar(v.v, v.x);
        for (const auto& c : kCols)
            gui_->PushStyleColor(c.c, ToVec4(Hex(c.hex)));
    }
    WindowStyle::~WindowStyle(void)
    {
        gui_->PopStyleColor(static_cast<int>(std::size(kCols)));
        gui_->PopStyleVar(static_cast<int>(std::size(kVarF) + std::size(kVarV)));
    }

    auto Header(host::Gui* gui, Context& ctx, const char* title, const char* pill, const char* sub, bool& open, float hh) -> float
    {
        EnsureButtons(ctx);
        const ImVec2 wp = gui->GetWindowPos();
        const float ww  = gui->GetWindowSize().x;
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(wp.x + 12, wp.y + 1), ImVec2(ww - 24, 1), ImVec2(0, 0), ImVec2(1, 1), Hex(0xfff0dc28));
        float x = wp.x + 22.0f;
        if (const BtnTex* badge = FindBtn(Btn::Badge))
        {
            PaintBtn(gui, *badge, ImVec2(x, wp.y + (hh - static_cast<float>(badge->lh)) * 0.5f), 0);
            x += static_cast<float>(badge->lw) + 8.0f;
        }
        PushFont(gui, Font::Title, 17.0f);
        x += TrackedText(gui, ImVec2(x, wp.y + (hh - gui->GetTextLineHeight()) * 0.5f), kAmber, Upper(title).c_str(), 1.6f) + 12.0f;
        PopFont(gui);
        if (pill != nullptr && pill[0] != '\0')
        {
            PushFont(gui, Font::Medium, 10.5f);
            const ImVec2 vs(gui->CalcTextSize(pill).x + 16.0f, 20.0f);
            Round(gui, ImVec2(x, wp.y + (hh - vs.y) * 0.5f), vs, kTrack, Hex(0xe6b47978), vs.y * 0.5f, 1.0f);
            ember::TextCenter(gui, x + vs.x * 0.5f, wp.y + (hh - gui->GetTextLineHeight()) * 0.5f, kAmber, pill);
            PopFont(gui);
            x += vs.x + 12.0f;
        }
        if (sub != nullptr && sub[0] != '\0')
        {
            PushFont(gui, Font::Medium, 14.0f);
            ember::Text(gui, ImVec2(x, wp.y + (hh - gui->GetTextLineHeight()) * 0.5f), kIvory, sub);
            PopFont(gui);
        }
        const float cb = 22.0f;
        const ImVec2 cp(std::floor(wp.x + ww - 18.0f - cb), std::floor(wp.y + (hh - cb) * 0.5f));
        gui->SetCursorScreenPos(cp);
        if (const BtnTex* t = FindBtn(Btn::Close))
        {
            if (ImageBtn(gui, "##fpui_close", *t, true, false))
                open = false;
        }
        else
        {
            if (gui->InvisibleButton("##fpui_close", ImVec2(cb, cb)))
                open = false;
            Round(gui, cp, ImVec2(cb, cb), gui->IsItemHovered() ? Hex(0xcf733e80) : kTrack, Hex(0xe6b479c0), cb * 0.5f, 1.0f);
            PushFont(gui, Font::Medium, 15.0f);
            ember::TextCenter(gui, cp.x + cb * 0.5f, cp.y + (cb - gui->GetTextLineHeight()) * 0.5f, kAmber, "\xC3\x97"); // ×
            PopFont(gui);
        }
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(wp.x + 16, wp.y + hh), ImVec2(ww - 32, 1), ImVec2(0, 0), ImVec2(1, 1), Hex(0xe6b4793c));
        return cp.x;
    }

    void LoadCards(const char* collapsed)
    {
        auto& set = Collapsed();
        set.clear();
        std::string s = collapsed != nullptr ? collapsed : "";
        size_t start  = 0;
        while (start < s.size())
        {
            const size_t bar = s.find('|', start);
            const std::string key = s.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
            if (!key.empty())
                set.insert(key);
            if (bar == std::string::npos)
                break;
            start = bar + 1;
        }
    }
    auto SaveCards(void) -> std::string
    {
        std::string s;
        for (const auto& k : Collapsed())
            s += (s.empty() ? "" : "|") + k;
        return s;
    }

    // ---- controller navigation --------------------------------------------------------------------

    auto Nav(void) -> NavState&
    {
        static NavState n;
        return n;
    }
    void NavFrame(bool on)
    {
        NavState& n = Nav();
        n.on        = on;
        n.lastCount = n.count;
        n.count     = 0;
        n.moved     = false;
        if (!on || n.lastCount <= 0)
            return;
        if (pad::Pressed(pad::Down))
            n.focus = (n.focus + 1) % n.lastCount, n.moved = true;
        if (pad::Pressed(pad::Up))
            n.focus = (n.focus + n.lastCount - 1) % n.lastCount, n.moved = true;
        n.focus = std::clamp(n.focus, 0, n.lastCount - 1);
    }
    // Controller step for a slider: x1, x10 after holding left / right for a second.
    static auto PadSteps(void) -> int
    {
        const float held = std::max(pad::HeldFor(pad::Left), pad::HeldFor(pad::Right));
        const int dir    = (pad::Pressed(pad::Right) ? 1 : 0) - (pad::Pressed(pad::Left) ? 1 : 0);
        return dir * (held > 1.0f ? 10 : 1);
    }

    // ---- cards and rows ---------------------------------------------------------------------------

    Grid::Grid(host::Gui* gui, Context& ctx, const char* page) : gui_{gui}, ctx_{ctx}, page_{page} { EnsureButtons(ctx_); }
    Grid::~Grid(void) { CloseCard(); }

    void Grid::Section(const char* title) { OpenCard(title); }
    void Grid::Free(void) { CloseCard(); }

    void Grid::OpenCard(const char* title)
    {
        CloseCard();
        gui_->PushStyleVar(ImGuiStyleVar_ChildRounding, 9.0f);
        gui_->PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
        gui_->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 6.0f));
        gui_->PushStyleColor(ImGuiCol_ChildBg, ToVec4(Hex(0x1a1f38c8)));
        gui_->PushStyleColor(ImGuiCol_Border, ToVec4(Hex(0xe6b47946)));
        // Card ids are numbered per frame, not per Grid: a page may build several Grids (the chat page plus
        // the host's Ember Dock card) and two children with one id would merge into one window.
        static int seq = 0, seqFrame = -1;
        if (gui_->GetFrameCount() != seqFrame)
            seq = 0, seqFrame = gui_->GetFrameCount();
        char id[32]{};
        ::sprintf_s(id, "##cfg_card_%d", seq++);
        ++cards_;
        gui_->BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        inCard_    = true;
        collapsed_ = false;
        if (title == nullptr || title[0] == '\0')
            return;

        // Header: collapse arrow + caps title; the whole row toggles. Open / closed is saved per page.
        const char* page    = page_ != nullptr ? page_ : ctx_.settingsModule != nullptr ? ctx_.settingsModule->Title() : "Performance";
        const std::string key = std::string(page) + "/" + title;
        const ImVec2 hp      = gui_->GetCursorScreenPos();
        const float w = gui_->GetContentRegionAvail().x, hh = 30.0f;
        if (gui_->InvisibleButton("##card_hdr", ImVec2(w, hh)))
        {
            auto& set = Collapsed();
            if (!set.erase(key))
                set.insert(key);
            ctx_.MarkDirty();
        }
        const bool hovered = gui_->IsItemHovered();
        const bool active  = gui_->IsItemActive();
        collapsed_         = Collapsed().count(key) != 0;
        const Rgba titleC  = hovered ? kIvory : kAmber;
        const BtnTex* fold = FindBtn(collapsed_ ? Btn::CollapseRight : Btn::CollapseDown);
        const float titleX = fold != nullptr ? hp.x + static_cast<float>(fold->lw) + 6.0f : hp.x + 16.0f;
        if (fold != nullptr)
            PaintBtn(gui_, *fold, ImVec2(hp.x, hp.y + (hh - static_cast<float>(fold->lh)) * 0.5f), active ? 2 : hovered ? 1 : 0);
        else
            Triangle(gui_, ctx_.white, ImVec2(hp.x, hp.y + (hh - 7.0f) * 0.5f), 7.0f, !collapsed_, titleC);
        PushFont(gui_, Font::Caps, 12.0f);
        TrackedText(gui_, ImVec2(titleX, hp.y + (hh - gui_->GetTextLineHeight()) * 0.5f), titleC, Upper(title).c_str(), 1.4f);
        PopFont(gui_);
        if (!collapsed_ && ctx_.white != nullptr)
            ui::ImageAt(gui_, ctx_.white, ImVec2(hp.x, hp.y + hh), ImVec2(w, 1), ImVec2(0, 0), ImVec2(1, 1), Hex(0xe6b47940));
        gui_->SetCursorScreenPos(ImVec2(hp.x, hp.y + hh + (collapsed_ ? 0.0f : 4.0f)));
        gui_->Dummy(ImVec2(0, 0));
    }

    void Grid::CloseCard(void)
    {
        if (!inCard_)
            return;
        gui_->Dummy(ImVec2(0, 2));
        gui_->EndChild();
        gui_->PopStyleColor(2);
        gui_->PopStyleVar(3);
        if (focusY_ >= 0.0f) // back in the scrolling page: bring the controller's row into view
        {
            gui_->SetScrollFromPosY(focusY_ - gui_->GetWindowPos().y, 0.35f); // window-relative; ImGui adds the scroll
            focusY_ = -1.0f;
        }
        inCard_    = false;
        collapsed_ = false;
        gui_->Dummy(ImVec2(0, 4)); // gap before the next card
    }

    // The control column for sliders / dropdowns: 300 px, less on a narrow page.
    auto Grid::WideW(void) const -> float { return std::clamp(gui_->GetContentRegionAvail().x * 0.48f, 140.0f, 300.0f); }

    auto Grid::BeginRow(const char* label, const char* desc, float controlW, float controlH, bool focusable) -> bool
    {
        if (!inCard_)
            OpenCard(nullptr);
        if (collapsed_)
            return false;
        NavState& nav = Nav();
        focused_      = false;
        rowStart_ = gui_->GetCursorScreenPos();
        if (focusable && nav.on)
        {
            focused_ = nav.count++ == nav.focus;
            if (focused_ && nav.moved) // the card doesn't scroll: the page scrolls to it in CloseCard
                focusY_ = rowStart_.y;
        }
        rowW_             = gui_->GetContentRegionAvail().x;
        ctlW_             = controlW < 0.0f ? WideW() : controlW;
        const float leftW = std::max(80.0f, rowW_ - ctlW_ - 24.0f);
        const bool hasDesc = desc != nullptr && desc[0] != '\0';

        PushFont(gui_, Font::SemiBold, kLabelPx);
        const float labelH = gui_->CalcTextSize(label, nullptr, false, leftW).y;
        PopFont(gui_);
        float descH = 0.0f;
        if (hasDesc)
        {
            PushFont(gui_, Font::Body, kDescPx);
            descH = gui_->CalcTextSize(desc, nullptr, false, leftW).y;
            PopFont(gui_);
        }
        const float textH = labelH + (hasDesc ? 2.0f + descH : 0.0f);
        rowH_             = std::max(textH, controlH) + 2.0f * kRowPad;
        const float ty    = rowStart_.y + (rowH_ - textH) * 0.5f;

        gui_->SetCursorScreenPos(ImVec2(rowStart_.x, ty));
        PushFont(gui_, Font::SemiBold, kLabelPx);
        gui_->PushTextWrapPos(gui_->GetCursorPosX() + leftW);
        gui_->TextColored(ToVec4(kIvory), "%s", label);
        gui_->PopTextWrapPos();
        PopFont(gui_);
        if (hasDesc)
        {
            gui_->SetCursorScreenPos(ImVec2(rowStart_.x, ty + labelH + 2.0f));
            PushFont(gui_, Font::Body, kDescPx);
            gui_->PushTextWrapPos(gui_->GetCursorPosX() + leftW);
            gui_->TextColored(ToVec4(kDim), "%s", desc);
            gui_->PopTextWrapPos();
            PopFont(gui_);
        }
        ctl_ = ImVec2(rowStart_.x + rowW_ - ctlW_, rowStart_.y + (rowH_ - controlH) * 0.5f);
        gui_->SetCursorScreenPos(ctl_);
        gui_->PushID(label);
        return true;
    }

    void Grid::EndRow(void)
    {
        gui_->PopID();
        if (focused_) // controller focus: an amber outline around the row
            Round(gui_, ImVec2(rowStart_.x - 8.0f, rowStart_.y + 1.0f), ImVec2(rowW_ + 16.0f, rowH_ - 2.0f), Rgba{kEmber.r, kEmber.g, kEmber.b, 0.10f}, kAmber, 7.0f, 1.5f);
        gui_->SetCursorScreenPos(ImVec2(rowStart_.x, rowStart_.y + rowH_));
        gui_->Dummy(ImVec2(rowW_, 0));
    }

    // ---- controls ---------------------------------------------------------------------------------

    auto Grid::Toggle(const char* label, const char* desc, bool& v) -> bool
    {
        if (!BeginRow(label, desc, kTogW, kTogH))
            return false;
        const ImVec2 p = ctl_;
        bool changed   = false;
        const BtnTex* onImg  = FindBtn(Btn::ToggleOn);
        const BtnTex* offImg = FindBtn(Btn::ToggleOff);
        if (focused_ && (pad::Pressed(pad::Confirm) || pad::Pressed(pad::Left) || pad::Pressed(pad::Right)))
            v = !v, changed = true;
        if (onImg != nullptr && offImg != nullptr)
        {
            gui_->SetCursorScreenPos(p);
            if (ImageBtn(gui_, "##pill", v ? *onImg : *offImg, true, false))
                v = !v, changed = true;
            EndRow();
            return changed;
        }
        if (gui_->InvisibleButton("##pill", ImVec2(kTogW, kTogH)))
            v = !v, changed = true;
        const bool hovered = gui_->IsItemHovered();
        // Animated knob: a fixed 0.12 s slide that always lands exactly at the end; snaps to the value when
        // the toggle wasn't drawn last frame (a page just opened), so it never slides on its own.
        Knob& kn       = Knobs()[gui_->GetItemID()];
        const int f    = gui_->GetFrameCount();
        const float to = v ? 1.0f : 0.0f;
        if (kn.frame != f - 1 && kn.frame != f)
            kn.k = to;
        else
        {
            const float stepK = std::min(1.0f, gui_->GetIO().DeltaTime / 0.12f);
            kn.k              = kn.k < to ? std::min(to, kn.k + stepK) : std::max(to, kn.k - stepK);
        }
        kn.frame      = f;
        const float k = kn.k * kn.k * (3.0f - 2.0f * kn.k); // ease in/out
        Round(gui_, p, ImVec2(kTogW, kTogH), v ? Hex(0xcf733ee0) : kTrack, v ? Hex(0xe6b47960) : (hovered ? Hex(0xe6b47978) : kAmberDim), kTogH * 0.5f, 1.0f);
        PushFont(gui_, Font::SemiBold, 8.5f);
        const float ty = p.y + (kTogH - gui_->GetTextLineHeight()) * 0.5f;
        if (v)
            ember::Text(gui_, ImVec2(p.x + 9.0f, ty), kIvory, "ON");
        else
            ember::TextRight(gui_, p.x + kTogW - 8.0f, ty, kMuted, "OFF");
        PopFont(gui_);
        const float d  = 15.0f;
        const float kx = p.x + 3.5f + k * (kTogW - 7.0f - d);
        Round(gui_, ImVec2(kx, p.y + 3.5f), ImVec2(d, d), v ? kIvory : kCream, kNone, d * 0.5f, 0.0f);
        EndRow();
        return changed;
    }

    // [-] [track ===gradient===] (value) [+] in the control column.
    template <typename T>
    static auto Stepper(host::Gui* gui, Context& ctx, T& v, T lo, T hi, T step, const char* fmt, const ImVec2& p, float width) -> bool
    {
        const float h = kCtlH;
        const T s     = gui->GetIO().KeyShift ? static_cast<T>(step * 10) : step;
        auto snap     = [&](T x) -> T {
            x = std::clamp(x, lo, hi);
            if constexpr (std::is_floating_point_v<T>)
                x = std::clamp(static_cast<T>(lo + std::round((x - lo) / step) * step), lo, hi);
            return x;
        };
        char val[32]{};
        if constexpr (std::is_floating_point_v<T>)
            ::sprintf_s(val, fmt, static_cast<double>(v));
        else
            ::sprintf_s(val, fmt, v);
        PushFont(gui, Font::Medium, 10.5f);
        const float valW = std::max(40.0f, gui->CalcTextSize(val).x + 16.0f);
        PopFont(gui);

        bool changed = false, typeIt = false;
        gui->SetCursorScreenPos(p);
        if (const BtnTex* dec = FindBtn(Btn::Minus))
        {
            if (ImageBtn(gui, "##dec", *dec, v > lo, true, "Decrease  \xC2\xB7  Shift = \xC3\x97" "10"))
                v = snap(v - s), changed = true;
        }
        else if (RoundButton(gui, "##dec", "-", h))
            v = snap(v - s), changed = true;

        // Track with the gradient fill; a transparent slider on top takes the drags (typing is ours).
        const float tx = p.x + h + 6.0f, tw = std::max(30.0f, width - 2.0f * (h + 6.0f) - valW - 8.0f), ty = p.y + (h - 8.0f) * 0.5f;
        Round(gui, ImVec2(tx, ty), ImVec2(tw, 8.0f), kTrack, Hex(0xe6b47930), 4.0f, 1.0f);
        const float frac = hi > lo ? std::clamp(static_cast<float>(v - lo) / static_cast<float>(hi - lo), 0.0f, 1.0f) : 0.0f;
        if (frac > 0.0f)
        {
            const float fw = std::max(8.0f, (tw - 2.0f) * frac);
            if (IDirect3DTexture8* grad = ember::Tex(ctx, "config\\slider_grad"); grad != nullptr)
                ui::ImageAt(gui, grad, ImVec2(tx + 1, ty + 1), ImVec2(fw, 6.0f), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            else
                Round(gui, ImVec2(tx + 1, ty + 1), ImVec2(fw, 6.0f), kEmber, kNone, 3.0f, 0.0f);
            if (ctx.white != nullptr && fw > 4.0f)
                ui::ImageAt(gui, ctx.white, ImVec2(tx + 2, ty + 1), ImVec2(fw - 2.0f, 1), ImVec2(0, 0), ImVec2(1, 1), Hex(0xfff0dc46));
        }
        gui->SetCursorScreenPos(ImVec2(tx, p.y));
        gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(kNone));
        gui->PushStyleColor(ImGuiCol_FrameBgHovered, ToVec4(Rgba{1, 1, 1, 0.03f}));
        gui->PushStyleColor(ImGuiCol_FrameBgActive, ToVec4(Rgba{1, 1, 1, 0.05f}));
        gui->PushStyleColor(ImGuiCol_SliderGrab, ToVec4(kNone));
        gui->PushStyleColor(ImGuiCol_SliderGrabActive, ToVec4(kNone));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(kNone));
        gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, std::max(0.0f, (h - gui->GetFontSize()) * 0.5f)));
        gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        gui->PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        gui->PushStyleVar(ImGuiStyleVar_GrabMinSize, 1.0f);
        // Ctrl+click types a value: caught before the slider, which would otherwise jump to the mouse first.
        const bool ctrlClick = gui->GetIO().KeyCtrl && gui->IsMouseClicked(0) && gui->IsMouseHoveringRect(ImVec2(tx, p.y), ImVec2(tx + tw, p.y + h));
        constexpr ImGuiSliderFlags kFlags = ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput;
        if (ctrlClick)
        {
            typeIt = true;
            gui->InvisibleButton("##s", ImVec2(tw, h)); // same space, value untouched this frame
        }
        else
        {
            gui->SetNextItemWidth(tw);
            if constexpr (std::is_integral_v<T>)
                changed |= gui->SliderInt("##s", &v, lo, hi, fmt, kFlags);
            else if (gui->SliderFloat("##s", &v, lo, hi, fmt, kFlags))
                v = snap(v), changed = true;
        }
        gui->PopStyleVar(4);
        gui->PopStyleColor(6);

        // Value pill: click it to type a value.
        const float vx = tx + tw + 8.0f;
        gui->SetCursorScreenPos(ImVec2(vx, p.y));
        if (gui->InvisibleButton("##val", ImVec2(valW, h)))
            typeIt = true;
        if (const BtnTex* pill = FindBtn(Btn::SliderPill); pill != nullptr && pill->pw != 0 && pill->ph != 0)
        {
            const int which = gui->IsItemActive() ? 2 : gui->IsItemHovered() ? 1 : 0;
            IDirect3DTexture8* face = pill->tex[which] != nullptr ? pill->tex[which] : pill->tex[0];
            const float srcM = Buttons().hi ? 22.0f : 11.0f;
            ui::NineSlice(gui, face, pill->pw, pill->ph, ImVec2(std::floor(vx), std::floor(p.y)), ImVec2(valW, h), srcM, 11.0f, Rgba{1, 1, 1, 1}, 1.0f);
        }
        else
            Round(gui, ImVec2(vx, p.y), ImVec2(valW, h), kTrack, gui->IsItemHovered() ? kAmber : Hex(0xe6b47978), h * 0.5f, 1.0f);
        PushFont(gui, Font::Medium, 10.5f);
        ember::TextCenter(gui, vx + valW * 0.5f, p.y + (h - gui->GetTextLineHeight()) * 0.5f, kIvory, val);
        PopFont(gui);

        gui->SetCursorScreenPos(ImVec2(vx + valW + 6.0f, p.y));
        if (const BtnTex* inc = FindBtn(Btn::Plus))
        {
            if (ImageBtn(gui, "##inc", *inc, v < hi, true, "Increase  \xC2\xB7  Shift = \xC3\x97" "10"))
                v = snap(v + s), changed = true;
        }
        else if (RoundButton(gui, "##inc", "+", h))
            v = snap(v + s), changed = true;

        // Type a value (one popup at a time, so one buffer is enough).
        static double typed = 0.0;
        if (typeIt)
        {
            typed = static_cast<double>(v);
            gui->OpenPopup("##type");
        }
        if (gui->BeginPopup("##type"))
        {
            if (gui->IsWindowAppearing())
                gui->SetKeyboardFocusHere();
            gui->SetNextItemWidth(120.0f);
            float f = static_cast<float>(typed);
            const bool done = gui->InputFloat("##typed", &f, 0.0f, 0.0f, std::is_integral_v<T> ? "%.0f" : "%.3f",
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            typed = f;
            if (done)
            {
                if constexpr (std::is_integral_v<T>)
                    v = std::clamp(static_cast<T>(std::lround(typed)), lo, hi);
                else
                    v = snap(static_cast<T>(typed));
                changed = true;
                gui->CloseCurrentPopup();
            }
            gui->EndPopup();
        }
        return changed;
    }

    auto Grid::Slider(const char* label, const char* desc, float& v, float min, float max, const char* fmt) -> bool
    {
        if (!BeginRow(label, desc, -1.0f, kCtlH))
            return false;
        bool changed = Stepper<float>(gui_, ctx_, v, min, max, StepFor(fmt), fmt, ctl_, ctlW_);
        if (const int n = focused_ ? PadSteps() : 0; n != 0)
        {
            const float step = StepFor(fmt);
            v                = std::clamp(min + std::round((v + n * step - min) / step) * step, min, max);
            changed          = true;
        }
        EndRow();
        return changed;
    }
    auto Grid::Slider(const char* label, const char* desc, int& v, int min, int max, const char* fmt) -> bool
    {
        if (!BeginRow(label, desc, -1.0f, kCtlH))
            return false;
        bool changed = Stepper<int>(gui_, ctx_, v, min, max, 1, fmt, ctl_, ctlW_);
        if (const int n = focused_ ? PadSteps() : 0; n != 0)
            v = std::clamp(v + n, min, max), changed = true;
        EndRow();
        return changed;
    }

    // A dropdown (amber chevron), or a segmented control for two or three short options.
    auto Grid::Choice(const char* label, const char* desc, int& index, const char* const* items, int count) -> bool
    {
        if (!inCard_)
            OpenCard(nullptr); // measure inside the card (WideW is the card's width, not the page's)
        const bool seg = count >= 2 && count <= 3 && SegmentedWidth(gui_, items, count, 0.0f) <= WideW();
        const float h  = seg ? 26.0f : 28.0f;
        if (!BeginRow(label, desc, -1.0f, h))
            return false;
        bool changed = false;
        if (count > 0)
        {
            index = std::clamp(index, 0, count - 1);
            if (seg)
            {
                int s = index;
                if (Segmented(gui_, "##seg", items, count, s, ImVec2(ctlW_, h)))
                    index = s, changed = true;
            }
            else
            {
                char buf[160]{};
                ::sprintf_s(buf, "%s (%d/%d)", items[index], index + 1, count);
                changed |= Dropdown(gui_, ctx_.white, "##dd", items, count, index, ImVec2(ctlW_, h), buf);
            }
            if (focused_ && (pad::Pressed(pad::Right) || pad::Pressed(pad::Confirm)))
                index = (index + 1) % count, changed = true;
            if (focused_ && pad::Pressed(pad::Left))
                index = (index + count - 1) % count, changed = true;
        }
        EndRow();
        return changed;
    }

    auto Grid::Button(const char* label, const char* desc, const char* button) -> bool
    {
        PushFont(gui_, Font::Medium, 12.5f);
        const float w = std::max(kTogW + 20.0f, gui_->CalcTextSize(button).x + 28.0f);
        PopFont(gui_);
        if (!BeginRow(label, desc, w, 24.0f))
            return false;
        gui_->PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
        gui_->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        gui_->PushStyleColor(ImGuiCol_Button, ToVec4(kTrack));
        gui_->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.33f}));
        gui_->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.66f}));
        gui_->PushStyleColor(ImGuiCol_Border, ToVec4(kAmber));
        gui_->PushStyleColor(ImGuiCol_Text, ToVec4(kAmber));
        PushFont(gui_, Font::Medium, 12.5f);
        const bool clicked = gui_->Button(button, ImVec2(w, 24.0f)) || (focused_ && pad::Pressed(pad::Confirm));
        PopFont(gui_);
        gui_->PopStyleColor(5);
        gui_->PopStyleVar(2);
        EndRow();
        return clicked;
    }

    auto Grid::Color(const char* label, const char* desc, ember::ColourSetting& v, const Rgba& fallback, const char* resetLabel) -> bool
    {
        PushFont(gui_, Font::Medium, 12.5f);
        const float resetW = gui_->CalcTextSize(resetLabel).x + 24.0f;
        PopFont(gui_);
        const float swatch = 24.0f, gap = 8.0f;
        if (!BeginRow(label, desc, swatch + gap + resetW, 24.0f))
            return false;
        bool changed = false;
        const Rgba shown = v.custom ? v.colour : fallback;
        float rgb[3] = {shown.r, shown.g, shown.b};
        gui_->PushID(label);
        if (gui_->ColorEdit3("##colour", rgb, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoAlpha))
        {
            v.custom = true;
            v.colour = Rgba{rgb[0], rgb[1], rgb[2], 1.0f};
            changed  = true;
        }
        gui_->SameLine(0.0f, gap);
        gui_->PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
        gui_->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        gui_->PushStyleColor(ImGuiCol_Button, ToVec4(kTrack));
        gui_->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.33f}));
        gui_->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(Rgba{kEmber.r, kEmber.g, kEmber.b, 0.66f}));
        gui_->PushStyleColor(ImGuiCol_Border, ToVec4(v.custom ? kAmber : kDim));
        gui_->PushStyleColor(ImGuiCol_Text, ToVec4(v.custom ? kAmber : kDim));
        PushFont(gui_, Font::Medium, 12.5f);
        // Back to the default: only while a colour of the player's is set.
        if ((gui_->Button(resetLabel, ImVec2(resetW, 24.0f)) || (focused_ && pad::Pressed(pad::Confirm))) && v.custom)
        {
            v.custom = false;
            changed  = true;
        }
        PopFont(gui_);
        gui_->PopStyleColor(5);
        gui_->PopStyleVar(2);
        gui_->PopID();
        EndRow();
        return changed;
    }

    void Grid::Info(const char* label, const char* value)
    {
        if (BeginRow(label, value, 0.0f, 0.0f, false)) // read-only: the controller skips it
            EndRow();
    }
} // namespace farplaneui::cfg
