/**
 * Farplane UI - hides the game's name over entities that have a FarplaneUI nameplate (see gamenames.hpp).
 *
 * The client draws each entity's name from the actor's name method (FFXiMain.dll), which ends in
 *   push eax; lea edx,[esp+1Ch]; push ecx; push edx; mov ecx,esi; call <name draw>
 * with the actor in ecx. <name draw> is a thiscall taking five stack arguments: it returns at once when the word at
 * actor+0xB2 is set, otherwise it pushes the five again, calls the routine that draws the text and pops them with
 * `add esp,14h; ret 14h`. The call's return value is not used (the next instruction, mov eax,[esi], overwrites it).
 *
 * Facts, and where they come from:
 *   - That this call draws entity names and takes the actor in ecx, the same pointer host::Entity::GetActorPointer gives:
 *     HeadsUp (Subligar/headsup, GPL-3.0), src/native_locate.cpp:316 (kEntityNameCallLead) and
 *     src/native_hook.cpp:196 (its gate on this call notes ecx as the actor and matches it to GetActorPointer).
 *     Only these facts are used; the code here is our own.
 *   - The bytes around the call and of the routine it calls, the ret 14h, and the unused return value: checked in our
 *     own disassembly of a FFXiMain.dll memory dump (call at RVA 0xD068C, routine at RVA 0xD0880). Both patterns
 *     below match exactly once in that dump.
 *
 * The write: the call's 4-byte relative target (call + 1) is pointed at NameGate. Nothing else in the client changes.
 * Install refuses unless both patterns match exactly once and the call still goes to the routine the second pattern
 * found, so another plugin's hook on the same call is never overwritten. Remove writes the original target back only
 * if the call still points at NameGate.
 */
#include "gamenames.hpp"

#include "common.hpp"

#include <cstring>

namespace farplaneui::gamenames
{
    namespace
    {
        // The name method's last loads and pushes, the call (wild target), and the instructions after it.
        constexpr const char* kCallPattern = "8B4E7C8B5424188B44241483C40C51528D4C2428508D54241C51528BCEE8????????8B068BCEFF90D0000000";
        constexpr uintptr_t kCallAt        = 0x1D; // the E8 inside kCallPattern
        // The name draw routine: cmp word [ecx+0B2h],0; jne; the five loads and pushes; call; add esp,14h; ret 14h.
        constexpr const char* kDrawPattern = "6683B9B200000000????8B4424148B4C24108B54240C508B44240C518B4C240C525051E8????????83C414C21400";
        constexpr uint8_t kCallOpcode      = 0xE8;
        constexpr uintptr_t kCallLength    = 5;

        using NameDraw_f = void(__thiscall*)(uintptr_t actor, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

        // Written and read on the game's render thread only (Present and the game's own draw), never at once.
        uintptr_t g_nameDraw = 0; // the game's routine; kept after Remove in case a pinned gate is still reached
        uintptr_t g_callSite = 0; // the E8 we retargeted, 0 while not installed
        int32_t g_originalRel = 0;
        uintptr_t g_hidden[kMaxHidden]{};
        size_t g_hiddenCount = 0;
        ULONGLONG g_hiddenAt = 0;
        // A list older than this is ignored: if the nameplates stop updating it (a module fault turns them off without a
        // Release), the game's names come back instead of staying hidden.
        constexpr ULONGLONG kFreshMs = 1000;

        // Stands in for the game's thiscall: the actor in ecx and five stack arguments the callee pops (ret 14h).
        // __fastcall takes ecx and edx (a scratch pointer the caller leaves there, unused) and pops the rest the same way.
        void __fastcall NameGate(uintptr_t actor, uintptr_t, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e)
        {
            if (g_hiddenCount != 0 && ::GetTickCount64() - g_hiddenAt <= kFreshMs)
                for (size_t i = 0; i < g_hiddenCount; ++i)
                    if (g_hidden[i] == actor)
                        return;
            reinterpret_cast<NameDraw_f>(g_nameDraw)(actor, a, b, c, d, e);
        }

        auto ModuleRange(uintptr_t& base, uintptr_t& size) -> bool
        {
            const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
            if (m == nullptr)
                return false;
            base            = reinterpret_cast<uintptr_t>(m);
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
            size            = nt->OptionalHeader.SizeOfImage;
            return true;
        }
        // A pattern that matches exactly once (0 otherwise).
        auto Unique(uintptr_t base, uintptr_t size, const char* pattern) -> uintptr_t
        {
            const uintptr_t at = host::FindPattern(base, size, pattern, 0, 0);
            return at != 0 && host::FindPattern(base, size, pattern, 0, 1) == 0 ? at : 0;
        }
        auto ReadRel(uintptr_t call) -> int32_t { return host::SafeRead<int32_t>(call + 1, 0); }
        auto RelTo(uintptr_t call, uintptr_t target) -> int32_t { return static_cast<int32_t>(target - (call + kCallLength)); }
        auto WriteRel(uintptr_t call, int32_t rel) -> bool
        {
            void* at  = reinterpret_cast<void*>(call + 1);
            DWORD old = 0;
            if (!::VirtualProtect(at, sizeof(rel), PAGE_EXECUTE_READWRITE, &old))
                return false;
            std::memcpy(at, &rel, sizeof(rel));
            ::FlushInstructionCache(::GetCurrentProcess(), at, sizeof(rel));
            ::VirtualProtect(at, sizeof(rel), old, &old);
            return true;
        }
    } // namespace

    auto Install(std::string& why) -> bool
    {
        if (g_callSite != 0)
            return true;
        uintptr_t base = 0, size = 0;
        if (!ModuleRange(base, size))
        {
            why = "FFXiMain.dll is not loaded";
            return false;
        }
        const uintptr_t lead = Unique(base, size, kCallPattern);
        if (lead == 0)
        {
            why = "the client's entity name call was not found exactly once (another client version?)";
            return false;
        }
        const uintptr_t draw = Unique(base, size, kDrawPattern);
        if (draw == 0)
        {
            why = "the client's name draw routine was not found exactly once (another client version, or another plugin changed it)";
            return false;
        }
        const uintptr_t call = lead + kCallAt;
        if (host::SafeRead<uint8_t>(call, 0) != kCallOpcode || call + kCallLength + static_cast<uintptr_t>(ReadRel(call)) != draw)
        {
            why = "the entity name call does not go to the game's name routine (another plugin hooks it)";
            return false;
        }
        const int32_t original = ReadRel(call);
        g_nameDraw             = draw;
        g_hiddenCount          = 0;
        if (!WriteRel(call, RelTo(call, reinterpret_cast<uintptr_t>(&NameGate))))
        {
            why = "the client's code could not be made writable";
            return false;
        }
        g_originalRel = original;
        g_callSite    = call;
        return true;
    }

    void Remove(void)
    {
        g_hiddenCount = 0;
        if (g_callSite == 0)
            return;
        if (ReadRel(g_callSite) == RelTo(g_callSite, reinterpret_cast<uintptr_t>(&NameGate)))
            WriteRel(g_callSite, g_originalRel);
        else
        {
            // Another hook went in over ours and may still call the gate: keep this DLL loaded for the process.
            HMODULE self = nullptr;
            ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&NameGate), &self);
        }
        g_callSite = 0;
    }

    auto Installed(void) -> bool
    {
        return g_callSite != 0;
    }

    void SetHidden(const uintptr_t* actors, size_t count)
    {
        count = actors != nullptr ? std::min(count, kMaxHidden) : 0;
        for (size_t i = 0; i < count; ++i)
            g_hidden[i] = actors[i];
        g_hiddenCount = count;
        g_hiddenAt    = ::GetTickCount64();
    }
} // namespace farplaneui::gamenames
