/**
 * Farplane UI - chat module: a full replacement for the native chat log.
 *
 * Capture: an ordinary line is stored in HandleIncomingText and blocked, so the native log
 * never gets it. When the two FFXiMain publish hooks are installed, the lines passed on to the
 * client (calls, NPC prompts, filtered modes, or all of them while this window is hidden) are
 * stored by the hook after the client finishes them, so a call sound still plays. If either
 * pattern is missing, the hooks stay off and only HandleIncomingText stores.
 *
 * Hiding the native log: on the Ashita path, HandleIncomingText returns true only for a line
 * this window kept. A line with <call>, <scall>, or <ncall> is not blocked, so the client can
 * play that sound. A line we did not store stays in the game log. NPC dialogue modes 150/151
 * always pass. The return is false whenever this window is hidden. The log is also pinned
 * shut while this window is shown, so a line the client keeps is not drawn natively.
 *
 * Keys are blocked from the game only while this line wants the keyboard. Ctrl+S, Ctrl+T,
 * Ctrl+P and Ctrl+L open this field on /say, /tell, /party and /linkshell. Ctrl+R opens
 * the reply field and cycles the last 20 tell senders. Chat Filters come from the client's config records.
 * A mode whose hide bit is set is not stored, and stays in the game log. When those records
 * are not found, nothing is blocked and the native log stays up. A mode with a game palette
 * entry is drawn in that color, unless the player set a colour for its Font Colors line (Settings > Chat >
 * Colors, kept per dock theme). Inline 0x1E / 0x1F codes use the game's swatch table and palette index;
 * a 0x1F code follows the same overrides. The font stays the one set here.
 *
 * F, then Enter, opens the client's expanded log. We hide that window and follow its visibility,
 * so the same keys open and close ours. Escape closes it. Until that slot has been read, F then
 * Enter is caught here instead. Dialogue modes 150/151 are stored here and still passed to the
 * client. Identical NPC or system text inside 0.4 s is one burst; 150/151 keep a 5 s window.
 */
#include "common.hpp"
#include "../chatowner.hpp"
#include "../ember_rail.h"
#include "chatpublish.hpp"
#include "../autotrans.hpp"
#include "../chatinput.hpp"
#include "../checker.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include "../ember.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace farplaneui
{
    using chat::Cat;
    namespace
    {
        // [chat] key of one Font Colors override: colour_ember_tell, colour_modern_party...
        auto ColourKey(int theme, int line) -> std::string
        {
            return std::string("colour_") + ember::DockThemeName(static_cast<ember::DockTheme>(theme)) + "_" + chatcolours::kLines[line].key;
        }
        constexpr uint32_t Bit(Cat c) { return 1u << static_cast<uint32_t>(c); }
        constexpr uint32_t kAll = (1u << chat::kCatCount) - 1u;

        // The previous stock row. A saved copy of those four names is replaced on load.
        auto LegacyStockTabs(const std::vector<ChatModule::Tab>& tabs) -> bool
        {
            static constexpr const char* kNames[] = {"All", "Chat", "Battle", "System"};
            if (tabs.size() != 4)
                return false;
            for (size_t i = 0; i < 4; ++i)
            {
                if (_stricmp(tabs[i].name.c_str(), kNames[i]) != 0)
                    return false;
            }
            return true;
        }

        // The expanded log replaces the game's fulllog. That window is not a dialog, so its name
        // must not eat the F-then-Enter chord or close our log the frame the client opens it.
        auto BlocksFullLog(const std::string& menu) -> bool
        {
            if (menu.empty())
                return false;
            return menu.find("fulllog") == std::string::npos;
        }

        // ImGui's clipboard is CF_TEXT on a Western code page, so a Japanese or Chinese paste
        // arrives as '?'. These read and write CF_UNICODETEXT as UTF-8. gPasteSuppress makes the
        // getter return empty for the Ctrl+V that this line handles itself, so the character is
        // inserted once.
        bool gPasteSuppress = false;
        std::string gClipboardUtf8;

        auto ReadClipboardUtf8(void) -> std::string
        {
            std::string out;
            if (!::OpenClipboard(nullptr))
                return out;
            HANDLE data = ::GetClipboardData(CF_UNICODETEXT);
            if (data != nullptr)
            {
                const auto* wide = static_cast<const wchar_t*>(::GlobalLock(data));
                if (wide != nullptr)
                {
                    const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
                    if (bytes > 1)
                    {
                        out.resize(static_cast<size_t>(bytes));
                        ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), bytes, nullptr, nullptr);
                        if (!out.empty() && out.back() == '\0')
                            out.pop_back();
                    }
                    ::GlobalUnlock(data);
                }
            }
            ::CloseClipboard();
            if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF && static_cast<unsigned char>(out[1]) == 0xBB && static_cast<unsigned char>(out[2]) == 0xBF)
                out.erase(0, 3);
            std::string flat;
            flat.reserve(out.size());
            bool broke = false;
            for (size_t i = 0; i < out.size(); ++i)
            {
                const char ch = out[i];
                if (ch == '\r' || ch == '\n')
                {
                    broke = true;
                    continue;
                }
                if (broke)
                {
                    if (!flat.empty() && flat.back() != ' ')
                        flat.push_back(' ');
                    broke = false;
                }
                if (ch == '\t')
                {
                    if (flat.empty() || flat.back() != ' ')
                        flat.push_back(' ');
                    continue;
                }
                flat.push_back(ch);
            }
            while (!flat.empty() && flat.back() == ' ')
                flat.pop_back();
            return flat;
        }

        void WriteClipboardUtf8(const char* text)
        {
            if (text == nullptr)
                text = "";
            int chars = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
            if (chars <= 0)
                chars = ::MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
            if (chars <= 0)
                return;
            HGLOBAL mem = ::GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(chars) * sizeof(wchar_t));
            if (mem == nullptr)
                return;
            auto* wide = static_cast<wchar_t*>(::GlobalLock(mem));
            if (wide == nullptr)
            {
                ::GlobalFree(mem);
                return;
            }
            ::MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, chars);
            ::GlobalUnlock(mem);
            if (!::OpenClipboard(nullptr))
            {
                ::GlobalFree(mem);
                return;
            }
            ::EmptyClipboard();
            if (::SetClipboardData(CF_UNICODETEXT, mem) == nullptr)
                ::GlobalFree(mem);
            ::CloseClipboard();
        }

        auto FpuiGetClipboard(ImGuiContext*) -> const char*
        {
            if (gPasteSuppress)
                return "";
            gClipboardUtf8 = ReadClipboardUtf8();
            return gClipboardUtf8.c_str();
        }
        void FpuiSetClipboard(ImGuiContext*, const char* text) { WriteClipboardUtf8(text); }
        auto FpuiGetClipboardUser(void*) -> const char* { return FpuiGetClipboard(nullptr); }
        void FpuiSetClipboardUser(void*, const char* text) { FpuiSetClipboard(nullptr, text); }

        void InstallChatClipboard(host::Gui* gui)
        {
            if (gui == nullptr)
                return;
            ImGuiPlatformIO& platform = gui->GetPlatformIO();
            platform.Platform_GetClipboardTextFn = &FpuiGetClipboard;
            platform.Platform_SetClipboardTextFn = &FpuiSetClipboard;
            ImGuiIO& io = gui->GetIO();
            io.GetClipboardTextFn = &FpuiGetClipboardUser;
            io.SetClipboardTextFn = &FpuiSetClipboardUser;
        }

        // Bytes that fit in `room` without cutting a UTF-8 character in half.
        auto ClipUtf8(const std::string& text, int room) -> int
        {
            if (room <= 0)
                return 0;
            if (static_cast<int>(text.size()) <= room)
                return static_cast<int>(text.size());
            int n = room;
            while (n > 0 && (static_cast<unsigned char>(text[static_cast<size_t>(n)]) & 0xC0) == 0x80)
                --n;
            return n;
        }

        void ApplyPaste(ImGuiInputTextCallbackData* d, const std::string& paste)
        {
            if (d == nullptr || d->Buf == nullptr || paste.empty() || d->BufSize <= 1)
                return;
            int a = d->SelectionStart;
            int b = d->SelectionEnd;
            if (a > b)
                std::swap(a, b);
            if (a < 0)
                a = 0;
            if (b < a)
                b = a;
            if (a > d->BufTextLen)
                a = d->BufTextLen;
            if (b > d->BufTextLen)
                b = d->BufTextLen;
            if (b > a)
            {
                std::memmove(d->Buf + a, d->Buf + b, static_cast<size_t>(d->BufTextLen - b) + 1);
                d->BufTextLen -= b - a;
                d->CursorPos = a;
                d->SelectionStart = d->SelectionEnd = a;
                d->BufDirty = true;
            }
            int at = d->CursorPos;
            if (at < 0)
                at = 0;
            if (at > d->BufTextLen)
                at = d->BufTextLen;
            const int n = ClipUtf8(paste, d->BufSize - 1 - d->BufTextLen);
            if (n <= 0)
                return;
            std::memmove(d->Buf + at + n, d->Buf + at, static_cast<size_t>(d->BufTextLen - at) + 1);
            std::memcpy(d->Buf + at, paste.data(), static_cast<size_t>(n));
            d->BufTextLen += n;
            d->CursorPos = at + n;
            d->SelectionStart = d->SelectionEnd = d->CursorPos;
            d->BufDirty = true;
        }

        auto TextNeedsCjk(const std::string& text) -> bool
        {
            for (char ch : text)
                if (static_cast<unsigned char>(ch) >= 0x80)
                    return true;
            return false;
        }
    } // namespace

    void ChatModule::DefaultTabs(void)
    {
        // Yell, emotes, battle, NPC, and system lines stay on All.
        // Linkshell covers both linkshell channels.
        tabs_ = {
            {"All", kAll},
            {"Say", Bit(Cat::Say)},
            {"Tell", Bit(Cat::Tell)},
            {"Party", Bit(Cat::Party)},
            {"Linkshell", Bit(Cat::Linkshell1) | Bit(Cat::Linkshell2)},
            {"Shout", Bit(Cat::Shout)},
        };
    }

    auto ChatModule::TabsToString(void) const -> std::string
    {
        // "Name:cat,cat;Name2:cat"  ("*" = all categories)
        std::string s;
        for (const auto& t : tabs_)
        {
            if (!s.empty())
                s += ';';
            s += t.name + ':';
            if (t.mask == kAll)
            {
                s += '*';
                continue;
            }
            bool first = true;
            for (int i = 0; i < chat::kCatCount; ++i)
            {
                if ((t.mask & (1u << i)) == 0)
                    continue;
                if (!first)
                    s += ',';
                s += chat::kCatNames[i];
                first = false;
            }
        }
        return s;
    }

    void ChatModule::TabsFromString(const std::string& s)
    {
        std::vector<Tab> out;
        size_t start = 0;
        while (start <= s.size())
        {
            size_t end = s.find(';', start);
            if (end == std::string::npos)
                end = s.size();
            const std::string item = s.substr(start, end - start);
            const size_t colon     = item.find(':');
            if (colon != std::string::npos && colon > 0)
            {
                Tab t{item.substr(0, colon), 0};
                std::string cats = item.substr(colon + 1);
                if (cats == "*")
                    t.mask = kAll;
                size_t a = 0;
                while (t.mask != kAll && a < cats.size())
                {
                    size_t b = cats.find(',', a);
                    if (b == std::string::npos)
                        b = cats.size();
                    Cat c{};
                    if (chat::CatFromName(cats.substr(a, b - a), c))
                        t.mask |= Bit(c);
                    a = b + 1;
                }
                out.push_back(t);
            }
            start = end + 1;
        }
        if (out.empty() || LegacyStockTabs(out))
            DefaultTabs();
        else
            tabs_ = std::move(out);
        activeTab_ = std::clamp(activeTab_, 0, static_cast<int>(tabs_.size()) - 1);
    }

    namespace { ChatModule* g_chat = nullptr; }

    void ChatModule::Initialize(Context& ctx)
    {
        if (tabs_.empty())
            DefaultTabs();
        core_  = ctx.core;
        g_chat = this;
        auto* im = core_ != nullptr ? core_->GetInputManager() : nullptr;
        auto* kb = im != nullptr ? im->GetKeyboard() : nullptr;
        if (kb != nullptr)
        {
            // The game also reads the keyboard through DirectInput; these remove Enter from what it sees
            // while the input line owns it (see EnterBlocked).
            const getdevicedatacallback_f dcb    = &ChatModule::DeviceDataCallback;
            const getdevicestatecallback_f scb   = &ChatModule::DeviceStateCallback;
            const keyboardcallback_f kcb         = &ChatModule::KeyboardCallback;
            kb->AddCallback("farplaneui_chatinput", dcb, scb, kcb);
        }
        // The game chat hooks wait for ArmGameChat (the host calls it once the character is logged in).
    }

    void ChatModule::ArmGameChat(Context& ctx)
    {
        if (core_ != nullptr)
        {
            const std::string dir = std::string(core_->GetInstallPath()) + "\\logs";
            ::CreateDirectoryA(dir.c_str(), nullptr);
            std::string note;
            InstallChatPublish((dir + "\\farplaneui_chat.log").c_str(), note);
        }
        NoteGameChat(ctx);
        gameChatTries_ = 1;
        gameChatTryAt_ = ::GetTickCount64() + 5000;
    }

    void ChatModule::NoteGameChat(Context& ctx)
    {
        if (ctx.core == nullptr)
            return;
        std::string report;
        gameChat_.Scan(report);
        const std::string dir = std::string(ctx.core->GetInstallPath()) + "\\logs";
        ::CreateDirectoryA(dir.c_str(), nullptr);
        const std::string path = dir + "\\farplaneui_chat.log";
        FILE* f = nullptr;
        // Retries after login repeat the same report: append it only when something changed.
        if (report != gameChatLastReport_ && ::fopen_s(&f, path.c_str(), "a") == 0 && f != nullptr)
        {
            std::fputs(report.c_str(), f);
            std::fputc('\n', f);
            std::fclose(f);
            gameChatLastReport_ = report;
        }
        if (!gameChatTold_)
        {
            const char* line = "FarplaneUI: game chat hooks were not found, so chat still uses the Ashita line. Details: logs\\farplaneui_chat.log";
            if (ChatPublishReady())
                line = "FarplaneUI: game chat hooks are in. A party <call14> should play the game sound. Details: logs\\farplaneui_chat.log";
            else if (!gameChat_.Filters())
                line = "FarplaneUI: game chat hooks and filters were not found, so the native log stays up. Details: logs\\farplaneui_chat.log";
            ctx.Print(line);
            gameChatTold_             = true;
            gameChatFiltersAnnounced_ = gameChat_.Filters();
            return;
        }
        if (gameChat_.Filters() && !gameChatFiltersAnnounced_)
        {
            gameChatFiltersAnnounced_ = true;
            ctx.Print("FarplaneUI: game chat filters found. The native log hides again for lines this window keeps. Details: logs\\farplaneui_chat.log");
        }
    }
    void ChatModule::Release(void)
    {
        mod::chatLine.usable = false; // the game's input bar comes back with this window gone
        SetInputAvailable(false);
        RemoveChatPublish();
        auto* im = core_ != nullptr ? core_->GetInputManager() : nullptr;
        auto* kb = im != nullptr ? im->GetKeyboard() : nullptr;
        if (kb != nullptr)
            kb->RemoveCallback("farplaneui_chatinput");
        g_chat = nullptr;
    }
    void ChatModule::ClearQueuedPaste(void)
    {
        pasteQueued_ = false;
        pendingPaste_.clear();
        gPasteSuppress = false;
    }

    void ChatModule::DiscardInput(void)
    {
        ClearModes();
        ClearQueuedPaste();
        tellHistory_.ResetCycle();
        inputOpen_ = inputFocus_ = wantsKeys_ = false;
        PublishChat();
        // Keep the release guards: a command that hides chat (or a cutscene starting) can land here while
        // the Enter that submitted it, or the Escape that closed the line, is still held. The key-up may
        // never reach KeyboardCallback now, so the close key is dropped and its time-bounded held guards
        // (chatowner::CloseKey) cover the release instead.
        closeKey_.Dropped();
        inputBuf_[0] = 0;
    }

    void ChatModule::SetInputAvailable(bool available)
    {
        inputAvailable_ = available;
        if (!available)
            DiscardInput();
    }

    void ChatModule::OpenInput(const std::string& text)
    {
        ClearModes();
        tellHistory_.ResetCycle();
        inputOpen_ = inputFocus_ = wantsKeys_ = inputCursorEnd_ = true;
        PublishChat();
        inputUnfocusedFrames_ = 0;
        historyPos_ = -1;
        compList_.clear();
        ::strncpy_s(inputBuf_, text.c_str(), _TRUNCATE);
        inputLength_ = GameLength(inputBuf_); // the counter is right from the first frame
    }

    void ChatModule::ObserveTell(int32_t mode, const char* message)
    {
        if ((static_cast<uint32_t>(mode) & 0xFFu) != 12 || !message || !core_)
            return;
        for (const auto& segments : chat::Decode(core_->GetChatManager(), message))
        {
            const auto sender = chatinput::TellSender(chat::PlainText(segments));
            if (!sender.empty())
            {
                tellHistory_.Observe(sender);
                break;
            }
        }
    }

    // Space, slash, and Ctrl+S/T/P/L/R enter our field. Enter still confirms game menus.
    void ChatModule::ParseOpenKeys(void)
    {
        const std::string k = ui::Lower(openKeys_);
        keyEnter_ = false; // Enter never opens the input line: trades and menus confirm with it
        keySpace_ = k.find("space") != std::string::npos;
        keySlash_ = k.find("slash") != std::string::npos;
    }

    // Used only until the client's fulllog slot has been read. After that, F, Enter, and Escape
    // go to the game, and our window follows the visibility byte.
    auto ChatModule::FullLogChord(WPARAM w, LPARAM l, bool blocked) -> bool
    {
        if (mod::gameLog.known)
            return false;
        auto* cm  = core_ != nullptr ? core_->GetChatManager() : nullptr;
        auto* gui = core_ != nullptr ? host::GuiOf(core_) : nullptr;
        chatexpand::ChordFacts f;
        f.blocked     = blocked;
        f.modifier    = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 || (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
                     (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        f.gameBarOpen = cm != nullptr && cm->IsInputOpen() != 0;
        f.textField   = gui != nullptr && gui->GetIO().WantTextInput;
        f.menuOpen    = BlocksFullLog(mod::TopMenuName());
        f.expanded    = logExpanded_;
        const ULONGLONG now = ::GetTickCount64();
        const auto key = chatinput::KeyOf(static_cast<unsigned>(w), static_cast<uint32_t>(l), false, false, false);
        const auto r   = chatexpand::OnFallbackChord(key.vk, key.up, key.repeat, now, logArmUntil_, f);
        logArmUntil_   = r.armUntil;
        switch (r.step)
        {
        case chatexpand::LogStep::Toggle:
            logExpanded_ = !logExpanded_;
            if (logExpanded_)
                JumpLog();
            closeKey_.Closed(chatowner::kVkEnter, now);
            return true;
        case chatexpand::LogStep::Close:
            logExpanded_ = false;
            closeKey_.Closed(chatowner::kVkEscape, now);
            return true;
        case chatexpand::LogStep::Swallow:
            return true;
        default:
            return false;
        }
    }

    // Keyboard hook (Ashita passes vkey + keystroke flags; TRUE blocks the key from the game).
    auto __stdcall ChatModule::KeyboardCallback(WPARAM w, LPARAM l, bool blocked) -> BOOL
    {
        ChatModule* c = g_chat;
        if (c == nullptr || c->core_ == nullptr || !c->show_)
            return FALSE;
        const bool keyUpEarly = (static_cast<uint32_t>(l) & 0x80000000u) != 0;
        if (c->trace_.On() && !keyUpEarly && (static_cast<uint32_t>(l) & 0x40000000u) == 0 && chatexpand::TracedKey(static_cast<uint32_t>(w)))
            TraceLine("WM down vk=0x%02X scan=0x%02X ext=%d blocked=%d blocksLogKey=%d menu=\"%s\"", static_cast<unsigned>(w),
                (static_cast<unsigned>(l) >> 16) & 0xFF, (static_cast<unsigned>(l) >> 24) & 1, blocked ? 1 : 0, c->BlocksLogKey() ? 1 : 0,
                mod::TopMenuName().c_str());
        if (!keyUpEarly && (static_cast<uint32_t>(l) & 0x40000000u) == 0)
        {
            c->lastKey_        = static_cast<uint32_t>(w);
            c->lastKeyAt_      = ::GetTickCount64();
            c->lastKeyCtrl_    = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            c->lastKeyAlt_     = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            c->lastKeyBlocked_ = blocked;
        }
        // Ctrl+C checks the current target. The reply is the checker line, written when the
        // check packet arrives. A text field keeps the key (copy).
        if (!c->inputOpen_ && w == 'C' && !keyUpEarly && (static_cast<uint32_t>(l) & 0x40000000u) == 0 &&
            (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 && (::GetAsyncKeyState(VK_MENU) & 0x8000) == 0 &&
            (::GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0)
        {
            auto* cm = c->core_->GetChatManager();
            auto* gui = host::GuiOf(c->core_);
            if (!blocked && (cm == nullptr || cm->IsInputOpen() == 0) && (gui == nullptr || !gui->GetIO().WantTextInput))
            {
                if (cm != nullptr)
                    cm->QueueCommand(-1, "/check");
                return TRUE;
            }
        }
        // F stays ours (BlocksLogKey): the game's log never wakes. F then Enter toggles this window's expanded log,
        // Escape closes it. logForced_ holds it open, since the game's fulllog no longer opens to drive it.
        // Reading the expanded log: the arrow keys (not the keypad's), Page Up / Down, Home and End scroll it.
        if (const auto scroll = chatexpand::ScrollKeyOf(static_cast<uint32_t>(w), static_cast<uint32_t>(l));
            scroll != chatexpand::ScrollKey::None && c->OwnsScrollKeys())
        {
            if ((static_cast<uint32_t>(l) & 0x80000000u) == 0 && c->expandedScroll_.Add(scroll))
                c->jumpExpanded_ = true;
            return TRUE;
        }
        // F (numpad + too) then Enter toggles this window's expanded log, F, F the game's status icons, Escape closes it.
        {
            const ULONGLONG now = ::GetTickCount64();
            const auto key = chatinput::KeyOf(static_cast<unsigned>(w), static_cast<uint32_t>(l), false, false, false);
            chatexpand::LogFacts f;
            f.ownsLogKey  = c->BlocksLogKey();
            f.blockF      = c->blockF_;
            f.menuOpen    = !mod::TopMenuName().empty();
            f.forced      = c->logForced_;
            f.inputOpen   = c->inputOpen_;
            f.tapping     = c->statusTaps_.Active();
            // Read only for a log key we own: the only press that can start the F, F taps.
            f.statusIcons = f.ownsLogKey && (key.vk == chatexpand::kVkF || key.vk == chatexpand::kVkNumpadAdd) && c->HasStatusIcons();
            const auto r    = chatexpand::OnLogKey(key.vk, key.up, key.repeat, now, c->logArmUntil_, f);
            c->logArmUntil_ = r.armUntil;
            switch (r.step)
            {
            case chatexpand::LogStep::Pass:
                break;
            case chatexpand::LogStep::StartTaps:
                c->statusTaps_.Start(now, static_cast<uint32_t>(w));
                return TRUE;
            case chatexpand::LogStep::Toggle:
                c->logForced_   = !(c->logExpanded_ || c->logForced_);
                c->logExpanded_ = c->logForced_;
                if (c->logExpanded_)
                    c->JumpLog();
                c->closeKey_.Closed(chatowner::kVkEnter, now);
                return TRUE;
            case chatexpand::LogStep::Close:
                c->logForced_   = false;
                c->logExpanded_ = false;
                c->closeKey_.Closed(chatowner::kVkEscape, now);
                return TRUE;
            case chatexpand::LogStep::Swallow:
            case chatexpand::LogStep::Arm:
                return TRUE;
            }
        }
        // A disabled input line still gets the full-log chord. An open line, or the key that just
        // closed one, keeps the path below.
        if ((!c->inputAvailable_ || !c->inputEnabled_) && !c->inputOpen_ && c->closeKey_.Key() == 0)
        {
            if (c->FullLogChord(w, l, blocked))
                return TRUE;
            return FALSE;
        }
        if (!c->inputAvailable_ || !c->inputEnabled_)
            return FALSE;
        const bool keyUp = (static_cast<uint32_t>(l) & 0x80000000u) != 0;
        if (w == VK_RETURN && (keyUp || (static_cast<uint32_t>(l) & 0x40000000u) == 0)) // not the auto-repeat
            TraceLine("WM key %s  open=%d swallow=%d -> %s", keyUp ? "up" : "down", c->inputOpen_ ? 1 : 0, c->closeKey_.Key() == chatowner::kVkEnter ? 1 : 0,
                (c->closeKey_.Key() == chatowner::kVkEnter || c->wantsKeys_ || c->inputFocus_) ? "BLOCKED" : "passed");
        // The key that closed the input line (Enter submits, Escape cancels) stays ours until it is released:
        // its auto-repeat and key-up would otherwise reach the game as confirm / target.
        if (c->closeKey_.Message(static_cast<uint32_t>(w), keyUp, ::GetTickCount64()))
            return TRUE;
        const auto key = chatinput::KeyOf(static_cast<unsigned>(w), static_cast<uint32_t>(l), (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0,
            (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0, (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        if (c->inputOpen_)
        {
            const auto on = chatinput::OnOpen(key, c->wantsKeys_ || c->inputFocus_);
            if (on.mode != chatinput::Open::None)
                c->QueueMode(on.mode);
            if (on.paste)
            {
                // Read Unicode here and insert once from the text callback. The getter returns empty for this same
                // press, which is what stops a second copy if ImGui pastes too.
                std::string text = ReadClipboardUtf8();
                if (!text.empty())
                {
                    c->pendingPaste_ = std::move(text);
                    c->pasteQueued_  = true;
                    gPasteSuppress   = true;
                }
            }
            // Escape is handled here too, so the line can always be closed even if ImGui misses it.
            if (on.cancel)
            {
                c->inputOpen_   = false;
                c->wantsKeys_   = false;
                c->inputBuf_[0] = 0;
                c->closeKey_.Closed(chatowner::kVkEscape, ::GetTickCount64()); // DirectInput still sees it held
            }
            if (on.send)
                c->closeKey_.Closed(chatowner::kVkEnter, ::GetTickCount64()); // ImGui sends the line this frame
            return on.block ? TRUE : FALSE;
        }
        // The input line is closed. F then Enter is the game log.
        if (c->FullLogChord(w, l, blocked))
            return TRUE;
        chatinput::Gate gate;
        gate.addonOwns = blocked;
        if (auto* cm = c->core_->GetChatManager(); cm != nullptr && cm->IsInputOpen() != 0)
            gate.gameBarOpen = true;
        if (auto* gui = host::GuiOf(c->core_); gui != nullptr && gui->GetIO().WantTextInput)
            gate.textField = true;
        gate.gameMenu = !mod::TopMenuName().empty();
        gate.space = c->keySpace_;
        gate.slash = c->keySlash_;
        const auto opened = chatinput::OnClosed(key, gate);
        if (!key.up && !key.repeat && chatinput::IsMode(chatinput::Opening(key, false, false)))
            TraceLine("chord Ctrl+%c -> %s (addon=%d gameBar=%d textField=%d menu=\"%s\")", static_cast<char>(key.vk),
                opened.open != chatinput::Open::None ? "opened" : "left alone", gate.addonOwns ? 1 : 0, gate.gameBarOpen ? 1 : 0,
                gate.textField ? 1 : 0, mod::TopMenuName().c_str());
        if (opened.open != chatinput::Open::None)
        {
            c->OpenInput(std::string(chatinput::OpenText(opened.open)));
            if (opened.open == chatinput::Open::Reply)
                c->QueueMode(chatinput::Open::Reply);
        }
        return opened.block ? TRUE : FALSE;
    }

    void ChatModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (data == nullptr)
            return;
        if (id == 0x000A)
        {
            scanLevels_.clear();
            return;
        }
        if (id == 0x00F4 && size >= 7)
        {
            uint16_t index = 0;
            int8_t level   = 0;
            std::memcpy(&index, data + 0x04, sizeof(index));
            std::memcpy(&level, data + 0x06, sizeof(level));
            scanLevels_[index] = level;
            return;
        }
        // Message basic. Only a check (a known difficulty, or "impossible to gauge") is replaced.
        // The game's own check line is kept when this window is hidden, or when the target has no name.
        if (id != 0x0029 || size < 0x1A || !show_)
            return;
        int32_t level    = 0;
        uint32_t type    = 0;
        uint16_t index   = 0;
        uint16_t defense = 0;
        std::memcpy(&level, data + 0x0C, sizeof(level));
        std::memcpy(&type, data + 0x10, sizeof(type));
        std::memcpy(&index, data + 0x16, sizeof(index));
        std::memcpy(&defense, data + 0x18, sizeof(defense));
        const auto scanned = scanLevels_.find(index);
        level = checker::ResolvedLevel(level, scanned != scanLevels_.end(), scanned == scanLevels_.end() ? 0 : scanned->second);
        auto* mm  = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
        if (ent == nullptr || index >= 2304 || ent->GetRawEntity(index) == nullptr)
            return;
        const char* nm = ent->GetName(index);
        if (nm == nullptr || nm[0] == '\0')
            return;
        const std::string line = checker::Format(level, type, defense, nm);
        if (line.empty())
            return;
        Remember(121, line.c_str()); // system text, so it shows on All
        ctx.takePacket = true;
    }

    // Enter belongs to the input line while it's open, until the key that closed it is released, and for a
    // short moment after (DirectInput may still report it held).
    auto ChatModule::OwnsKeyboard(void) const -> bool
    {
        return chatowner::Decide({LineUsable(), wantsKeys_, inputFocus_, false, false, false, false, false}).ownsKeyboard;
    }

    void ChatModule::PublishChat(void) const
    {
        chatowner::SetOpen(OwnsKeyboard());
    }

    auto ChatModule::Keyboard(void) const -> chatowner::Answer
    {
        chatowner::Facts f;
        f.lineUsable = LineUsable();
        f.wantsKeys  = wantsKeys_;
        f.focus      = inputFocus_;
        closeKey_.Fill(f, ::GetTickCount64(), (::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0, (::GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);
        return chatowner::Decide(f);
    }

    // Our expanded log is up (opened with F / numpad + then Enter) and nothing else wants the keys.
    auto ChatModule::OwnsScrollKeys(void) const -> bool
    {
        if (!blockF_ || !show_ || !logForced_ || inputOpen_ || core_ == nullptr)
            return false;
        if (auto* cm = core_->GetChatManager(); cm != nullptr && cm->IsInputOpen() != 0)
            return false;
        if (auto* gui = host::GuiOf(core_); gui != nullptr && gui->GetIO().WantTextInput)
            return false;
        return mod::TopMenuName().empty();
    }

    auto ChatModule::BlocksLogKey(void) const -> bool
    {
        if (!blockF_ || !show_ || inputOpen_ || core_ == nullptr)
            return false;
        if (statusTaps_.PassesF(::GetTickCount64()))
            return false; // F, F: our taps go to the game
        if ((::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 || (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0 || (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0)
            return false; // Ctrl / Alt / Shift + F stay the game's (macros, binds)
        if (auto* cm = core_->GetChatManager(); cm != nullptr && cm->IsInputOpen() != 0)
            return false; // typing into the game's own bar
        if (auto* gui = host::GuiOf(core_); gui != nullptr && gui->GetIO().WantTextInput)
            return false; // another ImGui text field has the keyboard
        return mod::TopMenuName().empty(); // a game menu is up: F is the game's
    }
    auto ChatModule::EnterBlocked(void) -> bool
    {
        const ChatModule* c = g_chat;
        if (c == nullptr)
            return false;
        c->PublishChat();
        return c->Keyboard().blockEnter;
    }

    auto ChatModule::HideTellReplyFromGame(void) const -> chatowner::TellHide
    {
        // The input line already clears the whole keyboard. A game input bar that is already open, or another
        // text field, keeps the chord. Ctrl+Shift / Ctrl+Alt stay with the client (Opening ignores them).
        if (!show_ || !inputAvailable_ || !inputEnabled_ || OwnsKeyboard())
            return {};
        auto* cm = core_ != nullptr ? core_->GetChatManager() : nullptr;
        if (cm != nullptr && cm->IsInputOpen() != 0)
            return {};
        if (auto* gui = core_ != nullptr ? host::GuiOf(core_) : nullptr)
            if (gui->GetIO().WantTextInput)
                return {};
        return chatowner::HideTellReply({
            (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0,
            (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0,
            (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0,
            (::GetAsyncKeyState('R') & 0x8000) != 0,
        });
    }
    // The Escape that closed the input line stays ours while it is held (DirectInput would otherwise see it
    // and clear the target / close a menu). Bounded in time and by the key's physical state.
    auto ChatModule::EscapeBlocked(void) -> bool
    {
        const ChatModule* c = g_chat;
        if (c == nullptr)
            return false;
        // The close key waits for a key-up that can be lost (alt-tab while holding it), so it only counts
        // while the key is physically down.
        return c->Keyboard().blockEscape;
    }
    // One line in the chat trace (/fpui chat trace), from anywhere in the module, the input hooks included.
    void ChatModule::TraceLine(const char* fmt, ...)
    {
        ChatModule* c = g_chat;
        if (c == nullptr || !c->trace_.On())
            return;
        va_list ap;
        va_start(ap, fmt);
        c->trace_.LineV(::GetTickCount64(), fmt, ap);
        va_end(ap);
    }
    auto __stdcall ChatModule::DeviceStateCallback(LPDIRECTINPUTDEVICE8A, DWORD size, LPVOID data) -> HRESULT
    {
        // 256-byte keyboard state: clear Enter (0x1C) and keypad Enter (0x9C).
        if (data != nullptr && size >= 256)
        {
            auto* keys = static_cast<uint8_t*>(data);
            const bool held = (keys[0x1C] & 0x80) != 0 || (keys[0x9C] & 0x80) != 0;
            const bool block = EnterBlocked();
            // Window-message suppression alone does not cover the game's DirectInput reader.
            if (g_chat != nullptr && g_chat->OwnsKeyboard())
            {
                std::memset(data, 0, 256);
                return DI_OK;
            }
            // Ctrl+R is the client's tell reply. Hide that chord or the game input bar opens under the input line
            // and stays open: Enter then hits an empty tell line and the client sits in text input.
            if (g_chat != nullptr)
            {
                const auto hide = g_chat->HideTellReplyFromGame();
                if (hide.r)
                    keys[0x13] = 0; // DIK_R
                if (hide.ctrl)
                {
                    keys[0x1D] = 0; // DIK_LCONTROL
                    keys[0x9D] = 0; // DIK_RCONTROL
                }
            }
            // Polled every frame: trace a change of state, not each poll.
            static bool tracedHeld = false, tracedBlock = false, tracedF = false, tracedAdd = false;
            if (held != tracedHeld || (held && block != tracedBlock))
                TraceLine("DI state Enter %s", held ? (block ? "held -> CLEARED" : "held -> passed") : "up");
            tracedHeld  = held;
            tracedBlock = block;
            const bool fDown   = (keys[chatexpand::kDikF] & 0x80) != 0;
            const bool addDown = (keys[chatexpand::kDikNumpadAdd] & 0x80) != 0;
            if (fDown != tracedF || addDown != tracedAdd)
                TraceLine("DI state F=%d numpad+=%d blocksLogKey=%d", fDown ? 1 : 0, addDown ? 1 : 0,
                    g_chat != nullptr && g_chat->BlocksLogKey() ? 1 : 0);
            tracedF   = fDown;
            tracedAdd = addDown;
            if (block)
            {
                keys[0x1C] = 0;
                keys[0x9C] = 0;
            }
            if (EscapeBlocked())
                keys[0x01] = 0; // DIK_ESCAPE
            if (g_chat != nullptr && g_chat->BlocksLogKey())
            {
                keys[chatexpand::kDikF]         = 0; // the game's log navigation
                keys[chatexpand::kDikNumpadAdd] = 0; // the same
            }
            if (g_chat != nullptr && g_chat->OwnsScrollKeys())
                for (const uint8_t k : chatexpand::kScrollDik)
                    keys[k] = 0;
        }
        return DI_OK;
    }
    auto __stdcall ChatModule::DeviceDataCallback(LPDIRECTINPUTDEVICE8A, DWORD objectSize, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD, DWORD) -> HRESULT
    {
        // Buffered key events: turn Enter presses into releases so the game never acts on them.
        if (data != nullptr && count != nullptr && objectSize >= sizeof(DIDEVICEOBJECTDATA))
        {
            const bool block     = EnterBlocked();
            const bool escBlock  = EscapeBlocked();
            const bool ownsKeyboard = g_chat != nullptr && g_chat->OwnsKeyboard();
            const auto hide = g_chat != nullptr ? g_chat->HideTellReplyFromGame() : chatowner::TellHide{};
            const bool fBlock = g_chat != nullptr && g_chat->BlocksLogKey();
            const bool scrollOurs = g_chat != nullptr && g_chat->OwnsScrollKeys();
            for (DWORD i = 0; i < *count; ++i)
            {
                auto* e = reinterpret_cast<DIDEVICEOBJECTDATA*>(reinterpret_cast<uint8_t*>(data) + i * objectSize);
                if (ownsKeyboard)
                {
                    e->dwData = 0;
                    continue;
                }
                if (hide.r && e->dwOfs == 0x13) // DIK_R, the client's tell reply
                {
                    e->dwData = 0;
                    continue;
                }
                if (hide.ctrl && (e->dwOfs == 0x1D || e->dwOfs == 0x9D))
                {
                    e->dwData = 0;
                    continue;
                }
                const bool logKey = e->dwOfs == chatexpand::kDikF || e->dwOfs == chatexpand::kDikNumpadAdd;
                if (logKey)
                    TraceLine("DI event %s %s -> %s", e->dwOfs == chatexpand::kDikF ? "F" : "numpad+", (e->dwData & 0x80) != 0 ? "press" : "release",
                        fBlock ? "CLEARED" : "passed");
                if (fBlock && logKey) // the game's log navigation
                {
                    e->dwData = 0;
                    continue;
                }
                if (scrollOurs && std::find(std::begin(chatexpand::kScrollDik), std::end(chatexpand::kScrollDik), e->dwOfs) != std::end(chatexpand::kScrollDik))
                {
                    e->dwData = 0; // reading the expanded log
                    continue;
                }
                if (e->dwOfs == 0x01 && escBlock) // DIK_ESCAPE: the press that cancelled the input line
                {
                    e->dwData = 0;
                    continue;
                }
                if (e->dwOfs != 0x1C && e->dwOfs != 0x9C)
                    continue;
                TraceLine("DI event Enter %s -> %s", (e->dwData & 0x80) != 0 ? "press" : "release", block ? "CLEARED" : "passed");
                if (block)
                    e->dwData = 0;
            }
        }
        return DI_OK;
    }
    auto ChatModule::GameLength(std::string_view text) -> int
    {
        if (std::none_of(text.begin(), text.end(), [](char ch) { return ch == '{' || static_cast<unsigned char>(ch) >= 0x80; }))
            return static_cast<int>(text.size());
        bool ok          = true;
        auto& dictionary = at::Dictionary::Shared();
        dictionary.Load(core_);
        const std::string sent = dictionary.Encode(std::string(text), ok);
        return static_cast<int>(ok ? sent.size() : text.size()); // a line the game cannot show is refused at Enter anyway
    }

    auto ChatModule::InputCallback(ImGuiInputTextCallbackData* d) -> int
    {
        auto* c = static_cast<ChatModule*>(d->UserData);
        if (c == nullptr)
            return 0;
        if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways)
        {
            // Editing inputBuf_ directly while InputText is active loses the edit to ImGui's
            // internal copy. Apply queued mode chords to its callback buffer instead.
            while (c->pendingModeCount_ != 0)
            {
                const auto mode = c->pendingModes_[0];
                for (unsigned i = 1; i < c->pendingModeCount_; ++i)
                    c->pendingModes_[i - 1] = c->pendingModes_[i];
                --c->pendingModeCount_;
                const std::string_view draft(d->Buf, static_cast<size_t>(d->BufTextLen));
                std::string next;
                std::string text;
                if (mode == chatinput::Open::Reply)
                {
                    next = c->tellHistory_.Peek();
                    text = chatinput::ReplyHistory::Retarget(draft, next);
                }
                else
                    text = chatinput::ApplyMode(draft, chatinput::ModePrefix(mode));
                if (text.size() >= static_cast<size_t>(d->BufSize))
                    continue; // never truncate an unsent message (a reply cycle stays put)
                if (mode == chatinput::Open::Reply)
                    c->tellHistory_.Select(next);
                std::memcpy(d->Buf, text.c_str(), text.size() + 1);
                d->BufTextLen = static_cast<int>(text.size());
                d->BufDirty = true;
                c->inputCursorEnd_ = true;
                c->compList_.clear();
            }
            // Focusing the field selects all of it; the first typed key would replace the prefilled "/".
            if (c->inputCursorEnd_)
            {
                d->CursorPos      = d->BufTextLen;
                d->SelectionStart = d->SelectionEnd = d->BufTextLen;
                c->inputCursorEnd_ = false;
            }
            if (c->pasteQueued_)
            {
                ApplyPaste(d, c->pendingPaste_);
                c->pasteQueued_ = false;
                c->pendingPaste_.clear();
                c->compList_.clear();
            }
            // Stop at the game's limit, as its own chat box does: whatever went in last (a key, a
            // paste, a completed phrase) is taken out again, a character at a time, until it fits.
            int length = c->GameLength(std::string_view(d->Buf, static_cast<size_t>(d->BufTextLen)));
            while (length > kGameLineMax && d->BufTextLen > 0)
            {
                const int end = d->CursorPos > 0 && d->CursorPos <= d->BufTextLen ? d->CursorPos : d->BufTextLen;
                int start     = end - 1;
                while (start > 0 && (static_cast<unsigned char>(d->Buf[start]) & 0xC0) == 0x80)
                    --start; // the whole of a multi-byte character
                std::memmove(d->Buf + start, d->Buf + end, static_cast<size_t>(d->BufTextLen - end) + 1);
                d->BufTextLen -= end - start;
                d->CursorPos      = start;
                d->SelectionStart = d->SelectionEnd = start;
                d->BufDirty       = true;
                length            = c->GameLength(std::string_view(d->Buf, static_cast<size_t>(d->BufTextLen)));
            }
            c->inputLength_ = length;
            // See scrollReset_: the cursor at the start for a frame scrolls the box back to its
            // beginning; the next frame it goes back where it was.
            if (c->scrollReset_ == 2)
            {
                c->scrollResetCursor_ = d->CursorPos;
                d->CursorPos          = 0;
                d->SelectionStart = d->SelectionEnd = 0;
                c->scrollReset_       = 1;
            }
            else if (c->scrollReset_ == 1)
            {
                d->CursorPos      = std::clamp(c->scrollResetCursor_, 0, d->BufTextLen);
                d->SelectionStart = d->SelectionEnd = d->CursorPos;
                c->scrollReset_   = 0;
            }
            return 0;
        }
        if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion)
        {
            c->Complete(d);
            return 0;
        }
        // Up/Down with the auto-translate list open step through the list (Down goes down it), not the history.
        if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory && c->CompletionOpen(d))
        {
            c->Complete(d, d->EventKey == ImGuiKey_DownArrow ? 1 : -1);
            return 0;
        }
        if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory || c->inputHistory_.empty())
            return 0;
        const int n = static_cast<int>(c->inputHistory_.size());
        if (d->EventKey == ImGuiKey_UpArrow)
            c->historyPos_ = c->historyPos_ < 0 ? n - 1 : std::max(0, c->historyPos_ - 1);
        else if (d->EventKey == ImGuiKey_DownArrow)
            c->historyPos_ = c->historyPos_ < 0 ? -1 : (c->historyPos_ + 1 >= n ? -1 : c->historyPos_ + 1);
        const std::string& t = c->historyPos_ >= 0 ? c->inputHistory_[static_cast<size_t>(c->historyPos_)] : std::string();
        const int len = std::min(static_cast<int>(t.size()), d->BufSize - 1);
        std::memcpy(d->Buf, t.data(), static_cast<size_t>(len));
        d->Buf[len]       = 0;
        d->BufTextLen     = len;
        d->CursorPos      = len;
        d->SelectionStart = d->SelectionEnd = len;
        d->BufDirty       = true;
        return 0;
    }
    // Tab: auto-translate completion, as in the game's own chat bar (and XIUI's). The phrase goes into the line as
    // "{Phrase}" and becomes the game's auto-translate token when the line is sent. Tab again cycles the matches,
    // Shift+Tab goes back; with the list open, Down and Up step through it too.
    auto ChatModule::CompletionOpen(const ImGuiInputTextCallbackData* d) const -> bool
    {
        return !compList_.empty() && d->CursorPos == compCursor_ && std::string_view(d->Buf, static_cast<size_t>(d->BufTextLen)) == compAfter_;
    }
    void ChatModule::Complete(ImGuiInputTextCallbackData* d, int step)
    {
        if (step != 0 && !CompletionOpen(d))
            return;
        auto& dict = at::Dictionary::Shared();
        if (!dict.Load(core_))
        {
            compNote_ = "FarplaneUI: auto-translate unavailable: " + dict.Status();
            return;
        }
        const std::string line(d->Buf, static_cast<size_t>(d->BufTextLen));
        const bool back = step != 0 ? step < 0 : (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (CompletionOpen(d))
        {
            const int n = static_cast<int>(compList_.size());
            compIndex_ = (compIndex_ + (back ? n - 1 : 1)) % n;
        }
        else
        {
            compList_.clear();
            const int end = std::clamp(d->CursorPos, 0, d->BufTextLen);
            // The word before the cursor reaches back to a space, a quote or a phrase; a phrase can be several
            // words, so the longest stretch (up to 5 words) that starts some phrase wins.
            int stop = end;
            while (stop > 0 && line[static_cast<size_t>(stop - 1)] != '{' && line[static_cast<size_t>(stop - 1)] != '}' && line[static_cast<size_t>(stop - 1)] != '"')
                --stop;
            std::vector<int> starts; // word starts, far to near
            for (int i = stop; i < end; ++i)
                if (line[static_cast<size_t>(i)] != ' ' && (i == stop || line[static_cast<size_t>(i - 1)] == ' '))
                    starts.push_back(i);
            if (starts.size() > 5)
                starts.erase(starts.begin(), starts.end() - 5);
            for (const int s : starts)
            {
                const auto m = dict.Match(line.substr(static_cast<size_t>(s), static_cast<size_t>(end - s)), 64);
                if (m.empty())
                    continue;
                for (const auto* p : m)
                    compList_.push_back(p->text);
                const int from = s > 0 && line[static_cast<size_t>(s - 1)] == '{' ? s - 1 : s; // an opening brace typed by hand
                compHead_  = line.substr(0, static_cast<size_t>(from));
                compTail_  = line.substr(static_cast<size_t>(end));
                if (!compTail_.empty() && compTail_[0] == '}')
                    compTail_.erase(0, 1);
                compIndex_ = back ? static_cast<int>(compList_.size()) - 1 : 0;
                break;
            }
            if (compList_.empty())
                return;
        }
        const std::string ins = "{" + compList_[static_cast<size_t>(compIndex_)] + "}";
        const std::string out = compHead_ + ins + compTail_;
        if (static_cast<int>(out.size()) >= d->BufSize)
            return; // no room in the line
        std::memcpy(d->Buf, out.data(), out.size());
        d->Buf[out.size()] = 0;
        d->BufTextLen      = static_cast<int>(out.size());
        d->CursorPos       = static_cast<int>(compHead_.size() + ins.size());
        d->SelectionStart  = d->SelectionEnd = d->CursorPos;
        d->BufDirty        = true;
        compAfter_  = out;
        compCursor_ = d->CursorPos;
    }
    // The game's own input bar is open. Its window is hidden while the input line is usable (Native UI, "Hide game chat
    // input"), so its text is drawn here, where the eye already is. The keys still go to the game input bar: Enter
    // sends from there and Escape closes it, as usual.
    void ChatModule::RenderNativeMirror(Context& ctx, host::Gui* gui)
    {
        auto* cm = core_ != nullptr ? core_->GetChatManager() : nullptr;
        std::string text;
        if (const char* raw = cm != nullptr ? cm->GetInputTextRaw() : nullptr; raw != nullptr && raw[0] != '\0')
            for (const auto& segs : chat::Decode(cm, raw))
                text += chat::PlainText(segs);
        const bool caretOn = (::GetTickCount64() / 500) % 2 == 0;
        const std::string line = text + (caretOn ? "|" : " ");
        if (ember::On())
        {
            const auto& t  = ember::T();
            const ImVec2 p = gui->GetCursorScreenPos();
            const float w = gui->GetContentRegionAvail().x, h = t.S(t.inputH);
            ember::Track(ctx, gui, p, ImVec2(w, h));
            const float ty     = p.y + (h - gui->GetTextLineHeight()) * 0.5f;
            const char* tag    = "Game input  ";
            const float tagW   = gui->CalcTextSize(tag).x;
            ember::Text(gui, ImVec2(p.x + t.S(12), ty), t.amber, tag);
            ember::Text(gui, ImVec2(p.x + t.S(12) + tagW, ty), t.ivory, line.c_str());
            gui->SetCursorScreenPos(p);
            gui->Dummy(ImVec2(w, h));
            return;
        }
        gui->TextColored(ImVec4(0.91f, 0.76f, 0.48f, 1.0f), "Game input ");
        gui->SameLine();
        gui->TextUnformatted(line.c_str());
    }
    void ChatModule::RenderInput(Context& ctx, host::Gui* gui)
    {
        PublishChat();
        const bool em = ember::On();
        auto* cmNative = core_ != nullptr ? core_->GetChatManager() : nullptr;
        if (!inputOpen_ && cmNative != nullptr && cmNative->IsInputOpen() != 0)
        {
            RenderNativeMirror(ctx, gui); // the game input bar is open (and may be hidden): show what is in it here
            return;
        }
        if (!inputOpen_)
        {
            ClearQueuedPaste();
            wantsKeys_ = false;
            if (em)
            {
                const auto& t  = ember::T();
                const ImVec2 p = gui->GetCursorScreenPos();
                const float w = gui->GetContentRegionAvail().x, h = t.S(t.inputH);
                ember::Track(ctx, gui, p, ImVec2(w, h));
                ember::Text(gui, ImVec2(p.x + t.S(12), p.y + (h - gui->GetTextLineHeight()) * 0.5f), t.dim, "Press Space or / to chat");
                gui->SetCursorScreenPos(p);
                gui->Dummy(ImVec2(w, h));
                return;
            }
            gui->TextDisabled("Press Space or / to chat");
            return;
        }
        if (gui->IsKeyPressed(ImGuiKey_Escape, false))
        {
            inputOpen_ = false;
            wantsKeys_ = false;
            inputBuf_[0] = 0;
            closeKey_.Cancelled(::GetTickCount64()); // keep the held Escape from the game (EscapeBlocked)
            ClearQueuedPaste();
            return;
        }
        // The input draws with a CJK face when one loaded. Inter has no kana, so a paste would
        // otherwise look blank even though the bytes are in the line.
        const bool cjkField = cjkFont_ != nullptr;
        if (cjkField)
            gui->PushFont(cjkFont_, fontSize_);
        // A line too long for the field is drawn smaller, just enough to fit (down to 70% of the
        // chat size), so the whole message stays in view while it is typed; past that it scrolls,
        // as any text box does. The user's choice, 2026-11-24. Measured at the field's normal size,
        // before the shrink is pushed, so the size does not chase itself from frame to frame.
        const bool counterDue    = inputLength_ >= kGameLineMax - 20;
        float counterTextW       = 0.0f;
        if (counterDue)
        {
            char widest[16]{};
            ::sprintf_s(widest, "%d/%d", kGameLineMax, kGameLineMax); // room for the widest, so the text's end does not twitch
            counterTextW = gui->CalcTextSize(widest).x;
        }
        float fit = 1.0f;
        {
            const float padX = em ? ember::T().S(12) : gui->GetStyle().FramePadding.x;
            const float room = gui->GetContentRegionAvail().x - 2.0f * padX - (counterDue ? counterTextW + padX : 0.0f);
            // inputBuf_ is last frame's text: room is kept for one more wide letter, so the text is
            // already small enough when the next key lands and the box never has cause to scroll.
            const float need = gui->CalcTextSize(inputBuf_).x + gui->CalcTextSize("W").x * 1.5f;
            if (room > 1.0f && need > room)
                fit = std::max(0.70f, room / need);
            const bool overflows = room > 1.0f && need * 0.70f > room; // too long even at the smallest size: scrolling is right
            const int bytes      = static_cast<int>(std::strlen(inputBuf_));
            // The text fits again after overflowing, or changed by more than a key's worth (a paste,
            // a completed phrase, a recalled line): whatever scroll the box has is stale.
            if (!overflows && (fitOverflowed_ || (fit < 1.0f && std::abs(bytes - fitLastBytes_) > 4)) && scrollReset_ == 0 && bytes > 0)
                scrollReset_ = 2;
            fitOverflowed_ = overflows;
            fitLastBytes_  = bytes;
        }
        if (fit < 1.0f)
            gui->PushFont(nullptr, gui->GetFontSize() * fit); // before the padding below, which centres this size in the field
        int emStyles = 0, emColors = 0;
        if (em)
        {
            const auto& t = ember::T();
            gui->PushStyleVar(ImGuiStyleVar_FrameRounding, t.S(t.inputH) * 0.5f);
            gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(t.S(12), std::max(1.0f, (t.S(t.inputH) - gui->GetTextLineHeight()) * 0.5f)));
            gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(t.track));
            gui->PushStyleColor(ImGuiCol_Border, ToVec4(t.edge));
            emStyles = 3, emColors = 2;
        }
        else
        {
            gui->TextColored(ToVec4(art::ember), ">");
            gui->SameLine();
        }
        // Near the game's limit a counter shows at the right end, inside the field (the user's choice,
        // 2026-11-24: the field keeps its full width). The field's own frame is drawn first, empty and
        // full width; the text box then sits on it with no frame of its own and ends short of the
        // counter, so the text never runs under it.
        char counter[16]{};
        float counterW = 0.0f; // room kept at the right for the counter
        ImVec2 fieldMin{}, fieldSize{};
        int counterColors = 0;
        if (counterDue)
        {
            ::sprintf_s(counter, "%d/%d", inputLength_, kGameLineMax);
            counterW = counterTextW + gui->GetStyle().ItemSpacing.x;
            if (em)
            {
                fieldMin  = gui->GetCursorScreenPos();
                fieldSize = ImVec2(gui->GetContentRegionAvail().x, ember::T().S(ember::T().inputH));
                gui->ProgressBar(0.0f, fieldSize, "##"); // the same frame the text box draws: background, hairline, rounding
                gui->SetCursorScreenPos(fieldMin);
                gui->PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
                gui->PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                counterColors = 2;
                counterW += ember::T().S(12) - gui->GetStyle().ItemSpacing.x; // the field's own inner margin at the right
            }
        }
        gui->PushItemWidth(counterW > 0.0f ? -counterW : -1.0f);
        const bool requesting = inputFocus_;
        if (inputFocus_)
        {
            gui->SetKeyboardFocusHere(0);
            wantsKeys_  = true;
            inputFocus_ = false;
        }
        InstallChatClipboard(gui);
        const bool enter = gui->InputText("##fpui_chat_input", inputBuf_, sizeof(inputBuf_),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCompletion,
            &ChatModule::InputCallback, this);
        // Leave the empty-getter up through InputText. ImGui pastes during that call. Clearing
        // here is after that, and only once our own insert has been taken.
        if (!pasteQueued_)
            gPasteSuppress = false;
        if (fit < 1.0f)
            gui->PopFont(); // the counter and everything after are at the normal size
        if (cjkField)
            gui->PopFont();
        const bool lostFocus = !enter && gui->IsItemDeactivated();
        const ImVec2 inMin = gui->GetItemRectMin();
        // Asked now: the counter drawn next is an item too, and would answer for the field below
        // (it did: at 100 characters the line was taken for unfocused and closed, 2026-11-24).
        const bool inputActive = gui->IsItemActive();
        if (counterColors > 0)
            gui->PopStyleColor(counterColors);
        if (counter[0] != '\0')
        {
            const ImVec2 inMax  = gui->GetItemRectMax();
            const ImVec2 cursor = gui->GetCursorScreenPos();
            const float y      = inMin.y + (inMax.y - inMin.y - gui->GetTextLineHeight()) * 0.5f;
            const bool full    = inputLength_ >= kGameLineMax;
            if (em)
                ember::TextRight(gui, fieldMin.x + fieldSize.x - ember::T().S(12), y, full ? ember::T().amber : ember::T().dim, counter);
            else
            {
                gui->SameLine();
                gui->TextColored(ToVec4(full ? art::ember : art::gold_hi), "%s", counter);
            }
            gui->SetCursorScreenPos(cursor); // what follows is laid out as if the counter were not there
        }
        if (!compNote_.empty())
        {
            ctx.Print(compNote_.c_str());
            compNote_.clear();
        }
        if (!compList_.empty() && std::string(inputBuf_) != compAfter_)
            compList_.clear(); // typed on: the match list is done
        if (!compList_.empty())
        {
            // The matches around the chosen one, in a small list just above the line. A tooltip-layer window: ImGui
            // draws those above every normal window, where a plain one kept its old place in the window order and
            // opened behind the chat log.
            const int n = static_cast<int>(compList_.size()), shown = std::min(n, 8);
            const int first = std::clamp(compIndex_ - shown / 2, 0, n - shown);
            const float lh = gui->GetTextLineHeightWithSpacing();
            gui->SetNextWindowPos(ImVec2(inMin.x, inMin.y - lh * static_cast<float>(shown + (n > shown ? 1 : 0)) - 10.0f), ImGuiCond_Always);
            gui->SetNextWindowBgAlpha(0.92f);
            const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                       ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_Tooltip;
            if (gui->Begin("##fpui_chat_autotrans", nullptr, f))
            {
                for (int i = first; i < first + shown; ++i)
                {
                    const std::string t = "{" + compList_[static_cast<size_t>(i)] + "}";
                    if (i == compIndex_)
                        gui->TextColored(ToVec4(art::ember), "%s", t.c_str());
                    else
                        gui->TextUnformatted(t.c_str());
                }
                if (n > shown)
                    gui->TextDisabled("%d / %d  (Tab or Down, Shift+Tab or Up)", compIndex_ + 1, n);
            }
            gui->End();
        }
        // The field blocks game keys only while it has focus, or on the frame that asked for it.
        // A line that never focuses stays open for the watchdog below, and those keys pass.
        inputUnfocusedFrames_ = inputActive ? 0 : inputUnfocusedFrames_ + 1;
        if (inputActive)
            wantsKeys_ = true;
        else if (!requesting)
            wantsKeys_ = false;
        gui->PopItemWidth();
        if (emColors > 0)
            gui->PopStyleColor(emColors);
        if (emStyles > 0)
            gui->PopStyleVar(emStyles);
        if (inputUnfocusedFrames_ > 10)
        {
            inputOpen_   = false;
            wantsKeys_   = false;
            inputBuf_[0] = 0;
            ClearQueuedPaste();
            ctx.Print("FarplaneUI: chat line could not take keyboard focus and was closed.");
            return;
        }
        if (enter)
        {
            std::string text(inputBuf_);
            while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
                text.pop_back();
            if (!text.empty() && core_ != nullptr && core_->GetChatManager() != nullptr)
            {
                // -1 = CommandMode::AshitaParse: Ashita's plugins/addons see it first, then the game
                // (same as typing into the chat bar; XIUI uses this too). /fpui is handled directly.
                const std::string low = ui::Lower(text.substr(0, 6));
                bool handled = false;
                if ((low == "/fpui" || low == "/fpui ") && ctx.commandFn != nullptr && ctx.host != nullptr)
                    handled = ctx.commandFn(ctx.host, text.c_str());
                if (!handled)
                {
                    // {Phrase} -> the game's auto-translate token; other text -> Shift-JIS, the game's encoding.
                    std::string send = text;
                    if (std::any_of(text.begin(), text.end(), [](char ch) { return ch == '{' || static_cast<unsigned char>(ch) >= 0x80; }))
                    {
                        bool ok = true;
                        auto& dictionary = at::Dictionary::Shared();
                        dictionary.Load(core_);
                        send = dictionary.Encode(text, ok);
                        if (!ok)
                        {
                            ctx.Print("FarplaneUI: that line has characters the game can't show; edit it and press Enter again.");
                            inputFocus_ = true;
                            wantsKeys_  = true;
                            return;
                        }
                    }
                    // The field stops at the limit; this catches a line that got past it some other way.
                    if (static_cast<int>(send.size()) > kGameLineMax)
                    {
                        char note[160];
                        ::sprintf_s(note, "FarplaneUI: not sent. That line is %d characters and the game takes %d; shorten it and press Enter again.",
                                    static_cast<int>(send.size()), kGameLineMax);
                        ctx.Print(note);
                        inputFocus_ = true;
                        wantsKeys_  = true;
                        return;
                    }
                    core_->GetChatManager()->QueueCommand(-1, send.c_str());
                }
                if (inputHistory_.empty() || inputHistory_.back() != text)
                    inputHistory_.push_back(text);
                if (inputHistory_.size() > 100)
                    inputHistory_.erase(inputHistory_.begin());
            }
            inputBuf_[0] = 0;
            inputLength_ = 0;
            inputOpen_   = false;
            wantsKeys_   = false;
            ClearQueuedPaste();
            closeKey_.Sent(::GetTickCount64());
            TraceLine("submitted %s, %zu chars", !text.empty() && text[0] == '/' ? "a command" : "chat", text.size()); // never the text
        }
        else if (lostFocus)
        {
            inputOpen_ = false; // clicked away
            wantsKeys_ = false;
            ClearQueuedPaste();
        }
    }


    namespace
    {
        // The game's menu resolution ([ffxi.registry] 0037 / 0038 in the Ashita boot profile; the game reads them
        // from the registry and Ashita answers with the profile's values). 0 = unknown.
        auto MenuResolution(float& w, float& h) -> bool
        {
            static float mw = -1, mh = -1;
            if (mw < 0)
            {
                mw = mh = 0;
                const char* keys[] = {"SOFTWARE\\PlayOnlineUS\\SquareEnix\\FinalFantasyXI", "SOFTWARE\\PlayOnline\\SquareEnix\\FinalFantasyXI",
                    "SOFTWARE\\PlayOnlineEU\\SquareEnix\\FinalFantasyXI"};
                // The same calls the game makes (RegOpenKeyExA / RegQueryValueExA): Ashita answers those with the boot
                // profile's values; RegGetValue goes around them.
                for (const char* k : keys)
                {
                    HKEY key = nullptr;
                    if (::RegOpenKeyExA(HKEY_LOCAL_MACHINE, k, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS || key == nullptr)
                        continue;
                    DWORD a = 0, b = 0, size = sizeof(DWORD), type = 0;
                    const bool okA = ::RegQueryValueExA(key, "0037", nullptr, &type, reinterpret_cast<LPBYTE>(&a), &size) == ERROR_SUCCESS;
                    size = sizeof(DWORD);
                    const bool okB = ::RegQueryValueExA(key, "0038", nullptr, &type, reinterpret_cast<LPBYTE>(&b), &size) == ERROR_SUCCESS;
                    ::RegCloseKey(key);
                    if (okA && okB && a >= 320 && b >= 240)
                    {
                        mw = static_cast<float>(a), mh = static_cast<float>(b);
                        break;
                    }
                }
            }
            w = mw, h = mh;
            return mw > 0 && mh > 0;
        }
    } // namespace

    // The open game menu's rectangle (menu object +0x42 x1, +0x44 y1, +0x46 x2, +0x48 y2 in the game's menu
    // resolution), scaled to the screen, against the chat panel. Unknown (no rect / resolution) counts as covering,
    // the old behaviour, so a menu is never drawn under the chat.
    auto ChatModule::MenuCoversChat(Context& ctx, const std::string& menu) -> bool
    {
        const uintptr_t obj = mod::TopMenuObject();
        float mw = 0, mh = 0;
        bool known = false, covers = true;
        float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        // (The Moogle's job list was once special-cased here as drawn from the bottom; the 2026-11-05 cmdmenu log
        // shows its rect is an ordinary top-down one, so the rect test below covers it.)
        if (obj != 0 && MenuResolution(mw, mh))
        {
            const int a = host::SafeRead<int16_t>(obj + 0x42, static_cast<int16_t>(0)), b = host::SafeRead<int16_t>(obj + 0x44, static_cast<int16_t>(0));
            const int c = host::SafeRead<int16_t>(obj + 0x46, static_cast<int16_t>(0)), d = host::SafeRead<int16_t>(obj + 0x48, static_cast<int16_t>(0));
            const float sx = ctx.layout.screenW / mw, sy = ctx.layout.screenH / mh;
            if (c > a && d > b && c - a < 4096 && d - b < 4096)
            {
                x1 = a * sx, y1 = b * sy, x2 = c * sx, y2 = d * sy;
                const Rect& r = docked_ ? ctx.layout.chat : user_;
                known  = true;
                covers = x1 < r.x + r.w && x2 > r.x && y1 < r.y + r.h && y2 > r.y;
            }
        }
        if (menuLog_.On())
        {
            char raw[160]{};
            int n = 0;
            for (uintptr_t o = 0x3C; obj != 0 && o < 0x50 && n >= 0 && n < static_cast<int>(sizeof(raw)) - 8; o += 2)
                n += ::sprintf_s(raw + n, sizeof(raw) - static_cast<size_t>(n), " %d", static_cast<int>(host::SafeRead<int16_t>(obj + o, static_cast<int16_t>(0))));
            const Rect& cr = docked_ ? ctx.layout.chat : user_;
            char b[480]{};
            ::sprintf_s(b, "menu \"%s\" raw int16 +0x3C..+0x4E:%s | rect %.0f,%.0f - %.0f,%.0f (screen) menu res %.0fx%.0f screen %.0fx%.0f chat %.0f,%.0f %.0fx%.0f -> %s",
                menu.c_str(), raw, static_cast<double>(x1), static_cast<double>(y1), static_cast<double>(x2), static_cast<double>(y2), static_cast<double>(mw),
                static_cast<double>(mh), static_cast<double>(ctx.layout.screenW), static_cast<double>(ctx.layout.screenH), static_cast<double>(cr.x),
                static_cast<double>(cr.y), static_cast<double>(cr.w), static_cast<double>(cr.h),
                !known ? "unknown: chat hidden" : covers ? "covers the chat: chat hidden" : "clear of the chat: chat stays");
            if (lastMenuLine_ != b)
            {
                lastMenuLine_ = b;
                menuLog_.Write(::GetTickCount64(), b);
            }
        }
        return covers;
    }

    void ChatModule::LoadCjkFont(host::Gui* gui)
    {
        cjkFont_ = nullptr;
        cjkStatus_.clear();
        if (gui == nullptr)
        {
            cjkStatus_ = "CJK font not loaded";
            return;
        }
        // Inter has no kana or han. A separate face is pushed for the input line and for any log
        // line that is not ASCII. TTC face 0 is what AddFontFromFileTTF picks when the config is
        // null. A CFF .otf is skipped by trying these TrueType files only.
        char windir[MAX_PATH]{};
        const DWORD n = ::GetEnvironmentVariableA("WINDIR", windir, MAX_PATH);
        const std::string root = (n > 0 && n < MAX_PATH) ? std::string(windir) + "\\Fonts\\" : std::string("C:\\Windows\\Fonts\\");
        static const char* kNames[] = { "YuGothM.ttc", "YuGothR.ttc", "msgothic.ttc", "msyh.ttc", "simsun.ttc", "malgun.ttf" };
        for (const char* name : kNames)
        {
            const std::string path = root + name;
            if (::GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                continue;
            ImFont* face = gui->AddFontFromFileTTF(path.c_str(), fontSize_, nullptr);
            if (face == nullptr)
                continue;
            cjkFont_ = face;
            cjkStatus_ = std::string("CJK ") + path;
            return;
        }
        cjkStatus_ = "no CJK font loaded; Japanese will not draw";
    }

    void ChatModule::Direct3DInit(Context& ctx)
    {
        font_ = nullptr;
        cjkFont_ = nullptr;
        auto* gui = ctx.core != nullptr ? host::GuiOf(ctx.core) : nullptr;
        // Shared Ember fonts are already in Ashita's atlas. Reuse them instead of adding a second copy.
        if (ImFont* shared = ember::style::FontByFile(fontFile_.c_str()))
        {
            font_       = shared;
            fontStatus_ = "shared Ember font " + fontFile_;
        }
        else if (fontFile_.empty())
            fontStatus_ = "default font";
        else
        {
            const std::string path = ctx.resourceDir + "fonts\\" + fontFile_;
            if (::GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                fontStatus_ = "font not found: " + path + " (using the default font)";
            else
            {
                font_ = gui != nullptr ? gui->AddFontFromFileTTF(path.c_str(), fontSize_, nullptr) : nullptr;
                fontStatus_ = font_ != nullptr ? "loaded " + path : "AddFontFromFileTTF failed for " + path + " (using the default font)";
            }
        }
        LoadCjkFont(gui);
        if (!cjkStatus_.empty())
            fontStatus_ += " | " + cjkStatus_;
    }

    void ChatModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "chat";
        mod::LoadDock(cfg, alias, S, show_, docked_, locked_, user_);
        hideNative_ = cfg->GetBool(alias, S, "hideNative", hideNative_);
        inputEnabled_ = cfg->GetBool(alias, S, "input", inputEnabled_);
        blockF_       = cfg->GetBool(alias, S, "blockF", blockF_);
        expandAnimate_ = cfg->GetBool(alias, S, "expand_anim", expandAnimate_);
        expandDim_     = cfg->GetBool(alias, S, "expand_dim", expandDim_);
        openKeys_     = ui::GetS(cfg, alias, S, "openKeys", openKeys_);
        ParseOpenKeys();
        timestamps_ = cfg->GetBool(alias, S, "timestamps", timestamps_);
        tsFormat_   = ui::GetS(cfg, alias, S, "timestampFormat", tsFormat_);
        autoScroll_ = cfg->GetBool(alias, S, "autoScroll", autoScroll_);
        opacity_    = std::clamp(cfg->GetFloat(alias, S, "opacity", opacity_), 0.0f, 1.0f);
        fontSize_   = std::clamp(cfg->GetFloat(alias, S, "fontSize", fontSize_), 8.0f, 40.0f);
        lineGap_    = std::clamp(cfg->GetFloat(alias, S, "lineGap", lineGap_), 0.0f, 12.0f);
        fontFile_   = ui::GetS(cfg, alias, S, "fontFile", fontFile_);
        if (fontFile_ == "default")
            fontFile_.clear();
        // One-time migration. Saved inis still say Play-Regular, which would keep chat on the old face.
        // Style version 1 is the Ember set. A font picked after this stays (the version is saved as 1).
        if (cfg->GetInt32(alias, S, "fontStyleVer", 0) < 1)
        {
            fontFile_ = "Inter-Medium.ttf";
        }
        history_  = std::clamp(cfg->GetInt32(alias, S, "history", history_), 100, 20000);
        artFrame_ = cfg->GetBool(alias, S, "artFrame", artFrame_);
        yieldToMenus_ = cfg->GetBool(alias, S, "yieldToMenus", yieldToMenus_);
        TabsFromString(ui::GetS(cfg, alias, S, "tabs", TabsToString()));
        activeTab_   = std::clamp(cfg->GetInt32(alias, S, "activeTab", 0), 0, static_cast<int>(tabs_.size()) - 1);
        tabRestored_ = false; // the classic tab bar selects this one again
        // Font Colors overrides: colour_<theme>_<line> = RRGGBB, or empty for the game's colour.
        for (int th = 0; th < ember::kDockThemes; ++th)
            for (int i = 0; i < chatcolours::kCount; ++i)
            {
                ember::ColourSetting& s = colours_[static_cast<size_t>(th)][static_cast<size_t>(i)];
                s.custom = ui::HexToColor(ui::GetS(cfg, alias, S, ColourKey(th, i).c_str(), ""), s.colour);
            }
    }

    void ChatModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "chat";
        mod::SaveDock(cfg, alias, S, show_, docked_, locked_, user_);
        ui::SetB(cfg, alias, S, "hideNative", hideNative_);
        ui::SetB(cfg, alias, S, "input", inputEnabled_);
        ui::SetB(cfg, alias, S, "blockF", blockF_);
        ui::SetB(cfg, alias, S, "expand_anim", expandAnimate_);
        ui::SetB(cfg, alias, S, "expand_dim", expandDim_);
        cfg->SetValue(alias, S, "openKeys", openKeys_.c_str());
        ui::SetB(cfg, alias, S, "timestamps", timestamps_);
        cfg->SetValue(alias, S, "timestampFormat", tsFormat_.c_str());
        ui::SetB(cfg, alias, S, "autoScroll", autoScroll_);
        ui::SetF(cfg, alias, S, "opacity", opacity_);
        ui::SetF(cfg, alias, S, "fontSize", fontSize_);
        ui::SetF(cfg, alias, S, "lineGap", lineGap_);
        cfg->SetValue(alias, S, "fontFile", fontFile_.empty() ? "default" : fontFile_.c_str());
        ui::SetI(cfg, alias, S, "fontStyleVer", 1);
        ui::SetI(cfg, alias, S, "history", history_);
        ui::SetB(cfg, alias, S, "artFrame", artFrame_);
        ui::SetB(cfg, alias, S, "yieldToMenus", yieldToMenus_);
        cfg->SetValue(alias, S, "tabs", TabsToString().c_str());
        ui::SetI(cfg, alias, S, "activeTab", activeTab_);
        for (int th = 0; th < ember::kDockThemes; ++th)
            for (int i = 0; i < chatcolours::kCount; ++i)
            {
                const ember::ColourSetting& s = colours_[static_cast<size_t>(th)][static_cast<size_t>(i)];
                cfg->SetValue(alias, S, ColourKey(th, i).c_str(), s.custom ? ui::ColorToHex(s.colour).substr(0, 6).c_str() : "");
            }
    }

    void ChatModule::PersistTab(const Context& ctx) const
    {
        char tab[16]{};
        ::sprintf_s(tab, "%d", activeTab_);
        // flush=false: the null profile flush rewrites the whole ini. On the slow tester machine that
        // blocked Present for about 10 s (settings-save in farplaneui_perf_2026-11-29_232746.log).
        ember::rail::WriteKey(ctx.core, ctx.alias.c_str(), "chat", "activeTab", tab, false);
    }

    // <call>, <call14>, <scall>, <ncall>. The client plays the sound, and a pad rumble for
    // <call> and <ncall>, while it adds the line. Numbers run 0 through 21. A bare tag is call 1.
    auto ContainsCall(const char* message) -> bool
    {
        if (message == nullptr)
            return false;
        auto word = [](const char* p, const char* w) -> const char* {
            for (; *w != '\0'; ++w, ++p)
            {
                char c = *p;
                if (c >= 'A' && c <= 'Z')
                    c = static_cast<char>(c - 'A' + 'a');
                if (c != *w)
                    return nullptr;
            }
            return p;
        };
        for (const char* p = message; *p != '\0'; ++p)
        {
            if (*p != '<')
                continue;
            const char* e = word(p + 1, "scall");
            if (e == nullptr)
                e = word(p + 1, "ncall");
            if (e == nullptr)
                e = word(p + 1, "call");
            if (e == nullptr)
                continue;
            while (*e == ' ')
                ++e;
            if (*e >= '0' && *e <= '9')
            {
                int n = 0;
                while (*e >= '0' && *e <= '9')
                {
                    n = n * 10 + (*e - '0');
                    ++e;
                    if (n > 21)
                        break;
                }
                if (n > 21)
                    continue;
            }
            while (*e == ' ')
                ++e;
            if (*e == '>')
                return true;
        }
        return false;
    }

    auto ChatModule::Remember(int32_t mode, const char* message) -> unsigned
    {
        if (message == nullptr || message[0] == '\0' || core_ == nullptr)
            return 0;
        const int modeByte = static_cast<int>(static_cast<uint32_t>(mode) & 0xFFu);
        const auto now   = std::time(nullptr);
        const Cat cat    = chat::Categorize(mode);
        auto decoded     = chat::Decode(core_->GetChatManager(), message);
        // Dialogue modes 150/151 are paged, so the same line arrives again within a few seconds.
        // Shop and chocobo lines use other NPC/system modes and arrive two or three times in one
        // burst. A 5 s window on every system line also dropped real repeats (system is the
        // catch-all). Battle and player chat are never deduped.
        const bool dialogue = modeByte == 150 || modeByte == 151;
        const bool burst    = !dialogue && (cat == Cat::Npc || cat == Cat::System);
        const ULONGLONG tick = ::GetTickCount64();
        if (dialogue || burst)
            while (!npcRecent_.empty() && tick - npcRecent_.front().second > 5000)
                npcRecent_.pop_front();
        bool kept = false;
        bool droppedDup = false;
        for (auto& segs : decoded)
        {
            Line l;
            l.seq   = ++seq_;
            l.time  = now;
            l.mode  = mode;
            l.cat   = cat;
            l.plain = chat::PlainText(segs);
            if (l.plain.empty())
                continue;
            if (dialogue || burst)
            {
                const ULONGLONG window = dialogue ? 5000ull : 400ull;
                bool dup = false;
                for (const auto& [text, at] : npcRecent_)
                    dup = dup || (text == l.plain && tick - at <= window);
                if (dup)
                {
                    droppedDup = true; // already shown; the game log does not need the repeat
                    continue;
                }
                npcRecent_.emplace_back(l.plain, tick);
            }
            l.segs = std::move(segs);
            lines_.push_back(std::move(l));
            kept = true;
        }
        while (lines_.size() > static_cast<size_t>(history_))
            lines_.pop_front();
        return (kept ? 1u : 0u) | (droppedDup ? 2u : 0u);
    }

    void ChatModule::AcceptGameLine(int32_t mode, const char* message)
    {
        if (message == nullptr || message[0] == '\0' || core_ == nullptr)
            return;
        ObserveTell(mode, message);
        const int modeByte = static_cast<int>(static_cast<uint32_t>(mode) & 0xFFu);
        // The client already published this line, so its own hide filters already passed it: running Decide again
        // only adds the guessed bit for unnamed modes, which could drop a line the game showed. A Log row that
        // Window 1 leaves off still stays out of this window.
        if (gameChat_.Filters() && modeByte != 150 && modeByte != 151 && !gameChat_.Routed(mode))
            return;
        Remember(mode, message);
    }

    // ChatAcceptPublished (chatpublish.hpp) is defined by the host, which runs AcceptGameLine
    // under the crash guard.

    auto ChatModule::IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool
    {
        (void)injected;
        if (message == nullptr || message[0] == '\0' || ctx.core == nullptr)
            return false;
        ObserveTell(mode, message); // reply works even if the active log excludes tells
        if (!gameChat_.Filters() && gameChatTries_ < 12 && ::GetTickCount64() >= gameChatTryAt_)
        {
            ++gameChatTries_;
            gameChatTryAt_ = ::GetTickCount64() + 5000;
            NoteGameChat(ctx);
        }
        const int modeByte = static_cast<int>(static_cast<uint32_t>(mode) & 0xFFu);
        // With the publish hooks in, a line that reaches the client is stored by the hook, and the client also
        // writes it to its own log, which then opens for a moment at the bottom of the screen (user, 2026-11-07:
        // the chat line flashed with every new line). So an ordinary line is still stored here and blocked, as on
        // the Ashita path, and the hook never sees it. Lines the client must handle itself are not
        // blocked: calls (the sound), NPC prompts, filtered or unrouted modes, or this window hidden.
        // NPC prompts are stored here as well, because a missed hook write would leave them in neither log.
        if (ChatPublishReady())
        {
            // Only a mode with its own Chat Filter checkbox is passed on as filtered. For the others the hide bit
            // is a guess, which held back combat lines the client then showed (2026-11-07).
            const bool filtered  = gameChat_.Named(mode) && gameChat_.Decide(mode) == 1;
            const bool blockable = CanHideNative() && modeByte != 150 && modeByte != 151 && !ContainsCall(message) &&
                                   !filtered && gameChat_.Routed(mode);
            if (!blockable)
            {
                // The client must show the prompt. Store the line here too: the publish hook drops
                // it when the inner write is not reported, and the native log is pinned shut.
                // A second copy from the hook matches this text and is dropped.
                if (modeByte == 150 || modeByte == 151)
                    Remember(mode, message);
                return false;
            }
            const unsigned stored = Remember(mode, message);
            return (stored & 3u) != 0; // kept, or a duplicate already kept
        }
        // A hidden filter, or a Log row Window 1 leaves off, stays in the game log.
        // NPC prompts are never dropped here.
        if (gameChat_.Filters() && modeByte != 150 && modeByte != 151 &&
            (gameChat_.Decide(mode) == 1 || !gameChat_.Routed(mode)))
            return false;
        const unsigned stored = Remember(mode, message);
        const bool kept       = (stored & 1u) != 0;
        const bool droppedDup = (stored & 2u) != 0;

        // Fail closed once the game's filters were read. Until then the native log stays up.
        // NPC prompts always pass. A call tag is left for the client so it can play the sound.
        if (ContainsCall(message))
            return false;
        return (kept || droppedDup) && CanHideNative() && modeByte != 150 && modeByte != 151;
    }

    auto ChatModule::Visible(const Line& l, const Tab& t) const -> bool
    {
        return (t.mask & Bit(l.cat)) != 0;
    }

    auto ChatModule::GameColour(unsigned mode, Rgba& out) const -> bool
    {
        // The client's colour for this mode; else for its Font Colors line's other mode (your own yell, mode 3, is
        // not in every client's table: it takes everyone else's, mode 11). Never FarplaneUI's own text colour.
        if (gameChat_.Color(static_cast<int>(mode), out))
            return true;
        const int i = chatcolours::Find(mode & 0xFFu);
        if (i < 0)
            return false;
        const chatcolours::Line& line = chatcolours::kLines[i];
        return gameChat_.Color(line.mode, out) || (line.other != 0 && gameChat_.Color(line.other, out));
    }

    auto ChatModule::Override(unsigned mode, Rgba& out) const -> bool
    {
        // The line naming this mode; else the line whose mode the client draws with the same palette entry.
        int i = chatcolours::Find(mode & 0xFFu);
        if (uint8_t slot = 0; i < 0 && gameChat_.Slot(static_cast<int>(mode), slot))
            for (int k = 0; k < chatcolours::kCount && i < 0; ++k)
                if (uint8_t other = 0; gameChat_.Slot(chatcolours::kLines[k].mode, other) && other == slot)
                    i = k;
        if (i < 0)
            return false;
        const ember::ColourSetting& s = colours_[static_cast<size_t>(ember::CurrentDockTheme())][static_cast<size_t>(i)];
        if (!s.custom)
            return false;
        out = s.colour;
        return true;
    }

    void ChatModule::DrawLine(host::Gui* gui, const Context& ctx, const Line& l, float wrapWidth)
    {
        bool cjk = cjkFont_ != nullptr && TextNeedsCjk(l.plain);
        if (!cjk && cjkFont_ != nullptr)
            for (const auto& seg : l.segs)
                if (TextNeedsCjk(seg.text)) { cjk = true; break; }
        if (cjk)
            gui->PushFont(cjkFont_, fontSize_);
        Rgba base = ctx.palette != nullptr ? ctx.palette->text : Rgba{0.90f, 0.88f, 0.84f, 1.0f};
        if (Rgba fromGame{}; GameColour(l.mode, fromGame))
            base = fromGame;
        Override(l.mode, base);
        auto segmentColor = [&](const chat::Segment& s) -> Rgba {
            Rgba c{};
            if (s.color == 1 && gameChat_.Swatch(s.code, c))
                return c;
            if (s.color == 2 && Override(s.code, c))
                return c;
            if ((s.color == 1 || s.color == 2) && gameChat_.Index(s.code, c))
                return c;
            if (s.color == 2 && gameChat_.Color(s.code, c))
                return c;
            return base;
        };
        const float startX = gui->GetCursorPosX();
        float x            = 0.0f;
        bool first         = true;
        // One scratch for the pieces. A tab switch used to allocate a string per word, and a long
        // log submitted one widget per word for every newly shown line.
        static std::string scratch;
        auto emit = [&](const char* word, size_t n, const Rgba& col) {
            if (word == nullptr || n == 0)
                return;
            scratch.assign(word, n);
            const float w = gui->CalcTextSize(scratch.c_str()).x;
            if (!first)
            {
                const bool space = n == 1 && word[0] == ' ';
                if (x + w > wrapWidth && x > 0.0f && !space)
                {
                    // The previous word already moved the cursor to the next line (no SameLine), so no
                    // NewLine here - that added a blank line under every wrapped line.
                    gui->SetCursorPosX(startX + 12.0f); // hanging indent
                    x = 12.0f;
                }
                else
                {
                    gui->SameLine(0.0f, 0.0f);
                }
            }
            gui->TextColored(ToVec4(col), "%s", scratch.c_str());
            x += w;
            first = false;
        };
        auto emitText = [&](const std::string& text, const Rgba& col) {
            if (text.empty())
                return;
            // A segment that fits on this line is one widget. Word splitting stays for a wrap, so the
            // hanging indent and the colors stay as they were.
            const float w = gui->CalcTextSize(text.c_str()).x;
            if (x + w <= wrapWidth)
            {
                emit(text.data(), text.size(), col);
                return;
            }
            size_t i = 0;
            while (i < text.size())
            {
                size_t j = text.find(' ', i);
                j        = (j == std::string::npos) ? text.size() : j + 1;
                emit(text.data() + i, j - i, col);
                i = j;
            }
        };
        if (timestamps_ && !tsFormat_.empty())
        {
            std::tm tm{};
            ::localtime_s(&tm, &l.time);
            char buf[64]{};
            if (std::strftime(buf, sizeof(buf), tsFormat_.c_str(), &tm) > 0)
            {
                char withSpace[68]{};
                const int n = ::sprintf_s(withSpace, "%s ", buf);
                Rgba ts     = base;
                ts.a        = 0.55f;
                if (n > 0)
                    emit(withSpace, static_cast<size_t>(n), ts);
            }
        }
        for (const auto& s : l.segs)
        {
            emitText(s.text, segmentColor(s));
        }
        if (first)
            gui->NewLine();
        if (cjk)
            gui->PopFont();
    }

    auto ChatModule::CopyTab(int maxLines) const -> std::string
    {
        if (tabs_.empty())
            return {};
        const Tab& t = tabs_[static_cast<size_t>(activeTab_)];
        std::vector<const Line*> sel;
        for (auto it = lines_.rbegin(); it != lines_.rend() && (maxLines <= 0 || static_cast<int>(sel.size()) < maxLines); ++it)
            if (Visible(*it, t))
                sel.push_back(&*it);
        std::string out;
        for (auto it = sel.rbegin(); it != sel.rend(); ++it)
        {
            if (timestamps_)
            {
                std::tm tm{};
                ::localtime_s(&tm, &(*it)->time);
                char buf[64]{};
                if (std::strftime(buf, sizeof(buf), tsFormat_.c_str(), &tm) > 0)
                    out += std::string(buf) + " ";
            }
            out += (*it)->plain + "\r\n";
        }
        return out;
    }

    void ChatModule::DrawFullTabs(Context& ctx, host::Gui* gui)
    {
        if (tabs_.empty())
            return;
        const bool emberOn = ember::On();
        const auto& theme  = ember::T();
        if (emberOn)
        {
            gui->PushFont(nullptr, std::max(10.0f, theme.S(12)));
            gui->PushStyleVar(ImGuiStyleVar_FrameRounding, theme.S(theme.tabH) * 0.5f);
            gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(theme.S(theme.tabPadX), std::max(0.0f, (theme.S(theme.tabH) - gui->GetTextLineHeight()) * 0.5f)));
        }
        for (size_t i = 0; i < tabs_.size(); ++i)
        {
            const bool active = static_cast<int>(i) == activeTab_;
            if (emberOn)
            {
                gui->PushStyleColor(ImGuiCol_Button, ToVec4(active ? theme.ember : theme.tabIdle));
                gui->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(active ? theme.ember : Rgba{theme.ember.r, theme.ember.g, theme.ember.b, 0.45f}));
                gui->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(theme.ember));
                gui->PushStyleColor(ImGuiCol_Border, ToVec4(active ? Rgba{0, 0, 0, 0} : theme.edgeDim));
                gui->PushStyleColor(ImGuiCol_Text, ToVec4(active ? theme.ivory : theme.muted));
                if (i > 0)
                    gui->SameLine(0.0f, theme.S(theme.tabGap));
            }
            else
            {
                gui->PushStyleColor(ImGuiCol_Button, ToVec4(active ? art::ember : Rgba{art::navy.r, art::navy.g, art::navy.b, 0.8f}));
                gui->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(art::ember));
                gui->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(art::ember));
                gui->PushStyleColor(ImGuiCol_Border, ToVec4(active ? Rgba{0, 0, 0, 0} : art::ember));
                gui->PushStyleColor(ImGuiCol_Text, ToVec4(active ? art::gold_hi : art::amber));
                if (i > 0)
                    gui->SameLine(0.0f, 4.0f);
            }
            gui->PushID(static_cast<int>(i));
            if (gui->Button(tabs_[i].name.c_str()) && !active)
            {
                activeTab_ = static_cast<int>(i);
                JumpLog();
                PersistTab(ctx);
            }
            gui->PopID();
            gui->PopStyleColor(5);
        }
        if (scrollLock_)
        {
            gui->SameLine();
            gui->TextColored(ToVec4(art::ember), "[scroll lock]");
        }
        if (emberOn)
        {
            gui->PopStyleVar(3);
            gui->PopFont();
            gui->Dummy(ImVec2(0, ember::T().S(2)));
        }
    }

    void ChatModule::DrawLines(Context& ctx, host::Gui* gui, int slot, float reserveH)
    {
        gui->PushStyleColor(ImGuiCol_ChildBg, ToVec4(Rgba{0, 0, 0, 0}));
        gui->PushStyleColor(ImGuiCol_ScrollbarBg, ToVec4(Rgba{0, 0, 0, 0}));
        gui->PushStyleColor(ImGuiCol_ScrollbarGrab, ToVec4(Rgba{ember::T().ember.r, ember::T().ember.g, ember::T().ember.b, 0.5f})); // the dock theme's accent
        gui->PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gui->GetStyle().ItemSpacing.x, lineGap_));
        const ImVec2 childSize(0.0f, reserveH > 0.0f ? -reserveH : 0.0f);
        const bool linesOpen = gui->BeginChild(slot == 0 ? "##fpui_chat_lines" : "##fpui_chat_full_lines", childSize, 0,
                                                ImGuiWindowFlags_NoNav);
        gui->PopStyleVar();
        if (linesOpen)
        {
            gui->PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gui->GetStyle().ItemSpacing.x, lineGap_));
            // Last frame's scroll max. A reader who was at the bottom follows the lines added this frame.
            const bool atBottom = gui->GetScrollY() >= gui->GetScrollMaxY() - 4.0f;
            bool jump           = slot == 0 ? scrollToBottom_ : jumpExpanded_;
            if (slot == 0)
                scrollToBottom_ = false;
            else
                jumpExpanded_ = false;
            const float wrap  = gui->GetContentRegionAvail().x - 4.0f;
            const float lineH = std::max(1.0f, gui->GetTextLineHeightWithSpacing());
            if (!tabs_.empty())
            {
                // Off-screen rows use one line of height until they are drawn. A wrap guess that
                // runs tall pushes later rows past the view, and those rows are then never measured.
                // The child keeps the previous tab's scroll. Aim a switch at this tab's own bottom,
                // or the frame submits the wrong slice and the following frames chase it through the
                // whole history (remeasure, then bake CJK glyphs) on the game thread.
                const Tab& tab = tabs_[static_cast<size_t>(activeTab_)];
                auto rowH = [&](const Line& line) -> float {
                    const float cachedH = slot == 0 ? line.height : line.heightExpanded;
                    const float cachedW = slot == 0 ? line.heightWrap : line.heightExpandedWrap;
                    const float dw      = cachedW - wrap;
                    if (cachedH > 1.0f && dw > -0.5f && dw < 0.5f)
                        return cachedH;
                    return lineH;
                };
                float total = 0.0f;
                for (const auto& line : lines_)
                {
                    if (Visible(line, tab))
                        total += rowH(line);
                }
                float viewH = gui->GetWindowHeight();
                const float screenH = ctx.layout.screenH > 1.0f ? ctx.layout.screenH : 1080.0f;
                if (viewH > screenH)
                    viewH = screenH;
                float scrollY = gui->GetScrollY();
                // Expanded log keys (expandedScroll_): a line, a page, or the top.
                const bool keyed = slot == 1 && !jump && expandedScroll_.Pending();
                if (keyed)
                    scrollY = expandedScroll_.Apply(scrollY, lineH, viewH, total);
                const bool follow = !jump && !keyed && autoScroll_ && !scrollLock_ && atBottom;
                if (jump || follow)
                    scrollY = std::max(0.0f, total - viewH);
                float viewT = scrollY - 40.0f;
                float viewB = scrollY + viewH + 40.0f;
                // A bad window height used to treat the whole history as on screen.
                const float limit = viewT + lineH * 120.0f;
                if (viewB > limit)
                    viewB = limit;
                float y = gui->GetCursorPosY();
                for (const auto& line : lines_)
                {
                    if (!Visible(line, tab))
                        continue;
                    float* cachedH = slot == 0 ? &line.height : &line.heightExpanded;
                    float* cachedW = slot == 0 ? &line.heightWrap : &line.heightExpandedWrap;
                    const float h  = rowH(line);
                    if (y + h < viewT || y > viewB)
                    {
                        y += h;
                        continue;
                    }
                    gui->SetCursorPosY(y);
                    DrawLine(gui, ctx, line, wrap);
                    float measured = gui->GetCursorPosY() - y;
                    // A sub-pixel cache made the next frame treat thousands of rows as visible.
                    if (!(measured > 1.0f))
                        measured = lineH;
                    *cachedH = measured;
                    *cachedW = wrap;
                    y += measured;
                }
                gui->SetCursorPosY(y);
                gui->Dummy(ImVec2(0, 0));
                if (jump || follow)
                    gui->SetScrollY(std::max(0.0f, y - viewH));
                else if (keyed)
                    gui->SetScrollY(scrollY);
            }

            if (gui->BeginPopupContextWindow(slot == 0 ? "##fpui_chat_ctx" : "##fpui_chat_full_ctx"))
            {
                if (gui->MenuItem("Copy this tab"))
                    WriteClipboardUtf8(CopyTab(0).c_str());
                if (gui->MenuItem("Copy last 20 lines"))
                    WriteClipboardUtf8(CopyTab(20).c_str());
                if (gui->MenuItem("Scroll lock", nullptr, scrollLock_))
                    scrollLock_ = !scrollLock_;
                if (gui->MenuItem("Jump to bottom"))
                    JumpLog();
                if (gui->MenuItem("Clear history"))
                    lines_.clear();
                gui->EndPopup();
            }
            gui->PopStyleVar();
        }
        gui->EndChild();
        gui->PopStyleColor(3);
    }

    // The expanded log's colours: the Ember glass when Ember is on, else the classic twilight frame. Nearly solid:
    // the client draws its fulllog before Present, and a see-through panel would show it.
    auto ChatModule::ExpandedLook(void) -> ExpandedStyle
    {
        if (ember::On())
        {
            const auto& theme = ember::T();
            Rgba panel        = theme.glass;
            panel.a           = 0.98f;
            return ExpandedStyle{panel, theme.edge, theme.ivory, theme.S(theme.radius), 12.0f};
        }
        return ExpandedStyle{Rgba{art::twilight_dark.r, art::twilight_dark.g, art::twilight_dark.b, 0.98f}, art::ember, art::amber, 0.0f, 8.0f};
    }

    // The rest of the screen (the 3D scene, the game's interface and the FarplaneUI windows under this one) darkens
    // as the expanded log opens. Drawn from inside the log's window, so it goes under the panel.
    void ChatModule::DimScreen(Context& ctx, host::Gui* gui, float sw, float sh, float eased)
    {
        gui->PushClipRect(ImVec2(0.0f, 0.0f), ImVec2(sw, sh), false);
        const Rgba dim{0.0f, 0.0f, 0.0f, 0.45f * eased};
        if (ctx.white != nullptr)
            ui::ImageAt(gui, ctx.white, ImVec2(0.0f, 0.0f), ImVec2(sw, sh), ImVec2(0, 0), ImVec2(1, 1), dim);
        else
            ember::RoundRect(gui, ImVec2(0.0f, 0.0f), ImVec2(sw, sh), dim, Rgba{0, 0, 0, 0}, 0.0f, 0.0f);
        gui->PopClipRect();
    }

    // The tabs and lines, faded in once the panel has some room. They are measured only then: each width re-wraps them.
    void ChatModule::DrawExpandedContent(Context& ctx, host::Gui* gui, float sh, float eased)
    {
        const float alpha = std::clamp((eased - 0.35f) / 0.65f, 0.0f, 1.0f);
        if (alpha <= 0.0f)
            return;
        gui->PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        const bool base = ember::style::PushBase(gui, sh / 1080.0f);
        gui->PushFont(font_, fontSize_);
        DrawFullTabs(ctx, gui);
        DrawLines(ctx, gui, 1, 0.0f);
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->PopFont();
        ember::style::PopBase(gui, base);
        gui->PopStyleVar();
    }

    void ChatModule::RenderExpanded(Context& ctx, host::Gui* gui)
    {
        const float sw = ctx.layout.screenW > 1.0f ? ctx.layout.screenW : 1920.0f;
        const float sh = ctx.layout.screenH > 1.0f ? ctx.layout.screenH : 1080.0f;
        // Grows out of the chat window (ease-out); closing runs the same path back into it.
        const float eased = chatexpand::EaseOut(expandAnim_);
        const auto open   = chatexpand::ExpandedRect(sw, sh, inputOpen_, chatRect_);
        const auto r      = chatexpand::GrowRect(chatRect_, open, sh, eased);
        const ImVec2 pos(r.x, r.y), size(r.w, r.h);
        gui->SetNextWindowPos(pos, ImGuiCond_Always);
        gui->SetNextWindowSize(size, ImGuiCond_Always);
        // The window's own background stays clear: the dim has to go under the panel, and both are drawn here.
        const ExpandedStyle look = ExpandedLook();
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(look.padX, 6.0f));
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(Rgba{0, 0, 0, 0}));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(Rgba{0, 0, 0, 0}));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(look.text));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowRounding, look.radius);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse;
        if (gui->Begin("##fpui_chat_full", nullptr, flags))
        {
            if (expandDim_)
                DimScreen(ctx, gui, sw, sh, eased);
            ember::RoundRect(gui, pos, size, look.panel, look.edge, look.radius, 1.0f);
            DrawExpandedContent(ctx, gui, sh, eased);
        }
        gui->End();
        gui->PopStyleVar(3);
        gui->PopStyleColor(3);
    }

    // After F (or numpad +), until Enter or the window runs out: what the next key does, over the chat window.
    void ChatModule::RenderLogHint(Context& ctx, host::Gui* gui)
    {
        const ULONGLONG now = ::GetTickCount64();
        if (!blockF_ || logArmUntil_ == 0 || now > logArmUntil_ || logExpanded_ || chatRect_.w < 1.0f)
            return;
        const float s = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
        const ExpandedStyle look = ExpandedLook();
        const char* hint = "Enter: expand the log      F / +: status icons";
        const ImVec2 pad(8.0f * s, 4.0f * s);
        const ImVec2 textSize = gui->CalcTextSize(hint);
        const ImVec2 size(textSize.x + pad.x * 2.0f, textSize.y + pad.y * 2.0f);
        const ImVec2 pos(chatRect_.x, std::max(0.0f, chatRect_.y - size.y - 4.0f * s));
        gui->SetNextWindowPos(pos, ImGuiCond_Always);
        gui->SetNextWindowSize(size, ImGuiCond_Always);
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(Rgba{0, 0, 0, 0}));
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
        if (gui->Begin("##fpui_chat_loghint", nullptr, f))
        {
            ember::RoundRect(gui, pos, size, look.panel, look.edge, look.radius * 0.5f, 1.0f);
            ember::Text(gui, ImVec2(pos.x + pad.x, pos.y + pad.y), look.text, hint);
        }
        gui->End();
        gui->PopStyleColor();
        gui->PopStyleVar(2);
    }

    void ChatModule::PaintFullLog(Context& ctx, host::Gui* gui)
    {
        if (!show_)
        {
            expandAnim_ = 0.0f;
            return;
        }
        // The client's own open and close. A rising edge jumps to the latest line.
        if (mod::gameLog.known)
        {
            const bool was = logExpanded_;
            logExpanded_   = mod::gameLog.open || logForced_;
            if (logExpanded_ && !was)
                JumpLog();
        }
        RenderLogHint(ctx, gui);
        // A dialog covers the log: it folds away, and comes back when the dialog closes.
        const bool want     = logExpanded_ && !BlocksFullLog(mod::TopMenuName());
        const ULONGLONG now = ::GetTickCount64();
        const float dt      = expandAnimAt_ != 0 ? static_cast<float>(now - expandAnimAt_) / 1000.0f : 0.0f;
        expandAnimAt_       = now;
        expandAnim_         = chatexpand::StepExpand(expandAnim_, want, dt, expandAnimate_);
        if (expandAnim_ <= 0.0f)
            return;
        RenderExpanded(ctx, gui);
    }

    // The game opened its own input bar while the input line could take it: gameinput::Redirect closes the game input bar with
    // Escape and opens the input line with the bar's text ("/tell Name " from a search result).
    void ChatModule::RedirectGameInput(Context& ctx, host::Chat* cm, bool barOpen)
    {
        std::string text;
        if (barOpen && !gameInputRedirect_.Busy())
            if (const char* raw = cm->GetInputTextRaw(); raw != nullptr && raw[0] != '\0')
                for (const auto& segs : chat::Decode(cm, raw))
                    text += chat::PlainText(segs);
        const bool enterHeld = (::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
        // A text field a game menu opened (a macro book's name, a search) is the game's. A bar opened from the field
        // (no menu up the frame before) is chat, and so is one a menu filled with a chat command ("/tell name" from
        // a search result): those move to the input line.
        if (!barOpen)
            menuBeforeBar_ = mod::TopMenuName();
        const bool chat   = menuBeforeBar_.empty() || (!text.empty() && text[0] == '/');
        const bool usable = LineUsable() && !inputOpen_ && chat;
        const bool wasBusy   = gameInputRedirect_.Busy();
        // nativeSeen_ still holds last frame's state here, so each of these fires once per change.
        if (barOpen && !nativeSeen_ && !wasBusy)
        {
            const char* kind = "other text";
            if (text.empty())
                kind = "empty";
            else if (text.rfind("/tell ", 0) == 0)
                kind = "a tell";
            TraceLine("redirect: game input bar opened (%zu chars, %s), input line %s%s%s", text.size(), kind,
                usable ? "usable: redirecting" : "not usable: left alone", menuBeforeBar_.empty() ? "" : "; opened from menu ",
                menuBeforeBar_.c_str());
        }
        if (!barOpen && nativeSeen_ && wasBusy)
            TraceLine("redirect: game input bar closed%s", enterHeld ? "; waiting for Enter to come up" : "");
        const auto a = gameInputRedirect_.Step(::GetTickCount64(), barOpen, usable, text, enterHeld);
        if (a.key != gameinput::Key::None)
            TraceLine("redirect: Escape %s", a.key == gameinput::Key::EscapeDown ? "down" : "up");
        if (a.clearGameBar)
            cm->SetInputText("");
        if (a.key != gameinput::Key::None)
        {
            INPUT in{};
            in.type       = INPUT_KEYBOARD;
            in.ki.wScan   = gameinput::kDikEscape;
            in.ki.dwFlags = KEYEVENTF_SCANCODE | (a.key == gameinput::Key::EscapeUp ? KEYEVENTF_KEYUP : 0u);
            ::SendInput(1, &in, sizeof(in));
        }
        if (a.restoreGameBar)
        {
            TraceLine("redirect: the game input bar did not close; its text is put back");
            cm->SetInputText(a.text.c_str());
            ctx.Print("FarplaneUI: the game's chat input didn't close, so it stays open (type there; Enter sends).");
        }
        if (a.openLine)
        {
            TraceLine("redirect: input line opened (%zu chars)", a.text.size());
            OpenInput(a.text);
        }
    }

    // The player's own status icons, as the game holds them (32 slots).
    auto ChatModule::HasStatusIcons(void) const -> bool
    {
        auto* mm     = core_ != nullptr ? core_->GetMemoryManager() : nullptr;
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        return player != nullptr && chatexpand::AnyStatusIcon(player->GetStatusIcons(), 32);
    }

    // F, F: sends the game the F taps chatexpand::StatusTaps asks for, then F is ours again. The status module
    // cancels the buff the game's cursor is on when Enter is pressed.
    void ChatModule::StepStatusKeys(void)
    {
        if (!statusTaps_.Active())
            return;
        DWORD pid = 0;
        ::GetWindowThreadProcessId(::GetForegroundWindow(), &pid);
        const bool focused   = pid == ::GetCurrentProcessId();
        const bool fHeld     = (::GetAsyncKeyState(static_cast<int>(statusTaps_.key)) & 0x8000) != 0;
        const bool buffMenu  = mod::TopMenuName() == chatexpand::kStatusIconMenu;
        const auto key       = statusTaps_.Step(::GetTickCount64(), focused, inputOpen_, fHeld, buffMenu);
        if (key == chatexpand::KeyEvent::None)
            return;
        INPUT in{};
        in.type       = INPUT_KEYBOARD;
        in.ki.wScan   = chatexpand::kDikF;
        in.ki.dwFlags = KEYEVENTF_SCANCODE | (key == chatexpand::KeyEvent::Up ? KEYEVENTF_KEYUP : 0u);
        ::SendInput(1, &in, sizeof(in));
    }

    void ChatModule::Render(Context& ctx, host::Gui* gui)
    {
        StepStatusKeys();
        mod::chatLine.usable = LineUsable();
        // The game's own input bar opened while ours was usable: nothing in the SDK closes it, so report what opened
        // it (the last key and the text the game put in it) once per opening, so that path can be caught.
        if (auto* cm = core_ != nullptr ? core_->GetChatManager() : nullptr)
        {
            const bool open = cm->IsInputOpen() != 0;
            RedirectGameInput(ctx, cm, open);
            if (open && !nativeSeen_ && LineUsable() && !gameInputRedirect_.Busy())
            {
                char key[64]{};
                const uint64_t ago = lastKeyAt_ != 0 ? ::GetTickCount64() - lastKeyAt_ : 0;
                if (lastKey_ != 0)
                {
                    char nm[32]{};
                    const LONG sc = static_cast<LONG>(::MapVirtualKeyA(lastKey_, MAPVK_VK_TO_VSC)) << 16;
                    if (::GetKeyNameTextA(sc, nm, sizeof(nm)) <= 0)
                        ::sprintf_s(nm, "0x%02X", lastKey_);
                    ::sprintf_s(key, "%s%s%s (vk 0x%02X)%s", lastKeyCtrl_ ? "Ctrl+" : "", lastKeyAlt_ ? "Alt+" : "", nm, lastKey_,
                        lastKeyBlocked_ ? ", already blocked by another plugin" : "");
                }
                std::string text;
                if (const char* raw = cm->GetInputTextRaw(); raw != nullptr && raw[0] != '\0')
                    for (const auto& segs : chat::Decode(cm, raw))
                        text += chat::PlainText(segs);
                ctx.Print(std::string("FarplaneUI: the game's chat input opened. Last key: ") + (lastKey_ != 0 ? key : "none seen") +
                          (lastKey_ != 0 ? ", " + std::to_string(ago) + " ms before" : "") + ". Text in it: " +
                          (text.empty() ? std::string("(empty)") : "\"" + text + "\"") + ".");
            }
            nativeSeen_ = open;
        }
        if (!show_)
        {
            DiscardInput();
            logExpanded_ = false;
            logForced_   = false;
            return;
        }
        // Experiment: hold the command menu's x copies (+0x3A, +0x52, +0x8C) every frame while it's open.
        if (holdMenuX_ >= 0 && mod::TopMenuName() == "menu    playermo")
            if (const uintptr_t o = mod::TopMenuObject(); o != 0)
                for (const uintptr_t off : {0x3Au, 0x52u, 0x8Cu})
                {
                    DWORD old = 0;
                    if (::VirtualProtect(reinterpret_cast<void*>(o + off), 2, PAGE_READWRITE, &old))
                    {
                        *reinterpret_cast<volatile int16_t*>(o + off) = static_cast<int16_t>(holdMenuX_);
                        ::VirtualProtect(reinterpret_cast<void*>(o + off), 2, old, &old);
                    }
                }
        // Step aside while a native game menu (command menu, trade, item lists...) is open: those draw
        // in the bottom-left where the docked chat sits, and ImGui always draws over the game UI.
        if (yieldToMenus_ && !inputOpen_)
        {
            const std::string menu = mod::TopMenuName();
            // The command menu and its lists are moved to their own frame when that's on.
            const bool moved = ctx.commandMenuMoved &&
                               (menu == "menu    playermo" || menu == "menu    magic" || menu == "menu    ability" || menu == "menu    magselec" ||
                                menu == "menu    abiselec" || menu == "menu    mount");
            if (!menu.empty() && !moved && MenuCoversChat(ctx, menu))
                return;
        }
        // The outer panel never scrolls (only the message log inside does): a wheel over the tabs used to
        // scroll the whole panel, pushing the tab row out and the lines over the frame.
        // The expanded log takes this window's place, as the game's does (it grows out of it and folds back in).
        // An open input line keeps the window; the expanded log then ends above it.
        if (expandAnim_ > 0.0f && !inputOpen_)
            return;
        auto p = mod::BeginPanel(ctx, gui, "##fpui_chat", nullptr, docked_, ctx.layout.chat, user_, locked_, opacity_, artFrame_,
            ImGuiWindowFlags_NoScrollWithMouse);
        if (p.open)
        {
            const ImVec2 dp = gui->GetWindowPos(), ds = gui->GetWindowSize();
            chatRect_           = chatexpand::Rect{dp.x, dp.y, ds.x, ds.y}; // where the expanded log grows from
            gui->SetScrollY(0.0f);
            gui->PushFont(font_, fontSize_); // nullptr = current font at our size (imgui 1.92 dynamic fonts)
            // Tabs (Ember: rounded pills; ember when active)
            if (ember::On())
            {
                const auto& t = ember::T();
                gui->PushFont(nullptr, std::max(10.0f, t.S(12)));
                gui->PushStyleVar(ImGuiStyleVar_FrameRounding, t.S(t.tabH) * 0.5f);
                gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
                gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(t.S(t.tabPadX), std::max(0.0f, (t.S(t.tabH) - gui->GetTextLineHeight()) * 0.5f)));
                for (size_t i = 0; i < tabs_.size(); ++i)
                {
                    const bool active = static_cast<int>(i) == activeTab_;
                    gui->PushStyleColor(ImGuiCol_Button, ToVec4(active ? t.ember : t.tabIdle));
                    gui->PushStyleColor(ImGuiCol_ButtonHovered, ToVec4(active ? t.ember : Rgba{t.ember.r, t.ember.g, t.ember.b, 0.45f}));
                    gui->PushStyleColor(ImGuiCol_ButtonActive, ToVec4(t.ember));
                    gui->PushStyleColor(ImGuiCol_Border, ToVec4(active ? Rgba{0, 0, 0, 0} : t.edgeDim));
                    gui->PushStyleColor(ImGuiCol_Text, ToVec4(active ? t.ivory : t.muted));
                    if (i > 0)
                        gui->SameLine(0.0f, t.S(t.tabGap));
                    gui->PushID(static_cast<int>(i));
                    if (gui->Button(tabs_[i].name.c_str()) && !active)
                    {
                        activeTab_ = static_cast<int>(i);
                        JumpLog();
                        PersistTab(ctx);
                    }
                    gui->PopID();
                    gui->PopStyleColor(5);
                }
                gui->PopStyleVar(3);
                gui->PopFont();
                gui->Dummy(ImVec2(0, t.S(2)));
            }
            else
            {
            gui->PushStyleColor(ImGuiCol_Tab, ToVec4(Rgba{art::navy.r, art::navy.g, art::navy.b, 0.8f}));
            gui->PushStyleColor(ImGuiCol_TabHovered, ToVec4(art::ember));
            gui->PushStyleColor(ImGuiCol_TabSelected, ToVec4(Rgba{art::ember.r, art::ember.g, art::ember.b, 0.85f}));
            gui->PushStyleColor(ImGuiCol_TabSelectedOverline, ToVec4(art::gold_hi));
            if (gui->BeginTabBar("##fpui_chat_tabs", ImGuiTabBarFlags_FittingPolicyScroll))
            {
                for (size_t i = 0; i < tabs_.size(); ++i)
                {
                    gui->PushID(static_cast<int>(i));
                    // First frame: open the saved tab. ImGui would select tab 0, which overwrote the saved
                    // activeTab_ (and marked the settings dirty) at every load.
                    const ImGuiTabItemFlags sel = !tabRestored_ && static_cast<int>(i) == activeTab_ ? ImGuiTabItemFlags_SetSelected : 0;
                    if (gui->BeginTabItem(tabs_[i].name.c_str(), nullptr, sel))
                    {
                        // Until the saved tab is the one showing, ImGui's own first pick is not a user click.
                        if (!tabRestored_)
                            tabRestored_ = static_cast<int>(i) == activeTab_;
                        else if (activeTab_ != static_cast<int>(i))
                        {
                            activeTab_ = static_cast<int>(i);
                            JumpLog();
                            PersistTab(ctx);
                        }
                        gui->EndTabItem();
                    }
                    gui->PopID();
                }
                gui->EndTabBar();
            }
            gui->PopStyleColor(4);
            }
            if (scrollLock_)
            {
                gui->SameLine();
                gui->TextColored(ToVec4(art::ember), "[scroll lock]");
            }

            const float inputH = !inputEnabled_ ? 0.0f : ember::On() ? ember::T().S(ember::T().inputH) + gui->GetStyle().ItemSpacing.y : gui->GetFrameHeightWithSpacing();
            DrawLines(ctx, gui, 0, inputH);
            if (inputEnabled_)
                RenderInput(ctx, gui);
            gui->PopFont();
        }
        mod::EndPanel(p, &user_, docked_, ctx, "chat");
    }
    auto ChatModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        if (mod::DockCommand(ctx, "chat", args, show_, docked_, locked_))
        {
            if (!show_)
                DiscardInput();
            return true;
        }
        const std::string sub = ui::Lower(args[0]);
        const std::string a1  = args.size() > 1 ? ui::Lower(args[1]) : std::string();
        int n = 0;
        float f = 0;
        if (sub == "menulog")
        {
            const bool want = ui::OnOff(a1, menuLog_.On());
            if (want && !menuLog_.On())
                lastMenuLine_.clear();
            ctx.Print(tracelog::Switch(menuLog_, want, tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_menu.log"),
                "Chat menu log", "Game menus, and whether the chat steps aside. /fpui chat menulog again to stop."));
            return true;
        }
        if (sub == "menu")
        {
            const std::string m = mod::TopMenuName();
            ctx.Print(m.empty() ? "Chat: no game menu open." : "Chat: open game menu is \"" + m + "\".");
            // "/fpui chat menu dump": the header's first 0x60 bytes as signed 16-bit values (offset: value),
            // to find the menu's on-screen position.
            // "/fpui chat menu set <hex offset> <value>": write one signed 16-bit value into the open
            // menu's header (experiment to find its position fields).
            // "/fpui chat menu obj set|dump ...": the same on the live menu object instead of its header.
            const bool obj = args.size() > 1 && ui::Lower(args[1]) == "obj";
            std::vector<std::string> a(args);
            if (obj)
                a.erase(a.begin() + 1);
            const uintptr_t target = obj ? mod::TopMenuObject() : mod::TopMenuHeader();
            if (a.size() > 3 && ui::Lower(a[1]) == "set")
                if (const uintptr_t h = target; h != 0)
                {
                    const auto off = static_cast<uintptr_t>(std::strtoul(a[2].c_str(), nullptr, 16));
                    const auto val = static_cast<int16_t>(std::atoi(a[3].c_str()));
                    if (off < 0xC0)
                    {
                        DWORD old = 0;
                        if (::VirtualProtect(reinterpret_cast<void*>(h + off), 2, PAGE_READWRITE, &old))
                        {
                            *reinterpret_cast<volatile int16_t*>(h + off) = val;
                            ::VirtualProtect(reinterpret_cast<void*>(h + off), 2, old, &old);
                            ctx.Print("Chat: wrote " + std::to_string(val) + " at +0x" + a[2] + ".");
                        }
                    }
                }
            // "/fpui chat menu hold <x>|off": keep the command menu's x pinned every frame (experiment).
            if (a.size() > 2 && ui::Lower(a[1]) == "hold")
            {
                holdMenuX_ = ui::Lower(a[2]) == "off" ? -1 : std::atoi(a[2].c_str());
                ctx.Print(holdMenuX_ < 0 ? "Chat: menu hold off." : "Chat: holding command menu x at " + std::to_string(holdMenuX_) + ".");
            }
            if (a.size() > 1 && ui::Lower(a[1]) == "dump")
                if (const uintptr_t h = target; h != 0)
                    for (int row = 0; row < (obj ? 8 : 4); ++row)
                    {
                        std::string line = "  ";
                        for (int i = 0; i < 12; ++i)
                        {
                            const int off = (row * 12 + i) * 2;
                            char b[24]{};
                            ::sprintf_s(b, "%02X:%d ", off, static_cast<int>(host::SafeRead<int16_t>(h + static_cast<uintptr_t>(off), static_cast<int16_t>(0))));
                            line += b;
                        }
                        ctx.Print(line);
                    }
            return true;
        }
        if (sub == "trace" || sub == "enterlog")
        {
            // /fpui chat trace [on|off]: what the chat window saw and decided (log keys, Enter, the redirect), never
            // what was typed. enterlog is the older name.
            ctx.Print(tracelog::Switch(trace_, ui::OnOff(a1, trace_.On()), tracelog::PathFor(ctx.core->GetInstallPath(), "chat"), "Chat trace",
                "Reproduce the problem, then /fpui chat trace off and send that file."));
            return true;
        }
        if (sub == "input")

        {
            inputEnabled_ = ui::OnOff(a1, inputEnabled_);
            if (!inputEnabled_)
                DiscardInput();
            ctx.Print(inputEnabled_ ? "FarplaneUI chat input ON (Space or / opens it; Ctrl+S say, Ctrl+T tell, Ctrl+P party, Ctrl+L linkshell, Ctrl+R reply)."
                                     : "FarplaneUI chat input OFF (the game input bar is used).");
        }
        else if (sub == "fkey")
        {
            blockF_ = ui::OnOff(a1, blockF_);
            ctx.MarkDirty();
            const std::string top = mod::TopMenuName();
            ctx.Print(blockF_ ? "FarplaneUI chat: F is kept from the game while no game menu is open (F or numpad + then Enter expands this log; the arrows, Page Up / Down, Home and End scroll it; Escape closes it; F, F or +, + goes to your status icons). "
                                "Game menu open now: " + (top.empty() ? std::string("none") : top) + "."
                              : "FarplaneUI chat: F goes to the game again (its log and status-icon navigation).");
        }
        else if (sub == "hidenative")
        {
            hideNative_ = ui::OnOff(a1, hideNative_);
            ctx.Print(hideNative_ ? "Native chat log hidden for lines this window kept. A line that is not kept stays in the game log. NPC dialogue 150/151 always passes." : "Native chat log shown.");
        }
        else if (sub == "timestamps" || sub == "ts")
        {
            if (a1 == "format" && args.size() > 2)
            {
                tsFormat_ = ui::Join(args, 2);
                ctx.Print("Timestamp format: " + tsFormat_);
            }
            else
            {
                timestamps_ = ui::OnOff(a1, timestamps_);
                ctx.Print(timestamps_ ? "Timestamps on." : "Timestamps off.");
            }
        }
        else if (sub == "opacity" && args.size() > 1 && ui::ParseFloat(args[1], f))
        {
            opacity_ = std::clamp(f, 0.0f, 1.0f);
            ctx.Print("Chat background opacity set.");
        }
        else if (sub == "font")
        {
            if (a1 == "size" && args.size() > 2 && ui::ParseFloat(args[2], f))
            {
                fontSize_ = std::clamp(f, 8.0f, 40.0f);
                ctx.Print("Chat font size set (applies now; a new TTF file needs a reload).");
            }
            else if (args.size() > 1)
            {
                fontFile_ = (a1 == "default") ? std::string() : ui::Join(args, 1);
                Direct3DInit(ctx);
                ctx.Print("Chat font: " + fontStatus_);
            }
            else
                ctx.Print("Chat font: " + fontStatus_ + ", size " + std::to_string(static_cast<int>(fontSize_)));
        }
        else if (sub == "scroll")
        {
            if (a1 == "lock" || a1 == "unlock")
                scrollLock_ = (a1 == "lock");
            else if (a1 == "auto")
                autoScroll_ = !autoScroll_;
            else
                JumpLog();
            ctx.Print(std::string("Scroll lock ") + (scrollLock_ ? "on" : "off") + ", auto-scroll " + (autoScroll_ ? "on" : "off") + ".");
            return true;
        }
        else if (sub == "copy")
        {
            const int count = (args.size() > 1 && ui::ParseInt(args[1], n)) ? n : 20;
            const std::string text = CopyTab(count);
            if (ctx.core != nullptr && host::GuiOf(ctx.core) != nullptr)
                WriteClipboardUtf8(text.c_str());
            ctx.Print("Copied " + std::to_string(count) + " lines of the current tab to the clipboard.");
            return true;
        }
        else if (sub == "clear")
        {
            lines_.clear();
            ctx.Print("Chat history cleared.");
            return true;
        }
        else if (sub == "history" && args.size() > 1 && ui::ParseInt(args[1], n))
        {
            history_ = std::clamp(n, 100, 20000);
            ctx.Print("History: " + std::to_string(history_) + " lines.");
        }
        else if (sub == "tab")
        {
            // /fpui chat tab list | add <name> <cat,cat|*> | del <name> | set <name> <cat,...> | reset
            if (a1 == "list" || a1.empty())
            {
                ctx.Print("Tabs: " + TabsToString());
                std::string cats;
                for (const auto* c : chat::kCatNames)
                    cats += (cats.empty() ? "" : ", ") + std::string(c);
                ctx.Print("Categories: " + cats + " (* = all)");
                return true;
            }
            if (a1 == "reset")
                DefaultTabs();
            else if ((a1 == "add" || a1 == "set") && args.size() > 3)
            {
                const std::string name = args[2];
                Tab t{name, 0};
                std::vector<Tab> keep = tabs_;
                TabsFromString(name + ":" + args[3]);
                t.mask = tabs_.front().mask;
                tabs_  = keep;
                auto it = std::find_if(tabs_.begin(), tabs_.end(), [&](const Tab& x) { return _stricmp(x.name.c_str(), name.c_str()) == 0; });
                if (it != tabs_.end())
                    it->mask = t.mask;
                else
                    tabs_.push_back(t);
            }
            else if (a1 == "del" && args.size() > 2)
            {
                const std::string name = args[2];
                std::erase_if(tabs_, [&](const Tab& x) { return _stricmp(x.name.c_str(), name.c_str()) == 0; });
                if (tabs_.empty())
                    DefaultTabs();
            }
            else
            {
                ctx.Print("Usage: /fpui chat tab list | add <name> <cat,cat|*> | set <name> <cats> | del <name> | reset");
                return true;
            }
            activeTab_ = std::clamp(activeTab_, 0, static_cast<int>(tabs_.size()) - 1);
            ctx.Print("Tabs: " + TabsToString());
        }
        else if (sub == "color")
        {
            ctx.Print("Chat colors follow the game's palette. Override a Font Colors line in Settings > Chat > Colors (per theme).");
            return true;
        }
        else if (sub == "frame")
        {
            artFrame_ = !artFrame_;
        }
        else if (sub == "expand" || sub == "fulllog")
        {
            if (!mod::gameLog.known)
            {
                logExpanded_ = !logExpanded_;
                logForced_   = logExpanded_;
                if (logExpanded_)
                    JumpLog();
                ctx.Print(logExpanded_ ? "Chat log expanded. Arrows, Page Up / Down, Home and End scroll it; Esc, or F then Enter, closes it." : "Chat log collapsed.");
                return true;
            }
            logForced_ = !logForced_;
            if (mod::gameLog.open && !logForced_)
                ctx.Print("The game still has the log open. Esc, or F then Enter, closes it.");
            else if (logForced_)
            {
                JumpLog();
                ctx.Print("Chat log expanded. Arrows, Page Up / Down, Home and End scroll it; Esc, or F then Enter, closes it.");
            }
            else
                ctx.Print("Chat log collapsed.");
            return true;
        }
        else
        {
            ctx.Print("/fpui chat [show|hide|dock|undock|lock|unlock] | hidenative [on|off] | ts [on|off|format <strftime>] | "
                      "opacity <0-1> | font <file.ttf|default> | font size <n> | scroll [lock|unlock|auto] | copy [n] | clear | "
                      "history <n> | tab ... | frame | expand");
            return true;
        }
        ctx.MarkDirty();
        return true;
    }

    void ChatModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        const Palette& c = *ctx.palette;
        bool ch = false;
        cfg::Grid g(gui, ctx);
        switch (ctx.settingsSection)
        {
        case 0: // General
        {
            mod::DockSettings(g, ctx, show_, docked_, locked_);
            ch |= g.Toggle("Hide native chat log", "Hides a kept line from the game log once the game's Chat Filters were read. Until that read lands, the native log stays up. NPC dialogue always passes.", hideNative_);
            ch |= g.Toggle("FarplaneUI input line", "Type into FarplaneUI's own input line instead of the game's.", inputEnabled_);
            ch |= g.Toggle("F keeps the game's log away", "F (or numpad +) no longer wakes the game's chat log over this window. F then Enter "
                                                         "opens this window's expanded log; the arrows, Page Up / Down, Home and End scroll "
                                                         "it, and Escape closes it. F, F (or +, +) still reaches your "
                                                         "status icons (Enter cancels a buff). Off gives F back to the game (its log and "
                                                         "status-icon navigation).", blockF_);
            ch |= g.Toggle("Expanded log animation", "The expanded log grows out of this window and folds back into it. Off: it opens "
                                                     "and closes at once.", expandAnimate_);
            ch |= g.Toggle("Dim behind the expanded log", "Darkens the rest of the screen while the expanded log is open.", expandDim_);
            bool kc = g.Toggle("Space opens input", "Space opens the input line.", keySpace_);
            kc |= g.Toggle("/ opens input", "Slash opens the input line, prefilled with /.", keySlash_);
            if (kc)
            {
                openKeys_.clear();
                if (keySpace_) openKeys_ += "space,";
                if (keySlash_) openKeys_ += "slash,";
                if (!openKeys_.empty()) openKeys_.pop_back();
                ch = true;
            }
            ch |= g.Toggle("Art frame", "Draw the ornate art-kit frame around the chat.", artFrame_);
            ch |= g.Toggle("Make room for game menus", "Hide the chat while a game menu (command menu, trade...) is open so it shows.", yieldToMenus_);
            break;
        }
        case 1: // Text
        {
            ch |= g.Toggle("Timestamps", "Prefix each line with the time.", timestamps_);
            ch |= g.Slider("Font size", "Chat text size.", fontSize_, 8.0f, 40.0f, "%.0f");
            ch |= g.Slider("Line spacing", "Extra pixels between chat lines (wrapped lines stay tight).", lineGap_, 0.0f, 12.0f, "%.0f");
            ch |= g.Slider("Background opacity", "Opacity of the chat background.", opacity_, 0.0f, 1.0f, "%.2f");
            ch |= g.Slider("History lines", "How many lines are kept for scrollback.", history_, 100, 20000);
            ch |= g.Toggle("Auto-scroll", "Follow new lines as they arrive.", autoScroll_);
            g.Toggle("Scroll lock", "Hold the current scroll position.", scrollLock_);
            g.Info("Font", fontStatus_.c_str());
            g.Free();
            char ts[64]{};
            ::strncpy_s(ts, tsFormat_.c_str(), _TRUNCATE);
            gui->PushItemWidth(160);
            if (gui->InputText("Timestamp format (strftime)", ts, sizeof(ts)))
            {
                tsFormat_ = ts;
                ch        = true;
            }
            gui->PopItemWidth();
            gui->TextDisabled("F, then Enter, opens the expanded log, the same way the game does. Esc closes it. /fpui chat expand toggles it.");
            gui->TextDisabled("Change the TTF with /fpui chat font <file.ttf> (from resources\\farplaneui\\fonts).");
            break;
        }
        case 2: // Tabs
        {
            g.Free();
            if (gui->BeginTable("##fpui_tabs", chat::kCatCount + 1, ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit, ImVec2(0, 220)))
            {
                gui->TableSetupColumn("Tab");
                for (const auto* nm : chat::kCatNames)
                    gui->TableSetupColumn(nm);
                gui->TableHeadersRow();
                for (size_t t = 0; t < tabs_.size(); ++t)
                {
                    gui->TableNextRow();
                    gui->TableSetColumnIndex(0);
                    gui->TextUnformatted(tabs_[t].name.c_str());
                    for (int k = 0; k < chat::kCatCount; ++k)
                    {
                        gui->TableSetColumnIndex(k + 1);
                        bool on = (tabs_[t].mask & (1u << k)) != 0;
                        gui->PushID(static_cast<int>(t * 64 + static_cast<size_t>(k)));
                        if (gui->Checkbox("##c", &on))
                        {
                            tabs_[t].mask = on ? (tabs_[t].mask | (1u << k)) : (tabs_[t].mask & ~(1u << k));
                            ch            = true;
                        }
                        gui->PopID();
                    }
                }
                gui->EndTable();
            }
            gui->TextDisabled("Add/remove tabs: /fpui chat tab add <name> <cats|*>, /fpui chat tab del <name>");
            break;
        }
        default: // Colors
        {
            (void)c;
            // Per dock theme. With no colour set, a line keeps the game's (its Config > Font Colors).
            const auto theme = ember::CurrentDockTheme();
            char title[64]{};
            ::sprintf_s(title, "Font colors: %s theme", theme == ember::DockTheme::Modern ? "Modern" : "Ember");
            g.Section(title);
            for (int i = 0; i < chatcolours::kCount; ++i)
            {
                const chatcolours::Line& line = chatcolours::kLines[i];
                Rgba game{1.0f, 1.0f, 1.0f, 1.0f}; // the client's white when it has no colour for this line
                GameColour(line.mode, game);
                ch |= g.Color(line.label, "Default: the game's colour for this line.",
                    colours_[static_cast<size_t>(theme)][static_cast<size_t>(i)], game, "Game");
            }
            break;
        }
        }
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
