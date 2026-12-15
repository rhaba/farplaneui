/**
 * Farplane UI - hooks on the client's chat publish.
 *
 * The publish function is thiscall and takes five stack arguments. It cleans those
 * arguments itself (ret 0x14). Its callee reads one stack dword at entry+0x40 and
 * returns success in AL. A success with that dword equal to 0 sets bit 0. A success
 * with it equal to 8 sets bit 1. The finished line is the second stack argument
 * (text) and the third (a small record whose first byte, or a leading dword below
 * 256, is the chat mode). The line is copied only when a bit was set, after the
 * client has returned, so the client still plays a call sound.
 *
 * The two sites are patched together or not at all. The trampolines replay the
 * six stolen bytes with the stack the client entered with, then jump back.
 */
#include "chatpublish.hpp"

#include "../host/host.hpp"

#include <Windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
    // Publish prologue: sub esp, 0x66C. Callee prologue: mov eax, ecx / mov ecx, [esp+0x40].
    constexpr const char* kOuter = "81EC6C0600005355568BD98B8C247C06000057C744242400000000C644241A1EC644241B01";
    constexpr const char* kInner = "8BC18B4C2440565785C98D74240C743883F908741951B90F00000083EC3C8BFCF3A58BC8";
    constexpr int kSteal = 6;

    struct Pub
    {
        void* ret{nullptr};
        const char* text{nullptr};
        const uint8_t* rec{nullptr};
        uintptr_t arg1{0};
        uint32_t flags{0};
    };
    struct Inner
    {
        void* ret{nullptr};
        uint32_t arg{0};
    };
    struct Raw
    {
        int mode{0};
        int ok{0};
        uint8_t head[8]{};
        char text[0x1000]{};
    };

    // Publishes nest when a line triggers another (e.g. a call or a filter notice). Past this depth a
    // frame is not tracked at all: its return address is left alone and its line is not copied.
    constexpr int kPubDepth = 16;
    constexpr int kInnerDepth = 8;

    thread_local Pub g_pub[kPubDepth]{};
    thread_local int g_pubDepth = 0;
    thread_local Pub* g_current = nullptr;
    thread_local void* g_lastRet = nullptr;

    thread_local Inner g_inner[kInnerDepth]{};
    thread_local int g_innerDepth = 0;

    volatile long g_live = 0;
    char g_log[MAX_PATH]{};
    uint8_t* g_page = nullptr;

    struct Site
    {
        uintptr_t address{0};
        uint8_t saved[kSteal]{};
        bool armed{false};
    };
    Site g_outer{};
    Site g_innerSite{};

    void LogLine(const char* line)
    {
        if (g_log[0] == '\0' || line == nullptr)
            return;
        FILE* f = nullptr;
        if (::fopen_s(&f, g_log, "a") == 0 && f != nullptr)
        {
            std::fputs(line, f);
            std::fputc('\n', f);
            std::fclose(f);
        }
    }

    auto Image(uintptr_t& base, uintptr_t& size) -> bool
    {
        const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
        if (m == nullptr)
            return false;
        base            = reinterpret_cast<uintptr_t>(m);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return false;
        size = nt->OptionalHeader.SizeOfImage;
        return size > 4;
    }

    auto Unique(uintptr_t base, uintptr_t size, const char* pattern) -> uintptr_t
    {
        const uintptr_t at = host::FindPattern(base, size, pattern, 0, 0);
        return at != 0 && host::FindPattern(base, size, pattern, 0, 1) == 0 ? at : 0;
    }

    auto Fits(uintptr_t at, uintptr_t dest) -> bool
    {
        const intptr_t rel = static_cast<intptr_t>(dest) - static_cast<intptr_t>(at + 5);
        return rel >= static_cast<intptr_t>(INT32_MIN) && rel <= static_cast<intptr_t>(INT32_MAX);
    }

    void WriteJmp(uint8_t* at, uintptr_t dest)
    {
        const auto rel = static_cast<int32_t>(static_cast<intptr_t>(dest) - static_cast<intptr_t>(reinterpret_cast<uintptr_t>(at) + 5));
        at[0]          = 0xE9;
        std::memcpy(at + 1, &rel, 4);
    }

    auto Protect(uintptr_t address, size_t n, DWORD flags, DWORD& old) -> bool
    {
        return ::VirtualProtect(reinterpret_cast<void*>(address), n, flags, &old) != 0;
    }

    void RememberBytes(Site& site)
    {
        std::memcpy(site.saved, reinterpret_cast<const void*>(site.address), kSteal);
    }

    auto Patch(Site& site, uintptr_t detour) -> bool
    {
        if (site.address == 0 || !Fits(site.address, detour))
            return false;
        DWORD old = 0;
        if (!Protect(site.address, kSteal, PAGE_EXECUTE_READWRITE, old))
            return false;
        WriteJmp(reinterpret_cast<uint8_t*>(site.address), detour);
        reinterpret_cast<uint8_t*>(site.address)[5] = 0x90;
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site.address), kSteal);
        DWORD back = 0;
        ::VirtualProtect(reinterpret_cast<void*>(site.address), kSteal, old, &back);
        site.armed = true;
        return true;
    }

    auto StillOurs(const Site& site, uintptr_t detour) -> bool
    {
        const auto* now = reinterpret_cast<const uint8_t*>(site.address);
        if (now[0] != 0xE9 || now[5] != 0x90)
            return false;
        int32_t rel = 0;
        std::memcpy(&rel, now + 1, sizeof rel);
        return site.address + 5 + static_cast<intptr_t>(rel) == detour;
    }

    // False when the site could not be put back (another hook was placed over ours), so the
    // detour and its trampoline may still be reached and must stay in memory.
    auto Unpatch(Site& site, uintptr_t detour) -> bool
    {
        if (!site.armed || site.address == 0)
            return true;
        bool restored = false;
        DWORD old = 0;
        if (Protect(site.address, kSteal, PAGE_EXECUTE_READWRITE, old))
        {
            if (StillOurs(site, detour))
            {
                std::memcpy(reinterpret_cast<void*>(site.address), site.saved, kSteal);
                restored = true;
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site.address), kSteal);
            DWORD back = 0;
            ::VirtualProtect(reinterpret_cast<void*>(site.address), kSteal, old, &back);
        }
        site.armed = false;
        return restored;
    }

    // No C++ objects: this runs against a client pointer.
    void ReadRaw(const uint8_t* rec, const char* text, Raw* out)
    {
        out->ok   = 0;
        out->mode = 0;
        out->text[0] = '\0';
        std::memset(out->head, 0, sizeof out->head);
        __try
        {
            if (rec == nullptr || text == nullptr || text[0] == '\0')
                return;
            const uint32_t word = *reinterpret_cast<const uint32_t*>(rec);
            out->mode           = word <= 0xFFu ? static_cast<int>(word) : static_cast<int>(rec[0]);
            std::memcpy(out->head, rec, sizeof out->head);
            unsigned i = 0;
            for (; i < 0xFFF && text[i] != '\0'; ++i)
                out->text[i] = text[i];
            out->text[i] = '\0';
            out->ok      = i > 0 ? 1 : 0;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            out->ok = 0;
        }
    }

    void NoteSample(int mode, uint32_t flags, uintptr_t arg1, const uint8_t head[8])
    {
        static volatile long once = 0;
        if (::InterlockedCompareExchange(&once, 1, 0) != 0)
            return;
        char b[160]{};
        ::sprintf_s(b, "chat publish sample mode=%d flags=%08X arg1=%08X head=%02X %02X %02X %02X %02X %02X %02X %02X",
            mode, flags, static_cast<unsigned>(arg1), head[0], head[1], head[2], head[3], head[4], head[5], head[6], head[7]);
        LogLine(b);
    }

    void Deliver(const Pub& pub)
    {
        if (g_live == 0 || pub.flags == 0)
            return;
        Raw raw{};
        ReadRaw(pub.rec, pub.text, &raw);
        if (raw.ok == 0)
        {
            static volatile long once = 0;
            if (::InterlockedCompareExchange(&once, 1, 0) == 0)
                LogLine("chat publish copy failed");
            return;
        }
        NoteSample(raw.mode, pub.flags, pub.arg1, raw.head);
        // The host runs this under the crash guard and turns the chat module off on a fault.
        // This is only a backstop so nothing unwinds into the client; it logs once.
        try
        {
            farplaneui::ChatAcceptPublished(raw.mode, raw.text);
        }
        catch (...)
        {
            static volatile long once = 0;
            if (::InterlockedCompareExchange(&once, 1, 0) == 0)
                LogLine("chat publish store failed (further failures are not logged)");
        }
    }
} // namespace

extern "C" volatile uintptr_t g_chatOuterTramp = 0;
extern "C" volatile uintptr_t g_chatInnerTramp = 0;

// Returns 0 when the frame is not tracked; the detour then leaves its return address alone.
extern "C" int __cdecl ChatOuterEnter(void* self, void* frame)
{
    (void)self;
    auto* d = static_cast<uintptr_t*>(frame);
    g_lastRet = reinterpret_cast<void*>(d[0]);
    if (g_pubDepth >= kPubDepth)
    {
        g_current = nullptr;
        return 0;
    }
    Pub& p = g_pub[g_pubDepth++];
    p.ret     = g_lastRet;
    p.arg1    = d[1];
    p.text    = reinterpret_cast<const char*>(d[2]);
    p.rec     = reinterpret_cast<const uint8_t*>(d[3]);
    p.flags   = 0;
    g_current = &p;
    return 1;
}

extern "C" void* __cdecl ChatOuterLeave(void)
{
    if (g_pubDepth <= 0)
        return g_lastRet;
    Pub saved = g_pub[--g_pubDepth];
    g_current = g_pubDepth > 0 ? &g_pub[g_pubDepth - 1] : nullptr;
    Deliver(saved);
    return saved.ret;
}

extern "C" int __cdecl ChatInnerEnter(void* ret, unsigned arg)
{
    if (g_current == nullptr || g_innerDepth >= kInnerDepth)
        return 0;
    g_inner[g_innerDepth].ret = ret;
    g_inner[g_innerDepth].arg = arg;
    ++g_innerDepth;
    return 1;
}

extern "C" void* __cdecl ChatInnerLeave(unsigned result)
{
    if (g_innerDepth <= 0)
        return g_lastRet;
    const Inner frame = g_inner[--g_innerDepth];
    if ((result & 0xFFu) != 0 && g_current != nullptr)
    {
        uint32_t bit = 0;
        if (frame.arg == 0)
            bit = 1;
        else if (frame.arg == 8)
            bit = 2;
        g_current->flags |= bit;
    }
    return frame.ret;
}

extern "C" __declspec(naked) void ChatOuterAfter()
{
    __asm {
        push eax
        call ChatOuterLeave
        mov edx, eax
        pop eax
        jmp edx
    }
}

extern "C" __declspec(naked) void ChatInnerAfter()
{
    __asm {
        movzx ecx, al
        push eax
        push ecx
        call ChatInnerLeave
        add esp, 4
        mov edx, eax
        pop eax
        jmp edx
    }
}

extern "C" __declspec(naked) void ChatOuterDetour()
{
    __asm {
        push ecx
        lea eax, [esp + 4]
        push eax
        push ecx
        call ChatOuterEnter
        add esp, 8
        pop ecx
        test eax, eax
        jz ChatOuterRun
        mov dword ptr [esp], offset ChatOuterAfter
    ChatOuterRun:
        jmp dword ptr [g_chatOuterTramp]
    }
}

extern "C" __declspec(naked) void ChatInnerDetour()
{
    __asm {
        push ecx
        push dword ptr [esp + 44h]
        push dword ptr [esp + 8]
        call ChatInnerEnter
        add esp, 8
        pop ecx
        test eax, eax
        jz ChatInnerRun
        mov dword ptr [esp], offset ChatInnerAfter
    ChatInnerRun:
        jmp dword ptr [g_chatInnerTramp]
    }
}

namespace farplaneui
{
    auto ChatPublishReady(void) -> bool
    {
        return g_live != 0;
    }

    auto InstallChatPublish(const char* logPath, std::string& note) -> bool
    {
        note.clear();
        if (g_live != 0)
        {
            note = "chat publish hooks already installed";
            return true;
        }
        if (logPath != nullptr)
            ::strncpy_s(g_log, logPath, _TRUNCATE);

        uintptr_t base = 0, size = 0;
        if (!Image(base, size))
        {
            note = "chat publish hooks not installed: FFXiMain is not loaded";
            LogLine(note.c_str());
            return false;
        }
        g_outer.address    = Unique(base, size, kOuter);
        g_innerSite.address = Unique(base, size, kInner);
        if (g_outer.address == 0 || g_innerSite.address == 0)
        {
            note = "chat publish hooks not installed: a pattern was missing or not unique";
            LogLine(note.c_str());
            g_outer.address = g_innerSite.address = 0;
            return false;
        }

        g_page = static_cast<uint8_t*>(::VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (g_page == nullptr)
        {
            note = "chat publish hooks not installed: no executable page";
            LogLine(note.c_str());
            return false;
        }

        RememberBytes(g_outer);
        RememberBytes(g_innerSite);
        std::memcpy(g_page, g_outer.saved, kSteal);
        std::memcpy(g_page + 16, g_innerSite.saved, kSteal);
        const auto outerBack = g_outer.address + static_cast<uintptr_t>(kSteal);
        const auto innerBack = g_innerSite.address + static_cast<uintptr_t>(kSteal);
        if (!Fits(reinterpret_cast<uintptr_t>(g_page + kSteal), outerBack) || !Fits(reinterpret_cast<uintptr_t>(g_page + 16 + kSteal), innerBack))
        {
            ::VirtualFree(g_page, 0, MEM_RELEASE);
            g_page = nullptr;
            note   = "chat publish hooks not installed: trampoline is out of range";
            LogLine(note.c_str());
            return false;
        }
        WriteJmp(g_page + kSteal, outerBack);
        WriteJmp(g_page + 16 + kSteal, innerBack);
        ::FlushInstructionCache(::GetCurrentProcess(), g_page, 64);
        g_chatOuterTramp = reinterpret_cast<uintptr_t>(g_page);
        g_chatInnerTramp = reinterpret_cast<uintptr_t>(g_page + 16);

        if (!Patch(g_outer, reinterpret_cast<uintptr_t>(&ChatOuterDetour)) || !Patch(g_innerSite, reinterpret_cast<uintptr_t>(&ChatInnerDetour)))
        {
            Unpatch(g_outer, reinterpret_cast<uintptr_t>(&ChatOuterDetour));
            Unpatch(g_innerSite, reinterpret_cast<uintptr_t>(&ChatInnerDetour));
            g_chatOuterTramp = 0;
            g_chatInnerTramp = 0;
            ::VirtualFree(g_page, 0, MEM_RELEASE);
            g_page = nullptr;
            note   = "chat publish hooks not installed: the sites could not be patched";
            LogLine(note.c_str());
            return false;
        }

        g_live = 1;
        char b[160]{};
        ::sprintf_s(b, "chat publish hooks installed outer=%08X inner=%08X", static_cast<unsigned>(g_outer.address), static_cast<unsigned>(g_innerSite.address));
        note = b;
        LogLine(b);
        return true;
    }

    void RemoveChatPublish(void)
    {
        if (g_outer.address == 0 && g_innerSite.address == 0 && g_page == nullptr)
            return;
        g_live = 0;
        const bool outerBack = Unpatch(g_outer, reinterpret_cast<uintptr_t>(&ChatOuterDetour));
        const bool innerBack = Unpatch(g_innerSite, reinterpret_cast<uintptr_t>(&ChatInnerDetour));
        if (!outerBack || !innerBack)
        {
            // Another hook copied our jump into its own trampoline. Keep the detours, the trampoline
            // page and this DLL in memory for the rest of the process; with g_live 0 they only pass
            // calls through to the client.
            HMODULE self = nullptr;
            ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                 reinterpret_cast<LPCWSTR>(&ChatOuterDetour), &self);
            g_outer.address = g_innerSite.address = 0;
            g_page = nullptr; // intentionally not freed
            LogLine("chat publish hooks left in place: another hook was placed over ours; FarplaneUI stays loaded");
            return;
        }
        g_chatOuterTramp = 0;
        g_chatInnerTramp = 0;
        if (g_page != nullptr)
            ::VirtualFree(g_page, 0, MEM_RELEASE);
        g_page = nullptr;
        g_outer.address = g_innerSite.address = 0;
        LogLine("chat publish hooks removed");
    }
} // namespace farplaneui
