#include "renderhook.hpp"
#include "renderprobe.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace farplaneui::renderhook;
static int dataProbe = 7;
static void Check(bool ok, const char* label)
{
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", label); std::exit(1); }
}

int main()
{
    using namespace farplaneui::renderprobe;
    for (int enabled = 0; enabled < 2; ++enabled)
        for (int faulted = 0; faulted < 2; ++faulted)
            for (int installed = 0; installed < 2; ++installed)
                Check(Active(enabled != 0, faulted != 0, installed != 0) == (enabled == 1 && faulted == 0 && installed == 1),
                    "bypass never reenables a faulted or missing renderer");
    // A plugin that copies the scene for its own post-processing (Phoenix Lighting) drops what we draw into it:
    // while one is loaded, nameplates and the target ring take their screen-space path.
    Check(SceneShown(true, false), "3D extras on with nothing copying the scene");
    Check(!SceneShown(true, true), "3D extras yield while a plugin copies the scene");
    Check(!SceneShown(false, false) && !SceneShown(false, true), "a renderer that is off stays off");
    {
        bool phoenix = false;
        for (const char* m : SceneCopiers)
            phoenix = phoenix || std::string(m) == "phoenixlighting.dll";
        Check(phoenix, "Phoenix Lighting is a known scene copier");
    }
    Stats stats;
    stats.phases[Capture].Add(.001, 100);
    stats.phases[Capture].Add(.400, 101);
    stats.phases[Capture].Add(.002, 102);
    Check(stats.phases[Capture].calls == 3 && stats.phases[Capture].peak == .400 && stats.phases[Capture].peakFrame == 101,
        "phase peak retains a hitch despite later cheap calls");
    Check(stats.phases[Capture].total > .4029 && stats.phases[Capture].total < .4031, "phase total");
    stats.phases[Driver].Add(.005, 102);
    Check(stats.phases[Driver].calls == 1 && stats.phases[Capture].calls == 3, "driver and plugin timings are separate");
    stats.Reset();
    Check(stats.phases[Capture].calls == 0 && stats.phases[Capture].peak == 0 && stats.phases[Capture].peakFrame == 0 &&
        stats.phases[Driver].total == 0, "window reset removes old peaks and totals");
    Check(Supported("C:\\WINDOWS\\SYSTEM32\\d3d8.dll", false, true), "native D3D8 regression");
    Check(Supported("C:\\Windows\\SysWOW64\\D3D8.DLL", false, true), "32-bit native D3D8");
    Check(Supported("C:\\PhoenixXI\\bootloader\\d3d8.dll", false, true), "dgVoodoo proxy");
    Check(Supported("C:/PhoenixXI/bootloader/d3d8.dll", false, true), "forward slash path");
    Check(Supported("C:\\Ashita\\Ashita.dll", true, true), "verified Ashita owner");
    Check(!Supported("C:\\FFXI\\FFXiMain.dll", false, true), "game owner rejected");
    Check(!Supported("C:\\other\\d3d9.dll", false, true), "unknown renderer rejected");
    Check(!Supported("C:\\d3d8.dll.backup", false, true), "exact filename required");
    Check(!Supported("", true, true), "missing owner path");
    Check(!Supported("C:\\Windows\\System32\\d3d8.dll", false, false), "unverified executable image rejected");
    Check(!MustPin(false, false, false), "no hook needs no pin");
    Check(!MustPin(true, true, true), "successful restoration can unload");
    Check(MustPin(true, true, false), "failed restoration must pin");
    Check(MustPin(true, false, false), "another hook chain must pin");
    Lifetime lifetime;
    Check(lifetime.CanInstall(), "initial install allowed");
    lifetime.RetainForwarder();
    Check(!lifetime.CanInstall(), "reload cannot replace retained forward target");
    lifetime.RetainForwarder();
    Check(!lifetime.CanInstall(), "forward-only state is permanent for this DLL lifetime");

    const HMODULE own = ::GetModuleHandleA(nullptr);
    Check(ExecutableImage(reinterpret_cast<void*>(&main), own), "live executable image accepted");
    Check(!ExecutableImage(&dataProbe, own), "image data is not executable");
    Check(!ExecutableImage(nullptr, own), "null address rejected");
    Check(!ExecutableImage(reinterpret_cast<void*>(&main), nullptr), "unknown module rejected");
    void* privateCode = ::VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    Check(privateCode != nullptr, "allocate private test page");
    Check(!ExecutableImage(privateCode, static_cast<HMODULE>(privateCode)), "private executable memory rejected");
    ::VirtualFree(privateCode, 0, MEM_RELEASE);

    // Test the actual Windows D3D8 image, not just a path string. No game or GPU needed.
    char system[MAX_PATH]{};
    Check(::GetSystemDirectoryA(system, MAX_PATH) != 0, "system directory");
    const auto path = std::string(system) + "\\d3d8.dll";
    const HMODULE native = ::LoadLibraryA(path.c_str());
    Check(native != nullptr, "load native D3D8");
    // Use code that is always inside d3d8.dll: its entry point. The Direct3DCreate8 export is not
    // reliable for this: Windows' app-compat engine (apphelp.dll) can shim it, and GetProcAddress then
    // returns a stub inside apphelp.dll. The plugin never uses the export; it checks the live device method.
    const auto* base = reinterpret_cast<const BYTE*>(native);
    const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    void* code       = const_cast<BYTE*>(base + nt->OptionalHeader.AddressOfEntryPoint);
    void* create     = reinterpret_cast<void*>(::GetProcAddress(native, "Direct3DCreate8"));
    MEMORY_BASIC_INFORMATION probe{};
    ::VirtualQuery(create, &probe, sizeof(probe));
    std::printf("D3D8 module=%p entry=%p; Direct3DCreate8 export=%p in allocation %p%s\n", static_cast<void*>(native), code, create,
        probe.AllocationBase, probe.AllocationBase == native ? "" : " (shimmed: not inside d3d8.dll)");
    Check(ExecutableImage(code, native), "native D3D8 code passes image validation");
    Check(Supported(path, false, ExecutableImage(code, native)), "native D3D8 accepted end to end");
    Check(!ExecutableImage(code, own), "mismatched module rejected");
    ::FreeLibrary(native);
    std::puts("renderer hook compatibility tests passed");
}
