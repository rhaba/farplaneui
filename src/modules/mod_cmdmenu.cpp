/**
 * Farplane UI - moves the game's own command menu (and its Magic / Abilities sub-windows) to a spot
 * you choose, shown as a draggable "COMMAND MENU" frame while editing.
 *
 * The game positions a window through its own set-position routine (thiscall: window, x, y), which
 * stores x / y as int16 at window+0x52 / +0x54 and then re-lays the window out; writing those fields
 * directly does nothing visible. Each frame we walk the game's window list and call that routine for
 * the command windows, the approach xiuinative uses (mechanism re-implemented here):
 *   UI manager   sig 32DBB9????????E8????????85C08944240C74??8D44240CB9????????50E8????????8BF0, imm32 at +3;
 *                its UI width / height are int16 at +0x80 / +0x82; *manager = first list node
 *   list node    next = *(node+0), window = *(node+0x10), skip if byte node+0x14 != 0
 *   window       byte +0x70 == 0, header = *(window+4) with the 16-byte name "menu    <name8>" at +0x46,
 *                *(*(window+0xC)+8) == window, rect (int16 left, top, right, bottom) at +0x42
 *   set position sig 83EC0C668B44241453558B6C2418568BF15733FF8D5E1466896E528BCB66894654897C2414897C2418E8
 * The command windows move together: the group's left edge goes to the frame's x and each window's
 * bottom to the frame's bottom (screen pixels scaled to the game's UI size). Original positions are
 * remembered per window and restored when disabled or unloaded.
 * "Move dialog menus": any other game menu that opens over the chat panel (yes / no boxes, the Moogle's
 * job list, event choices) moves to the same frame as one group, its bottom-left on the frame's
 * bottom-left. Decided once per window from where the game first put it; the game's own log and input
 * windows never move.
 */
#include "common.hpp"

#include <cmath>
#include <cstring>

// Window update hook (the item description pin). The client's per-window update method (thiscall, the window in
// ebp after its prologue) uses the window's position, and the client re-places the description on each new item
// hovered, so a move from Present or BeginScene came a frame late and the box flashed in the game's spot (/fpui
// cmdmenu log, 2026-11-07). The jump sits after the method's first call, on `mov ax,[ebp+0x56]; xor edi,edi`
// (6 bytes, no relative operands): the stub calls the pin with the window, replays those two instructions and
// returns to the method. The same hook point as XIUI's window anchor (technique only; written here).
extern "C" uintptr_t g_fpWinResume = 0;
extern "C" void __cdecl FarplaneWindowUpdate(uintptr_t window);

extern "C" __declspec(naked) void FarplaneWindowUpdateDetour()
{
    __asm {
        pushfd
        pushad
        push ebp
        call FarplaneWindowUpdate
        add esp, 4
        popad
        popfd
        mov ax, word ptr [ebp + 56h]
        xor edi, edi
        jmp dword ptr [g_fpWinResume]
    }
}

// The game's set-position routine without whatever another plugin hooked onto its start. HeadsUp puts a jump over the
// routine's first two instructions (`sub esp,0Ch; mov ax,[esp+14h]`, 8 bytes) to see, and with its own window layout
// on, rewrite, every move. Our moves then go: those two instructions here, then the rest of the routine (start + 8),
// so another plugin can't put the command menu somewhere else. Same thiscall frame as calling the start.
extern "C" uintptr_t g_fpMoveResume = 0;
extern "C" __declspec(naked) void FarplaneMoveToBody()
{
    __asm {
        sub esp, 0Ch
        mov ax, word ptr [esp + 14h]
        jmp dword ptr [g_fpMoveResume]
    }
}

namespace
{
    farplaneui::CommandMenuModule* g_pinOwner = nullptr; // set while the hook is in
    volatile uintptr_t g_pinWindow            = 0;       // the description window Frame last pinned
    volatile ULONGLONG g_pinFresh             = 0;       // when Frame last set it (a stale pointer is ignored)
} // namespace

extern "C" void __cdecl FarplaneWindowUpdate(uintptr_t window)
{
    // Every window, every frame: leave at once unless it is the description, set by a Frame in the last half second.
    if (window == 0 || window != g_pinWindow || g_pinOwner == nullptr || ::GetTickCount64() - g_pinFresh > 500)
        return;
    __try
    {
        g_pinOwner->PinWindow(window);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        g_pinWindow = 0;
    }
}

namespace farplaneui
{
    namespace
    {
        using SetPos_f = void(__thiscall*)(void* window, int x, int y);

        // Update hook site: match + 0xE, and the 6 bytes the stub replays.
        constexpr uint8_t kWinHookBytes[6] = {0x66, 0x8B, 0x45, 0x56, 0x33, 0xFF};
        uintptr_t g_winSite = 0;
        bool g_winHooked    = false;

        auto WriteCode(uintptr_t at, const uint8_t* bytes, size_t n) -> bool
        {
            DWORD old = 0;
            if (!::VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &old))
                return false;
            std::memcpy(reinterpret_cast<void*>(at), bytes, n);
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(at), n);
            ::VirtualProtect(reinterpret_cast<void*>(at), n, old, &old);
            return true;
        }
        void JumpBytes(uintptr_t at, uint8_t (&out)[6])
        {
            const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&FarplaneWindowUpdateDetour) - (at + 5));
            out[0]            = 0xE9;
            std::memcpy(out + 1, &rel, 4);
            out[5] = 0x90;
        }
        auto InstallWinHook(uintptr_t site) -> bool
        {
            if (g_winHooked || site == 0 || std::memcmp(reinterpret_cast<const void*>(site), kWinHookBytes, 6) != 0)
                return g_winHooked; // already in, or not the bytes we expect (another hook, or another client build)
            g_fpWinResume = site + 6;
            uint8_t jmp[6]{};
            JumpBytes(site, jmp);
            if (!WriteCode(site, jmp, 6))
                return false;
            g_winSite   = site;
            g_winHooked = true;
            return true;
        }
        void RemoveWinHook(void)
        {
            if (!g_winHooked)
                return;
            uint8_t jmp[6]{};
            JumpBytes(g_winSite, jmp);
            if (std::memcmp(reinterpret_cast<const void*>(g_winSite), jmp, 6) == 0)
                WriteCode(g_winSite, kWinHookBytes, 6);
            else
            {
                // Another hook went in over ours and may still jump to the stub: keep this DLL loaded for the process.
                HMODULE self = nullptr;
                ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                    reinterpret_cast<LPCWSTR>(&FarplaneWindowUpdateDetour), &self);
            }
            g_winHooked = false;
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
        template <typename T>
        auto Rd(uintptr_t a) -> T
        {
            return a != 0 ? host::SafeRead<T>(a, T{}) : T{};
        }
        // The set-position routine's own first 8 bytes. When they're there, call it; when another plugin has hooked its
        // start (checked on every move, so load order doesn't matter), run the body past the hook (FarplaneMoveToBody).
        constexpr uint8_t kMoveToHead[8] = {0x83, 0xEC, 0x0C, 0x66, 0x8B, 0x44, 0x24, 0x14};
        auto MoveFn(uintptr_t start) -> SetPos_f
        {
            if (start == 0)
                return nullptr;
            if (std::memcmp(reinterpret_cast<const void*>(start), kMoveToHead, sizeof kMoveToHead) == 0)
                return reinterpret_cast<SetPos_f>(start);
            g_fpMoveResume = start + sizeof kMoveToHead;
            return reinterpret_cast<SetPos_f>(&FarplaneMoveToBody);
        }
        // The game routine can fault on a window that is being torn down; never let that take the client.
        auto CallSetPos(SetPos_f fn, uintptr_t window, int x, int y) -> bool
        {
            __try
            {
                fn(reinterpret_cast<void*>(window), x, y);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }
        constexpr const char* kCommandWindows[] = {"playermo", "magic   ", "ability ", "magselec", "abiselec", "mount   "};
        // The game's chat log / input and HUD windows: never moved as dialogs.
        // The Moogle's menus: the room menu, Change Job's job list and its Main Job / Support Job box, the mog post.
        // The game opens them as one stack at the bottom left and settles that layout over a few frames. The settling
        // is not a fight over the height, so these always move with the dialogs onto the frame, never sideways to the
        // buff lane. (/fpui cmdmenu log 2026-11-05: jobcselu 16,878-284,1064, jobchang 16,1024-128,1064 and
        // myroom 16,944-128,1064, all top-down like any other window.)
        constexpr const char* kMenuStack[] = {"myroom  ", "jobchang", "jobcselu", "mogpost "};
        auto MenuStack(const char* name8) -> bool
        {
            for (const char* c : kMenuStack)
                if (std::strncmp(name8, c, 8) == 0)
                    return true;
            return false;
        }
        constexpr const char* kNeverMove[] = {"logwindo", "inline  ", "fulllog ", "buff    ", "compass ", "casttime", "targetwi", "party   ", "partywin"};
        // Item list and the description beside it. Neither is lifted onto the chat.
        // Only the description is placed on the command menu frame. The list stays
        // where the game opened it (2026-11-04: putting the list on the frame pulled
        // it down over the chat).
        auto ItemPanel(const char* name8) -> bool
        {
            return std::strncmp(name8, "inventor", 8) == 0 || std::strncmp(name8, "iteminfo", 8) == 0;
        }
    } // namespace

    void CommandMenuModule::Scan(Context& ctx)
    {
        scanned_ = true;
        uintptr_t base = 0, size = 0;
        if (!ModuleRange(base, size))
            return;
        setPos_ = Unique(base, size, "83EC0C668B44241453558B6C2418568BF15733FF8D5E1466896E528BCB66894654897C2414897C2418E8");
        // Loaded after HeadsUp: a jump over the first 8 bytes, the rest of the routine as the game has it.
        if (setPos_ == 0)
            setPos_ = Unique(base, size, "E9??????????????53558B6C2418568BF15733FF8D5E1466896E528BCB66894654897C2414897C2418E8");
        if (const uintptr_t m = Unique(base, size, "32DBB9????????E8????????85C08944240C74??8D44240CB9????????50E8????????8BF0"); m != 0)
            manager_ = Rd<uint32_t>(m + 3);
        if (setPos_ == 0 || manager_ == 0)
        {
            ctx.Print("Command menu: game signatures not found (client version?); the command menu stays in place.");
            return;
        }
        // Per-window update method: sub esp,24 / push ebx..edi / mov ebp,ecx / call / mov ax,[ebp+56] / xor edi,edi ...
        // Another plugin may have put a 5-byte jump on the method's start (over sub esp,24 / push ebx / push ebp); our
        // hook point at +0xE is past it either way.
        uintptr_t u = Unique(base, size, "83EC24535556578BE9E8????????668B455633FF663BC77E054866894556");
        if (u == 0)
            u = Unique(base, size, "E9????????56578BE9E8????????668B455633FF663BC77E054866894556");
        if (u != 0 && InstallWinHook(u + 0xE))
            g_pinOwner = this;
        else
            ctx.Print("Command menu: window update hook not installed; the item description may flash in the game's spot when you hover another item.");
        // Without the hook the description is still pinned from Frame / BeginScene; it just shows in the game's spot
        // for a frame when another item is hovered.
    }

    void CommandMenuModule::PinWindow(uintptr_t window)
    {
        PinOne(window);
    }

    // The command windows currently open: (window, rect).
    auto CommandMenuModule::Windows(void) const -> std::vector<Win>
    {
        std::vector<Win> out;
        uintptr_t node = Rd<uint32_t>(manager_);
        for (int guard = 0; node != 0 && guard < 512; ++guard, node = Rd<uint32_t>(node))
        {
            if (Rd<uint8_t>(node + 0x14) != 0)
                continue;
            const uintptr_t win = Rd<uint32_t>(node + 0x10);
            if (win == 0 || Rd<uint8_t>(win + 0x70) != 0)
                continue;
            const uintptr_t hdr = Rd<uint32_t>(win + 4);
            const uintptr_t own = Rd<uint32_t>(win + 0xC);
            if (hdr == 0 || own == 0 || Rd<uint32_t>(own + 8) != win)
                continue;
            char name[17]{};
            for (int i = 0; i < 16; ++i)
                name[i] = static_cast<char>(Rd<uint8_t>(hdr + 0x46 + static_cast<uintptr_t>(i)));
            if (std::strncmp(name, "menu    ", 8) != 0)
                continue;
            bool command = false, never = false;
            for (const char* c : kCommandWindows)
                command |= std::strncmp(name + 8, c, 8) == 0;
            for (const char* c : kNeverMove)
                never |= std::strncmp(name + 8, c, 8) == 0;
            if (never)
                continue;
            Win w{win, Rd<int16_t>(win + 0x42), Rd<int16_t>(win + 0x44), Rd<int16_t>(win + 0x46), Rd<int16_t>(win + 0x48), command, {}};
            std::memcpy(w.name, name + 8, 8);
            // Some windows keep a stale rect and only update their position (the item info box: rect 240..296 while
            // it is drawn at y 944 - 1008, growing upward from a fixed bottom): take left / top from the position.
            const int16_t px = Rd<int16_t>(win + 0x52), py = Rd<int16_t>(win + 0x54);
            if (!command && (px != w.left || py != w.top) && w.right > w.left && w.bottom > w.top)
            {
                const int16_t rw = static_cast<int16_t>(w.right - w.left), rh = static_cast<int16_t>(w.bottom - w.top);
                w.left = px, w.top = py, w.right = static_cast<int16_t>(px + rw), w.bottom = static_cast<int16_t>(py + rh);
                w.stale = true;
            }
            if (w.right > w.left && w.bottom > w.top)
                out.push_back(w);
        }
        return out;
    }

    // The item description's pin. The game places the box again on each new item hovered (and once more the frame
    // after). The update hook (FarplaneWindowUpdate) puts it back before the game uses the position; Frame and
    // BeginScene also run it, and are all there is when the hook could not go in.
    void CommandMenuModule::PinItemInfo(const std::vector<Win>& all)
    {
        uintptr_t found = 0;
        if (pinReady_ && setPos_ != 0)
            for (const auto& w : all)
                if (std::strncmp(w.name, "iteminfo", 8) == 0 && held_.find(w.window) != held_.end())
                {
                    found = w.window;
                    PinOne(w.window);
                }
        g_pinWindow = found;
        g_pinFresh  = ::GetTickCount64();
    }

    void CommandMenuModule::PinOne(uintptr_t window)
    {
        const auto it = held_.find(window);
        if (it == held_.end() || !pinReady_ || setPos_ == 0)
            return;
        // Height: the game places the description with its bottom 16 UI px above the screen's, so its height is read
        // from the y the game gave it (re-read whenever the game places it again). Its rect is stale and the open frame
        // is its largest size: a height taken from those was 333 instead of 56-88.
        HeldWin& hw        = it->second;
        const uint32_t cur = Rd<uint32_t>(window + 0x52);
        if (hw.gameY < 0 || cur != hw.pinned)
            hw.gameY = Rd<int16_t>(window + 0x54);
        // A box the game hangs from the bottom of the screen: its height is that bottom minus the y it was given.
        // Some lists put it at the top instead (the auction house, above its item list). Read as bottom-placed, that
        // gave a height of nearly the whole screen and the box went off the top (user, 2026-11-07). Those take the
        // height of the window's own rect, and land in the same place as any other description.
        int h = pinUiH_ - 16 - hw.gameY;
        if (hw.gameY < pinUiH_ / 2)
            h = Rd<int16_t>(window + 0x48) - Rd<int16_t>(window + 0x44);
        if (h <= 0 || h > pinUiH_ / 2)
            return; // no sensible height: leave it where the game put it
        const int nx = pinFrameL_ + (hw.x - pinMinX_);
        const int ny = std::max(0, pinFrameB_ - h);
        hw.pinned    = static_cast<uint32_t>(static_cast<uint16_t>(nx)) | (static_cast<uint32_t>(static_cast<uint16_t>(ny)) << 16);
        if (cur != hw.pinned)
            CallSetPos(MoveFn(setPos_), window, nx, ny);
    }

    void CommandMenuModule::PinBeforeDraw(void)
    {
        if (!pinReady_ || setPos_ == 0 || manager_ == 0 || held_.empty())
            return;
        PinItemInfo(Windows()); // the live window list: a box closed since Frame is simply not in it
    }

    void CommandMenuModule::Frame(Context& ctx)
    {
        if (!scanned_)
            Scan(ctx);
        ctx.commandMenuMoved = enabled_ && setPos_ != 0 && manager_ != 0;
        ctx.dialogsMoved     = ctx.commandMenuMoved && dialogs_;
        if (setPos_ == 0 || manager_ == 0)
            return;
        auto* party = ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        const bool loggedIn = party != nullptr && party->GetMemberName(0) != nullptr && party->GetMemberName(0)[0] != '\0';
        const auto fn = MoveFn(setPos_);
        // Off, and nothing we moved is still open: the window list is a walk of game memory every frame.
        if (!enabled_ && held_.empty() && orig_.empty() && dialog_.empty() && !log_.On())
        {
            pinReady_ = false;
            return;
        }
        auto releaseOff = [&] {
            if (enabled_ || !loggedIn)
                return;
            pinReady_ = false;
            held_.clear();
            orig_.clear();
            dialog_.clear();
            placed_.clear();
            seen_.clear();
            height_.clear();
            stuck_.clear();
            movedAt_.clear();
            yFights_.clear();
        };
        auto all = loggedIn ? Windows() : std::vector<Win>{};
        // Screen pixels <-> the game's UI coordinates.
        const int uiW = Rd<int16_t>(manager_ + 0x80), uiH = Rd<int16_t>(manager_ + 0x82);
        const float sx = uiW >= 320 && ctx.layout.screenW > 0 ? uiW / ctx.layout.screenW : 1.0f;
        const float sy = uiH >= 240 && ctx.layout.screenH > 0 ? uiH / ctx.layout.screenH : 1.0f;
        // A non-command menu is a "dialog" while the game has it over the chat panel. Windows not over the chat are
        // checked every frame (the game reuses some, like the item info box, and moves them onto the chat later); a
        // dialog we moved is decided again if the game moves it after us.
        // The area game menus must stay off: the whole Ember dock (chat, party, gear grid...), else the chat panel.
        const Rect& chat = ctx.layout.dock.valid() ? ctx.layout.dock : ctx.layout.chat;
        const float cl = chat.x * sx, ct = chat.y * sy, cr = (chat.x + chat.w) * sx, cb = (chat.y + chat.h) * sy;
        // Stale-rect windows: the real height, measured from where the game put the window (it grows upward to a
        // bottom 16 UI px above the screen's), kept while we move it so the group's size doesn't follow our move.
        for (auto& w : all)
        {
            if (!w.stale)
                continue;
            const uint32_t cur = Rd<uint32_t>(w.window + 0x52);
            const auto pl      = placed_.find(w.window);
            if (pl == placed_.end() || pl->second != cur) // placed by the game
                height_[w.window] = w.top >= uiH / 2 ? std::max<int>(w.bottom - w.top, uiH - 16 - w.top) : w.bottom - w.top; // grows up from a bottom edge only when low
            if (const auto h = height_.find(w.window); h != height_.end())
                w.bottom = static_cast<int16_t>(w.top + h->second);
        }
        // Frames each window has been open: a new box is left alone for its first frames (the item info box shows up at
        // its largest size for a frame, then shrinks to its real one; moving it on that first frame made it fight back).
        const ULONGLONG tick = ::GetTickCount64();
        for (const auto& w : all)
            if (seen_[w.window] < 100)
                ++seen_[w.window];
        for (auto it = seen_.begin(); it != seen_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : seen_.erase(it);
        }
        for (const auto& w : all)
        {
            if (w.command)
                continue;
            if (ItemPanel(w.name))
            {
                dialog_[w.window] = false; // not lifted onto the chat
                // After the open settles (the description is one size for a frame, then its real one).
                if (seen_[w.window] >= 3 && held_.find(w.window) == held_.end())
                {
                    held_[w.window] = {w.left, w.top, std::max(1, w.bottom - w.top)};
                    if (orig_.find(w.window) == orig_.end())
                        orig_[w.window] = Rd<uint32_t>(w.window + 0x52);
                }
                continue;
            }
            if (stuck_.count(w.window) != 0)
            {
                dialog_[w.window] = true; // the game owns its height: decided for good (moved sideways only)
                continue;
            }
            const uint32_t cur = Rd<uint32_t>(w.window + 0x52);
            const auto it      = dialog_.find(w.window);
            bool decide        = it == dialog_.end() || !it->second;
            if (!decide)
                if (const auto pl = placed_.find(w.window); pl != placed_.end() && cur != pl->second)
                {
                    // Our x stuck but the game put the height back: it re-places that window's y every frame (the MP cost
                    // box of a spell list opened from the main menu). Counted; the chat steps aside for such a window.
                    // Only a reset right after our move counts as a fight; later the game re-places it for new content
                    // (another item hovered), which is where it wants it now.
                    const auto at = movedAt_.find(w.window);
                    if (!MenuStack(w.name) && at != movedAt_.end() && tick - at->second < 300)
                    {
                        if (++yFights_[w.window] >= 2)
                            stuck_.insert(w.window); // put back twice right after our move: the game re-places it every frame
                    }
                    else
                        yFights_.erase(w.window);
                    decide = true; // the game moved it again: that is where it wants it now
                    placed_.erase(pl);
                    orig_.erase(w.window);
                }
            // Over the dock AND opened in the lower half of the screen: tall lists that start near the top and only reach down
            // into the dock (the equipment menu's item column, inventory, bank) are never moved.
            if (decide)
                dialog_[w.window] = MenuStack(w.name) ||
                                    (chat.valid() && w.left < cr && w.right > cl && w.top < cb && w.bottom > ct && w.top >= uiH / 2);
        }
        std::vector<Win> wins, dialogs, forced;
        for (const auto& w : all)
            if (w.command)
                wins.push_back(w);
            else if (dialogs_ && dialog_[w.window] && seen_[w.window] >= 3)
            {
                const auto f = yFights_.find(w.window);
                (stuck_.count(w.window) != 0 || (f != yFights_.end() && f->second >= 2) ? forced : dialogs).push_back(w);
            }
        if (log_.On())
        {
            std::string line;
            for (const auto& w : all)
            {
                char b[200]{};
                ::sprintf_s(b, " [%s %d,%d-%d,%d pos %d,%d %s]", w.name, w.left, w.top, w.right, w.bottom, Rd<int16_t>(w.window + 0x52),
                    Rd<int16_t>(w.window + 0x54),
                    w.command ? "command" : dialog_[w.window] ? (dialogs_ ? "dialog: moved" : "dialog (moving off)") : "left alone");
                line += b;
                // The spell's MP cost box: its whole window object as 16-bit words, to find what the game places it from.
                if (std::strncmp(w.name, "subwindo", 8) == 0)
                {
                    line += " {subwindo words +0x00..+0xFE:";
                    for (uintptr_t o = 0; o < 0x100; o += 2)
                    {
                        char d[16]{};
                        ::sprintf_s(d, " %d", static_cast<int>(Rd<int16_t>(w.window + o)));
                        line += d;
                    }
                    line += "}";
                }
            }
            char head[96]{};
            ::sprintf_s(head, "UI %dx%d, chat %.0f,%.0f-%.0f,%.0f (UI):", uiW, uiH, static_cast<double>(cl), static_cast<double>(ct), static_cast<double>(cr),
                static_cast<double>(cb));
            line = head + line;
            if (line != lastLog_)
            {
                lastLog_ = line;
                log_.Write(::GetTickCount64(), line);
            }
        }

        // Forget windows that closed.
        for (auto it = yFights_.begin(); it != yFights_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : yFights_.erase(it);
        }
        for (auto it = height_.begin(); it != height_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : height_.erase(it);
        }
        for (auto it = placed_.begin(); it != placed_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : placed_.erase(it);
        }
        for (auto it = stuck_.begin(); it != stuck_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == *it;
            it = open ? std::next(it) : stuck_.erase(it);
        }
        for (auto it = movedAt_.begin(); it != movedAt_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : movedAt_.erase(it);
        }
        for (auto it = dialog_.begin(); it != dialog_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : dialog_.erase(it);
        }
        for (auto it = orig_.begin(); it != orig_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : orig_.erase(it);
        }
        for (auto it = held_.begin(); it != held_.end();)
        {
            bool open = false;
            for (const auto& w : all)
                open |= w.window == it->first;
            it = open ? std::next(it) : held_.erase(it);
        }
        for (const auto& w : dialogs)
            if (orig_.find(w.window) == orig_.end())
                orig_[w.window] = Rd<uint32_t>(w.window + 0x52);
        // Dialogs: one group, bottom-left on the frame's bottom-left (or back where the game had them).
        if (!dialogs.empty())
        {
            if (!enabled_ || user_.x < 0)
            {
                for (const auto& w : dialogs)
                    if (Rd<uint32_t>(w.window + 0x52) != orig_[w.window])
                    {
                        const uint32_t o = orig_[w.window];
                        CallSetPos(fn, w.window, static_cast<int16_t>(o & 0xFFFF), static_cast<int16_t>(o >> 16));
                    }
            }
            else
            {
                // Measure the group where the game put it (orig_), not where an earlier frame of ours left part of it.
                // A window joining a group we had already lifted lifted the whole group again: the Moogle menu climbed
                // to the top of the screen when Change Job opened (/fpui cmdmenu log 2026-11-05).
                std::vector<Win> game = dialogs;
                for (auto& g : game)
                {
                    const uint32_t o = orig_[g.window];
                    const int ddx    = static_cast<int16_t>(o & 0xFFFF) - Rd<int16_t>(g.window + 0x52);
                    const int ddy    = static_cast<int16_t>(o >> 16) - Rd<int16_t>(g.window + 0x54);
                    g.left = static_cast<int16_t>(g.left + ddx), g.right = static_cast<int16_t>(g.right + ddx);
                    g.top = static_cast<int16_t>(g.top + ddy), g.bottom = static_cast<int16_t>(g.bottom + ddy);
                }
                int left = 32767, bottom = -32768, right = -32768, top0 = 32767;
                for (const auto& w : game)
                    left = std::min<int>(left, w.left), bottom = std::max<int>(bottom, w.bottom), right = std::max<int>(right, w.right),
                    top0 = std::min<int>(top0, w.top);
                // Beside the command menu when it is open (the spell list and its MP cost box side by side), else at the frame's left.
                float anchor = user_.x * sx;
                if (!wins.empty())
                {
                    int cl0 = 32767, cr0 = -32768;
                    for (const auto& c : wins)
                        cl0 = std::min<int>(cl0, c.left), cr0 = std::max<int>(cr0, c.right);
                    anchor += static_cast<float>(cr0 - cl0) + 4.0f;
                }
                int dx = static_cast<int>(std::lround(std::clamp(anchor - left, -16000.0f, 16000.0f)));
                int dy = static_cast<int>(std::lround(std::clamp((user_.y + user_.h) * sy - bottom, -16000.0f, 16000.0f)));
                // No command menu open (a list opened from the main menu, like Items at the top left): the box stays where the
                // game puts it across, just lifted so its bottom sits above the dock and the compass block over it.
                if (wins.empty())
                {
                    float limit = chat.y;
                    if (ctx.compassTop > 0.0f)
                        limit = std::min(limit, ctx.compassTop);
                    dx = 0;
                    dy = static_cast<int>(std::lround((limit - 6.0f) * sy)) - bottom;
                    (void)right;
                }
                // Never push a window off screen: a group that can't fit above the frame's bottom stays where the game put it.
                const bool fits = top0 + dy >= 0;
                for (const auto& w : dialogs)
                {
                    // Target = the game's position plus the group's offset, so a window already there is left alone.
                    const uint32_t o = orig_[w.window];
                    const int tx = static_cast<int16_t>(o & 0xFFFF) + dx, ty = static_cast<int16_t>(o >> 16) + dy;
                    if (fits && (Rd<int16_t>(w.window + 0x52) != tx || Rd<int16_t>(w.window + 0x54) != ty))
                        CallSetPos(fn, w.window, tx, ty), movedAt_[w.window] = tick;
                    placed_[w.window] = Rd<uint32_t>(w.window + 0x52); // to tell our move from the game's next one
                }
            }
        }
        // Windows whose height the game forces every frame (the MP cost box of a spell list opened from the main menu):
        // only sideways, to the left end of the buff lane (open dock space), the height as the game keeps it.
        for (const auto& w : forced)
        {
            if (orig_.find(w.window) == orig_.end())
                orig_[w.window] = Rd<uint32_t>(w.window + 0x52);
            const Rect& lane = ctx.layout.buffLane;
            const int nx     = static_cast<int>(std::lround((lane.valid() ? lane.x + 8.0f : ctx.layout.screenW * 0.5f) * sx));
            if (!enabled_ || user_.x < 0)
                continue;
            // x only: the height stays the game's own (its current position's y), so nothing fights over it.
            if (w.left != nx)
                CallSetPos(fn, w.window, nx, Rd<int16_t>(w.window + 0x54)), movedAt_[w.window] = tick;
            placed_[w.window] = Rd<uint32_t>(w.window + 0x52);
        }
        // Dialogs the option was turned off for: put back.
        if (!dialogs_)
            for (const auto& w : all)
                if (!w.command && orig_.find(w.window) != orig_.end() && Rd<uint32_t>(w.window + 0x52) != orig_[w.window])
                {
                    const uint32_t o = orig_[w.window];
                    CallSetPos(fn, w.window, static_cast<int16_t>(o & 0xFFFF), static_cast<int16_t>(o >> 16));
                }
        // Description only. Its bottom sits on the command menu frame's bottom, and its
        // horizontal gap from the list is the gap it opened with. The list is not moved:
        // anchoring its top to the frame pulled the whole list down over the chat.
        pinReady_ = false;
        if (enabled_)
        {
            const Rect frame = user_.x >= 0 ? user_
                                             : Rect{16.0f, std::max(40.0f, ctx.layout.bandTop - 150.0f - 220.0f), 150.0f, 220.0f};
            pinFrameL_ = static_cast<int>(std::lround(std::clamp(frame.x * sx, -16000.0f, 16000.0f)));
            pinFrameB_ = static_cast<int>(std::lround(std::clamp((frame.y + frame.h) * sy, -16000.0f, 16000.0f)));
            pinUiH_    = uiH;
            pinMinX_   = 32767;
            for (const auto& w : all)
                if (ItemPanel(w.name))
                    if (const auto it = held_.find(w.window); it != held_.end())
                        pinMinX_ = std::min(pinMinX_, it->second.x);
            pinReady_ = pinMinX_ < 32767;
            PinItemInfo(all);
        }
        if (wins.empty())
        {
            releaseOff();
            return;
        }
        for (const auto& w : wins)
            if (orig_.find(w.window) == orig_.end())
                orig_[w.window] = Rd<uint32_t>(w.window + 0x52); // x | y << 16, as the game had it

        if (!enabled_ || user_.x < 0)
        {
            // Off: put every window we moved back where the game had it.
            for (const auto& w : wins)
                if (Rd<uint32_t>(w.window + 0x52) != orig_[w.window])
                {
                    const uint32_t o = orig_[w.window];
                    CallSetPos(fn, w.window, static_cast<int16_t>(o & 0xFFFF), static_cast<int16_t>(o >> 16));
                }
            releaseOff();
            return;
        }
        int minLeft = 32767;
        for (const auto& w : wins)
            minLeft = std::min<int>(minLeft, w.left);
        const int dx     = static_cast<int>(std::lround(std::clamp(user_.x * sx - minLeft, -16000.0f, 16000.0f)));
        const int bottom = static_cast<int>(std::lround(std::clamp((user_.y + user_.h) * sy, -16000.0f, 16000.0f)));
        for (const auto& w : wins)
        {
            const int nx = w.left + dx, ny = bottom - (w.bottom - w.top);
            const uint32_t want = static_cast<uint16_t>(nx) | (static_cast<uint32_t>(static_cast<uint16_t>(ny)) << 16);
            if (Rd<uint32_t>(w.window + 0x52) != want)
                CallSetPos(fn, w.window, nx, ny);
        }
        releaseOff();
    }

    void CommandMenuModule::Release(void)
    {
        // The update hook first: nothing may call back into a module that is going away.
        g_pinOwner  = nullptr;
        g_pinWindow = 0;
        RemoveWinHook();
        pinReady_ = false;
        scanned_  = false; // so /fpui faults reset puts the hook back
        // Restore any open command window we moved.
        if (setPos_ == 0)
            return;
        const auto fn = MoveFn(setPos_);
        for (const auto& [win, o] : orig_)
            if (Rd<uint32_t>(win + 0x52) != o)
                CallSetPos(fn, win, static_cast<int16_t>(o & 0xFFFF), static_cast<int16_t>(o >> 16));
        orig_.clear();
    }

    // While editing (settings open on this module, or /fpui cmdmenu edit) a dashed frame marks where the
    // command menu will open; drag it to move.
    void CommandMenuModule::Render(Context& ctx, host::Gui* gui)
    {
        if (user_.x < 0) // default: left edge, bottom above the compass / chat
            user_ = Rect{16.0f, std::max(40.0f, ctx.layout.bandTop - 150.0f - 220.0f), 150.0f, 220.0f};
        if (!editing_ && !ctx.settingsOpen)
            return;
        if (!editing_ && ctx.settingsModule != this)
            return;
        gui->SetNextWindowPos(ImVec2(user_.x, user_.y), ImGuiCond_Appearing);
        gui->SetNextWindowSize(ImVec2(user_.w, user_.h), ImGuiCond_Appearing);
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(Rgba{art::twilight_dark.r, art::twilight_dark.g, art::twilight_dark.b, 0.55f}));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(art::ember));
        if (gui->Begin("##fpui_cmdmenu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
        {
            const ImVec2 p = gui->GetWindowPos(), s = gui->GetWindowSize();
            const char* label = "COMMAND MENU";
            const ImVec2 ts = gui->CalcTextSize(label);
            gui->SetCursorScreenPos(ImVec2(p.x + (s.x - ts.x) * 0.5f, p.y + (s.y - ts.y) * 0.5f));
            gui->TextColored(ToVec4(art::gold_hi), "%s", label);
            if (ui::ReadBack(gui, user_))
                ctx.MarkDirty();
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
        gui->PopStyleColor(2);
    }

    void CommandMenuModule::Load(host::Config* cfg, const char* alias)
    {
        enabled_ = cfg->GetBool(alias, "cmdmenu", "enabled", enabled_);
        dialogs_ = cfg->GetBool(alias, "cmdmenu", "dialogs", dialogs_);
        ui::LoadRect(cfg, alias, "cmdmenu", "frame", user_);
    }
    void CommandMenuModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "cmdmenu", "enabled", enabled_);
        ui::SetB(cfg, alias, "cmdmenu", "dialogs", dialogs_);
        ui::SaveRect(cfg, alias, "cmdmenu", "frame", user_);
    }
    auto CommandMenuModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "on" || sub == "off")
            enabled_ = sub == "on";
        else if (sub == "edit")
        {
            editing_ = !editing_;
            ctx.Print(editing_ ? "Command menu: drag the COMMAND MENU frame, then /fpui cmdmenu edit again." : "Command menu: position saved.");
        }
        else if (sub == "reset")
            user_.x = -1;
        else if (sub == "dialogs")
            dialogs_ = args.size() > 1 ? ui::Lower(args[1]) != "off" : !dialogs_;
        else if (sub == "log")
        {
            const bool want = ui::OnOff(args.size() > 1 ? args[1] : std::string(), log_.On());
            if (want && !log_.On())
                lastLog_.clear();
            ctx.Print(tracelog::Switch(log_, want,
                tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_cmdmenu.log"), "Command menu log",
                "The game's open windows. /fpui cmdmenu log again to stop."));
            return true;
        }
        else if (sub == "status")
        {
            ctx.Print(std::string("Command menu: ") + (enabled_ ? "on" : "off") + "; set-position " + (setPos_ != 0 ? "found" : "NOT found") +
                      "; window list " + (manager_ != 0 ? "found" : "NOT found") + "; " + std::to_string(Windows().size()) + " command window(s) open.");
            return true;
        }
        else
        {
            ctx.Print("/fpui cmdmenu [on|off] | dialogs [on|off] | edit (drag the frame) | reset | status | log");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }
    void CommandMenuModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Move command menu", "Open the game's command menu (and Magic / Abilities lists) at the COMMAND MENU frame.", enabled_);
        ch |= g.Toggle("Move dialog menus", "Also move any other game menu that would open under the dock (yes / no boxes, the Moogle's job list, "
                                             "a spell's MP cost) to the same frame, beside the command menu when it is open. The item list and its "
                                             "description use this frame even when the command menu is closed.", dialogs_);
        if (g.Button("Position", "Drag the COMMAND MENU frame shown while this page is open. Its bottom-left is where the menu opens.", "Reset"))
        {
            user_.x = -1;
            ch      = true;
        }
        g.Info("Game hooks", setPos_ != 0 && manager_ != 0 ? "Found." : "Not found - the command menu stays where the game puts it.");
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
