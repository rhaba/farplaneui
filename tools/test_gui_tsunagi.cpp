/**
 * Test for src/host/gui_tsunagi.cpp: drives Tsunagi's GUI through Ashita's GUI interface, the way
 * FarplaneUI's modules will, on a real Direct3D 8 device in a hidden window, and reads the pixels.
 * No game, no Ashita. A plain ImGuiIO and ImGuiStyle stand in for Ashita's (the "source" that is
 * mirrored each frame).
 *
 * Built by the comparison configuration:  cmake --build <dir> --target test_gui_tsunagi
 * Exit codes: 0 pass, 1 fail, 77 skipped (no Direct3D 8 device here).
 */
#include "host/gui_tsunagi.hpp"

#include "imgui.h" // Tsunagi's vendored Dear ImGui

#include <d3d8.h>

#include "host/generated/gui_interface.generated.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    constexpr int kWidth  = 320;
    constexpr int kHeight = 240;
    constexpr D3DCOLOR kClear = 0xFF000040; // r 0, g 0, b 64

    int g_failed = 0;
    float g_wheel = 0.0f;    // the wheel value ImGui saw during the last frame (it is cleared when the frame ends)
    bool g_mirrorAll = true; // false: buttons and keys come from window messages instead
    std::vector<DWORD> g_pixels;

    struct Rgb
    {
        int r, g, b;
    };

    auto At(const int x, const int y) -> Rgb
    {
        const DWORD p = g_pixels[static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x)];
        return Rgb{static_cast<int>((p >> 16) & 0xFF), static_cast<int>((p >> 8) & 0xFF), static_cast<int>(p & 0xFF)};
    }

    void Expect(const char* what, const int x, const int y, const Rgb want, const int tolerance = 0)
    {
        const Rgb got = At(x, y);
        if (std::abs(got.r - want.r) > tolerance || std::abs(got.g - want.g) > tolerance || std::abs(got.b - want.b) > tolerance)
        {
            std::printf("FAIL %-40s at (%d,%d): want (%d,%d,%d) got (%d,%d,%d)\n", what, x, y, want.r, want.g, want.b, got.r, got.g, got.b);
            ++g_failed;
        }
    }

    void Check(const char* what, const bool ok)
    {
        if (!ok)
        {
            std::printf("FAIL %s\n", what);
            ++g_failed;
        }
    }

    auto ReadBackBuffer(IDirect3DDevice8* dev) -> bool
    {
        IDirect3DSurface8* back = nullptr;
        if (FAILED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &back)) || back == nullptr)
            return false;
        D3DLOCKED_RECT locked{};
        const bool ok = SUCCEEDED(back->LockRect(&locked, nullptr, D3DLOCK_READONLY));
        if (ok)
        {
            g_pixels.resize(static_cast<std::size_t>(kWidth) * kHeight);
            for (int y = 0; y < kHeight; ++y)
                std::memcpy(&g_pixels[static_cast<std::size_t>(y) * kWidth], static_cast<const BYTE*>(locked.pBits) + static_cast<std::ptrdiff_t>(y) * locked.Pitch,
                            static_cast<std::size_t>(kWidth) * 4);
            back->UnlockRect();
        }
        back->Release();
        return ok;
    }

    // Counts bright pixels in a rectangle: "did text get drawn here".
    auto Bright(const int x1, const int y1, const int x2, const int y2) -> int
    {
        int n = 0;
        for (int y = y1; y < y2; ++y)
            for (int x = x1; x < x2; ++x)
                if (At(x, y).g > 180)
                    ++n;
        return n;
    }

    // One frame: a borderless window with a red background and two lines of text, drawn through
    // the interface. Returns whether the bigger font could be pushed.
    void Frame(IDirect3DDevice8* dev, IGuiManager* gui, const ImGuiIO& sourceIo, const ImGuiStyle& sourceStyle, ImFont* big)
    {
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, kClear, 1.0f, 0);
        host::tsu::BeginFrame(&sourceIo, &sourceStyle, g_mirrorAll);
        g_wheel = gui->GetIO().MouseWheel;
        gui->SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always, ImVec2(0, 0));
        gui->SetNextWindowSize(ImVec2(200, 100), ImGuiCond_Always);
        gui->PushStyleColor(ImGuiCol_WindowBg, ImVec4(1, 0, 0, 1));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        if (gui->Begin("test window", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings))
        {
            gui->Text("value %d of %s", 5, "ten"); // a variadic method: goes through TextV
            if (big != nullptr)
            {
                gui->PushFont(big, 28.0f);
                gui->TextUnformatted("BIG", nullptr);
                gui->PopFont();
            }
        }
        gui->End();
        gui->PopStyleVar(2);
        gui->PopStyleColor(1);
        host::tsu::EndFrame(); // draws; opens and closes its own scene
    }
} // namespace

int main()
{
    WNDCLASSA wc{};
    wc.lpfnWndProc   = ::DefWindowProcA;
    wc.hInstance     = ::GetModuleHandleA(nullptr);
    wc.lpszClassName = "farplaneui_gui_tsunagi_test";
    ::RegisterClassA(&wc);
    const HWND hwnd = ::CreateWindowA(wc.lpszClassName, "test", WS_OVERLAPPEDWINDOW, 0, 0, kWidth, kHeight, nullptr, nullptr, wc.hInstance, nullptr);

    using Create8 = IDirect3D8*(WINAPI*)(UINT);
    const HMODULE d3d8 = ::LoadLibraryA("d3d8.dll");
    const auto create  = d3d8 != nullptr ? reinterpret_cast<Create8>(::GetProcAddress(d3d8, "Direct3DCreate8")) : nullptr;
    IDirect3D8* d3d    = create != nullptr ? create(D3D_SDK_VERSION) : nullptr;
    if (hwnd == nullptr || d3d == nullptr)
    {
        std::printf("SKIP: Direct3D 8 is not available here\n");
        return 77;
    }
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed         = TRUE;
    pp.SwapEffect       = D3DSWAPEFFECT_COPY;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferWidth  = kWidth;
    pp.BackBufferHeight = kHeight;
    pp.BackBufferCount  = 1;
    pp.hDeviceWindow    = hwnd;
    pp.Flags            = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    IDirect3DDevice8* dev = nullptr;
    if (FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev)) || dev == nullptr)
    {
        std::printf("SKIP: cannot create a windowed X8R8G8B8 Direct3D 8 device here\n");
        d3d->Release();
        return 77;
    }

    // The stand-ins for Ashita's ImGui state.
    ImGuiIO sourceIo;
    sourceIo.DisplaySize = ImVec2(static_cast<float>(kWidth), static_cast<float>(kHeight));
    sourceIo.DeltaTime   = 1.0f / 30.0f;
    sourceIo.MousePos    = ImVec2(300, 220); // away from the window
    ImGuiStyle sourceStyle;

    Check("not started before Start", !host::tsu::Started() && host::tsu::Gui() == nullptr);
    Check("Start", host::tsu::Start(dev, std::string()));
    Check("Start again is harmless", host::tsu::Start(dev, std::string()));
    IGuiManager* gui = host::tsu::Gui();
    Check("Gui object", gui != nullptr);
    if (gui == nullptr)
        return 1;
    Check("reports the vendored version", std::strcmp(gui->GetVersion(), IMGUI_VERSION) == 0);

    ImFont* big = gui->AddFontFromFileTTF("C:\\Windows\\Fonts\\arial.ttf", 16.0f, nullptr);
    Check("font loaded through the interface", big != nullptr);

    // --- frames 1-2: the window, the mouse elsewhere ---
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("read back buffer", ReadBackBuffer(dev));
    const Rgb clear{0, 0, 64};
    Expect("window background", 200, 110, {255, 0, 0});
    Expect("window first pixel", 20, 20, {255, 0, 0});
    Expect("window last pixel", 219, 119, {255, 0, 0});
    Expect("left of the window", 19, 60, clear);
    Expect("right of the window", 220, 60, clear);
    Expect("below the window", 100, 120, clear);
    Check("first text line drawn", Bright(24, 24, 200, 44) > 20);
    Check("big text drawn in the loaded font", Bright(24, 44, 200, 80) > 60);
    Check("mouse elsewhere: not wanted", !host::tsu::WantsMouse());
    Check("display size mirrored", gui->GetIO().DisplaySize.x == static_cast<float>(kWidth) && gui->GetIO().DisplaySize.y == static_cast<float>(kHeight));

    // --- the mouse moves over the window and clicks: mirrored from the source ---
    sourceIo.MousePos     = ImVec2(100, 60);
    sourceIo.MouseDown[0] = true;
    // A real ImGui also shows the pressed mouse button in its key table. Mirroring must not pass
    // that on as a key (ImGui rejects it): this is what crashed the game on 2026-11-12.
    sourceIo.KeysData[ImGuiKey_MouseLeft - ImGuiKey_NamedKey_BEGIN].Down         = true;
    sourceIo.KeysData[ImGuiKey_ReservedForModCtrl - ImGuiKey_NamedKey_BEGIN].Down = true;
    sourceIo.KeysData[ImGuiKey_A - ImGuiKey_NamedKey_BEGIN].Down                 = true;
    sourceIo.KeyCtrl                                                             = true;
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("mouse over our window: wanted", host::tsu::WantsMouse());
    Check("mouse position mirrored", gui->GetIO().MousePos.x == 100.0f && gui->GetIO().MousePos.y == 60.0f);
    Check("mouse button mirrored", gui->IsMouseDown(ImGuiMouseButton_Left));
    Check("key mirrored", gui->IsKeyDown(ImGuiKey_A));
    Check("modifier mirrored", gui->GetIO().KeyCtrl);
    Check("no ImGui check failed while mirroring input", host::tsu::AssertCount() == 0);
    sourceIo.KeysData[ImGuiKey_MouseLeft - ImGuiKey_NamedKey_BEGIN].Down         = false;
    sourceIo.KeysData[ImGuiKey_ReservedForModCtrl - ImGuiKey_NamedKey_BEGIN].Down = false;
    sourceIo.KeysData[ImGuiKey_A - ImGuiKey_NamedKey_BEGIN].Down                 = false;
    sourceIo.KeyCtrl                                                             = false;
    sourceIo.MouseDown[0] = false;
    sourceIo.MousePos     = ImVec2(300, 220);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("mouse left: not wanted again", !host::tsu::WantsMouse());
    Check("mouse button release mirrored", !gui->IsMouseDown(ImGuiMouseButton_Left));
    Check("key release mirrored", !gui->IsKeyDown(ImGuiKey_A) && !gui->GetIO().KeyCtrl);

    // --- as in the game: buttons, wheel and keys from window messages, not from the source ---
    g_mirrorAll           = false;
    sourceIo.MousePos     = ImVec2(100, 60);
    sourceIo.MouseDown[0] = true; // must be ignored now: the source no longer sees our clicks
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("source buttons ignored in message mode", !gui->IsMouseDown(ImGuiMouseButton_Left));
    sourceIo.MouseDown[0] = false;
    host::tsu::OnMouseMessage(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(100, 60));
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("click from a window message", gui->IsMouseDown(ImGuiMouseButton_Left));
    host::tsu::OnMouseMessage(WM_LBUTTONUP, 0, MAKELPARAM(100, 60));
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("release from a window message", !gui->IsMouseDown(ImGuiMouseButton_Left));
    host::tsu::OnMouseMessage(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("wheel from a window message", g_wheel == 1.0f);
    host::tsu::OnKeyMessage('A', 0x001E0001);
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("key down from a window message", gui->IsKeyDown(ImGuiKey_A));
    host::tsu::OnKeyMessage('A', static_cast<std::intptr_t>(0xC01E0001u));
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("key up from a window message", !gui->IsKeyDown(ImGuiKey_A));
    Check("no ImGui check failed in message mode", host::tsu::AssertCount() == 0);
    sourceIo.MousePos = ImVec2(300, 220);
    g_mirrorAll       = true;

    // --- the default font of the source is copied into ours ---
    {
        ImFontAtlas sourceAtlas;
        ImFont* sourceFont = sourceAtlas.AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 18.0f, nullptr);
        Check("stand-in source font", sourceFont != nullptr);
        sourceIo.Fonts       = &sourceAtlas;
        sourceIo.FontDefault = sourceFont;
        const std::string result = host::tsu::MirrorDefaultFont(&sourceIo);
        Check("default font mirrored", result.rfind("mirrored", 0) == 0);
        const ImFont* ours = gui->GetIO().FontDefault;
        Check("our default font is the copy", ours != nullptr && ours != sourceFont && ours->LegacySize == 18.0f);
        Frame(dev, gui, sourceIo, sourceStyle, big);
        Frame(dev, gui, sourceIo, sourceStyle, big);
        Check("read back buffer", ReadBackBuffer(dev));
        Check("text still drawn, now in the mirrored font", Bright(24, 24, 210, 46) > 20);
        Check("no ImGui check failed mirroring the font", host::tsu::AssertCount() == 0);
        sourceIo.Fonts       = nullptr; // the stand-in atlas goes away; ours holds its own copy of the data
        sourceIo.FontDefault = nullptr;
    }
    Frame(dev, gui, sourceIo, sourceStyle, big);

    // --- the source style changes: mirrored on the next frame ---
    sourceStyle.Alpha = 0.5f;
    Frame(dev, gui, sourceIo, sourceStyle, big);
    Check("read back buffer", ReadBackBuffer(dev));
    Expect("style alpha mirrored (half-transparent window)", 200, 110, {128, 0, 32}, 2);
    Check("style value visible through the interface", gui->GetStyle().Alpha == 0.5f);

    Check("not drawing between frames", !host::tsu::IsDrawing());
    if (host::tsu::AssertCount() != 0)
        std::printf("ImGui checks that failed:\n%s", host::tsu::AssertText().c_str());
    Check("no ImGui check failed in the whole run", host::tsu::AssertCount() == 0);
    host::tsu::Stop();
    Check("stopped", !host::tsu::Started() && host::tsu::Gui() == nullptr);
    const ULONG left = dev->Release();
    Check("device fully released", left == 0);
    d3d->Release();
    ::DestroyWindow(hwnd);

    std::printf(g_failed == 0 ? "test_gui_tsunagi: all passed\n" : "test_gui_tsunagi: %d failed\n", g_failed);
    return g_failed == 0 ? 0 : 1;
}
