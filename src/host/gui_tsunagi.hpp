/**
 * Tsunagi's GUI for FarplaneUI: our own Dear ImGui context, drawn by Tsunagi's Direct3D 8
 * backend, behind the same interface Ashita's GUI manager has. Comparison builds only.
 *
 * This header deliberately names no ImGui type. The implementation (gui_tsunagi.cpp) is the one
 * file compiled against Tsunagi's ImGui headers; everything else in FarplaneUI is compiled
 * against the Ashita SDK's copy of the same types and must not see both.
 *
 * While FarplaneUI still runs inside Ashita, the display size, frame time, mouse position and
 * style are mirrored from Ashita's ImGui each frame, so both GUIs lay out identically. Mouse
 * buttons, the wheel and the keyboard come straight from the window messages Ashita passes to
 * plugins (OnMouseMessage / OnKeyMessage): they cannot be mirrored, because a click or key we
 * keep from the game is also kept from Ashita's ImGui. A real input source replaces all of
 * this in the loader phase.
 */
#pragma once

#if FARPLANEUI_HOST_DIFF

#include <cstdint>
#include <string>

struct IGuiManager;
struct IDirect3DDevice8;

namespace host::tsu
{
    // Creates the context and the renderer. `iniPath` is where window positions are remembered.
    auto Start(IDirect3DDevice8* device, const std::string& iniPath) -> bool;
    void Stop(void);
    auto Started(void) -> bool;

    // The GUI object. Valid from Start to Stop.
    auto Gui(void) -> IGuiManager*;

    // Begin a frame, mirroring the given ImGuiIO and ImGuiStyle (Ashita's, same ImGui version).
    // `mirrorButtonsAndKeys` also copies mouse buttons, wheel, keys and typed characters from the
    // source; leave it off when OnMouseMessage / OnKeyMessage supply them.
    void BeginFrame(const void* sourceIo, const void* sourceStyle, bool mirrorButtonsAndKeys);
    // End the frame and draw it on the device.
    void EndFrame(void);

    // Window messages for our GUI: mouse buttons and wheel (WM_xBUTTONDOWN/UP/DBLCLK, WM_MOUSEWHEEL),
    // and a key going down or up (wParam = virtual key, lParam as in WM_KEYDOWN / WM_KEYUP).
    void OnMouseMessage(unsigned message, std::uintptr_t wParam, std::intptr_t lParam);
    void OnKeyMessage(std::uintptr_t wParam, std::intptr_t lParam);

    // Copies the source ImGui's default font (its font data, sizes and glyph ranges) into ours and
    // makes it our default. Call once, right after Start. Returns a description for the log.
    auto MirrorDefaultFont(const void* sourceIo) -> std::string;

    // True while EndFrame is drawing on this thread: the plugin's device hooks ignore those calls.
    auto IsDrawing(void) -> bool;
    // True if the mouse is over one of our windows, or one of them is taking keyboard text.
    auto WantsMouse(void) -> bool;
    auto WantsKeyboard(void) -> bool;

    // ImGui's internal checks that failed so far (they are recorded, not fatal), and their text.
    auto AssertCount(void) -> unsigned;
    auto AssertText(void) -> std::string;

    // For the log: the name and size of the source ImGui's default font, read from its ImGuiIO.
    auto DescribeDefaultFont(const void* sourceIo) -> std::string;
} // namespace host::tsu

#endif // FARPLANEUI_HOST_DIFF
