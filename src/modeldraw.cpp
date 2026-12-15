/**
 * Farplane UI - which character's model the game is drawing (modeldraw.hpp).
 *
 * The client draws one character's model with
 *   lea ecx,[esp+78h]; push eax; push ecx; push edi; push esi; lea ecx,[esi+674h]; call <model draw>
 * where esi is the actor, pushed last, so it is the routine's first stack argument; ecx is the actor's model.
 *
 * Facts, and where they come from:
 *   - That these calls draw one character's model, with the actor as the first argument, and that every mesh drawn
 *     until the routine returns is that character's: HeadsUp (Subligar/headsup, GPL-3.0), src/native_locate.cpp:87
 *     (kModelDrawCall) and src/native_hook.h:118 (ModelHook). Only these facts are used; the code here is our own.
 *   - The bytes: checked in our own FFXiMain.dll memory dump. The pattern matches exactly twice (calls at RVA 0xCCDC1
 *     and 0xCCDF5), both going to the routine at RVA 0x2B6E0.
 *
 * The write: each call's 4-byte relative target (call + 1) is pointed at ModelGate. Nothing else in the client changes.
 * Install refuses unless the pattern matches exactly twice and both calls go to the same place. ModelGate notes the
 * actor and the return address, swaps the return address for ModelBack and jumps on to that place; ModelBack drops the
 * note and returns to the game. No argument or register the game passes is changed. Remove writes the original targets
 * back only where the call still points at ModelGate.
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "modeldraw.hpp"

#include "host/host.hpp"

#include <cstring>

namespace farplaneui::modeldraw
{
    namespace
    {
        constexpr const char* kCallPattern = "8D4C2478505157568D8E74060000E8????????";
        constexpr uintptr_t kCallAt        = 14; // the E8 inside kCallPattern
        constexpr int kCalls               = 2;
        constexpr uint8_t kCallOpcode      = 0xE8;
        constexpr uintptr_t kCallLength    = 5;
        constexpr uint32_t kMaxDepth       = 8; // nested model draws noted; deeper ones pass straight through

        // Game render thread only. Read by the naked gates below, so plain globals.
        uintptr_t g_target = 0; // where the calls went: the game's routine, or another plugin's gate on it
        uint32_t g_depth   = 0;
        uintptr_t g_actors[kMaxDepth]{};
        uintptr_t g_returns[kMaxDepth]{};
        uintptr_t g_calls[kCalls]{}; // the E8s we retargeted, 0 while not installed
        int32_t g_original[kCalls]{};
    } // namespace

    // After the game's routine returns (it pops its own arguments): drop the note, back to the game. eax and edx (the
    // return value) are kept.
    extern "C" __declspec(naked) void FarplaneModelBack()
    {
        __asm {
            push eax // becomes the return address
            push eax
            push edx
            mov eax, g_depth
            dec eax
            mov g_depth, eax
            mov edx, dword ptr g_returns[eax * 4]
            mov dword ptr [esp + 8], edx
            pop edx
            pop eax
            ret
        }
    }

    // In place of the game's call: [esp] the return address, [esp+4] the actor. Notes both, has the routine return to
    // FarplaneModelBack, and jumps on with every register as the game left it.
    extern "C" __declspec(naked) void FarplaneModelGate()
    {
        __asm {
            push eax
            push edx
            mov eax, g_depth
            cmp eax, 8 // kMaxDepth
            jae pass
            mov edx, dword ptr [esp + 8]
            mov dword ptr g_returns[eax * 4], edx
            mov edx, dword ptr [esp + 12]
            mov dword ptr g_actors[eax * 4], edx
            inc eax
            mov g_depth, eax
            mov dword ptr [esp + 8], offset FarplaneModelBack
        pass:
            pop edx
            pop eax
            jmp dword ptr [g_target]
        }
    }

    namespace
    {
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
        auto Gate(void) -> uintptr_t { return reinterpret_cast<uintptr_t>(&FarplaneModelGate); }
    } // namespace

    auto Install(std::string& why) -> bool
    {
        if (g_calls[0] != 0)
            return true;
        const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
        if (m == nullptr)
        {
            why = "FFXiMain.dll is not loaded";
            return false;
        }
        const auto base = reinterpret_cast<uintptr_t>(m);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
        const uintptr_t size = nt->OptionalHeader.SizeOfImage;
        uintptr_t calls[kCalls]{};
        for (int i = 0; i < kCalls; ++i)
            calls[i] = host::FindPattern(base, size, kCallPattern, 0, static_cast<uint32_t>(i));
        if (calls[0] == 0 || calls[1] == 0 || host::FindPattern(base, size, kCallPattern, 0, kCalls) != 0)
        {
            why = "the client's model draw calls were not found exactly twice (another client version?)";
            return false;
        }
        for (uintptr_t& c : calls)
            c += kCallAt;
        const uintptr_t target = calls[0] + kCallLength + static_cast<uintptr_t>(ReadRel(calls[0]));
        for (const uintptr_t c : calls)
            if (host::SafeRead<uint8_t>(c, 0) != kCallOpcode || c + kCallLength + static_cast<uintptr_t>(ReadRel(c)) != target ||
                target == Gate())
            {
                why = "the client's model draw calls do not go to one routine (another plugin changed one)";
                return false;
            }
        g_target = target;
        g_depth  = 0;
        for (int i = 0; i < kCalls; ++i)
        {
            g_original[i] = ReadRel(calls[i]);
            if (!WriteRel(calls[i], RelTo(calls[i], Gate())))
            {
                for (int j = 0; j < i; ++j)
                    WriteRel(calls[j], g_original[j]);
                why = "the client's code could not be made writable";
                return false;
            }
        }
        for (int i = 0; i < kCalls; ++i)
            g_calls[i] = calls[i];
        return true;
    }

    void Remove(void)
    {
        if (g_calls[0] == 0)
            return;
        bool pin = false;
        for (int i = 0; i < kCalls; ++i)
        {
            if (ReadRel(g_calls[i]) == RelTo(g_calls[i], Gate()))
                WriteRel(g_calls[i], g_original[i]);
            else
                pin = true; // another hook went in over ours and may still reach the gate
            g_calls[i] = 0;
        }
        pin |= g_depth != 0; // a model draw still to return through FarplaneModelBack
        if (pin)
        {
            HMODULE self = nullptr;
            ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&FarplaneModelGate), &self);
        }
    }

    auto Installed(void) -> bool { return g_calls[0] != 0; }

    auto Drawing(void) -> uintptr_t { return g_depth > 0 && g_depth <= kMaxDepth ? g_actors[g_depth - 1] : 0; }
} // namespace farplaneui::modeldraw
