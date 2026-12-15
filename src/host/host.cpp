#include "host.hpp"

#include "config_diff.hpp"
#include "gui_switch.hpp"
#include "gui_tsunagi.hpp"

#include <cstring>
#include <memory>
#include <string>

namespace host
{
#if FARPLANEUI_HOST_DIFF
    namespace
    {
        // One of each per session. Created on first use and kept until the plugin unloads; the
        // plugin is loaded and used on the game thread.
        std::unique_ptr<ConfigDiff> g_configDiff;
        IConfigurationManager* g_configDiffFor = nullptr;
        unsigned g_reported                    = 0;

        std::unique_ptr<GuiSwitch> g_gui;
        IGuiManager* g_guiFor = nullptr;
        Core* g_guiCore       = nullptr;

        constexpr auto kMouseAlias = "farplaneui_hostgui";
        constexpr auto kKeyAlias   = "farplaneui_hostgui";

        // A text field of ours is being typed into while Tsunagi's GUI draws FarplaneUI.
        auto Typing(void) -> bool { return g_gui != nullptr && g_gui->UsingTsunagi() && tsu::WantsKeyboard(); }

        // Ashita keeps the keyboard from the game while one of its own ImGui text fields is being
        // typed into. Our text fields are not Ashita's, so do the same here. The game reads keys
        // both as window messages and through DirectInput; all three paths are covered.
        auto __stdcall KeyMessageCallback(WPARAM w, LPARAM l, bool) -> BOOL
        {
            // The 'already blocked' flag is deliberately ignored: it is set by any earlier callback,
            // including FarplaneUI's own chat module, which blocks every key from the game while its
            // input line is open. Those are exactly the keys our GUI must still receive.
            if (g_gui == nullptr || !g_gui->UsingTsunagi())
                return FALSE;
            tsu::OnKeyMessage(static_cast<std::uintptr_t>(w), static_cast<std::intptr_t>(l));
            return Typing() ? TRUE : FALSE;
        }

        auto __stdcall KeyStateCallback(LPDIRECTINPUTDEVICE8A, DWORD size, LPVOID data) -> HRESULT
        {
            if (data != nullptr && size >= 256 && Typing())
                std::memset(data, 0, 256); // no key is held, as far as the game can tell
            return DI_OK;
        }

        auto __stdcall KeyDataCallback(LPDIRECTINPUTDEVICE8A, DWORD objectSize, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD, DWORD) -> HRESULT
        {
            if (data != nullptr && count != nullptr && objectSize >= sizeof(DIDEVICEOBJECTDATA) && Typing())
                for (DWORD i = 0; i < *count; ++i) // every buffered press becomes a release
                    reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<uint8_t*>(data) + i * objectSize)->dwData = 0;
            return DI_OK;
        }

        // Ashita keeps clicks from the game while the mouse is over one of its own ImGui windows.
        // When Tsunagi's GUI is drawing FarplaneUI, Ashita's ImGui has no windows there, so do the
        // same here: TRUE keeps the click or wheel turn from the game.
        auto __stdcall MouseCallback(uint32_t msg, WPARAM w, LPARAM l, bool blocked) -> BOOL
        {
            if (g_gui == nullptr || !g_gui->UsingTsunagi() || blocked) // blocked: an Ashita window is on top and took it
                return FALSE;
            switch (msg)
            {
                case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
                case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
                case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
                case WM_MOUSEWHEEL:
                    // Our GUI gets every button and wheel message directly: what we keep from the game
                    // below never reaches Ashita's ImGui either, so it could not be mirrored from there.
                    tsu::OnMouseMessage(msg, static_cast<std::uintptr_t>(w), static_cast<std::intptr_t>(l));
                    return tsu::WantsMouse() ? TRUE : FALSE;
                default:
                    return FALSE;
            }
        }
    } // namespace

    auto ConfigOf(Core* core) -> Config*
    {
        if (core == nullptr)
            return nullptr;
        IConfigurationManager* ashita = core->GetConfigurationManager();
        if (ashita == nullptr)
            return nullptr;
        if (g_configDiff == nullptr || g_configDiffFor != ashita)
        {
            g_configDiff    = std::make_unique<ConfigDiff>(ashita, core->GetInstallPath());
            g_configDiffFor = ashita;
        }
        return g_configDiff.get();
    }

    auto GuiOf(Core* core) -> Gui*
    {
        if (core == nullptr)
            return nullptr;
        IGuiManager* ashita = core->GetGuiManager();
        if (ashita == nullptr)
            return nullptr;
        if (g_gui == nullptr || g_guiFor != ashita)
        {
            g_gui     = std::make_unique<GuiSwitch>(ashita, core->GetInstallPath());
            g_guiFor  = ashita;
            g_guiCore = core;
            if (auto* im = core->GetInputManager(); im != nullptr && im->GetMouse() != nullptr)
                im->GetMouse()->AddCallback(kMouseAlias, &MouseCallback);
            if (auto* im = core->GetInputManager(); im != nullptr && im->GetKeyboard() != nullptr)
            {
                const getdevicedatacallback_f dataCb   = &KeyDataCallback;
                const getdevicestatecallback_f stateCb = &KeyStateCallback;
                const keyboardcallback_f messageCb     = &KeyMessageCallback;
                im->GetKeyboard()->AddCallback(kKeyAlias, dataCb, stateCb, messageCb);
            }
        }
        return g_gui.get();
    }

    GuiFrame::GuiFrame(Core* core, IDirect3DDevice8* device)
    {
        if (GuiOf(core) != nullptr && device != nullptr)
            g_gui->OpenFrame(device);
    }

    GuiFrame::~GuiFrame(void)
    {
        if (g_gui != nullptr)
            g_gui->CloseFrame();
    }

    auto GuiDrawing(void) -> bool { return tsu::IsDrawing(); }

    auto GuiCommand(Core* core, const std::string& which) -> std::string
    {
        if (GuiOf(core) == nullptr)
            return "no GUI is available yet.";
        if (which == "tsunagi")
            g_gui->Request(true);
        else if (which == "ashita")
            g_gui->Request(false);
        else if (!which.empty())
            return "unknown GUI '" + which + "'. Use /fpui host gui tsunagi or /fpui host gui ashita.";
        return g_gui->Status();
    }

    auto DiffNotice(void) -> std::string
    {
        if (g_gui != nullptr)
            if (std::string gone = g_gui->TakeNotice(); !gone.empty())
                return gone;
        if (g_configDiff == nullptr)
            return {};
        const unsigned now = g_configDiff->Mismatches();
        if (now == 0 || g_reported != 0)
            return {};
        g_reported = now;
        return "host comparison found a difference between Ashita and Tsunagi. Details: logs\\farplaneui_hostdiff.log";
    }

    void DiffShutdown(void)
    {
        CompareGameStateShutdown(); // writes its summary line
        CompareResourcesShutdown();
        ComparePacketShutdown();
        CompareChatInputShutdown();
        if (g_gui != nullptr && g_guiCore != nullptr)
            if (auto* im = g_guiCore->GetInputManager(); im != nullptr && im->GetMouse() != nullptr)
                im->GetMouse()->RemoveCallback(kMouseAlias);
        if (g_gui != nullptr && g_guiCore != nullptr)
            if (auto* im = g_guiCore->GetInputManager(); im != nullptr && im->GetKeyboard() != nullptr)
                im->GetKeyboard()->RemoveCallback(kKeyAlias);
        g_gui.reset(); // ends Tsunagi's GUI and releases its device reference
        g_guiFor  = nullptr;
        g_guiCore = nullptr;

        g_configDiff.reset();
        g_configDiffFor = nullptr;
        g_reported      = 0;
    }
#else
    auto ConfigOf(Core* core) -> Config*
    {
        return core != nullptr ? core->GetConfigurationManager() : nullptr;
    }

    auto GuiOf(Core* core) -> Gui*
    {
        return core != nullptr ? core->GetGuiManager() : nullptr;
    }

    GuiFrame::GuiFrame(Core*, IDirect3DDevice8*) {}
    GuiFrame::~GuiFrame(void) {}

    auto GuiDrawing(void) -> bool { return false; }

    auto GuiCommand(Core*, const std::string&) -> std::string
    {
        return "this is not a host comparison build; FarplaneUI is drawn by Ashita's GUI.";
    }

    auto DiffNotice(void) -> std::string { return {}; }
    void DiffShutdown(void) {}
#endif
} // namespace host
