/**
 * See gui_tsunagi.hpp. Compiled against Tsunagi's Dear ImGui headers, never the Ashita SDK's.
 */
#if FARPLANEUI_HOST_DIFF

#include "gui_tsunagi.hpp"

#include "imgui.h"                 // Tsunagi's vendored Dear ImGui
#include "imgui_internal.h"        // BeginMenuEx / MenuItemEx, which Ashita's interface exposes
#include "render/imgui_d3d8.hpp"   // Tsunagi
#include "render/imgui_assert.hpp" // Tsunagi

#include <d3d8.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

#include "generated/gui_interface.generated.hpp" // declares IGuiManager in terms of the types above

// Virtual key to ImGuiKey, from the vendored Win32 backend (built into Tsunagi's render library).
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM wParam, LPARAM lParam);

namespace host::tsu
{
    namespace
    {
        // Every method forwards to the same-named function of our ImGui (generated), except the
        // few written out below.
        class TsunagiGui final : public IGuiManager
        {
        public:
#include "generated/gui_tsunagi.generated.inc"

        private:
            bool visible_{true};
        };

        // Ashita-specific: whether the GUI as a whole is shown. Ours is shown whenever it is active.
        auto TsunagiGui::GetVisible(void) const -> bool { return visible_; }
        void TsunagiGui::SetVisible(const bool visible) { visible_ = visible; }

        // The context belongs to this file, not to callers.
        auto TsunagiGui::CreateContext(ImFontAtlas*) -> ImGuiContext* { return ImGui::GetCurrentContext(); }
        void TsunagiGui::DestroyContext(ImGuiContext*) {}
        auto TsunagiGui::GetCurrentContext(void) -> ImGuiContext* { return ImGui::GetCurrentContext(); }
        void TsunagiGui::SetCurrentContext(ImGuiContext*) {}

        auto TsunagiGui::AddFontFromFileTTF(const char* filename, const float size_pixels, const ImFontConfig* font_cfg) -> ImFont*
        {
            return ImGui::GetIO().Fonts->AddFontFromFileTTF(filename, size_pixels, font_cfg);
        }
        auto TsunagiGui::AddFontFromMemoryCompressedTTF(const void* compressed_font_data, const int compressed_font_size, const float size_pixels,
                                                        const ImFontConfig* font_cfg) -> ImFont*
        {
            return ImGui::GetIO().Fonts->AddFontFromMemoryCompressedTTF(compressed_font_data, compressed_font_size, size_pixels, font_cfg);
        }
        auto TsunagiGui::AddFontFromMemoryCompressedBase85TTF(const char* compressed_font_data_base85, const float size_pixels, const ImFontConfig* font_cfg)
            -> ImFont*
        {
            return ImGui::GetIO().Fonts->AddFontFromMemoryCompressedBase85TTF(compressed_font_data_base85, size_pixels, font_cfg);
        }
        void TsunagiGui::PushFont(ImFont* font, const float font_size_base_unscaled) { ImGui::PushFont(font, font_size_base_unscaled); }

        struct State
        {
            IDirect3DDevice8* device{nullptr};
            ImGuiContext* context{nullptr};
            TsunagiGui gui;
            std::string iniPath;
            bool inFrame{false};
            bool keyDown[ImGuiKey_NamedKey_COUNT]{};
            bool mouseDown[ImGuiMouseButton_COUNT]{};
            bool mods[4]{}; // ctrl, shift, alt, super
            std::vector<std::vector<ImWchar>> glyphRanges; // copies of the mirrored font's range lists
        };
        State* g_state = nullptr;
        thread_local bool t_drawing = false;

        // Feed our context the same input the source ImGui saw this frame.
        void MirrorInput(State& st, const ImGuiIO& src, const bool buttonsAndKeys)
        {
            ImGuiIO& io    = ImGui::GetIO();
            io.DisplaySize = src.DisplaySize;
            io.DisplayFramebufferScale = src.DisplayFramebufferScale;
            io.DeltaTime   = src.DeltaTime > 0.0f ? src.DeltaTime : 1.0f / 60.0f;

            io.AddMousePosEvent(src.MousePos.x, src.MousePos.y);
            if (!buttonsAndKeys)
            {
                // Buttons and keys arrive as window messages; the modifiers are read here so they
                // are right even for keys that were already held when we started.
                const bool held[4]        = {(::GetKeyState(VK_CONTROL) & 0x8000) != 0, (::GetKeyState(VK_SHIFT) & 0x8000) != 0,
                                             (::GetKeyState(VK_MENU) & 0x8000) != 0, false};
                const ImGuiKey modKeys[4] = {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super};
                for (int m = 0; m < 3; ++m)
                {
                    if (held[m] != st.mods[m])
                    {
                        st.mods[m] = held[m];
                        io.AddKeyEvent(modKeys[m], held[m]);
                    }
                }
                return;
            }
            for (int b = 0; b < ImGuiMouseButton_COUNT; ++b)
            {
                if (src.MouseDown[b] != st.mouseDown[b])
                {
                    st.mouseDown[b] = src.MouseDown[b];
                    io.AddMouseButtonEvent(b, src.MouseDown[b]);
                }
            }
            if (src.MouseWheel != 0.0f || src.MouseWheelH != 0.0f)
                io.AddMouseWheelEvent(src.MouseWheelH, src.MouseWheel);

            // Real keys only. The source's key table also holds entries that an input source must
            // not submit: the mouse buttons and wheel seen as keys (ImGui derives those itself from
            // the mouse events above, and rejects them here) and the four slots reserved for the
            // modifiers, which are submitted as modifiers below.
            for (int k = 0; k < ImGuiKey_NamedKey_COUNT; ++k)
            {
                const auto key = static_cast<ImGuiKey>(ImGuiKey_NamedKey_BEGIN + k);
                if (ImGui::IsAliasKey(key) || (key >= ImGuiKey_ReservedForModCtrl && key <= ImGuiKey_ReservedForModSuper))
                    continue;
                const bool down = src.KeysData[k].Down;
                if (down != st.keyDown[k])
                {
                    st.keyDown[k] = down;
                    io.AddKeyEvent(key, down);
                }
            }
            const bool mods[4]         = {src.KeyCtrl, src.KeyShift, src.KeyAlt, src.KeySuper};
            const ImGuiKey modKeys[4]  = {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super};
            for (int m = 0; m < 4; ++m)
            {
                if (mods[m] != st.mods[m])
                {
                    st.mods[m] = mods[m];
                    io.AddKeyEvent(modKeys[m], mods[m]);
                }
            }
            for (int i = 0; i < src.InputQueueCharacters.Size; ++i)
                io.AddInputCharacterUTF16(static_cast<ImWchar16>(src.InputQueueCharacters[i]));
        }
    } // namespace

    auto Start(IDirect3DDevice8* device, const std::string& iniPath) -> bool
    {
        if (g_state != nullptr)
            return true;
        if (device == nullptr)
            return false;

        auto* st    = new State();
        st->device  = device;
        st->iniPath = iniPath;
        st->context = ImGui::CreateContext();
        ImGui::SetCurrentContext(st->context);
        ImGuiIO& io    = ImGui::GetIO();
        io.IniFilename = st->iniPath.empty() ? nullptr : st->iniPath.c_str();
        io.LogFilename = nullptr;
        io.BackendPlatformName = "farplaneui_mirror";
        if (!tsunagi::render::d3d8::Init(device))
        {
            ImGui::DestroyContext(st->context);
            delete st;
            return false;
        }
        g_state = st;
        return true;
    }

    void Stop(void)
    {
        if (g_state == nullptr)
            return;
        ImGui::SetCurrentContext(g_state->context);
        if (g_state->inFrame)
            ImGui::EndFrame();
        tsunagi::render::d3d8::Shutdown();
        ImGui::DestroyContext(g_state->context);
        delete g_state;
        g_state = nullptr;
    }

    auto Started(void) -> bool { return g_state != nullptr; }

    auto Gui(void) -> IGuiManager* { return g_state != nullptr ? &g_state->gui : nullptr; }

    void BeginFrame(const void* sourceIo, const void* sourceStyle, const bool mirrorButtonsAndKeys)
    {
        if (g_state == nullptr || g_state->inFrame)
            return;
        ImGui::SetCurrentContext(g_state->context);
        if (sourceStyle != nullptr)
            ImGui::GetStyle() = *static_cast<const ImGuiStyle*>(sourceStyle); // same ImGui version: same layout
        if (sourceIo != nullptr)
            MirrorInput(*g_state, *static_cast<const ImGuiIO*>(sourceIo), mirrorButtonsAndKeys);
        ImGui::NewFrame();
        g_state->inFrame = true;
    }

    void EndFrame(void)
    {
        if (g_state == nullptr || !g_state->inFrame)
            return;
        g_state->inFrame = false;
        ImGui::Render();

        // The plugin calls this from its present callback, normally after the game's EndScene. If a
        // scene is somehow still open, BeginScene fails and we draw inside it instead.
        t_drawing        = true;
        const bool began = SUCCEEDED(g_state->device->BeginScene());
        tsunagi::render::d3d8::RenderDrawData(ImGui::GetDrawData());
        if (began)
            g_state->device->EndScene();
        t_drawing = false;
    }

    void OnMouseMessage(const unsigned message, const std::uintptr_t wParam, std::intptr_t)
    {
        if (g_state == nullptr)
            return;
        ImGui::SetCurrentContext(g_state->context);
        ImGuiIO& io = ImGui::GetIO();
        switch (message)
        {
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: io.AddMouseButtonEvent(0, true); break;
            case WM_LBUTTONUP: io.AddMouseButtonEvent(0, false); break;
            case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: io.AddMouseButtonEvent(1, true); break;
            case WM_RBUTTONUP: io.AddMouseButtonEvent(1, false); break;
            case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: io.AddMouseButtonEvent(2, true); break;
            case WM_MBUTTONUP: io.AddMouseButtonEvent(2, false); break;
            case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0.0f, static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA)); break;
            case WM_MOUSEHWHEEL: io.AddMouseWheelEvent(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA), 0.0f); break;
            default: break;
        }
    }

    void OnKeyMessage(const std::uintptr_t wParam, const std::intptr_t lParam)
    {
        if (g_state == nullptr || wParam >= 256)
            return;
        ImGui::SetCurrentContext(g_state->context);
        ImGuiIO& io     = ImGui::GetIO();
        const bool down = (static_cast<std::uint32_t>(lParam) & 0x80000000u) == 0;
        const ImGuiKey key = ImGui_ImplWin32_KeyEventToImGuiKey(static_cast<WPARAM>(wParam), static_cast<LPARAM>(lParam));
        if (key != ImGuiKey_None)
            io.AddKeyEvent(key, down);
        if (!down)
            return;
        // The text this key press types, as the keyboard layout and the held modifiers make it.
        // Flag 4: do not disturb the keyboard state (dead keys stay with the game's own input).
        BYTE keys[256]{};
        if (!::GetKeyboardState(keys))
            return;
        WCHAR text[8]{};
        const int n = ::ToUnicode(static_cast<UINT>(wParam), (static_cast<UINT>(lParam) >> 16) & 0xFFu, keys, text, 8, 4);
        for (int i = 0; i < n; ++i)
            if (text[i] >= 32 && text[i] != 127)
                io.AddInputCharacterUTF16(text[i]);
    }

    auto MirrorDefaultFont(const void* sourceIo) -> std::string
    {
        if (g_state == nullptr || sourceIo == nullptr)
            return "not mirrored: nothing to copy from";
        const ImGuiIO& src = *static_cast<const ImGuiIO*>(sourceIo);
        const ImFont* font = src.FontDefault;
        if (font == nullptr && src.Fonts != nullptr && src.Fonts->Fonts.Size > 0)
            font = src.Fonts->Fonts[0];
        if (font == nullptr || font->Sources.Size == 0)
            return "not mirrored: the source has no default font";
        for (int i = 0; i < font->Sources.Size; ++i)
            if (font->Sources[i] == nullptr || font->Sources[i]->FontData == nullptr || font->Sources[i]->FontDataSize <= 0)
                return "not mirrored: a source of the default font has no font data to copy";

        ImGui::SetCurrentContext(g_state->context);
        ImGuiIO& io  = ImGui::GetIO();
        ImFont* mine = nullptr;
        const auto copyRanges = [](const ImWchar* list) -> const ImWchar* {
            if (list == nullptr)
                return nullptr;
            std::vector<ImWchar> copy;
            for (int n = 0; n < 8192 && list[n] != 0; ++n)
                copy.push_back(list[n]);
            copy.push_back(0);
            g_state->glyphRanges.push_back(std::move(copy));
            return g_state->glyphRanges.back().data();
        };
        for (int i = 0; i < font->Sources.Size; ++i)
        {
            ImFontConfig cfg = *font->Sources[i]; // sizes, offsets, oversampling, name
            void* data       = IM_ALLOC(static_cast<size_t>(cfg.FontDataSize));
            std::memcpy(data, font->Sources[i]->FontData, static_cast<size_t>(cfg.FontDataSize));
            cfg.FontData             = data;
            cfg.FontDataOwnedByAtlas = true;  // our atlas frees our copy
            cfg.MergeMode            = i > 0; // later sources merge into the first, as in the source font
            cfg.GlyphRanges          = copyRanges(cfg.GlyphRanges);
            cfg.GlyphExcludeRanges   = copyRanges(cfg.GlyphExcludeRanges);
            cfg.DstFont              = nullptr;
            cfg.FontLoader           = nullptr; // our own rasteriser, not a pointer into the source
            cfg.FontLoaderData       = nullptr;
            cfg.FontLoaderFlags      = 0;
            ImFont* added = io.Fonts->AddFont(&cfg);
            if (added == nullptr)
                return "not mirrored: our atlas refused source " + std::to_string(i);
            if (i == 0)
                mine = added;
        }
        io.FontDefault = mine;
        return "mirrored (" + std::to_string(font->Sources.Size) + " source(s))";
    }

    auto IsDrawing(void) -> bool { return t_drawing; }

    auto WantsMouse(void) -> bool
    {
        if (g_state == nullptr)
            return false;
        ImGui::SetCurrentContext(g_state->context);
        return ImGui::GetIO().WantCaptureMouse;
    }

    auto WantsKeyboard(void) -> bool
    {
        if (g_state == nullptr)
            return false;
        ImGui::SetCurrentContext(g_state->context);
        return ImGui::GetIO().WantTextInput;
    }

    auto AssertCount(void) -> unsigned { return tsunagi::render::ImGuiAssertCount(); }
    auto AssertText(void) -> std::string { return tsunagi::render::ImGuiAssertText(); }

    auto DescribeDefaultFont(const void* sourceIo) -> std::string
    {
        if (sourceIo == nullptr)
            return "unknown";
        const ImGuiIO& io = *static_cast<const ImGuiIO*>(sourceIo);
        const ImFont* font = io.FontDefault;
        if (font == nullptr && io.Fonts != nullptr && io.Fonts->Fonts.Size > 0)
            font = io.Fonts->Fonts[0];
        if (font == nullptr)
            return "none";
        char text[160]{};
        const char* name = font->Sources.Size > 0 && font->Sources[0] != nullptr ? font->Sources[0]->Name : "?";
        ::sprintf_s(text, "'%.80s' legacy size %.1f, %d source(s), %d font(s) in the atlas", name, static_cast<double>(font->LegacySize), font->Sources.Size,
                    io.Fonts != nullptr ? io.Fonts->Fonts.Size : 0);
        return text;
    }
} // namespace host::tsu

#endif // FARPLANEUI_HOST_DIFF
