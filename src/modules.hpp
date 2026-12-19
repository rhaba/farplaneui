/**
 * Farplane UI - built-in modules.
 */

#ifndef FARPLANEUI_MODULES_HPP_INCLUDED
#define FARPLANEUI_MODULES_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "chatparse.hpp"
#include "chatinput.hpp"
#include "chatexpand.hpp"
#include "tracelog.hpp"
#include "onoff.hpp"
#include "gameinput.hpp"
#include "modules/chatclient.hpp"
#include "chatcolours.hpp"
#include "ember.hpp"

#include <set>
#include "mask.hpp"
#include "invorder.hpp"
#include "killcount.hpp"
#include "mobdb.hpp"
#include "phtimers.hpp"
#include "panelkeys.hpp"
#include "platetext.hpp"
#include "module.hpp"
#include "chatowner.hpp"
#include "copyimage.hpp"
#include "poolact.hpp"
#include "notify_resync.hpp"
#include "settings.hpp"

#include <array>
#include <ctime>
#include <memory>
#include <deque>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace farplaneui
{
    // The bottom UI mask (port of farplaneui.lua). Also owns the global [settings] (theme etc.).
    // The host forwards the Direct3D draw hooks to it directly (it must draw under the game UI).
    // How a dockable panel ships: docked or free, locked or not, and its free-floating place (used once undocked).
    struct DockDefaults
    {
        bool docked{true}, locked{false};
        Rect user{};
    };
    // Reset layout: the panel shown, and as it ships.
    inline void ResetDock(const DockDefaults& d, bool& show, bool& docked, bool& locked, Rect& user)
    {
        show   = true;
        docked = d.docked;
        locked = d.locked;
        user   = d.user;
    }

    namespace cfg
    {
        class Grid; // cfgui.hpp
    }

    class MaskModule final : public IModule
    {
    public:
        Settings settings{};
        Mask mask{};
        int theme{kDefaultTheme};
        bool hidden{false};

        auto Name(void) const -> const char* override { return "mask"; }
        auto Title(void) const -> const char* override { return "Background & mask"; }
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"Background", "General", "Size"}; }
        void Direct3DInit(Context& ctx) override;
        void Release(void) override { mask.Release(); }
        void Render(Context& ctx, host::Gui* gui) override; // setup label
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        // Band edges for the layout without drawing.
        void Band(float& top, float& bottom) const;
        void SetTheme(int index);
        void Report(Context& ctx) const;
        // Rows on the host's Theme & Layout settings page.
        void ThemeSetting(cfg::Grid& g, Context& ctx);
        void ResetLayoutSetting(cfg::Grid& g, Context& ctx);

    private:
        // Settings' Reset layout: armed by the first click until this time (seconds), reset by the second.
        static constexpr double kResetConfirmSeconds = 4.0;
        double resetArmedUntil_{0.0};
    };

    class PartyModule final : public IModule
    {
        static constexpr DockDefaults kDock{true, false, {1500, 700, 300, 280}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        Rect user_{kDock.user};
        bool buffs_{true}, footer_{true};
        int buffShown_{8}; // buff and debuff icons beside each name; 0 hides the lane
        struct RowPos
        {
            uint32_t slot, serverId;
            float y, h;
        };
        std::vector<RowPos> rowsY_; // member rows this frame (buff icons line up with them)
        float panelX_{0};
        double testUntil_{0}; // /fpui party test: sample party until this time
        void RenderBuffs(Context& ctx, host::Gui* gui);
        void RenderEmber(Context& ctx, host::Gui* gui);
        void RenderFxLane(Context& ctx, host::Gui* gui, bool demo);
        void NoteBuffSlots(void) const;
        std::unordered_map<uint16_t, double> fxMax_; // your effects: longest time left seen (= full duration)
        int popMember_{-1}, popHoverMember_{-1};     // +N popup
        double popHoverSince_{0}, popLast_{0};
        ImVec2 popA_{}, popB_{};
        // Party rows: HP ghost chunk per member (WIRING.md P4) and members that have shown MP this zone (P1).
        struct Ghost
        {
            float last{1.0f}, ghost{1.0f};
            double at{0};
        };
        std::unordered_map<uint32_t, Ghost> ghost_;
        std::set<uint32_t> mpSeen_;
        uint16_t ghostZone_{0xFFFF};
        tracelog::Trace petLog_;  // /fpui party petlog: logs\farplaneui_pet.log
        std::string lastPetLine_;
        // Cast bars in the job line (dock wiring P9): what each member is casting / just used, from action packets.
        struct Cast
        {
            std::string name;
            Rgba color{1, 1, 1, 1};
            double start{0}, dur{0}, endedAt{0};
            int state{0}; // 0 casting, 1 completed, 2 interrupted, 3 ability / weapon skill (instant)
        };
        std::unordered_map<uint32_t, Cast> casts_; // member server id -> cast
        bool castBars_{true};
        void DrawCast(Context& ctx, host::Gui* gui, const Cast& cs, float x, float y, float w, float a, double now);

    public:
        auto Name(void) const -> const char* override { return "party"; }
        auto Title(void) const -> const char* override { return "Party"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        auto Shown(void) const -> bool { return show_; }
        // Icons the dock should reserve beside party names. 0 when buffs are off. Readable before Frame.
        static auto BuffSlots(void) -> int;
        // Rows the party drew last frame (members and a pet), 1..6: the Modern layout's party frame height.
        static auto Rows(void) -> int;
        // Shown and docked last frame: only then does the Modern layout give the party its own frame.
        static auto Framed(void) -> bool;
        void Toggle(Context& ctx) { show_ = !show_; ctx.MarkDirty(); }
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    class ChatModule final : public IModule
    {
    public:
        struct Line
        {
            uint64_t seq{0};
            std::time_t time{0};
            int32_t mode{0};
            chat::Cat cat{chat::Cat::System};
            std::vector<chat::Segment> segs;
            std::string plain;
            // Two caches: the chat window and the expanded log wrap at different widths.
            mutable float height{-1.0f}, heightWrap{0.0f};
            mutable float heightExpanded{-1.0f}, heightExpandedWrap{0.0f};
        };
        struct Tab
        {
            std::string name;
            uint32_t mask{0}; // bit per chat::Cat
        };

    private:
        std::deque<Line> lines_;
        std::deque<std::pair<std::string, ULONGLONG>> npcRecent_; // recent NPC/system text (dialogue 5 s, other bursts 0.4 s)
        uint64_t seq_{0};
        std::vector<Tab> tabs_;
        int activeTab_{0};
        bool tabRestored_{false}; // classic tab bar: the saved tab was selected once (else ImGui picks tab 0)
        ImFont* font_{nullptr};
        ImFont* cjkFont_{nullptr}; // a Windows CJK face; Inter has no kana or han glyphs
        std::string fontStatus_{"default font"};
        std::string cjkStatus_;

        // settings
        static constexpr DockDefaults kDock{true, false, {20, 700, 700, 260}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        bool hideNative_{true}; // default ON (user: hide replaced native UI on load)
        bool timestamps_{true};
        std::string tsFormat_{"[%H:%M]"};
        bool autoScroll_{true};
        bool scrollLock_{false};
        float opacity_{0.0f}; // window bg over the mask (0 = the mask shows through)
        float fontSize_{16.0f};
        float lineGap_{2.0f}; // pixels between chat lines
        std::string fontFile_{"Inter-Medium.ttf"};
        int history_{2000};
        bool artFrame_{true};
        Rect user_{kDock.user};
        bool scrollToBottom_{false}; // dock log: jump to the bottom once
        bool jumpExpanded_{false};       // expanded log: same jump, so one window does not eat the other's
        bool logExpanded_{false};    // expanded log is up (the game opened its game log, or /fpui chat expand)
        bool logForced_{false};      // /fpui chat expand, kept while the game's log is closed
        ULONGLONG logArmUntil_{0};   // fallback chord only, until fulllog's visibility has been read
        // Expanded log keys: Up / Down scroll a line, Page Up / Down a page, Home the top, End the latest line.
        chatexpand::ScrollQueue expandedScroll_;
        auto OwnsScrollKeys(void) const -> bool;
        // The expanded log grows out of the chat window and shrinks back into it (expandAnim_ 0..1), with the
        // rest of the screen dimmed behind it. [chat] expand_anim / expand_dim turn either off.
        bool expandAnimate_{true};
        bool expandDim_{true};
        float expandAnim_{0.0f};
        ULONGLONG expandAnimAt_{0};
        chatexpand::Rect chatRect_; // the chat window as last drawn (where the animation starts)

        // FarplaneUI chat input line (v0.3.3)
        bool inputEnabled_{true};
        bool inputAvailable_{false}; // host rendering availability; false before login or after a fault
        bool yieldToMenus_{true}; // hide while a native game menu covers the chat
        tracelog::Trace menuLog_; // /fpui chat menulog: logs\farplaneui_menu.log
        std::string lastMenuLine_;
        auto MenuCoversChat(Context& ctx, const std::string& menu) -> bool;
        int holdMenuX_{-1};       // experiment: pin the command menu x (-1 = off)
        chatowner::CloseKey closeKey_; // the Enter / Escape that closed the input line or toggled the expanded log, ours while held
        // /fpui chat trace (or enterlog): log keys, Enter paths and the redirect, to logs\farplaneui_chat_trace.log.
        tracelog::Trace trace_;
        static void TraceLine(const char* fmt, ...);
        bool inputOpen_{false};
        bool inputFocus_{false};
        bool wantsKeys_{false}; // game keys are blocked only while this is set
        bool inputCursorEnd_{false}; // drop ImGui's select-all on focus so the prefilled "/" survives
        int inputUnfocusedFrames_{0};  // watchdog: close the line if it never gets keyboard focus
        char inputBuf_[256]{};
        // The game's own chat box takes 120 bytes for the whole line, command included (the
        // default it gives its input line's maximum: FFXiMain rva 0x1ABBA4, read 2026-11-24). A
        // longer line handed to the game is dropped without a word, so ours stops there too. The
        // length is that of the line as the game gets it: its own encoding, an auto-translate
        // phrase as its 6-byte code.
        static constexpr int kGameLineMax = 120;
        int inputLength_{0}; // of the line being typed, for the counter
        // Shrink-to-fit bookkeeping. The text box keeps its own sideways scroll and only moves it
        // to follow the cursor, so once it has scrolled it stays scrolled even when the text fits
        // again. To bring it back, the cursor is parked at the start for one frame and returned
        // the next (scrollReset_: 2 = park, 1 = return).
        int scrollReset_{0}, scrollResetCursor_{0}, fitLastBytes_{0};
        bool fitOverflowed_{false};
        auto GameLength(std::string_view text) -> int;
        std::vector<std::string> inputHistory_;
        int historyPos_{-1};
        // Auto-translate completion (Tab): matches for the word before the cursor, the one shown, the line around it.
        std::vector<std::string> compList_;
        int compIndex_{0};
        std::string compHead_, compTail_; // line before / after the completed word
        std::string compAfter_;           // the line as our last Tab left it (another Tab then cycles)
        int compCursor_{0};
        std::string compNote_;            // message for the chat log (dictionary missing), printed by RenderInput
        void Complete(ImGuiInputTextCallbackData* d, int step = 0); // step 0: Tab (Shift goes back); +1/-1: Down/Up
        auto CompletionOpen(const ImGuiInputTextCallbackData* d) const -> bool;
        std::string openKeys_{"space,slash"};
        bool keyEnter_{false}, keySpace_{true}, keySlash_{true};
        bool nativeSeen_{false};
        // The game input bar, opened by the game (a search result's "send tell"), redirected to the input line.
        gameinput::Redirect gameInputRedirect_;
        void RedirectGameInput(Context& ctx, host::Chat* cm, bool barOpen);
        // Last key-down the keyboard hook saw: reported when the game's own input bar opens, to find what opened it.
        uint32_t lastKey_{0};
        uint64_t lastKeyAt_{0};
        bool lastKeyCtrl_{false}, lastKeyAlt_{false}, lastKeyBlocked_{false};
        void RenderNativeMirror(Context& ctx, host::Gui* gui);
        void ParseOpenKeys(void);
        void OpenInput(const std::string& text);
        void DiscardInput(void);
        void ObserveTell(int32_t mode, const char* message);
        host::Core* core_{nullptr};
        void RenderInput(Context& ctx, host::Gui* gui);
        static auto InputCallback(ImGuiInputTextCallbackData* d) -> int;
        static auto __stdcall KeyboardCallback(WPARAM w, LPARAM l, bool blocked) -> BOOL;
        static auto __stdcall DeviceStateCallback(LPDIRECTINPUTDEVICE8A device, DWORD size, LPVOID data) -> HRESULT;
        static auto __stdcall DeviceDataCallback(LPDIRECTINPUTDEVICE8A device, DWORD objectSize, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags, DWORD extra) -> HRESULT;
        auto LineUsable(void) const -> bool { return inputAvailable_ && inputEnabled_ && show_; }
        auto OwnsKeyboard(void) const -> bool;
        // DirectInput keys to clear so the client does not open its Ctrl+R tell bar under ours.
        auto HideTellReplyFromGame(void) const -> chatowner::TellHide;
        auto Keyboard(void) const -> chatowner::Answer;
        void PublishChat(void) const;
        static auto EnterBlocked(void) -> bool;
        // F wakes the game's own chat log (its scroll / status-icon navigation), drawn over this window. While
        // this window is shown and no game menu is open, F (no modifiers) is kept from the game and F then Enter /
        // Escape drive this window's expanded log instead ([chat] blockF, /fpui chat fkey on|off).
        bool blockF_{true};
        auto BlocksLogKey(void) const -> bool;
        // F twice (the second within the F-then-Enter window) is the game's way to its status-icon cursor, where
        // Enter cancels a buff. Neither real press reached the game, so two F taps are sent to it once the second
        // is released, and F passes to the game while they go.
        chatexpand::StatusTaps statusTaps_;
        void StepStatusKeys(void);
        auto HasStatusIcons(void) const -> bool;
        static auto EscapeBlocked(void) -> bool;
        // Last incoming tell sender, used to prefill our Ctrl+R reply field.
        chatinput::ReplyHistory tellHistory_;
        // Widescan levels (packet 0xF4), used when a check does not carry the mob's level. Cleared on zone.
        std::unordered_map<uint16_t, int> scanLevels_;
        // Mode chords pressed before ImGui's text callback (Ctrl+R reply, Ctrl+S/T/P/L).
        // A frame only applies a few; a full queue keeps the earliest presses.
        std::array<chatinput::Open, 4> pendingModes_{};
        unsigned pendingModeCount_{0};
        void QueueMode(chatinput::Open mode)
        {
            if (pendingModeCount_ >= pendingModes_.size())
                return;
            pendingModes_[pendingModeCount_++] = mode;
        }
        void ClearModes(void) { pendingModeCount_ = 0; }
        // One Ctrl+V / Shift+Insert. Applied from the text callback so it is not inserted twice.
        bool pasteQueued_{false};
        std::string pendingPaste_;
        void ClearQueuedPaste(void);
        void LoadCjkFont(host::Gui* gui);
        // Game palette and Chat Filters. A missed filter scan leaves the native log up.
        GameChat gameChat_;
        // The game menu on top the last frame its input bar was closed. A bar opened from a menu stays the game's.
        std::string menuBeforeBar_;
        // The player's Font Colors overrides, per dock theme. None set: the game's colour.
        std::array<std::array<ember::ColourSetting, chatcolours::kCount>, ember::kDockThemes> colours_{};
        // The client's colour for this chat mode, or for its Font Colors line's other mode.
        auto GameColour(unsigned mode, Rgba& out) const -> bool;
        // The override for this chat mode's Font Colors line in the current dock theme, if one is set.
        auto Override(unsigned mode, Rgba& out) const -> bool;
        bool gameChatTold_{false};
        bool gameChatFiltersAnnounced_{false};
        int gameChatTries_{0};
        std::string gameChatLastReport_; // the log gets a scan report only when it differs from the last one
        ULONGLONG gameChatTryAt_{0};
        void NoteGameChat(Context& ctx);

        void DefaultTabs(void);
        auto TabsToString(void) const -> std::string;
        void TabsFromString(const std::string& s);
        // bit 0 = a line was stored, bit 1 = an NPC repeat was dropped
        auto Remember(int32_t mode, const char* message) -> unsigned;
        auto Visible(const Line& l, const Tab& t) const -> bool;
        void JumpLog(void) { scrollToBottom_ = jumpExpanded_ = true; }
        // One chat/activeTab key. A full SaveAll rewrites the ini on Present and froze a tester for ~10 s.
        void PersistTab(const Context& ctx) const;
        // Fallback until fulllog's visibility has been read. TRUE when this key was the chord and the game must not see it.
        auto FullLogChord(WPARAM w, LPARAM l, bool blocked) -> bool;
        void DrawFullTabs(Context& ctx, host::Gui* gui);
        void DrawLines(Context& ctx, host::Gui* gui, int slot, float reserveH);
        void RenderExpanded(Context& ctx, host::Gui* gui);
        void RenderLogHint(Context& ctx, host::Gui* gui);
        struct ExpandedStyle
        {
            Rgba panel, edge, text;
            float radius{0.0f};
            float padX{8.0f};
        };
        static auto ExpandedLook(void) -> ExpandedStyle;
        static void DimScreen(Context& ctx, host::Gui* gui, float sw, float sh, float eased);
        void DrawExpandedContent(Context& ctx, host::Gui* gui, float sh, float eased);
        void DrawLine(host::Gui* gui, const Context& ctx, const Line& l, float wrapWidth);
        auto CopyTab(int maxLines) const -> std::string;

    public:
        auto Name(void) const -> const char* override { return "chat"; }
        auto Title(void) const -> const char* override { return "Chat"; }
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"General", "Text", "Tabs", "Colors"}; }
        void Initialize(Context& ctx) override;
        void Direct3DInit(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        // After every other panel, so the dock and the pop-outs do not cover the expanded log.
        void PaintFullLog(Context& ctx, host::Gui* gui);
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        auto IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        // Installs the game chat hooks and reads the game's chat filters. Not in Initialize: nothing is
        // patched in the client until the character is logged in (the host calls this then, and after a reset).
        void ArmGameChat(Context& ctx);
        // A line the game chat hooks already let the client finish.
        void AcceptGameLine(int32_t mode, const char* message);
        auto LineCount(void) const -> size_t { return lines_.size(); }
        auto HideNativeFlag(void) -> bool* { return &hideNative_; }
        // Suppression is safe only while the replacement is visible and its filters are ready.
        auto CanHideNative(void) const -> bool { return inputAvailable_ && show_ && hideNative_ && gameChat_.Filters(); }
        void SetInputAvailable(bool available);
    };

    // Skeleton: frame slot, zone id, player position/heading; optional calibrated PNG map.
    class MinimapModule final : public IModule
    {
        struct MapEntry
        {
            uint32_t zone{0}, floorId{0}, floorIndex{0}, flags{0}, datOffset{0};
            int scale{0}, keyOffset{0}, offsetX{0}, offsetY{0};
        };
        static constexpr DockDefaults kDock{true, false, {760, 760, 220, 220}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        float zoom_{1.0f};
        Rect user_{kDock.user};
        bool scanned_{false}, hasEntry_{false};
        uintptr_t table_{0}, floorFn_{0}, floorThis_{0};
        uint32_t curZone_{0xFFFFFFFFu};
        int32_t curFloor_{-1};
        int32_t floorSeen_{-1}; // candidate floor; SelectMap waits until it holds for two checks
        int floorSeenN_{0};
        ULONGLONG lastFloorCheck_{0};
        struct CachedDat
        {
            IDirect3DTexture8* tex{nullptr};
            UINT w{0}, h{0};
        };
        std::unordered_map<uint32_t, CachedDat> datCache_;
        MapEntry entry_{};
        IDirect3DTexture8* tex_{nullptr};    // current map (owned only when == datTex_)
        IDirect3DTexture8* datTex_{nullptr}; // texture decoded from a DAT (we release it)
        UINT texW_{0}, texH_{0};
        std::string source_, status_;
        IDirect3DTexture8* arrowTex_{nullptr}; // generated atlas of 64 pre-rotated player arrows
        bool enemies_{true};                   // draw nearby monsters as dots
        bool party_{true};                     // party (blue) and alliance (pale blue) members as dots
        bool npcs_{true};                      // NPCs / objects you can interact with as green dots
        // Ctrl + mouse wheel zoom: Ashita's mouse hook (works even when another window overlaps the map in
        // ImGui) adds notches here while the cursor is over the map; Render applies them.
        host::Core* core_{nullptr};
        Rect mapRect_{};
        DWORD mapRectAt_{0}; // GetTickCount when mapRect_ was last drawn
        float wheel_{0};
        double hoverAt_{0};
        ImVec2 hoverPos_{-1, -1};
        static auto __stdcall MouseCallback(uint32_t msg, WPARAM w, LPARAM l, bool blocked) -> BOOL;
        void Scan(Context& ctx);
        void BuildArrow(Context& ctx);
        auto ReadEntry(uint32_t i, MapEntry& e) const -> bool;
        auto CurrentFloor(float x, float y, float z) const -> int32_t;
        void SelectMap(Context& ctx, uint32_t zone, int32_t floor);
        auto LoadDat(Context& ctx, uint32_t fileId) -> bool;
        void Audit(Context& ctx); // /fpui minimap audit
        uint32_t entries_{0};     // map table pages up to the table's real end (found in Scan)
        int mapRetries_{0};       // loads retried for a zone whose page did not load
        ULONGLONG mapRetryAt_{0};
        bool allMaps_{true};      // the game's /map without the key items (allmaps technique)
        void ApplyAllMaps(Context& ctx);
        void RestoreAllMaps(void);
        void FreeMap(void);

    public:
        void Initialize(Context& ctx) override;
        void Release(void) override;
        auto Name(void) const -> const char* override { return "minimap"; }
        auto Title(void) const -> const char* override { return "Minimap"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    class InventoryModule final : public IModule
    {
        static constexpr DockDefaults kDock{true, false, {1100, 760, 200, 220}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        uint32_t bags_{0x1u | 0x20u | 0x40u | 0x80u | 0x100u}; // inventory, satchel, sack, case, wardrobe
        Rect user_{kDock.user};

    public:
        auto Name(void) const -> const char* override { return "inventory"; }
        auto Title(void) const -> const char* override { return "Inventory"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    class EquipModule final : public IModule
    {
        static constexpr DockDefaults kDock{true, false, {1700, 760, 180, 180}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        float cell_{40.0f};
        Rect user_{kDock.user};

    public:
        auto Name(void) const -> const char* override { return "equip"; }
        auto Title(void) const -> const char* override { return "Equipment"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        auto Cell(void) const -> float { return cell_; }
    };
    // Ctrl+I Items window and Ctrl+E Equipment window: our own windows instead of the game's menus.
    // Use, equip, move between bags, sort and drop, with drag and drop between the two windows (modules/invui.hpp).
    class ItemsModule final : public IModule
    {
        bool show_{false}, equipShow_{false};
        bool hotkeys_{true}; // Ctrl+I / Ctrl+E bound through Ashita while true
        bool bound_{false};
        host::Core* core_{nullptr}; // for Release(), which gets no Context
        Rect user_{560, 200, 420, 460};
        Rect equipUser_{1000, 200, 440, 300};
        uint32_t bag_{0};
        char search_[48]{};
        int pickSlot_{-1};      // Equipment window: the slot whose choices are listed
        // Drop confirmation: the item is checked again before anything is sent.
        uint32_t dropIndex_{0};
        uint16_t dropItem_{0};
        uint32_t dropCount_{0};
        bool dropRareAck_{false};
        std::array<invorder::Order, 18> order_{}; // per bag (invact::kBagCount): the game's display order

        void Bind(host::Core* core);
        void Unbind(void);
        void RenderItems(Context& ctx, host::Gui* gui);
        void RenderBag(Context& ctx, host::Gui* gui, uint32_t bag);
        void RenderItemMenu(Context& ctx, host::Gui* gui, uint32_t bag, uint32_t index, host::Item* item);
        void RenderDropConfirm(Context& ctx, host::Gui* gui);
        void RenderEquipment(Context& ctx, host::Gui* gui);

    public:
        auto Name(void) const -> const char* override { return "items"; }
        auto Title(void) const -> const char* override { return "Items & Equipment"; }
        void Initialize(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };
    // Hides native FFXI UI that FarplaneUI replaces; restores it on unload / toggle off.
    // Party/alliance frames + target frame: the primitive-visibility method of atom0s's official
    // Ashita addon "hideparty" (Ashita-v4beta/addons/hideparty). Chat log: see ChatModule.
    class NativeUiModule final : public IModule
    {
        bool hideParty_{true}, hideTarget_{false};
        bool scanned_{false}, found_{false};
        uintptr_t party0_{0}, party1_{0}, party2_{0}, target_{0};
        bool hideCompass_{true}, hideClock_{true}, hideBuffs_{true}, hideCastBar_{true};
        bool hideGauge_{true}, hideFullLog_{true};
        bool hideNetstat_{false}, hideTitle_{false}, hideHelp_{false};
        bool clockHidden_{false};
        uintptr_t compass_{0}, buffs_{0}, castbar_{0}, targetWin_{0}; // menu slots found by name
        uintptr_t gauge_{0}, fullLog_{0}, netstat_{0}, title_{0}, help_{0};
        uintptr_t compassByte_{0}; // code byte gating the native compass draw (1 = drawn, 0 = not); see mod_native.cpp
        uintptr_t manager_{0};     // game UI manager: live window list (for /fpui native windows | hidewin)
        std::vector<std::string> hideWins_; // extra live windows hidden by name ([native] hideWindows)
        // The game's chat input bar: live windows hidden by name while FarplaneUI's chat line is usable
        // ([native] hideInput / inputWindows). Names come from /fpui native inputwatch.
        std::vector<std::string> inputWins_;
        bool hideInput_{true}, inputHidden_{false};
        void ApplyInput(bool restore);
        // /fpui native inputwatch: for 2 minutes, report live windows that appear or go while the game's input opens.
        uint64_t watchUntil_{0};
        std::vector<std::string> watchPrev_, watchPrinted_; // last frame / last printed (changes settle 300 ms before printing)
        uint64_t watchChangedAt_{0};
        bool watchInputWas_{false}, watchPrintedOpen_{false};
        void Watch(Context& ctx);
        bool fishing_{false};  // fish on the line (status 57, or 38 on older clients)
        bool fishSplit_{true}; // while a fish is on the line, hide the bottom-right player frame and leave the fatigue gauge
        bool wasEnabled_{true};
        bool enabled_{true};   // master switch: /fpui native all on|off (off = the game UI is left alone)
        bool noTarget_{false}; // nothing targeted (shown by /fpui native)
        bool targetIsObject_{false}; // a door / counter etc. is targeted: the game's own target frame shows
        tracelog::Trace targetLog_;  // /fpui native targetlog: logs\farplaneui_target.log
        tracelog::Trace fishLog_;    // fish fights and gauge repairs, always on: logs\farplaneui_native.log (kept across sessions)
        void FishNote(const char* line);
        std::string lastTargetLine_;
        uint32_t status_{0};
        void ApplyLive(bool restoreAll);
        void ListWindows(Context& ctx);
        host::Core* core_{nullptr};
        void SetClock(bool hidden);
        uintptr_t chatWin1_{0}, chatWin2_{0}; // addresses of the code operands holding the window slots
        uintptr_t chatShow1_{0}, chatShow2_{0}; // immediates in the show routine (1 = draw the log this frame)
        bool chatFound_{false};
        bool chatAllowHide_{true};
        bool chatPinNew_{false}; // /fpui native chatpin new: show-byte patch + BeginScene pin (flashed the log)
        uint64_t fishStuckSince_{0}; // GetTickCount64 when +0x40 was first seen set outside fishing (0 = not set)
        bool fishRepairTold_{false};  // the stuck-bars chat line is printed once per session // false while the chat module is off: the native log must stay up
        bool* hideChat_{nullptr}; // ChatModule's flag (shown in this tab too)
        void Scan(Context& ctx);
        void Apply(bool restoreAll);

    public:
        explicit NativeUiModule(bool* hideChat) : hideChat_{hideChat} {}
        // Collapse the native log before the UI draw, and keep its show routine from
        // marking the windows visible while the native input is closed.
        // allowHide false puts the log's show bytes back and leaves it alone (chat module off or faulted).
        void PinChatBeforeDraw(bool allowHide);
        auto Name(void) const -> const char* override { return "native"; }
        auto Title(void) const -> const char* override { return "Native UI"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Release(void) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // World-space ground ring + facing arrow under the current target, and an HP bar near it.
    // Top-centre target bar: name (claim colour), level range, distance, HP, and mobdb data -
    // aggro/link/detection, damage weaknesses/resistances and status immunities.
    class TargetBarModule final : public IModule
    {
        static constexpr DockDefaults kDock{false, false, {-1, 18, 440, 96}}; // x < 0: centre on first use
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        bool showResists_{true}, showImmunities_{true};
        Rect user_{kDock.user};
        MobDb& db_{MobDb::Shared()};
        bool slim_{false}; // slim bar: name, HP and distance only (level / detection / resists move to the ring)
        int lines_{1}; // text lines the last target needed; extra lines grow the panel upward
        bool infoOpen_{false}; // mob info window (book on the end of the bar)
        ImVec2 infoPos_{-1, -1};
        int th_{0};            // treasure hunter level for drop rates
        void RenderInfo(Context& ctx, host::Gui* gui);
        // Empty: no target. Blocked: a target with no monster data (or an object). Known: opens the window.
        enum class InfoGate { Empty, Blocked, Known };
        // Book end-cap on the right of the bar. The hit rect is the whole cap.
        // A click toggles infoOpen_ only when the target is Known. Returns the screen x text must stay left of.
        auto InfoCaret(Context& ctx, host::Gui* gui, InfoGate gate) -> float;

    public:
        auto Name(void) const -> const char* override { return "targetbar"; }
        auto Title(void) const -> const char* override { return "Target Bar"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;

    private:
        void RenderTarget(Context& ctx, host::Gui* gui, uint32_t idx);
    };

    // Points strip (port of the points addon by Shinzaku, based on Byrthnoth's Pointwatch):
    // job/level, XP or LP, merits, XP/hr, chain + timer, CP/JP at 99.
    class PointsModule final : public IModule
    {
    public:
        struct Kill
        {
            double gap; // seconds since the previous kill of the same kind
            uint32_t value;
        };

    private:
        static constexpr DockDefaults kDock{true, false, {900, 600, 520, 46}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        Rect user_{kDock.user};
        std::vector<Kill> xpKills_, cpKills_;
        double lastXpKill_{0}, lastCpKill_{0};
        double xpChainEnd_{0}, cpChainEnd_{0};
        uint32_t xpChain_{0}, cpChain_{0};
        void ClearRates(void);
        void ResetRates(Context& ctx); // ClearRates, then a chat line saying so

    public:
        auto Name(void) const -> const char* override { return "points"; }
        auto SkipsInjectedPackets(void) const -> bool override { return true; } // counts XP / CP / kills
        auto Title(void) const -> const char* override { return "Points"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Strip centre. Resting: next HP/MP tick, MP (or HP) to full, last measured gains.
    // Engaged: next auto-attack swing, rounds since engaging, TP and seconds to 1000 TP.
    class TicksModule final : public IModule
    {
        static constexpr DockDefaults kDock{true, false, {900, 560, 260, 46}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        Rect user_{kDock.user};
        bool resting_{false};
        double startedAt_{0}, nextTick_{0};
        uint32_t ticks_{0}, lastHp_{0}, lastMp_{0}, lastHpGain_{0}, lastMpGain_{0};
        // Auto-attack, measured from our own melee rounds (action packet category 1).
        bool engaged_{false};
        uint32_t rounds_{0}, roundTp_{0};
        double lastRound_{0};
        std::deque<double> swingGaps_;
        std::deque<uint32_t> tpGains_;
        void RenderResting(Context& ctx, host::Gui* gui, const PillInner& in, float textTop, float& frac);
        void RenderAttack(Context& ctx, host::Gui* gui, const PillInner& in, float textTop, float& frac);

    public:
        auto Name(void) const -> const char* override { return "ticks"; }
        auto Title(void) const -> const char* override { return "Ticks / Auto-attack"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Event notifications left of the character: XP/LP/CP, items, gil, skill ups, key items,
    // treasure pool, party invitations and trade requests (with countdowns).
    class NotifyModule final : public IModule
    {
    public:
        struct Note
        {
            std::string text;
            Rgba color{1, 1, 1, 1};
            uint16_t itemId{0}; // icon (0 = none, 0xFFFF = gil)
            bool countdown{false};      // invitation / trade request: shows the time it arrived
            double born{0}, expires{0};
            int kind{0};                // 0 plain, 1 party / alliance invitation, 2 trade request
            std::string who, clock;     // the other player; "HH:MM" it arrived
        };

    private:
        static constexpr int kTypes = 8;
        enum { kXpType, kItemType, kGilType, kSkillType, kKeyType, kTreasureType, kInviteType, kTradeType };
        static constexpr const char* kTypeKeys[kTypes]   = {"xp", "items", "gil", "skills", "keyitems", "treasure", "invites", "trades"};
        static constexpr const char* kTypeTitles[kTypes] = {"Experience", "Items", "Gil", "Skill ups", "Key items", "Treasure pool",
            "Party invitations", "Trade requests"};
        static constexpr const char* kTypeDescs[kTypes] = {"XP, limit and capacity points gained.", "Items added to any bag.",
            "Gil gained or spent.", "Combat, magic and crafting skill ups.", "Newly obtained key items.", "New items in the treasure pool.",
            "Party and alliance invitations; closes when you join (or after 90s).", "Incoming trade requests; closes when answered (or after 30s)."};
        bool show_{true};
        bool on_[kTypes]{true, true, true, true, true, true, true, true};
        float lifetime_{6.0f}, offsetX_{0.0f}, offsetY_{0.0f};
        int maxRows_{8};
        std::deque<Note> notes_;
        std::unordered_map<uint16_t, uint32_t> counts_;
        uint32_t lastGil_{0};
        double lastScan_{0};
        // Bags are being resent (zone in / login). Items that appear while this is on are the
        // inventory streaming in, not newly obtained items. See notify_resync.hpp.
        notify::Resync resync_{};
        // logs\farplaneui_notify.log: what happened in the two minutes after each zone-in (when
        // the bags were reported finished, and any item announced). Rewritten at each zone-in.
        tracelog::Trace zoneLog_; // logs\farplaneui_notify.log: one zone's bag resync (emptied each zone)
        int zoneLogLines_{0};
        void ZoneLog(Context& ctx, const char* format, ...);
        // The plugin only hands packets and frames to modules once the player is logged in, which
        // is after the login's own zone-in packet has gone by. So the first frame also starts the
        // quiet period (seen 2026-11-24: no 0x00A ever reached this module at login).
        bool started_{false};
        void BeginBagLoad(Context& ctx, const char* why);
        void Push(Note n);

    public:
        auto Name(void) const -> const char* override { return "notify"; }
        auto Title(void) const -> const char* override { return "Notifications"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        auto IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Timers in the tTimers "classic" look (Farplane IX skin): your ability / spell recasts, party members'
    // job ability recasts (from action packets; port of the tTimers party fork), party buffs, and placeholder
    // respawns (phtimers.hpp), each its own stack.
    class RecastModule final : public IModule
    {
        struct Timer
        {
            std::string name, tooltip;
            double left{0}, total{0}, created{0}, done{0}; // done: when it finished (0 = running)
            uint32_t icon{0};                              // id | main job << 16
            bool spell{false}, seen{false};
        };
        struct PartyTimer
        {
            std::string member, ability, tooltip;
            uint32_t recastId{0}, job{0};
            double expires{0}, total{0};
        };
        struct Group
        {
            float x, y, scale;
            int maxRows;
            bool enabled{true}, bottom{true}, countDown{false}, reverse{false};
        };
        struct Row
        {
            const std::string *name, *tooltip;
            IDirect3DTexture8* icon;
            double left, total;
            bool done;
        };
        bool show_{true}, abilities_{true}, spells_{true}, tenths_{true}, animate_{true}, tooltips_{true}, locked_{true};
        int look_{0}; // bar look: 0 Farplane IX (tTimers skin), 1 the Bar Styles setting
        bool party_{true}, partySelf_{false}, partyAlliance_{false}, memberName_{true};
        bool groupByName_{true}; // party abilities and party buffs: one row per spell / ability (timergroup.hpp)
        float completion_{3.0f};
        Group recast_{592.0f, 516.0f, 1.3f, 10}, partyGroup_{1557.0f, 517.0f, 1.3f, 12}; // tTimers settings
        Group buffGroup_{1262.0f, 517.0f, 1.3f, 16, true, true, true, true}; // party buffs (mod_pbuffs): drain, red when short
        Group respawnGroup_{297.0f, 517.0f, 1.3f, 8, true, true, true, false}; // placeholder respawns: drain toward the respawn
        bool respawns_{true};                  // track placeholder / NM defeats ([timers] respawns)
        phtimers::Tracker respawnTimers_;      // every zone's, for the session
        std::unordered_map<uint32_t, Timer> timers_;           // key: spell id, 0x10000 | ability timer id
        std::unordered_map<uint64_t, PartyTimer> partyTimers_; // key: member server id << 32 | recast group
        std::vector<uint16_t> activeSpells_;                   // spell ids with a recast, rescanned 10x a second
        double spellScanAt_{0};
        std::unordered_map<uint32_t, std::string> abilityNames_;
        uintptr_t recastBase_{0};
        bool recastSigTried_{false};
        ImFont* font_{nullptr}; // Play, like the skin
        auto AbilityName(Context& ctx, uint32_t slot, uint32_t timerId) -> std::string;
        auto Icon(Context& ctx, const char* dir, uint32_t id, uint32_t job) -> IDirect3DTexture8*;
        auto ChargeModifier(uint32_t slot) -> int;
        void DrawGroup(Context& ctx, host::Gui* gui, const char* id, std::vector<Row>& rows, Group& grp, int index);
        void OnPartyAbility(Context& ctx);
        void OnDefeat(Context& ctx, uint32_t size, const uint8_t* data);
        void RenderRespawns(Context& ctx, host::Gui* gui, double now);

    public:
        auto Name(void) const -> const char* override { return "recast"; }
        auto Title(void) const -> const char* override { return "Timers"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Direct3DInit(Context& ctx) override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Cast bar below the character: the game's own cast progress, spell / item name from action packets.
    class CastBarModule final : public IModule
    {
        bool show_{true}, items_{true}, showPercent_{true}, showIcon_{true};
        bool savePos_{false};     // ini x/y are written only after the player sets them
        float width_{320.0f}, offsetX_{0.0f}, offsetY_{0.0f}; // width is 1080p px; offsets are a legacy screen-pixel shift
        float iniX_{800.0f}, iniY_{653.0f};
        int style_{0};             // 0 ring around your feet, 1 bar, 2 both
        float ringSize_{1.0f};
        bool ringLabel_{true};     // ring style: also draw the bar under the character
        std::string name_;
        bool item_{false};
        uint16_t skill_{0};        // host::Spell::Skill, for the type colour and icon
        double durSec_{0};         // spell CastTime/4; 0 for items (their unit is not documented)
        enum class Phase : uint8_t { Idle, Casting, Complete, Interrupted, Cancelled };
        Phase phase_{Phase::Idle};
        double phaseAt_{0}, startedAt_{0};
        float lastPct_{0};
        float pctPrev_{-1.0f};   // last cast percent read from the game
        double pctMovedAt_{0};   // when it last changed
        bool primed_{false};     // the first percent sample after load or zone is only remembered
        void ClearVisual(void);

    public:
        auto Name(void) const -> const char* override { return "castbar"; }
        auto Title(void) const -> const char* override { return "Cast Bar"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Spells and TP moves other actors are using (your target, enemies, party members), tracked from
    // 0x028 action packets and shared through Context::actorCasts. Background only: it draws nothing
    // and has no settings page; /fpui targetcast [status|log] for diagnostics.
    class TargetCastModule final : public IModule
    {
        tracelog::Trace log_; // /fpui targetcast log: logs\farplaneui_targetcast.log
        void Log(const std::string& line) const;

    public:
        auto Name(void) const -> const char* override { return "targetcast"; }
        auto Title(void) const -> const char* override { return "Target Cast"; }
        auto ShowInSettings(void) const -> bool override { return false; } // background tracker; no page
        void Release(void) override {}
        void Frame(Context& ctx) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Player status effects centred below the cast bar: icons with time left.
    class StatusModule final : public IModule
    {
        bool show_{true};
        float iconSize_{24.0f}, x_{6.0f}, y_{6.0f}; // top-left corner of the grid, like the native icons
        float gap_{5.0f}; // space between icons (matches the game's status icon selector)
        bool locked_{true}; // unlocked: drag the icons to move them
        int perRow_{16};
        bool enterDown_{false}; // Enter edge for the game's status icon cursor (confirm = cancel the effect)
        int lastCursor_{-2};
        tracelog::Trace alignLog_; // /fpui status align: logs\farplaneui_status.log
        void LogAlign(Context& ctx, uintptr_t obj, int cursor, int count) const;

    public:
        auto Name(void) const -> const char* override { return "status"; }
        auto Title(void) const -> const char* override { return "Status Effects"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Enemy list (left): monsters engaged with the party, who they target, HP; click to target.
    class EnemyModule final : public IModule
    {
        bool show_{true}, locked_{false}, clickTarget_{true};
        int maxRows_{8};
        Rect user_{-1, 0, 250, 60}; // x < 0: default spot on first use
        std::unordered_map<uint32_t, double> aggro_; // monster server id -> last time it acted on the party
        double testUntil_{0};

    public:
        auto Name(void) const -> const char* override { return "enemies"; }
        auto Title(void) const -> const char* override { return "Enemy List"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Ready check over party chat, compatible with XIUI's (see mod_readycheck.cpp for the format).
    class ReadyCheckModule final : public IModule
    {
        struct Member
        {
            std::string name;
            uint8_t job{0};
            int state{0}; // 0 waiting, 1 ready, 2 not ready
        };
        bool enabled_{true}, summary_{false};
        bool active_{false}, open_{false}, mine_{false}, summarySent_{false}, preview_{false};
        bool popFront_{false}; // a check just started: bring the box in front of other windows once
        std::vector<Member> members_;
        std::string initiator_;
        double startedAt_{0}, endedAt_{0};
        Rect user_{-1, 0, 320, 378};
        bool placed_{false}; // the window was put at user_ once; after that ImGui keeps where it was dragged
        void Begin(Context& ctx, const std::string& initiator);
        void Send(Context& ctx, const std::string& text);
        void Answer(Context& ctx, bool ready);

    public:
        auto Name(void) const -> const char* override { return "readycheck"; }
        auto Title(void) const -> const char* override { return "Ready Check"; }
        auto ReadsBlockedText(void) const -> bool override { return true; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        auto IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool override;
    };

    // Alliance parties 2 and 3 (right side), each shown only while that party has members.
    class AllianceModule final : public IModule
    {
        bool show_{true}, locked_{false};
        Rect user_[2]{{-1, 0, 250, 60}, {-1, 0, 250, 60}};
        double testUntil_{0};
        void RenderParty(Context& ctx, host::Gui* gui, int which);

    public:
        auto Name(void) const -> const char* override { return "alliance"; }
        auto Title(void) const -> const char* override { return "Alliance"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Compass (turns with the camera) and Vana'diel clock, far left on the chat panel's top edge.
    class CompassModule final : public IModule
    {
        bool show_{true}, showCompass_{true}, showClock_{true}, showDate_{false}, showDay_{false}, showWeather_{true}, showMoon_{true}, showZone_{true};
        float scale_{1.0f}, offsetX_{0.0f}, offsetY_{0.0f};
        bool foldFishing_{true}; // fold the compass away while fishing, like the game's (you can cast again once it's back)
        float fold_{0.0f};       // 0 open .. 1 folded

    public:
        auto Name(void) const -> const char* override { return "compass"; }
        auto Title(void) const -> const char* override { return "Compass / Clock"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // World Info (mod_worldinfo.cpp, drawn with ember_world.h): weather forecast, guild hours and turn-ins, ships
    // and the calendar, opened from the clock pill's button or /fpui world (/fpui worldinfo still works).
    class WorldInfoModule final : public IModule
    {
    public:
        WorldInfoModule();
        ~WorldInfoModule() override;
        auto Name(void) const -> const char* override { return "world"; }
        auto Title(void) const -> const char* override { return "World Info"; }
        void Initialize(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
        void RenderWeather(Context& ctx, host::Gui* gui, double now);
        void RenderGuilds(Context& ctx, host::Gui* gui, double now);
        void RenderTurnIns(Context& ctx, host::Gui* gui, double now, const Rect& card, int craft);
        void RenderTravel(Context& ctx, host::Gui* gui, double now);
        void RenderCalendar(Context& ctx, host::Gui* gui, double now);
    };

    // Fishing fatigue bar (mod_fishbar.cpp): reads the client's fishing struct (read only) and draws a bar in the
    // cast bar's slot while a fish is on the line, since the game's own gauge lives in its hidden party window.
    class FishBarModule final : public IModule
    {
        bool show_{true};
        bool resolved_{false};
        uintptr_t fish_{0}, gold_{0}; // FFXiMain globals: the fight struct pointer, the intuition / gold-arrow struct pointer
        std::string status_;
        void Resolve(void);

    public:
        auto Name(void) const -> const char* override { return "fishbar"; }
        auto Title(void) const -> const char* override { return "Fishing Bar"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Keyboard shortcuts for the side panels (Ctrl+Shift+T treasure pool, ... ; next, previous, close all), bound
    // through Ashita while the chat line is closed. /fpui keys.
    class PanelKeysModule final : public IModule
    {
    public:
        struct Slot
        {
            const char* name;  // in chat and the ini: treasure, dps, ... next, prev, close
            const char* label; // in settings
            const char* panel; // the rail panel it toggles; "" for next, prev and close
            const char* def;   // default key
        };
        static constexpr int kSlotCount = 8;

        PanelKeysModule();
        auto Name(void) const -> const char* override { return "keys"; }
        auto Title(void) const -> const char* override { return "Panel Keys"; }
        void Initialize(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;

    private:
        bool enabled_{true};
        host::Core* core_{nullptr}; // for Release(), which gets no Context
        panelkeys::Key keys_[kSlotCount];
        panelkeys::Key bound_[kSlotCount]; // what is bound with Ashita now, so a changed key unbinds the old one
        void Bind(void);
        void Unbind(void);
        void Rebind(void);
        auto Find(const std::string& name) const -> int;
        void Press(int slot);
        auto Assign(int slot, const panelkeys::Key& key) -> std::string;
    };

    // Asks farplane.org once a day whether a newer FarplaneUI is out and says so in chat (/fpui update).
    class UpdateModule final : public IModule
    {
    public:
        UpdateModule();
        ~UpdateModule() override;
        auto Name(void) const -> const char* override { return "update"; }
        auto Title(void) const -> const char* override { return "Updates"; }
        void Initialize(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    // Moves the game's own command menu (and Magic / Abilities lists) to a draggable COMMAND MENU frame.
    class CommandMenuModule final : public IModule
    {
        struct Win
        {
            uintptr_t window;
            int16_t left, top, right, bottom;
            bool command{false}; // one of the command menu windows (else another game menu)
            bool stale{false};   // rect (+0x42) not kept up to date: left / top come from the position (+0x52)
            char name[9]{};
        };
        bool enabled_{true}, editing_{false}, scanned_{false};
        bool dialogs_{true};                           // also move game menus that open over the chat
        std::unordered_map<uintptr_t, bool> dialog_;   // window -> over the chat where the game put it
        std::unordered_map<uintptr_t, uint32_t> placed_; // dialog -> the position we last moved it to
        std::unordered_map<uintptr_t, int> height_;      // stale-rect window -> its height where the game placed it
        std::unordered_map<uintptr_t, int> yFights_;     // frames in a row the game put a moved window's height back
        std::unordered_map<uintptr_t, int> seen_;            // frames each window has been open
        std::set<uintptr_t> stuck_;                          // windows the game re-places every frame (sideways only, until closed)
        std::unordered_map<uintptr_t, ULONGLONG> movedAt_;   // when we last moved it (a reset soon after = a fight)
        tracelog::Trace log_;                          // /fpui cmdmenu log: logs\farplaneui_cmdmenu.log
        std::string lastLog_;
        Rect user_{-1, 0, 150, 220};
        uintptr_t setPos_{0}, manager_{0};
        std::unordered_map<uintptr_t, uint32_t> orig_; // window -> position the game gave it
        // Item list and description, captured after they open. The description is placed
        // from this size. The list is not moved.
        struct HeldWin
        {
            int x, y, h;
            int gameY{-1};       // description: the y the game last gave it (its bottom is then at UI height - 16)
            uint32_t pinned{0};  // description: the position we last set (x | y << 16)
        };
        std::unordered_map<uintptr_t, HeldWin> held_;
        // Item description pin, as last measured by Frame (UI coordinates), for PinBeforeDraw.
        bool pinReady_{false};
        int pinFrameL_{0}, pinFrameB_{0}, pinMinX_{0}, pinUiH_{0};
        void PinItemInfo(const std::vector<Win>& all);
        void PinOne(uintptr_t window);
        void Scan(Context& ctx);
        auto Windows(void) const -> std::vector<Win>;

    public:
        auto Name(void) const -> const char* override { return "cmdmenu"; }
        auto Title(void) const -> const char* override { return "Command Menu"; }
        // Host, from Direct3DBeginScene: puts the item description back on the frame before the game draws it.
        void PinBeforeDraw(void);
        // The game's window update hook, for the description window only (mod_cmdmenu.cpp).
        void PinWindow(uintptr_t window);
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void Release(void) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Bar Style settings page (no on-screen element; see modules/bars.cpp).
    class BarStyleModule final : public IModule
    {
    public:
        auto Name(void) const -> const char* override { return "bars"; }
        auto Title(void) const -> const char* override { return "Bar Style"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
    };

    // Debuffs on your target, tracked from combat messages, as icons above the target bar (mod_mobfx.cpp).
    class MobDebuffModule final : public IModule
    {
        bool show_{true};
        std::unordered_map<uint32_t, std::map<uint16_t, double>> fx_; // monster server id -> status -> ends at
        double sweptAt_{0};
        void Add(uint32_t target, uint32_t buff, double seconds);

    public:
        auto Name(void) const -> const char* override { return "mobfx"; }
        auto Title(void) const -> const char* override { return "Target Debuffs"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    namespace pbuff
    {
        struct Spell;
    }
    // Buff timers on party members (songs, enhancing magic), cast by you or others, in a movable block (mod_pbuffs.cpp).
    class PartyBuffModule final : public IModule
    {
        struct Timer
        {
            uint16_t spell, buff;
            double start, ends;
            bool mine, exact;
            uint16_t roll{0};  // a Corsair roll: its ability id (spell is 0)
            uint8_t total{0};  // and the number it is on
            bool jobBonus{false}; // the roll's job was in the party when it landed
        };
        bool show_{true}, self_{true}, mineOnly_{false}, rolls_{true};
        void RollPacket(Context& ctx);
        std::unordered_map<uint32_t, std::vector<Timer>> timers_; // member server id -> timers
        double sweptAt_{0};
        static auto MyDuration(Context& ctx, const pbuff::Spell& s, bool onSelf) -> double;
        void Sweep(Context& ctx);

    public:
        auto Name(void) const -> const char* override { return "pbuffs"; }
        auto Title(void) const -> const char* override { return "Party Buff Timers"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Skillchain helper (dock wiring SC1): a movable window following the chain on your target (mod_skillchain.cpp).
    class SkillchainModule final : public IModule
    {
        struct Chain
        {
            uint8_t props[3]{};  // opener's properties (the resonance while no chain has landed)
            uint8_t result{0};   // the skillchain made (0 = just opened)
            int step{1};
            double start{0}, dur{10}, landedAt{0};
            std::string lastWs, prevWs;
        };
        bool show_{true}, locked_{true}, autoHide_{true}, mine_{true};
        int maxOpts_{6};
        float scale_{1.0f};
        Rect user_{-1, 0, 330, 96};
        Rect lastTb_{};       // the target bar where it was last drawn (anchor)
        bool anchored_{true}; // follow the target bar (until dragged)
        std::unordered_map<uint32_t, Chain> chains_; // target server id -> chain
        uint32_t lastTarget_{0};
        double previewUntil_{0};

    public:
        auto Name(void) const -> const char* override { return "skillchain"; }
        auto Title(void) const -> const char* override { return "Skillchains"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    namespace cor
    {
        struct Roll;
    }
    // COR roll tracker (dock wiring COR1): your two Phantom Rolls above the equipment grid (mod_cor.cpp).
    class CorModule final : public IModule
    {
        struct Slot
        {
            const cor::Roll* roll{nullptr};
            int total{0};
            double at{0}, left{-1};
            bool mine{false};  // you rolled it (Double-Up applies)
            std::string from;  // the corsair who rolled it
            double tumbleAt{0}; // dice tumble start (value changed)
            bool jobBonus{false}; // the roll's job was in the party when it was rolled or doubled up (Phoenix adds Roll::bonus)
        };
        static constexpr int kSlots = 4; // two corsairs can put four rolls on you
        static constexpr DockDefaults kDock{true, true, {-1, 0, 196, 178}};
        bool show_{true}, docked_{kDock.docked}, locked_{kDock.locked};
        int showWhen_{0}; // 0 COR or a roll on you, 1 only with a roll on you, 2 always, 3 never
        Rect user_{kDock.user};
        Slot slots_[kSlots]{};
        const cor::Roll* latest_{nullptr}; // the roll Double-Up applies to
        double duLeft_{-1}, sweptAt_{0}, previewUntil_{0};
        bool crooked_{false}, snake_{false};
        bool showSelf_{true}; // your own name after your own rolls

    public:
        auto Name(void) const -> const char* override { return "cor"; }
        auto Title(void) const -> const char* override { return "COR Rolls"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void ResetPlacement(void) override { ResetDock(kDock, show_, docked_, locked_, user_); }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Floating combat text (dock wiring FT1): numbers rising over heads from action packets (mod_combattext.cpp).
    class CombatTextModule final : public IModule
    {
        enum class Kind : uint8_t { None, Hit, Crit, WeaponSkill, Burst, Skillchain, Heal, Miss, Incoming };
        struct Item
        {
            Kind kind{Kind::None};
            std::string text, label;
            Rgba color{1, 1, 1, 1};
            uint16_t index{0};
            int lane{0};
            float jitter{0};
            double born{0};
        };
        bool show_{false}, mine_{true}, party_{true}, others_{false}, incoming_{true}, heals_{true}, misses_{true};
        int minDamage_{0};
        float scale_{1.0f};
        std::vector<Item> items_;
        static auto Who(Context& ctx, uint32_t serverId) -> int;
        auto IndexOf(Context& ctx, uint32_t serverId) -> uint16_t;
        // Server id -> entity index for targets outside the party and the monster range (other players, pets):
        // spares a 0x900-entity scan per target per action. Hits are re-checked; a miss is retried after 2 s.
        struct IndexHit
        {
            uint16_t index;
            uint32_t at;
        };
        std::unordered_map<uint32_t, IndexHit> indexCache_;
        void Push(Context& ctx, uint16_t idx, Item it);

    public:
        auto Name(void) const -> const char* override { return "combattext"; }
        auto Title(void) const -> const char* override { return "Combat Text"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Mob nameplates (mod_nameplates.cpp): a flat label over each monster in range, its name in the aggro colour
    // (aggrocolor.hpp), its level range and one mark for links or true sight. Drawn in the under-UI pass so game menus
    // cover it. Optionally hides the game's own name over the same entities (gamenames.hpp, a client code write).
    class NameplateModule final : public IModule
    {
        struct Plate
        {
            uint16_t index{0};
            float dist{0};
        };
        bool show_{true}, fade_{true}, mobsOnly_{true}, hideGame_{true};
        // 1.1 and 1.2 shipped plates off and saved show=0 for everyone. Until a player turns plates on or off
        // themselves (showChosen in the ini), that saved 0 is ignored and plates are on.
        bool showChosen_{false};
        float range_{30.0f}, scale_{1.0f};
        std::vector<uint16_t> nearby_;  // entities worth a look, rescanned every kScanMs
        std::vector<uint16_t> knownIdx_; // every actor within kKnownRange, for Ember Glow's owner test (same rescan)
        ULONGLONG scannedAt_{0};
        std::vector<Plate> plates_;     // this frame's, farthest first so the nearest draws on top (reused every frame)
        std::vector<uintptr_t> actors_; // their actor pointers, for the game-name gate
        PlateText text_;
        bool hideFailed_{false};        // the patterns did not match: do not search again until reloaded or re-enabled
        // Ember Glow: an outline around the monster's model (emberglow.hpp) and a soft glow under its name.
        bool glow_{true}, glowBloom_{false};
        int glowWho_{1};     // 0 target and sub-target only, 1 + monsters that will attack you, 2 + every plated monster
        int glowQuality_{1}; // 0 low, 1 medium, 2 high
        float glowWidth_{1.5f}, glowAlpha_{100.0f}, glowRange_{15.0f}, glowText_{100.0f};
        int32_t glowColor_[6]{-1, -1, -1, -1, -1, -1}; // 0xRRGGBB overrides, -1 default: attacks, nm, party, other, sub, ph
        bool noStencilSaid_{false}, faultSaid_{false};
        std::string iconPath_[8]; // detection glyphs (mobdb\icons), in aggro::Detect bit order
        std::string whitePath_;
        auto GlowColor(int which) const -> uint32_t;
        auto GlowCommand(Context& ctx, const std::vector<std::string>& args) -> bool;
        void Scan(Context& ctx);
        void Collect(Context& ctx);
        void SyncGameNames(Context& ctx);
        void Draw(Context& ctx);

    public:
        auto Name(void) const -> const char* override { return "nameplates"; }
        auto Title(void) const -> const char* override { return "Nameplates"; }
        void Direct3DInit(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // CrankWatch (VelnerXI's Windower addon, rebuilt): cinematic weapon skill tracker (mod_crankwatch.cpp).
    class CrankWatchModule final : public IModule
    {
        bool show_{true}, scOn_{true}, mbOn_{true};
        float scale_{1.0f}, posX_{-1.0f}, posY_{-1.0f}, hold_{60.0f};
        std::string lastWs_{"-"}, flair_;
        uint64_t lastDmg_{0}, total_{0}, count_{0}, bonus_{0}, mbValue_{0};
        std::vector<uint64_t> recent_;
        int trend_{0}, cranked_{0}; // trend: 0 none, 1 up, -1 down, 2 level
        bool whiff_{false}, barWaiting_{false};
        Rgba flairColor_{1, 1, 1, 1};
        double shownAt_{0}, popAt_{0}, shakeAt_{0}, flairAt_{0}, bonusAt_{0}, mbAt_{0}, testUntil_{0};
        // Skillchain window on the target of the last weapon skill.
        uint32_t barTarget_{0};
        int barStep_{1}, chain_{0};
        double barStart_{0}, barOpen_{0}, barClose_{0}, barShakeAt_{0};
        uint32_t chainName_{0};
        double chainAt_{0}, chainShakeAt_{0};
        void Commit(const std::string& ws, bool whiff, uint64_t dmg, bool mine, bool crit = false);
        bool crit_{false}, debug_{false}; // crit: the last weapon skill was a critical hit (0x028 action info bit, CriticalHit = 2)
        double critAt_{0};
        bool partyWs_{true};                    // party members' weapon skills fire the HUD too
        int tier_[4]{1000, 2000, 3000, 4000};   // damage tiers: blue, BIG HIT, MASSIVE HIT, CRANKED (this era's damage)
        void Test(const std::string& kind);

    public:
        auto Name(void) const -> const char* override { return "crankwatch"; }
        auto Title(void) const -> const char* override { return "CrankWatch"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Controller support for FarplaneUI's own menus (pad.hpp; /fpui pad).
    class PadModule final : public IModule
    {
        host::Core* core_{nullptr};
        bool enabled_{true};
        bool log_{false}, inBuff_{false};
        std::string lastMenu_{"?"};
        uint32_t dStates_{0}, dStateSize_{0};
        std::vector<std::pair<uint64_t, std::string>> pending_; // (tick, line) queued by the input callbacks
        std::array<uint32_t, 64> obj_{}, hdr_{};
        tracelog::Trace trace_; // /fpui pad log: logs\farplaneui_pad.log; log_ mirrors On() for the callbacks
        void Queue(const std::string& line);
        void Write(const std::string& line) const;
        static auto __stdcall DDataCallback(LPDIRECTINPUTDEVICE8A dev, DWORD size, LPDIDEVICEOBJECTDATA data, LPDWORD count, DWORD flags, DWORD extra) -> HRESULT;
        static auto __stdcall DStateCallback(LPDIRECTINPUTDEVICE8A dev, DWORD size, LPVOID data) -> HRESULT;
        static auto __stdcall DButtonCallback(uint32_t* offset, int32_t* state, bool blocked, bool injected) -> BOOL;

    public:
        // Per action (pad::Action): button number (-1 = the D-pad), pressed this frame, down since, next repeat.
        std::array<int, 11> buttons_;
        std::array<bool, 11> pressed_{};
        std::array<double, 11> downAt_{}, repeatAt_{};

        PadModule(void);
        auto Name(void) const -> const char* override { return "pad"; }
        auto Title(void) const -> const char* override { return "Controller"; }
        void Initialize(Context& ctx) override;
        void Release(void) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // DPS meter: party / alliance damage from action packets (message list derived from Parse, BSD).
    class DpsModule final : public IModule
    {
    public:
        static constexpr int kCats = 6; // melee, ranged, weapon skill, magic, abilities, extra
        struct Stat
        {
            std::string name;
            uint64_t total{0};
            uint64_t cats[kCats]{};
            double active{0}, last{0};
            uint64_t pet{0}; // of total, the share dealt by this member's pet (avatar, automaton, wyvern, jug, luopan)
        };

    private:
        bool show_{true}, docked_{true}, locked_{false}, hideEmpty_{true}, paused_{false};
        Rect user_{-1, 0, 280, 60};
        std::unordered_map<uint32_t, Stat> stats_;
        double startedAt_{0}, lastHitAt_{0}, testUntil_{0};
        std::string reportCh_{"p"}; // report channel: p, l, l2, s or echo
        // [dps] dock_metric: damage (default) or dps. The dock only. The pop-out always shows both.
        bool dockDamage_{true};
        bool reportDps_{false}; // [dps] report_include_dps: also put the rate on the party line
        double lastReport_{0};  // Report throttle
        bool popout_{false}, popChip_{false};
        bool dpsLive_{false};
        int popTab_{0}; // 0 overview, 1 damage, 2 healing, 3 taken, 4 skillchains, 5 log
        float popScroll_{0}; // overview name list; the report block stays pinned
        float popX_{-1}, popY_{-1};
        // Kills (side window): yours and your pet's, or your party's too when killsParty_. Kept across sessions.
        kills::Counter kills_;
        bool killsParty_{false};
        bool killsOn_{true}; // off: no counting, no Kills row, no count in the header ([dps] kills_on)
        char killBuf_[12]{};
        bool killEditing_{false}; // the field is being typed in: leave its text alone
        void OnBattleMessage(Context& ctx, uint32_t size, const uint8_t* data);
        void RenderKills(Context& ctx, host::Gui* gui, float x, float y, float w, float h);
        void Add(uint32_t actor, const std::string& name, int cat, uint32_t dmg, bool pet);
        void Report(Context& ctx, const std::string& channel);
        auto BuildReport(void) const -> std::string;
        void Clear(void);
        // Reset + pop-out (ember) or Reset + Report (classic). `right` = their right edge.
        void HeaderButtons(Context& ctx, host::Gui* gui, float right, float y, float h);
        void RenderPopout(Context& ctx, host::Gui* gui, const std::vector<Stat>& rows, uint64_t total, double elapsed, bool live, bool ended);

    public:
        auto Name(void) const -> const char* override { return "dps"; }
        auto SkipsInjectedPackets(void) const -> bool override { return true; } // counts damage
        auto Title(void) const -> const char* override { return "DPS Meter"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    class TargetModule final : public IModule
    {
        bool show_{true}, ring_{true}, bar_{true}, useModelSize_{true};
        float ringScale_{1.0f};
        // Ashita (X, Y, Z=height) -> game world. 0 = (x, z, y), confirmed on PhoenixXI 2026-11-02 from
        // /fpui target debug (the only mapping that puts the target a few units from the camera).
        // ini key "axis"; the old auto-detect key "axisMode" is ignored because it could latch a wrong mode.
        int axisMode_{0};
        mutable int lastMode_{0};
        uint32_t prevIdx_{0};
        ImVec2 prevPos_{-1, -1};
        uint32_t skipped_{0};
        // Ember ring: style 0 hairline, 1 HP arc, 2 classic band
        int style_{0};
        float hpShown_{1.0f}, hpGhost_{1.0f};
        double ghostAt_{0}, lastFrameAt_{0};
        uint32_t hpIdx_{0};
        double pulseStart_{-100};      // TP move / cast pulse
        uint32_t pulseActor_{0};
        int pulseKind_{0};             // 1 TP move, 2 spell (ring colour while pulsing)
        bool warnColors_{true};        // recolour the ring while the target readies a move / casts
        bool aggroRing_{true};         // an unclaimed monster's ring takes its nameplate colour (aggrocolor.hpp)
        std::string pulseLabel_;
        bool info_{true}; // ring info overlay
        ImVec2 aTop_{}, aBot_{}, aRight_{}, aCen_{};
        uint32_t anchorIdx_{0};
        double anchorAt_{0};
        float infoBottom_{0};
        void RenderRingInfo(Context& ctx, host::Gui* gui, uint32_t idx, bool projected, const ImVec2& top, const ImVec2& bot, const ImVec2& right,
            const ImVec2& centre, float dist, float hp, const Rgba& claim, const Rgba& distCol);

    public:
        auto Name(void) const -> const char* override { return "target"; }
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        auto IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool override;
        auto Title(void) const -> const char* override { return "Target"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        void Debug(Context& ctx) const;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Quest tracker: slide-in panel on the right with tracked quests and each one's next step
    // (data + engine from the questtracker addon; see mod_quests.cpp).
    class QuestModule final : public IModule
    {
        struct Step
        {
            std::string text, zone, grid;
            std::vector<std::pair<int, int>> ev; // (zone, cutscene) that finish it
            int ki{0};                            // holding this key item finishes it
            struct Need
            {
                int id, qty;
                std::string name;
            };
            std::vector<Need> need;
            std::vector<std::pair<int, std::string>> needKi;
        };
        struct Quest
        {
            int id{0}, log{0}, startZoneId{0};
            bool repeatable{false};
            std::string key, name, startNpc, startZone, startGrid, note;
            std::vector<Step> steps;
        };
        std::map<int, Quest> quests_;
        std::string dataStatus_, char_;
        bool dataTried_{false}, stateDirty_{false};
        std::set<int> active_, completed_, tracked_, seenLog_;
        std::map<int, int> step_; // quest id -> current step (1-based)
        double kiCheckAt_{0}, savedAt_{0}, lastAt_{0};
        bool show_{true}, open_{true}, expanded_{false}, marks_{true};
        float width_{300.0f}, slide_{1.0f}, scroll_{0}, contentH_{120.0f};
        Context* ctxSave_{nullptr};
        // NPCs in the current zone who can start a quest this character has not accepted.
        // A repeatable quest still qualifies after it has been completed. haveState_ is the saved
        // log (or an imported one). seenLog_ is a log the server sent this session. Either one is
        // enough to decide a mark; a brand-new character has neither until then.
        bool haveState_{false};
        bool markDirty_{true};
        int markZone_{-1}, markLevel_{-1}, markJob_{-1};
        std::string markZoneKey_;
        // Folded NPC name -> icon stem ("available" or "repeatable"). A one-time start wins
        // when the same NPC also has a repeatable.
        std::unordered_map<std::string, const char*> markStem_;
        // Indexes whose folded name is in markStem_. Rebuilt with the mark table and about every 500 ms.
        std::vector<uint32_t> markIndex_;
        ULONGLONG markScanAt_{0};
        void DrawMarks(Context& ctx, host::Gui* gui);
        void LoadData(Context& ctx);
        auto StatePath(Context& ctx) const -> std::string;
        void LoadState(Context& ctx);
        void SaveState(Context& ctx);
        void ImportAddon(Context& ctx);
        auto StepOf(int id) const -> int;
        void SetStep(Context& ctx, int id, int n, bool announce);

    public:
        auto Name(void) const -> const char* override { return "quests"; }
        auto Title(void) const -> const char* override { return "Quests"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        void Release(void) override;
    };

    // Treasure pool: slide-in panel on the left with the pool's items, the highest lot on each and
    // who cast it, your own lot, and the time left (see mod_treasure.cpp). The quest tracker's twin.
    class TreasureModule final : public IModule
    {
        struct Row
        {
            uint32_t slot{0};
            uint16_t itemId{0};
            uint32_t count{0};
            uint16_t lot{0}, winningLot{0};
            uint32_t timeToLive{0}, dropTime{0};
            int64_t packetExpiry{0}; // unix expiry from 0x0D2, or 0
            std::string name, winner;
        };
        struct DropClock
        {
            uint16_t itemId{0};
            int64_t expiry{0};
        };
        struct Got
        {
            uint16_t itemId{0}, lot{0};
            std::string name, winner;
            int64_t at{0};
        };
        std::vector<Row> rows_;
        std::vector<Got> got_;
        DropClock clock_[10]{};
        poolact::SeenDrop seen_[10]{}; // five minutes from the first time this drop was shown
        poolact::ServerClock cal_{};   // uptime-ms stamp of the latest fresh drop, paired with local time
        uint8_t pending_[10]{}; // a lot or pass already sent for this slot, until the pool shows it
        uint16_t pendingItem_[10]{};
        double pendingAt_[10]{};
        double armPass_[10]{}; // autopass fires 0.4 s after a rare-owned drop; -1 once sent
        uint16_t heldId_[10]{};
        uint16_t heldLot_[10]{};
        std::string heldName_[10], heldWinner_[10];
        struct Todo
        {
            uint32_t slot{0};
            uint16_t itemId{0};
            double at{0};
            bool pass{false};
        };
        std::vector<Todo> todo_;
        double readAt_{0}, lastAt_{0}, passAllArm_{0};
        bool show_{true}, open_{false}, autoOpen_{true}, chip_{false};
        bool poolOpen_{true}, logOpen_{false}, filtersOpen_{false};
        bool autopassRare_{true}, warnAt30_{true}, hidePassed_{false}, soundDrop_{false};
        std::string autopassIds_; // comma list of item ids that pass themselves
        char addBox_[48]{};
        float width_{456.0f}, top_{52.0f}, slide_{0.0f}, scroll_{0}, contentH_{120.0f};
        int tab_{0}; // 0 Treasure Pool, 1 Loot
        bool full_{false}; // [treasure] mode: compact (default) or full. Chip stays on chip_.
        float poolScroll_{0};
        float poolViewX_{0}, poolViewY_{0}, poolViewW_{0}, poolViewH_{0};
        bool poolWheel_{false}; // the row list owns the wheel when more than six rows are showing
        void ApplyMode(Context& ctx, int which);
        auto DrawCompact(Context& ctx, host::Gui* gui, float x, float y, float w, float scale, int soon, int leading, int openCount, bool expiring) -> float;
        void Read(Context& ctx);
        void Act(Context& ctx, uint32_t slot, uint16_t itemId, uint16_t lot, bool left, bool right);
        auto DrawEmber(Context& ctx, host::Gui* gui, float x, float y, float w, float scale) -> float;

    public:
        auto Name(void) const -> const char* override { return "treasure"; }
        auto Title(void) const -> const char* override { return "Treasure Pool"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Loot feed: the Loot tab of the left-edge popout (TreasureModule draws the panel), with this
    // session's kills, what each dropped and who got it; exports to CSV (see mod_loot.cpp).
    class LootModule final : public IModule
    {
        struct Drop
        {
            uint16_t itemId{0};
            uint32_t count{1};
            int slot{-1};      // its treasure pool slot while it is in the pool
            int outcome{0};    // 0 in the pool, 1 obtained by `winner`, 2 lost
            uint16_t lot{0};   // the highest lot seen
            std::string name, winner;
        };
        struct Kill
        {
            uint32_t mobId{0};
            double at{0};          // tick seconds, for "2m ago"
            std::time_t clock{0};  // wall clock, for the export
            std::string mob;
            std::vector<Drop> drops;
        };
        std::deque<Kill> kills_; // newest first
        bool show_{true}, showEmpty_{false};
        auto KillFor(Context& ctx, uint32_t mobId, uint32_t mobIndex) -> Kill&;
        auto Export(Context& ctx) -> std::string;
        auto Content(Context& ctx, host::Gui* gui, float x, float y, float w, float clipTop, float clipBottom) -> float;

    public:
        auto Name(void) const -> const char* override { return "loot"; }
        auto Title(void) const -> const char* override { return "Loot Feed"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Release(void) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    // Utsusemi shadows (ember_dock WIRING.md U1-U7, plus kanji / wisp sprites / Holtzman from the
    // ember_dock_shadows, ember_dock_wisps and ember_dock_marker packs): your Copy Image count drawn
    // around your character in the 3D scene.
    class ShadowModule final : public IModule
    {
    public:
        static constexpr int kStyles = 8;
        static constexpr int kPips   = 5; // kKeys index: the row above the head
        static constexpr int kOthers = 5; // party slots 1-5 (slot 0 is you)
        static constexpr const char* kKeys[kStyles]  = {"none", "wisps", "diamond", "runering", "smoke", "pips", "kanji", "holtzman"};
        static constexpr const char* kNames[kStyles] = {"Off", "Wisps", "Diamond", "Rune ring", "Smoke", "Pips", "Kanji", "Holtzman"};
        struct Look
        {
            int color{0};
            float size{1.0f}, opacity{1.0f}, speed{0.35f};
            bool glow{true};
        };

    private:
        int style_{2};
        int wispVariant_{1};   // 0 violet, 1 ember, 2 teal, 3 white (tinted by the style colour)
        int kanjiVariant_{3};  // 0 ember, 1 native, 2 indigo, 3 unified
        bool combatQuiet_{true};
        float worldGain_{0.75f};
        float quiet_{0.0f};    // 0 idle -> 1 engaged, eased over 0.6 s
        int kanjiSet_{0};      // 0 shinobi, 1 kage, 2 count, 3 bunshin
        int holtzShape_{0};    // 0 slabs, 1 diamond
        int holtzTint_{0};     // 0 blue, 1 amber, 2 white
        // Per-race fit (0 Hume, 1 Elvaan, 2 Tarutaru, 3 Mithra, 4 Galka): height scales every style, width the
        // Holtzman shield's radius. 1.0 = the built-in race height. raceGroup_ / race_ are the character in use.
        std::array<float, 5> fitH_{1, 1, 1, 1, 1}, fitW_{1, 1, 1, 1, 1};
        int raceGroup_{0}, race_{0};
        float modelSize_{0};
        std::array<Look, kStyles> look_{};
        float lostTime_{0.45f}, outTime_{0.6f};
        int maxShown_{4};
        // Utsusemi: Ichi reset: Ichi can't replace shadows from Ni / San (the server only lets a spell replace Copy Image
        // of its own tier or lower), so late in an Ichi cast the old shadows are cancelled and Ichi lands fresh.
        bool ichiReset_{false};
        float ichiAt_{0.75f};      // cast progress at which the old shadows go
        int shadowTier_{0};        // 1 Ichi, 2 Ni, 3 San made the current shadows (0 unknown)
        bool ichiCasting_{false}, ichiDone_{false};
        double ichiStart_{0};
        void FrameIchi(Context& ctx, int count);
        bool hideFirstPerson_{true};
        int depthMode_{1};     // 0 always on top, 1 depth split, 2 fully depth-tested (WIRING.md D6)
        float crossfade_{0.15f};
        bool preview_{false};  // settings: cycle 4 -> 0 every 1.5 s while the settings window is open
        int previewCount_{-1}; // /fpui shadows preview <0-4>; -1 = off
        double previewAt_{0};
        // Animation state (U4).
        copyimage::Anim anim_;
        float spin_{0};
        // Party members' shadows: off by default, in their own style, which spins at its own speed.
        bool party_{false};
        int partyStyle_{kPips};
        float partySpin_{0};
        struct Member
        {
            uint32_t id{0}; // server id the animation belongs to
            copyimage::Anim anim;
        };
        std::array<Member, kOthers> members_{};
        void FramePartyMembers(Context& ctx, float dt, float gain);
        // Style, count animation and look for one character's shadows (position and height are the caller's).
        void Dress(WorldShadows& s, int style, float spin, const copyimage::Anim& a, float gain) const;
        double lastAt_{0};
        auto Count(Context& ctx) const -> int;

        // Blink shimmer (WIRING.md K1-K6).
        bool blinkOn_{true}, blinkFlashOnCast_{true}, blinkRipple_{true}, blinkPreview_{false};
        int blinkColor_{6}, blinkMotes_{200};
        int whenUtsusemi_{0}; // 0 dim, 1 hide, 2 both
        float blinkOpacity_{0.9f}, blinkSize_{1.0f}, blinkSpeed_{1.0f}, blinkFadeOut_{0.8f};
        enum class Blink { Off, FlashIn, Active, FadeOut } phase_{Blink::Off};
        bool blinkPrev_{false};
        float phaseT_{0}, rippleT_{99}, blinkClock_{0};
        double zoneAt_{-99}, blinkPreviewAt_{0};
        bool previewBlinkUp_{false};
        auto HasBlink(Context& ctx) const -> bool;
        void FrameBlink(Context& ctx, float dt, int utsusemi);

    public:
        ShadowModule(void);
        auto Name(void) const -> const char* override { return "shadows"; }
        auto Title(void) const -> const char* override { return "Shadows"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"Style", "Look", "Behaviour", "Blink", "Layering"}; }
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
    };

    namespace gearswap
    {
        class Backend;
        class CommandGate;
        class Runtime;
    } // namespace gearswap

    // GearSwap: runs Windower's GearSwap (unmodified Lua, assets\gearswap) on Ashita through the
    // runtime in src\gearswap. Phase 1 of docs\plan-gearswap.md: load user files, /gs equip, sets,
    // console commands; actions (precast / midcast / aftercast) come in phase 2. (mod_gearswap.cpp)
    class GearSwapModule final : public IModule
    {
        bool enabled_{false};
        bool failed_{false}; // GearSwap failed to load: don't retry every frame (reset by /gs reload, on)
        bool logStarted_{false}; // the log is cleared once per session, then appended to
        bool dockTexts_{true};   // files' on-screen text in one box above the strip panels (off: where the file puts it)
        float boxW_{0}, boxH_{0}; // that box's size last frame (it fits its text)
        void RenderDocked(Context& ctx, host::Gui* gui);
        void RenderFree(Context& ctx, host::Gui* gui);

        // Settings > GearSwap > Sets (/fpui gearswap sets): the loaded file's sets, one as an equipment grid.
        struct SetSlot
        {
            std::string name;          // as the file wrote it ("" = slot not in the set)
            host::Item* item{nullptr};      // the game's item of that name (nullptr = no such item)
            bool have{false};          // in your inventory or wardrobes
        };
        struct SetView
        {
            std::string path, lower;   // lower: path without "sets.", lower case (for the filter)
            bool equippable{true};
            const void* table{nullptr}; // same value = the same set under another name (an alias)
            int missing{0};
            std::array<SetSlot, 16> slots{};
        };
        std::vector<SetView> sets_;    // sorted by path; looked up on refresh, not every frame
        std::string selectedSet_;
        char setFilter_[64]{};
        char newSetName_[48]{};
        std::string setsNote_;
        bool setsNoteError_{false};
        std::string deleteArm_; // a set path waiting for the confirm click
        double setsReadAt_{-1};
        std::unordered_map<std::string, host::Item*> nameItems_; // resolved set item names, kept across the 2 s refresh
        int hoveredSlot_{-1}; // grid cell under the mouse last frame (highlights its row in the list)

        // Set editor (/fpui gearswap sets -> Edit): the Lua text that assigns one set, edited in game and
        // written back to its file (src/gearswap/set_source.hpp does the text work).
        struct SetLocation
        {
            std::string file;               // full path
            std::vector<std::string> keys;  // the set path it assigns (set_source SplitSetPath)
            size_t nth{0};                  // which assignment of `keys` in that file (they are found again on every load)
            int line{0};
            size_t begin{0}, end{0};        // in the file's text as last loaded
            int rank{0};                    // 0 the loaded file ... 5 another job's file (sorting, labels)
        };
        struct SetEditor
        {
            bool open{false};
            std::string path;        // the set, as the Gear Sets window names it
            std::vector<SetLocation> places;
            int pick{0};             // which of `places` is open
            std::string fileText;    // that file as it was when loaded (refuses to save if it changed since)
            bool loaded{false};      // fileText / buf hold this place's current text (Save needs it)
            bool utf8{true};         // the block is valid UTF-8 (the text box would change other bytes)
            bool crlf{false};        // the file uses \r\n
            std::vector<char> buf;   // the block being edited (\n newlines), null-terminated
            std::set<std::string> backedUp; // files already backed up while this editor is open (first save only)
            std::string message;
            bool messageIsError{false};
        } editor_{};
        Rect editorWin_{320, 200, 640, 380};
        std::string addonPath_; // <Ashita>\config\farplaneui\gearswap\ (where the player's files are)
        void OpenEditor(Context& ctx, const std::string& path);
        void LoadEditorPlace(int pick);
        void SaveEditor(Context& ctx);
        void CreateSet(Context& ctx, bool fromEquipped);
        void DeleteSet(Context& ctx, const std::string& path);
        void AssignSetSlot(Context& ctx, const std::string& path, int slot, const std::string& name);
        struct PendingSlot
        {
            bool on{false};
            std::string path;
            int slot{0};
            std::string name;
        };
        PendingSlot pendingSlot_{}; // a grid pick, applied at the start of the next RenderSets
        void UseEquippedInEditor(Context& ctx);
        void OpenInExternalEditor(void);
        void RenderEditor(Context& ctx, host::Gui* gui);
        void RefreshSets(Context& ctx, bool force);
        void RenderSets(Context& ctx, host::Gui* gui);
        void RenderSetGrid(Context& ctx, host::Gui* gui, const SetView& view);
        double readySince_{-1};  // when the character was first seen in game with a job (auto-start waits a moment)
        std::unique_ptr<gearswap::Backend> backend_;
        std::unique_ptr<gearswap::Runtime> runtime_;
        auto EnsureStarted(Context& ctx, bool announce) -> bool;
        void Shutdown(void);

    public:
        GearSwapModule(void);
        ~GearSwapModule(void) override;
        auto Name(void) const -> const char* override { return "gearswap"; }
        auto Title(void) const -> const char* override { return "GearSwap"; }
        static constexpr int kSetsSection = 1; // SettingsSections() {"General", "Sets"}
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"General", "Sets"}; }
        void Release(void) override { Shutdown(); }
        void Render(Context& ctx, host::Gui* gui) override; // the files' on-screen texts (mode displays)
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        // /fpui gearswap on|off|status|reload, and /gs ... (the host passes {"/gs", args...}).
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        // Called by the host for every other command and every outgoing packet; true = block it.
        auto OutgoingCommand(Context& ctx, const char* command, bool injected) -> bool;
        // "/fpgs <console line>": what keys bound by GearSwap run (Windower's bind command).
        auto BoundCommand(Context& ctx, const char* command) -> bool;
        auto OutgoingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data, bool injected, bool blocked) -> bool;
        auto Running(void) const -> bool;

    private:
        std::unique_ptr<gearswap::CommandGate> gate_; // rewrites and subtarget actions (command_gate.hpp)
    };

    // TrueFPS and TrueFont, edited from this settings page. The plugins keep their own windows and
    // their own ini files. This page only sends their chat commands (see mod_framefont.cpp).
    class FrameFontModule final : public IModule
    {
        enum class Pend : uint8_t
        {
            None,
            Limit,
            Background,
        };
        int rateChoice_{0}, customRate_{60}; // Max, 30, 60, Uncapped, Custom
        bool smooth_{true};
        int bgChoice_{0}, customBg_{30}; // Off, Max, Uncapped, Custom
        int csChoice_{0};                // Off, 2x .. 6x
        bool ovVisible_{true}, ovLock_{false}, ovDetail_{false}, ovBands_{false};
        bool enabled_{false}, original_{false};
        bool groupOn_[8]{};
        char fontBuf_[96]{};
        std::string chatFont_;
        bool familyDirty_{false}, fontActive_{false};
        bool shareAll_{false};
        Pend pend_{Pend::None};
        int pendValue_{0};
        double pendAt_{0}, holdUntil_{0}, readAt_{0}, warnFpsAt_{0}, warnFontAt_{0};
        void Refresh(Context& ctx);
        void Send(Context& ctx, const char* command);
        auto Ready(Context& ctx, bool fps) -> bool;
        void Arm(Pend kind, int value);
        void SendLimit(Context& ctx);
        void SendBackground(Context& ctx);
        void CommitFont(Context& ctx);

    public:
        auto Name(void) const -> const char* override { return "framefont"; }
        auto Title(void) const -> const char* override { return "Frame & Font"; }
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"TrueFPS", "TrueFont"}; }
        void Frame(Context& ctx) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
    };

    // Phoenix Tracker counts: a second right-edge panel under the quest tab.
    // One of the two panels is open at a time. See mod_tracker.cpp.
    class TrackerModule final : public IModule
    {
    public:
        TrackerModule();
        ~TrackerModule() override;
        auto Name(void) const -> const char* override { return "tracker"; }
        auto Title(void) const -> const char* override { return "Phoenix Tracker"; }
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        void Release(void) override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

    // Craft Guide on the right rail. Recipes and prices only. This plugin does not send synth packets.
    class CraftModule final : public IModule
    {
    public:
        CraftModule();
        ~CraftModule() override;
        auto Name(void) const -> const char* override { return "craft"; }
        auto Title(void) const -> const char* override { return "Craft Guide"; }
        auto SettingsSections(void) const -> std::vector<const char*> override { return {"General"}; }
        void Initialize(Context& ctx) override;
        void Load(host::Config* cfg, const char* alias) override;
        void Save(host::Config* cfg, const char* alias) const override;
        void Frame(Context& ctx) override;
        void Render(Context& ctx, host::Gui* gui) override;
        void RenderSettings(Context& ctx, host::Gui* gui) override;
        void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) override;
        auto Command(Context& ctx, const std::vector<std::string>& args) -> bool override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
} // namespace farplaneui

#endif
