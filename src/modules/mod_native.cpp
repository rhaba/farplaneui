/**
 * Farplane UI - hides the native FFXI UI elements that FarplaneUI replaces.
 *
 * Party / alliance frames and the target frame use the method from atom0s's official Ashita v4
 * addon "hideparty" (https://github.com/AshitaXI/Ashita-v4beta/tree/main/addons/hideparty):
 *   sig1 "66C78182000000????C7818C000000????????C781900000" -> party0 = *(sig1+0x19), target = *(sig1+0x23)
 *   sig2 "A1????????8B0D????????89442424A1????????33DB89"   -> party1 = *(sig2+0x01), party2 = *(sig2+0x07)
 *   each is a pointer to a game UI object; obj = *ptr, prim = *(obj+0x08); visibility bytes at
 *   prim+0x69 and prim+0x6A (1 = shown, 0 = hidden). The game resets them, so they are written
 *   every frame, exactly like the addon's d3d_present handler.
 * Re-implemented in C++ (no code copied); only the published signatures/offsets are reused.
 * Restored to visible on toggle-off and in Release().
 *
 * Other native windows by name (status icons, cast bar, the target box, the solo gauge, the
 * expanded log, and the network / title / help strips): the client keeps a static table of its
 * menus, each entry the 16-byte name "menu    <name8>" followed by 16 zero bytes and, at +0x20,
 * the address of the slot holding that menu's object. The object takes the same visibility bytes
 * as the party frames above. Each of those names is its own object, so hiding one does not blank
 * a neighbor.
 *
 * The overhead target cursor is a different pointer from the target box (hideparty's target slot
 * versus the "targetwi" menu). Writing the cursor's visibility also removes the door triangle, so
 * that pointer is never written. Only the box is hidden.
 *
 * The bottom-right player frame is the party window's plate (the solo plate when alone). On a
 * bite the client draws the fatigue bars from that object's callback while its byte +0x40 is set.
 * Forcing +0x40 from the prim draw left the plate on that path after the fight, so HP and MP
 * stayed at 0 even after unload, and the fatigue bar did not appear (2026-11-04, five fights,
 * farplaneui_native.log "root" counts with "other 0"). That byte is no longer written. While no
 * fish is on the line it is cleared if a previous fight left it set, so the real bars draw again.
 * /fpui native fish off shows the plate for the fight.
 *
 * The clock is toggled with the game's own /clock off and /clock on.
 *
 * Native compass: not a menu in the table. The client decides whether to draw it from a one-byte
 * immediate in its HUD code: sig "33C0668B81????????483DE3000000", byte at +0x24 is 1 (draw) and
 * 0 hides it - the switch xiuinative's Game HUD uses for its compass control (it flips the same byte
 * with VirtualProtect + FlushInstructionCache and restores 1). Restored on toggle-off and unload.
 *
 * Native chat log WINDOW: method from the FancyChat addon (ariel-logos, GPL-3,
 * https://github.com/ariel-logos/Fancychat, lib/lifecycle.lua + lib/render.lua):
 *   sig "A1????????C64059018B0D????????C6415901C20800" (the client's message-window draw routine)
 *   win1 = *(sig+0x01), win2 = *(sig+0x0B); obj = *win, write uint32 0 at obj+0x34
 *   (the log window's stay-open timer). The same routine's two immediates (sig+8 and
 *   sig+18) are the 1s in `mov byte [reg+0x59], 1`, which marks both logs visible for
 *   the draw that follows the call. Zeroing the timer before BeginScene does not stop
 *   that call, so Escape closing a menu still paints the line for one frame. While the
 *   native input is closed those immediates are 0, so the call marks the logs hidden.
 *   An open input (the Ctrl+R tell bar) leaves them at 1. They are restored to 1 on
 *   unload. The Escape key is not eaten.
 */
#include "common.hpp"

#include <algorithm>
#include <cstring>
#include <string>

// The client's per-primitive UI draw. ebp is the primitive after the prologue.
// g_fpFishWant is 0 except during a fish fight. While it is 0 the stub continues the draw.
// A skipped primitive jumps to the draw's own epilogue. The party root is not skipped.
extern "C" uintptr_t g_fpFishEarly = 0;
extern "C" uintptr_t g_fpFishTramp = 0;
extern "C" volatile long g_fpFishWant = 0;

namespace
{
    struct FishHook
    {
        uintptr_t site{0};
        uintptr_t page{0};
        uint8_t saved[6]{};
        uint8_t patched[6]{};
        volatile uintptr_t party[3]{};
        volatile uintptr_t gauge{0};
        volatile long want{0};
        volatile long rootDraws{0};
        volatile long frameSkips{0};
        volatile long repaired{0};
        bool armed{false};
        bool wasFishing{false};
        int told{0};
    };
    FishHook g_fish;
} // namespace

// The draw hook is not installed. This stays so a stale patch cannot skip a plate.
extern "C" int __cdecl FarplaneFishDecide(uintptr_t)
{
    return 0;
}

extern "C" __declspec(naked) void FarplaneFishDetour()
{
    __asm {
        cmp dword ptr [g_fpFishWant], 0
        je farplane_fish_draw
        pushfd
        pushad
        push ebp
        call FarplaneFishDecide
        add esp, 4
        mov byte ptr [esp + 1Ch], al
        popad
        popfd
        test al, al
        jz farplane_fish_draw
        jmp dword ptr [g_fpFishEarly]
    farplane_fish_draw:
        jmp dword ptr [g_fpFishTramp]
    }
}

namespace
{
    // Not installed. Writing the party object's fish byte from the prim draw left HP and MP at 0.
    auto FishArm(uintptr_t, uintptr_t) -> bool
    {
        return false;
    }

    void FishDisarm()
    {
        g_fpFishWant = 0;
        g_fish.want = 0;
        if (!g_fish.armed)
            return;
        DWORD old = 0;
        if (::VirtualProtect(reinterpret_cast<void*>(g_fish.site), 6, PAGE_EXECUTE_READWRITE, &old))
        {
            if (std::memcmp(reinterpret_cast<void*>(g_fish.site), g_fish.patched, 6) == 0)
                std::memcpy(reinterpret_cast<void*>(g_fish.site), g_fish.saved, 6);
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(g_fish.site), 6);
            ::VirtualProtect(reinterpret_cast<void*>(g_fish.site), 6, old, &old);
        }
        g_fpFishEarly = 0;
        g_fpFishTramp = 0;
        if (g_fish.page != 0)
            ::VirtualFree(reinterpret_cast<void*>(g_fish.page), 0, MEM_RELEASE);
        g_fish.page = 0;
        g_fish.site = 0;
        g_fish.armed = false;
    }

    void FishSet(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t gauge, bool want)
    {
        g_fish.party[0] = a;
        g_fish.party[1] = b;
        g_fish.party[2] = c;
        g_fish.gauge = gauge;
        const long on = (want && g_fish.armed && g_fpFishEarly != 0 && g_fpFishTramp != 0) ? 1 : 0;
        g_fish.want = on;
        g_fpFishWant = on;
    }

    // One line when a fish takes the line, one when the fight ends (nullptr: no change).
    auto FishObserve(bool fishing) -> const char*
    {
        if (fishing == g_fish.wasFishing)
            return nullptr;
        g_fish.wasFishing = fishing;
        return fishing ? "fish: fight, player bars left alone" : "fish: fight ended";
    }
} // namespace

namespace farplaneui
{
    namespace
    {
        auto Writable(uintptr_t addr, size_t n) -> bool
        {
            if (addr == 0)
                return false;
            MEMORY_BASIC_INFORMATION mbi{};
            if (::VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
                return false;
            if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) == 0 || (mbi.Protect & PAGE_GUARD) != 0)
                return false;
            return addr + n <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        }
        auto ReadU32(uintptr_t addr) -> uintptr_t
        {
            return addr != 0 ? host::SafeRead<uint32_t>(addr, 0u) : 0u;
        }
        void SetVisible(uintptr_t pp, uint8_t v)
        {
            if (pp == 0)
                return;
            const uintptr_t obj = ReadU32(pp);
            if (obj == 0)
                return;
            const uintptr_t prim = ReadU32(obj + 0x08);
            if (prim == 0)
                return;
            // The client puts these bytes back, so they are written every frame, but only when they
            // differ. VirtualQuery stays off the path once a write has stuck.
            if (host::SafeRead<uint8_t>(prim + 0x69, 0xFFu) == v && host::SafeRead<uint8_t>(prim + 0x6A, 0xFFu) == v)
                return;
            if (!Writable(prim + 0x69, 2))
                return;
            *reinterpret_cast<volatile uint8_t*>(prim + 0x69) = v;
            *reinterpret_cast<volatile uint8_t*>(prim + 0x6A) = v;
        }
        // What the client wanted this frame, before SetVisible writes it shut.
        // 1 shown, 0 hidden, -1 the slot, object, or prim is missing.
        auto FullLogShown(uintptr_t pp) -> int
        {
            if (pp == 0)
                return -1;
            const uintptr_t obj = ReadU32(pp);
            if (obj == 0)
                return -1;
            const uintptr_t prim = ReadU32(obj + 0x08);
            if (prim == 0)
                return -1;
            const uint8_t frame = host::SafeRead<uint8_t>(prim + 0x69, 0xFFu);
            const uint8_t gauge = host::SafeRead<uint8_t>(prim + 0x6A, 0xFFu);
            return (frame == 1 || gauge == 1) ? 1 : 0;
        }
        // Frame byte (+0x69) and gauge byte (+0x6A) are not the same switch. The client clears
        // the frame byte on a bite and draws the fatigue gauge only while the other byte is shown.
        void SetVisiblePair(uintptr_t pp, uint8_t frame, uint8_t gauge)
        {
            if (pp == 0)
                return;
            const uintptr_t obj = ReadU32(pp);
            if (obj == 0)
                return;
            const uintptr_t prim = ReadU32(obj + 0x08);
            if (prim == 0)
                return;
            if (host::SafeRead<uint8_t>(prim + 0x69, 0xFFu) == frame && host::SafeRead<uint8_t>(prim + 0x6A, 0xFFu) == gauge)
                return;
            if (!Writable(prim + 0x69, 2))
                return;
            *reinterpret_cast<volatile uint8_t*>(prim + 0x69) = frame;
            *reinterpret_cast<volatile uint8_t*>(prim + 0x6A) = gauge;
        }
        // Party object +0x40 selects the fatigue callback instead of HP/MP. The draw hook left it
        // set, so the plate kept drawing that callback at 0 after unload. Clear it outside a fight.
        auto FishModeSet(uintptr_t slot) -> bool
        {
            const uintptr_t obj = ReadU32(slot);
            return obj >= 0x10000 && host::SafeRead<uint8_t>(obj + 0x40, 0) == 1;
        }
        void ClearStuckFishMode(uintptr_t slot)
        {
            const uintptr_t obj = ReadU32(slot);
            if (obj < 0x10000 || host::SafeRead<uint8_t>(obj + 0x40, 0) != 1)
                return;
            __try
            {
                *reinterpret_cast<volatile uint8_t*>(obj + 0x40) = 0;
                g_fish.repaired = 1;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }
        // Slot address of the client's "menu    <name>" window (0 if not found or not unique).
        auto MenuSlot(uintptr_t base, uintptr_t size, const char* name) -> uintptr_t
        {
            char id[17]{};
            ::sprintf_s(id, "menu    %-8.8s", name);
            std::string pattern;
            char hex[4]{};
            for (int i = 0; i < 32; ++i)
            {
                ::sprintf_s(hex, "%02X", i < 16 ? static_cast<unsigned>(static_cast<uint8_t>(id[i])) : 0u);
                pattern += hex;
            }
            const uintptr_t at = host::FindPattern(base, size, pattern.c_str(), 0, 0);
            if (at == 0 || host::FindPattern(base, size, pattern.c_str(), 0, 1) != 0)
                return 0;
            return ReadU32(at + 0x20);
        }
        // One byte of game code (only when it differs, so this is cheap every frame).
        void PatchByte(uintptr_t at, uint8_t v)
        {
            if (at == 0 || *reinterpret_cast<volatile uint8_t*>(at) == v)
                return;
            DWORD old = 0;
            if (!::VirtualProtect(reinterpret_cast<void*>(at), 1, PAGE_EXECUTE_READWRITE, &old))
                return;
            *reinterpret_cast<volatile uint8_t*>(at) = v;
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(at), 1);
            ::VirtualProtect(reinterpret_cast<void*>(at), 1, old, &old);
        }
        void PinChatClosed(uintptr_t pp)
        {
            if (pp == 0)
                return;
            const uintptr_t obj = ReadU32(pp);
            if (obj == 0 || host::SafeRead<uint32_t>(obj + 0x34, 0u) == 0)
                return;
            if (!Writable(obj + 0x34, 4))
                return;
            *reinterpret_cast<volatile uint32_t*>(obj + 0x34) = 0;
        }
    } // namespace

    void NativeUiModule::PinChatBeforeDraw(const bool allowHide)
    {
        chatAllowHide_ = allowHide; // Apply (Frame) uses the host's last answer
        if (!chatFound_)
            return;
        if (!chatPinNew_)
        {
            // Old pin (0.11.9): the game's show routine is left as it is, and only Apply clears the timer.
            // The new pin made the log flash open on each new line (user, 2026-11-07).
            PatchByte(chatShow1_, 1);
            PatchByte(chatShow2_, 1);
            return;
        }
        const bool hide = allowHide && enabled_ && hideChat_ != nullptr && *hideChat_;
        bool inputOpen = false;
        if (core_ != nullptr && core_->GetChatManager() != nullptr)
            inputOpen = core_->GetChatManager()->IsInputOpen() != 0;
        // 1 while the player is using the native input, so Ctrl+R can still open the tell bar.
        // 0 while that input is closed, so the show routine cannot flash the log on Escape.
        PatchByte(chatShow1_, (!hide || inputOpen) ? 1 : 0);
        PatchByte(chatShow2_, (!hide || inputOpen) ? 1 : 0);
        if (!hide)
            return;
        PinChatClosed(ReadU32(chatWin1_));
        PinChatClosed(ReadU32(chatWin2_));
    }

    void NativeUiModule::Scan(Context& ctx)
    {
        scanned_         = true;
        const HMODULE m  = ::GetModuleHandleA("FFXiMain.dll");
        if (m == nullptr)
        {
            ctx.Print("Native UI: FFXiMain.dll not found; party/target frames will stay visible.");
            return;
        }
        const auto base = reinterpret_cast<uintptr_t>(m);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
        const uintptr_t size = nt->OptionalHeader.SizeOfImage;
        const uintptr_t sc = host::FindPattern(base, size, "A1????????C64059018B0D????????C6415901C20800", 0, 0);
        if (sc != 0)
        {
            chatWin1_  = sc + 0x01;
            chatWin2_  = sc + 0x0B;
            chatShow1_ = sc + 8;  // the 1 in mov byte [eax+0x59], 1
            chatShow2_ = sc + 18; // the 1 in mov byte [ecx+0x59], 1
            chatFound_ = true;
        }
        else
            ctx.Print("Native UI: chat window signature not found (client version?); native chat log frame stays visible.");
        {
            const char* sig    = "33C0668B81????????483DE3000000";
            const uintptr_t at = host::FindPattern(base, size, sig, 0, 0);
            if (at != 0 && host::FindPattern(base, size, sig, 0, 1) == 0)
            {
                const uint8_t b = host::SafeRead<uint8_t>(at + 0x24, 0xFF);
                if (b == 0 || b == 1) // anything else: not the byte we expect, leave the code alone
                    compassByte_ = at + 0x24;
            }
        }
        // Game UI manager (live window list), as in mod_cmdmenu.cpp: imm32 at +3.
        if (const uintptr_t mgr = host::FindPattern(base, size, "32DBB9????????E8????????85C08944240C74??8D44240CB9????????50E8????????8BF0", 0, 0);
            mgr != 0)
            manager_ = ReadU32(mgr + 3);
        const uintptr_t s1 = host::FindPattern(base, size, "66C78182000000????C7818C000000????????C781900000", 0, 0);
        const uintptr_t s2 = host::FindPattern(base, size, "A1????????8B0D????????89442424A1????????33DB89", 0, 0);
        compass_   = MenuSlot(base, size, "compass");
        buffs_     = MenuSlot(base, size, "buff");
        castbar_   = MenuSlot(base, size, "casttime");
        targetWin_ = MenuSlot(base, size, "targetwi");
        gauge_     = MenuSlot(base, size, "gaugewin");
        fullLog_   = MenuSlot(base, size, "fulllog");
        netstat_   = MenuSlot(base, size, "netstat");
        title_     = MenuSlot(base, size, "titlewin");
        help_      = MenuSlot(base, size, "helpwind");
        if (s1 == 0 || s2 == 0)
        {
            ctx.Print("Native UI: signatures for the game's party list / game target bar not found (client version?); they stay visible.");
            return;
        }
        party0_ = ReadU32(s1 + 0x19);
        target_ = ReadU32(s1 + 0x23);
        party1_ = ReadU32(s2 + 0x01);
        party2_ = ReadU32(s2 + 0x07);
        found_  = true;
        (void)FishArm(base, size);
        if (fishSplit_)
            ctx.Print("Native UI: a fish fight no longer rewrites the player bars. If they were stuck at 0, they draw from the game again once this loads.");
    }

    void NativeUiModule::Apply(bool restoreAll)
    {
        // win slots are re-read every frame (FancyChat does the same: the objects are recreated).
        // Present is after this frame's UI draw. BeginScene pins the same timer beforehand.
        if (!restoreAll)
        {
            if (chatPinNew_)
                PinChatBeforeDraw(chatAllowHide_);
            else if (chatFound_ && chatAllowHide_ && enabled_ && hideChat_ != nullptr && *hideChat_)
            {
                PinChatClosed(ReadU32(chatWin1_));
                PinChatClosed(ReadU32(chatWin2_));
            }
        }
        const bool showCompass = restoreAll || !hideCompass_;
        // The target box ("targetwi") only. The overhead cursor is a different pointer and is left
        // alone: hiding it also hid the triangle on doors. Objects, no target, and events (status 4)
        // keep the box, because FarplaneUI has nothing of its own to put there.
        const bool showTarget = restoreAll || !hideTarget_ || targetIsObject_ || noTarget_ || status_ == 4;
        SetVisible(compass_, showCompass ? 1 : 0);
        PatchByte(compassByte_, showCompass ? 1 : 0);
        SetVisible(buffs_, (restoreAll || !hideBuffs_) ? 1 : 0);
        SetVisible(castbar_, (restoreAll || !hideCastBar_) ? 1 : 0);
        SetVisible(targetWin_, showTarget ? 1 : 0);
        SetVisible(gauge_, (restoreAll || !hideGauge_) ? 1 : 0);
        // Present is after the client's UI draw, which is when it puts these bytes back.
        // Read them first. While it wants the log open it rewrites 1 every frame.
        {
            const int fullShown = FullLogShown(fullLog_);
            if (fullShown >= 0)
                mod::gameLog.known = true;
            if (restoreAll || !enabled_ || !hideFullLog_)
                mod::gameLog.open = false;
            else if (fullShown >= 0)
                mod::gameLog.open = fullShown == 1;
        }
        SetVisible(fullLog_, (restoreAll || !hideFullLog_) ? 1 : 0);
        SetVisible(netstat_, (restoreAll || !hideNetstat_) ? 1 : 0);
        SetVisible(title_, (restoreAll || !hideTitle_) ? 1 : 0);
        SetVisible(help_, (restoreAll || !hideHelp_) ? 1 : 0);
        ApplyLive(restoreAll);
        ApplyInput(restoreAll);
        if (!found_)
            return;
        // Do not write object +0x40. The client sets it for the fatigue callback and clears it
        // when the fight ends. A leftover 1 draws HP and MP as 0.
        FishSet(ReadU32(party0_), ReadU32(party1_), ReadU32(party2_), ReadU32(gauge_), false);
        // The client can set +0x40 a little before the fishing status shows, and hold it through the catch
        // animation, so only clear it once it has stayed set outside fishing for a few seconds.
        if (restoreAll)
            ClearStuckFishMode(party0_);
        else if (fishing_ || !FishModeSet(party0_))
            fishStuckSince_ = 0;
        else if (fishStuckSince_ == 0)
            fishStuckSince_ = ::GetTickCount64();
        else if (::GetTickCount64() - fishStuckSince_ >= 3000)
        {
            ClearStuckFishMode(party0_);
            fishStuckSince_ = 0;
        }
        const bool showList = restoreAll || !hideParty_ || (fishing_ && !fishSplit_);
        if (showList)
        {
            SetVisible(party0_, 1);
            SetVisible(party1_, 1);
            SetVisible(party2_, 1);
        }
        else if (fishing_)
        {
            // Frame byte off, gauge byte on. Alliance lists stay hidden.
            SetVisiblePair(party0_, 0, 1);
            SetVisible(party1_, 0);
            SetVisible(party2_, 0);
        }
        else
        {
            SetVisible(party0_, 0);
            SetVisible(party1_, 0);
            SetVisible(party2_, 0);
        }
    }

    namespace
    {
        // Live window list: node next +0, window +0x10, skip if byte +0x14; window header *(+4) with
        // "menu    <name8>" at +0x46, owner *(+0xC) pointing back at the window at +8; rect int16 at +0x42.
        template <typename F>
        void ForEachWindow(uintptr_t manager, F&& fn)
        {
            if (manager == 0)
                return;
            uintptr_t node = ReadU32(manager);
            for (int guard = 0; node != 0 && guard < 512; ++guard, node = ReadU32(node))
            {
                if (host::SafeRead<uint8_t>(node + 0x14, 1) != 0)
                    continue;
                const uintptr_t win = ReadU32(node + 0x10);
                const uintptr_t hdr = ReadU32(win + 4), own = ReadU32(win + 0xC);
                if (win == 0 || hdr == 0 || own == 0 || ReadU32(own + 8) != win)
                    continue;
                char name[17]{};
                for (int i = 0; i < 16; ++i)
                    name[i] = static_cast<char>(host::SafeRead<uint8_t>(hdr + 0x46 + static_cast<uintptr_t>(i), 0));
                fn(win, own, name);
            }
        }
    } // namespace

    // Hide extra live windows by name ("weather" matches "menu    weather "): the owner object takes the
    // same visibility bytes as the table windows (prim = *(owner + 8) = the window).
    void NativeUiModule::ApplyLive(bool restoreAll)
    {
        if (hideWins_.empty())
            return;
        ForEachWindow(manager_, [&](uintptr_t win, uintptr_t, const char* name) {
            std::string n(name + 8, 8);
            while (!n.empty() && n.back() == ' ')
                n.pop_back();
            for (const auto& h : hideWins_)
                if (_stricmp(n.c_str(), h.c_str()) == 0 && Writable(win + 0x69, 2))
                {
                    *reinterpret_cast<volatile uint8_t*>(win + 0x69) = restoreAll ? 1 : 0;
                    *reinterpret_cast<volatile uint8_t*>(win + 0x6A) = restoreAll ? 1 : 0;
                }
        });
    }
    void NativeUiModule::ListWindows(Context& ctx)
    {
        if (manager_ == 0)
        {
            ctx.Print("Native UI: window list not found.");
            return;
        }
        int n = 0;
        ForEachWindow(manager_, [&](uintptr_t win, uintptr_t, const char* name) {
            char b[160]{};
            ::sprintf_s(b, "  \"%.16s\"  rect %d,%d - %d,%d  shown %u/%u", name, host::SafeRead<int16_t>(win + 0x42, 0),
                host::SafeRead<int16_t>(win + 0x44, 0), host::SafeRead<int16_t>(win + 0x46, 0),
                host::SafeRead<int16_t>(win + 0x48, 0), host::SafeRead<uint8_t>(win + 0x69, 0),
                host::SafeRead<uint8_t>(win + 0x6A, 0));
            ctx.Print(b);
            ++n;
        });
        ctx.Print("Native UI: " + std::to_string(n) + " open game windows. Hide one with /fpui native hidewin <name> (e.g. weather).");
    }

    namespace
    {
        // "menu    inline  " -> "inline".
        auto ShortName(const char* name) -> std::string
        {
            std::string n(name + 8, 8);
            while (!n.empty() && (n.back() == ' ' || n.back() == '\0'))
                n.pop_back();
            return n;
        }
    } // namespace

    // The game's chat input bar, hidden while FarplaneUI's chat line is usable (mod::chatLine), so typing has one
    // place on screen. Same visibility bytes as the other live windows. When our line stops being usable (chat
    // window hidden, input off, logged out) the bar is given back once, so the game always has an input.
    void NativeUiModule::ApplyInput(bool restore)
    {
        if (inputWins_.empty())
            return;
        const bool hide = !restore && enabled_ && hideInput_ && mod::chatLine.usable;
        if (!hide && !inputHidden_)
            return;
        ForEachWindow(manager_, [&](uintptr_t win, uintptr_t, const char* name) {
            const std::string n = ShortName(name);
            for (const auto& h : inputWins_)
                if (_stricmp(n.c_str(), h.c_str()) == 0 && Writable(win + 0x69, 2))
                {
                    *reinterpret_cast<volatile uint8_t*>(win + 0x69) = hide ? 0 : 1;
                    *reinterpret_cast<volatile uint8_t*>(win + 0x6A) = hide ? 0 : 1;
                }
        });
        inputHidden_ = hide;
    }

    // /fpui native inputwatch: reads only. Each frame, the live window names; a change is printed with whether
    // the game's input is open, so opening it (however it opens) names its window.
    void NativeUiModule::Watch(Context& ctx)
    {
        if (watchUntil_ == 0)
            return;
        const uint64_t now = ::GetTickCount64();
        if (now > watchUntil_)
        {
            watchUntil_ = 0;
            watchPrev_.clear();
            ctx.Print("Native UI: input watch ended.");
            return;
        }
        std::vector<std::string> cur;
        ForEachWindow(manager_, [&](uintptr_t, uintptr_t, const char* name) { cur.push_back(ShortName(name)); });
        std::sort(cur.begin(), cur.end());
        cur.erase(std::unique(cur.begin(), cur.end()), cur.end());
        auto* cm = ctx.core != nullptr ? ctx.core->GetChatManager() : nullptr;
        const bool open = cm != nullptr && cm->IsInputOpen() != 0;
        const bool first = watchChangedAt_ == 0; // the first frame after inputwatch: list what is open now
        if (first || cur != watchPrev_ || open != watchInputWas_)
            watchChangedAt_ = now;
        watchPrev_     = cur;
        watchInputWas_ = open;
        // Print once things have held still for 300 ms, against what was last printed: a window that flickers
        // (the macro palette while Ctrl is held) nets out to one line, or none.
        if (!first && now - watchChangedAt_ < 300)
            return;
        if (!first && cur == watchPrinted_ && open == watchPrintedOpen_)
            return;
        std::string appeared, gone;
        for (const auto& n : cur)
            if (!std::binary_search(watchPrinted_.begin(), watchPrinted_.end(), n))
                appeared += (appeared.empty() ? "" : ", ") + n;
        for (const auto& n : watchPrinted_)
            if (!std::binary_search(cur.begin(), cur.end(), n))
                gone += (gone.empty() ? "" : ", ") + n;
        std::string line = std::string("Input watch: game input ") + (open ? "OPEN" : "closed");
        if (first)
            line += " | open now: " + (appeared.empty() ? std::string("nothing") : appeared);
        else
        {
            if (!appeared.empty())
                line += " | appeared: " + appeared;
            if (!gone.empty())
                line += " | gone: " + gone;
        }
        ctx.Print(line);
        if (open && !watchPrintedOpen_ && !appeared.empty() && !first)
            ctx.Print("Input watch: if that is the input bar, hide it with /fpui native inputwin <name>.");
        watchPrinted_     = cur;
        watchPrintedOpen_ = open;
    }

    void NativeUiModule::Frame(Context& ctx)
    {
        if (ctx.core == nullptr)
            return;
        if (!scanned_)
            Scan(ctx);
        Watch(ctx);
        // Fishing statuses: 38-43 (fish on the line, caught, rod / line break, monster, stop) and 50-62
        // (casting and the newer fishing animations).
        {
            auto* mm  = ctx.core->GetMemoryManager();
            auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
            auto* pty = mm != nullptr ? mm->GetParty() : nullptr;
            const uint32_t st = ent != nullptr && pty != nullptr ? ent->GetStatus(pty->GetMemberTargetIndex(0)) : 0;
            status_  = st;
            // Fish on the line: 57 (38 on older clients). The gauge only exists then; the other fishing
            // statuses linger after the catch, which kept the party list showing.
            fishing_ = st == 57 || st == 38;
            auto* tgt = mm != nullptr ? mm->GetTarget() : nullptr;
            const uint32_t ti = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
            noTarget_       = ti == 0;
            targetIsObject_ = ti != 0 && ent != nullptr && ent->GetRawEntity(ti) != nullptr && !mod::ShowObjects() && mod::IsObject(ent, ti);
            // /fpui native targetlog: one line per change of what decides the game's target frame / cursor.
            if (targetLog_.On() && tgt != nullptr && ent != nullptr)
            {
                const uint32_t t0 = tgt->GetTargetIndex(0), t1 = tgt->GetTargetIndex(1);
                const bool raw    = ti != 0 && ti < 2304 && ent->GetRawEntity(ti) != nullptr;
                char b[320]{};
                ::sprintf_s(b, "slot0 %u slot1 %u sub %d -> idx %u \"%s\" type %u spawn 0x%X render 0x%X | object %d status %u -> game target bar %s", t0, t1,
                    tgt->GetIsSubTargetActive() != 0 ? 1 : 0, ti, raw && ent->GetName(ti) != nullptr ? ent->GetName(ti) : "", raw ? static_cast<unsigned>(ent->GetType(ti)) : 0u,
                    raw ? static_cast<unsigned>(ent->GetSpawnFlags(ti)) : 0u, raw ? static_cast<unsigned>(ent->GetRenderFlags0(ti)) : 0u, targetIsObject_ ? 1 : 0, st,
                    (!hideTarget_ || targetIsObject_ || ti == 0 || st == 4) ? "box shown" : "box hidden, cursor left up");
                if (lastTargetLine_ != b)
                {
                    lastTargetLine_ = b;
                    targetLog_.Write(::GetTickCount64(), b);
                }
            }
        }
        if (!enabled_)
        {
            if (wasEnabled_)
            {
                Apply(true); // put everything back once
                if (clockHidden_)
                    SetClock(false);
                wasEnabled_ = false;
            }
            return;
        }
        wasEnabled_ = true;
        Apply(false);
        // Clock: the game's own command, sent only when the wanted state changes (and once logged in).
        core_ = ctx.core;
        if (core_ != nullptr && hideParty_ && fishSplit_)
            if (const char* line = FishObserve(fishing_))
                FishNote(line);
        if (g_fish.repaired != 0)
        {
            g_fish.repaired = 0;
            if (!fishRepairTold_) // once per session; every repair still goes to the log below
                ctx.Print("Native UI: player bars were stuck at 0 after a fish fight. That is cleared.");
            fishRepairTold_ = true;
            FishNote("fish: cleared stuck gauge mode, player bars draw again");
        }
        auto* party = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        if (party != nullptr && party->GetMemberName(0) != nullptr && party->GetMemberName(0)[0] != '\0' && clockHidden_ != hideClock_)
            SetClock(hideClock_);
    }
    void NativeUiModule::SetClock(bool hidden)
    {
        if (core_ != nullptr && core_->GetChatManager() != nullptr)
            core_->GetChatManager()->QueueCommand(-1, hidden ? "/clock off" : "/clock on");
        clockHidden_ = hidden;
    }
    void NativeUiModule::Release(void)
    {
        FishSet(0, 0, 0, 0, false);
        PatchByte(chatShow1_, 1);
        PatchByte(chatShow2_, 1);
        Apply(true);
        chatFound_ = false; // BeginScene must not keep collapsing the log after it is given back
        scanned_   = false; // so /fpui faults reset finds the chat window again
        FishDisarm();
        if (clockHidden_)
            SetClock(false);
    }

    void NativeUiModule::Load(host::Config* cfg, const char* alias)
    {
        hideParty_    = cfg->GetBool(alias, "native", "hideParty", hideParty_);
        hideTarget_   = cfg->GetBool(alias, "native", "hideTargetFrame", true); // target box only; the overhead cursor stays
        hideCompass_  = cfg->GetBool(alias, "native", "hideCompass", hideCompass_);
        hideClock_    = cfg->GetBool(alias, "native", "hideClock", hideClock_);
        hideBuffs_    = cfg->GetBool(alias, "native", "hideBuffs", hideBuffs_);
        hideCastBar_  = cfg->GetBool(alias, "native", "hideCastBar", hideCastBar_);
        hideGauge_    = cfg->GetBool(alias, "native", "hideGauge", hideGauge_);
        hideFullLog_  = cfg->GetBool(alias, "native", "hideExpandedLog", hideFullLog_);
        hideNetstat_  = cfg->GetBool(alias, "native", "hideNetstat", hideNetstat_);
        hideTitle_    = cfg->GetBool(alias, "native", "hideTitle", hideTitle_);
        hideHelp_     = cfg->GetBool(alias, "native", "hideHelp", hideHelp_);
        fishSplit_    = cfg->GetBool(alias, "native", "splitFishGauge", fishSplit_);
        hideInput_    = cfg->GetBool(alias, "native", "hideInput", hideInput_);
        auto readList = [&](const char* key, std::vector<std::string>& out) {
            out.clear();
            const char* list = cfg->GetString(alias, "native", key);
            std::string cur;
            for (const char* p = list != nullptr ? list : ""; ; ++p)
            {
                if (*p == ',' || *p == '\0')
                {
                    if (!cur.empty())
                        out.push_back(cur);
                    cur.clear();
                    if (*p == '\0')
                        break;
                }
                else if (*p != ' ')
                    cur += *p;
            }
        };
        readList("hideWindows", hideWins_);
        readList("inputWindows", inputWins_);
    }
    void NativeUiModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "native", "hideParty", hideParty_);
        ui::SetB(cfg, alias, "native", "hideTargetFrame", hideTarget_);
        ui::SetB(cfg, alias, "native", "hideCompass", hideCompass_);
        ui::SetB(cfg, alias, "native", "hideClock", hideClock_);
        ui::SetB(cfg, alias, "native", "hideBuffs", hideBuffs_);
        ui::SetB(cfg, alias, "native", "hideCastBar", hideCastBar_);
        ui::SetB(cfg, alias, "native", "hideGauge", hideGauge_);
        ui::SetB(cfg, alias, "native", "hideExpandedLog", hideFullLog_);
        ui::SetB(cfg, alias, "native", "hideNetstat", hideNetstat_);
        ui::SetB(cfg, alias, "native", "hideTitle", hideTitle_);
        ui::SetB(cfg, alias, "native", "hideHelp", hideHelp_);
        ui::SetB(cfg, alias, "native", "splitFishGauge", fishSplit_);
        ui::SetB(cfg, alias, "native", "hideInput", hideInput_);
        auto join = [](const std::vector<std::string>& v) {
            std::string list;
            for (const auto& h : v)
                list += (list.empty() ? "" : ",") + h;
            return list;
        };
        cfg->SetValue(alias, "native", "hideWindows", join(hideWins_).c_str());
        cfg->SetValue(alias, "native", "inputWindows", join(inputWins_).c_str());
    }

    // The fish log is always on and kept across sessions: opened (never emptied) at its first event, tried again at the
    // next event if that failed.
    void NativeUiModule::FishNote(const char* line)
    {
        if (core_ == nullptr)
            return;
        if (!fishLog_.On())
            fishLog_.StartAt(tracelog::LogPath(core_->GetInstallPath(), "farplaneui_native.log"), true);
        fishLog_.Write(::GetTickCount64(), line);
    }

    auto NativeUiModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string what = args.empty() ? std::string() : ui::Lower(args[0]);
        const std::string v    = args.size() > 1 ? ui::Lower(args[1]) : std::string();
        auto set = [&](bool& flag) { flag = ui::OnOff(v, flag); };
        if (what == "all")
        {
            enabled_ = ui::OnOff(v, enabled_);
            ctx.Print(std::string("Native UI: hiding ") + (enabled_ ? "on." : "off - the game's own UI is left alone."));
            return true;
        }
        if (what == "chatpin")
        {
            // Test switch: how the game's chat log is kept shut. Not saved; each load starts on "old".
            if (v == "new" || v == "old")
                chatPinNew_ = v == "new";
            ctx.Print(std::string("Native UI: chat log pin ") + (chatPinNew_ ? "new (show bytes patched, closed before each frame)." : "old (timer cleared once per frame, as in 0.11.9).") +
                      " /fpui native chatpin old|new to switch.");
            return true;
        }
        if (what == "party")
            set(hideParty_);
        else if (what == "target")
            set(hideTarget_);
        else if (what == "chat" && hideChat_ != nullptr)
            set(*hideChat_);
        else if (what == "compass")
            set(hideCompass_);
        else if (what == "clock")
            set(hideClock_);
        else if (what == "buffs" || what == "status")
            set(hideBuffs_);
        else if (what == "castbar")
            set(hideCastBar_);
        else if (what == "gauge")
            set(hideGauge_);
        else if (what == "fulllog" || what == "log")
            set(hideFullLog_);
        else if (what == "netstat")
            set(hideNetstat_);
        else if (what == "title")
            set(hideTitle_);
        else if (what == "help")
            set(hideHelp_);
        else if (what == "fish")
            set(fishSplit_);
        else if (what == "targetlog")
        {
            const bool want = ui::OnOff(v, targetLog_.On());
            if (want && !targetLog_.On())
                lastTargetLine_.clear();
            ctx.Print(tracelog::Switch(targetLog_, want, tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_target.log"),
                "Native UI target log", "What decides the game's target frame and cursor. /fpui native targetlog again to stop."));
            return true;
        }
        else if (what == "inputwatch")
        {
            if (watchUntil_ != 0 && v != "on")
            {
                watchUntil_ = 0;
                watchPrev_.clear();
                ctx.Print("Native UI: input watch off.");
            }
            else
            {
                watchUntil_    = ::GetTickCount64() + 120000;
                watchPrev_.clear();
                watchPrinted_.clear();
                watchPrintedOpen_ = false;
                watchChangedAt_   = 0;
                watchInputWas_ = false;
                ctx.Print("Native UI: input watch on for 2 minutes (reads only). The first line lists what is open now. Then open the game's own "
                          "input bar the way it usually opens on you, and the window that appears is printed.");
            }
            return true;
        }
        else if (what == "inputwin" && args.size() > 1)
        {
            const std::string name = ui::Lower(args[1]);
            const bool had = std::find_if(inputWins_.begin(), inputWins_.end(), [&](const std::string& h) { return _stricmp(h.c_str(), name.c_str()) == 0; }) != inputWins_.end();
            ApplyInput(true); // give the bar back first, then hide with the new list
            std::erase_if(inputWins_, [&](const std::string& h) { return _stricmp(h.c_str(), name.c_str()) == 0; });
            if (!had)
                inputWins_.push_back(name);
            ctx.MarkDirty();
            std::string l;
            for (const auto& h : inputWins_)
                l += (l.empty() ? "" : ", ") + h;
            ctx.Print("Native UI: game input windows hidden while the FarplaneUI chat line is on: " + (l.empty() ? std::string("none") : l) +
                      (had ? " (" + name + " removed)." : "."));
            return true;
        }
        else if (what == "input")
        {
            set(hideInput_);
            if (!hideInput_)
                ApplyInput(true);
            ctx.MarkDirty();
            ctx.Print(std::string("Native UI: hide the game's chat input ") + (hideInput_ ? "on" : "off") +
                      (inputWins_.empty() ? " (no input window named yet: /fpui native inputwatch)." : "."));
            return true;
        }
        else if (what == "windows")
        {
            ListWindows(ctx);
            return true;
        }
        else if ((what == "hidewin" || what == "showwin") && args.size() > 1)
        {
            const std::string name = ui::Lower(args[1]);
            ApplyLive(true); // show everything first, then re-apply the new list
            std::erase_if(hideWins_, [&](const std::string& h) { return _stricmp(h.c_str(), name.c_str()) == 0; });
            if (what == "hidewin")
                hideWins_.push_back(name);
            ctx.MarkDirty();
            ctx.Print("Native UI: hidden windows: " + (hideWins_.empty() ? std::string("none") : [&] {
                std::string l;
                for (const auto& h : hideWins_)
                    l += (l.empty() ? "" : ", ") + h;
                return l;
            }()));
            return true;
        }
        else
        {
            {
                auto* mm  = ctx.core->GetMemoryManager();
                auto* tgt = mm->GetTarget();
                auto* ent = mm->GetEntity();
                const uint32_t ti = tgt != nullptr ? tgt->GetTargetIndex(tgt->GetIsSubTargetActive() != 0 ? 1u : 0u) : 0;
                const char* tn    = ti != 0 && ent != nullptr && ent->GetRawEntity(ti) != nullptr ? ent->GetName(ti) : nullptr;
                char b[200]{};
                ::sprintf_s(b, "Native UI: player status %u%s; target index %u \"%s\" type %u spawn 0x%X; me %u", status_, fishing_ ? " (fishing)" : "", ti,
                    tn != nullptr ? tn : "", ti != 0 && ent != nullptr ? static_cast<unsigned>(ent->GetType(ti)) : 0u,
                    ti != 0 && ent != nullptr ? static_cast<unsigned>(ent->GetSpawnFlags(ti)) : 0u, mm->GetParty()->GetMemberTargetIndex(0));
                ctx.Print(b);
            }
            auto yn = [](bool on) { return on ? "yes" : "no"; };
            auto slot = [](uintptr_t p) { return p != 0 ? "found" : "missing"; };
            ctx.Print(std::string("Native UI hidden - party: ") + yn(hideParty_) +
                      (fishSplit_ ? " (fish gauge stays, bottom-right frame hidden)" : " (player frame shows while fishing)") +
                      ", target box: " + yn(hideTarget_) +
                      " (overhead cursor stays), gauge: " + yn(hideGauge_) + ", expanded log: " + yn(hideFullLog_) +
                      ", chat log: " + (hideChat_ != nullptr && *hideChat_ ? "yes" : "no") + (chatFound_ ? "" : " (chat window signature not found)") +
                      (found_ ? "" : " (frame signatures not found)") + ".");
            ctx.Print(std::string("Slots: cursor ") + slot(target_) + " (never hidden), compass " + (compassByte_ != 0 ? "found" : "missing") + ", status " + slot(buffs_) + ", cast bar " +
                      slot(castbar_) + ", target box " + slot(targetWin_) + ", gauge " + slot(gauge_) + ", expanded log " + slot(fullLog_) +
                      ", netstat " + slot(netstat_) + " (" + yn(hideNetstat_) + "), title " + slot(title_) + " (" + yn(hideTitle_) + "), help " +
                      slot(help_) + " (" + yn(hideHelp_) + ").");
            ctx.Print("Usage: /fpui native party|target|chat|compass|clock|buffs|castbar|gauge|fulllog|netstat|title|help|fish|input [on|off] | windows | hidewin|showwin <name> | inputwatch | inputwin <name>");
            return true;
        }
        Apply(false);
        ctx.MarkDirty();
        return Command(ctx, {});
    }

    void NativeUiModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Hide party list", "Hide the game's party / alliance list.", hideParty_);
        ch |= g.Toggle("Keep the fish gauge", "On a bite, leave the fatigue gauge's draw byte on. The player plate can still appear beside it. This does not rewrite the plate's HP or MP.", fishSplit_);
        ch |= g.Toggle("Hide target box", "Hide the game's target box. The overhead cursor stays, including on doors.", hideTarget_);
        if (hideChat_ != nullptr)
            ch |= g.Toggle("Hide chat log", "Hide the game's chat log window (its input line stays).", *hideChat_);
        ch |= g.Toggle("Hide compass", "Hide the game's compass (FarplaneUI has its own).", hideCompass_);
        ch |= g.Toggle("Hide clock", "Hide the game's clock with /clock off (restored with /clock on).", hideClock_);
        ch |= g.Toggle("Hide status icons", "Hide the game's status icons at the upper left.", hideBuffs_);
        ch |= g.Toggle("Hide cast bar", "Hide the game's cast bar (FarplaneUI has its own).", hideCastBar_);
        ch |= g.Toggle("Hide solo gauge", "Hide the game's solo HP / MP / TP plate in the bottom right (shown outside a party).", hideGauge_);
        ch |= g.Toggle("Hide expanded log", "Hide the game's expanded chat log.", hideFullLog_);
        ch |= g.Toggle("Hide network frame", "Hide the game's connection window. Off leaves it up; FarplaneUI does not replace it.", hideNetstat_);
        ch |= g.Toggle("Hide menu title", "Hide the strip at the top of a game menu. Off leaves it up.", hideTitle_);
        ch |= g.Toggle("Hide help bar", "Hide the instruction strip at the top of a game menu. Off leaves it up.", hideHelp_);
        if (g.Toggle("Hide game chat input", "Hide the game's own chat input bar while FarplaneUI's chat line is on. Anything typed into it "
                                             "shows in the FarplaneUI chat window instead.", hideInput_))
        {
            if (!hideInput_)
                ApplyInput(true);
            ch = true;
        }
        if (ch)
            ctx.MarkDirty();
        {
            std::string l;
            for (const auto& h : inputWins_)
                l += (l.empty() ? "" : ", ") + h;
            g.Info("Game input window", l.empty() ? "Not named yet. Run /fpui native inputwatch, then open the game's input bar." : l.c_str());
        }
        g.Info("Chat window", chatFound_ ? "Signature found." : "Signature NOT found - the native log can't be hidden.");
        g.Info("Frames", found_ ? "Signatures found." : "Signatures NOT found - party/target frames can't be hidden.");
        auto mark = [](uintptr_t p, const char* name) { return std::string(p != 0 ? name : "-"); };
        g.Info("Slots found", (mark(compassByte_, "compass") + ", " + mark(buffs_, "status") + ", " + mark(castbar_, "cast bar") + ", " +
                               mark(targetWin_, "target box") + ", " + mark(gauge_, "gauge") + ", " + mark(fullLog_, "expanded log") + ", " +
                               mark(netstat_, "netstat") + ", " + mark(title_, "title") + ", " + mark(help_, "help"))
                                  .c_str());
        g.Info("On unload", "Everything is restored when FarplaneUI unloads.");
    }
} // namespace farplaneui
