/**
 * Farplane UI - module framework.
 *
 * Every feature (mask, party, chat, minimap, inventory, equipment) is an IModule owned by the
 * plugin host. The host forwards Ashita events to each module in registration order and gives
 * them a shared Context: the Ashita core, the active palette, art/texture helpers, chat output,
 * a "settings changed" callback and the dock Layout (slots inside the bottom UI mask).
 *
 * Porting a Lua addon = writing one module. See README "Adding a module".
 */

#ifndef FARPLANEUI_MODULE_HPP_INCLUDED
#define FARPLANEUI_MODULE_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#ifndef NOMINMAX
#define NOMINMAX // windows.h min/max macros break std::min/std::max under MSVC (C2589)
#endif
#include "host/host.hpp"
#include "action.hpp"
#include <utility>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include "theme.hpp"

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace farplaneui
{
    // ---------------------------------------------------------------------------------------------
    // Art kit palette (artkit.json / ember-navy)
    // ---------------------------------------------------------------------------------------------
    namespace art
    {
        inline constexpr Rgba navy          = hex(0x272e40);
        inline constexpr Rgba twilight_dark = hex(0x181c34);
        inline constexpr Rgba ember         = hex(0xcf733e);
        inline constexpr Rgba amber         = hex(0xe6b479);
        inline constexpr Rgba gold_hi       = hex(0xf6da93);
        inline constexpr Rgba orb_cyan      = hex(0xbff4f0);
    } // namespace art

    struct Rect
    {
        float x{0}, y{0}, w{0}, h{0};
        auto valid(void) const -> bool { return w > 1.0f && h > 1.0f; }
    };

    // Slots inside one top pill. PlaceTopPills fills these for the target, resting, and XP
    // from the same 1080p tokens. Modules draw the rects; they do not measure a second track.
    struct PillInner
    {
        Rect pill;      // the layout rect (the glass)
        Rect band;      // [pill.y, track.y) — text is centered in here
        Rect text;      // left label, inset by the text pad
        Rect track;     // bottom-anchored bar
        Rect cap;       // target only: book, inside the pill
        Rect divider;   // 1 px at the cap's left edge
        Rect icon;      // book glyph
        Rect rightNums; // target only: right edge is the cap minus the number pad
    };

    // y is the top of the glyphs. Name and the percent line share this y.
    inline auto TextTopInBand(const Rect& band, float textH) -> float
    {
        return band.y + std::floor((band.h - textH) * 0.5f);
    }

    // scale = screenH/1080. fit is the UI scale (1 at the spec size). hasCap is the target book.
    inline auto MakePillInner(const Rect& pill, float scale, float fit, bool hasCap) -> PillInner
    {
        PillInner o;
        o.pill = pill;
        if (!(pill.w > 1.0f) || !(pill.h > 1.0f))
            return o;
        if (!(scale > 0.0f))
            scale = 1.0f;
        if (!(fit > 0.0f))
            fit = 1.0f;
        const float s = scale * fit;
        const auto fl = [](float v) { return std::floor(v); };
        const float trackH = std::max(1.0f, fl(8.0f * s));
        const float padBot = fl(13.0f * s);
        const float padX   = fl(12.0f * s);
        float ty = pill.y + pill.h - padBot - trackH;
        if (ty < pill.y)
            ty = pill.y;
        if (ty + trackH > pill.y + pill.h)
            ty = pill.y + pill.h - trackH;
        o.track = Rect{pill.x + padX, ty, std::max(1.0f, pill.w - 2.0f * padX), trackH};
        o.band  = Rect{pill.x, pill.y, pill.w, std::max(0.0f, o.track.y - pill.y)};
        o.text  = Rect{pill.x + padX, o.band.y, std::max(1.0f, pill.w - 2.0f * padX), o.band.h};
        if (!hasCap)
            return o;
        const float capW = std::min(pill.w, std::max(fl(28.0f * scale), fl(32.0f * s)));
        const float icon = std::max(1.0f, fl(20.0f * s));
        float inset = fl(8.0f * s);
        if (inset * 2.0f > pill.h)
            inset = std::floor(pill.h * 0.25f);
        const float rpad = fl(10.0f * s);
        const float stop = fl(8.0f * s);
        o.cap = Rect{pill.x + pill.w - capW, pill.y, capW, pill.h};
        o.divider = Rect{o.cap.x, pill.y + inset, 1.0f, std::max(1.0f, pill.h - 2.0f * inset)};
        const float capFace = std::max(icon, capW - fl(pill.h * 0.25f));
        o.icon = Rect{o.cap.x + fl((capFace - icon) * 0.5f), pill.y + fl((pill.h - icon) * 0.5f), icon, icon};
        const float right = o.cap.x - rpad;
        o.rightNums = Rect{o.text.x, o.band.y, std::max(1.0f, right - o.text.x), o.band.h};
        o.text.w = o.rightNums.w;
        o.track.w = std::max(1.0f, (o.cap.x - stop) - o.track.x);
        return o;
    }

    // Slots inside the bottom mask, recomputed every frame by the host from the band edges.
    // Left -> right: chat | minimap | (free) | inventory | party | equipment.
    // Strip just above the band, centred: target bar | resting ticks | points.
    struct Layout
    {
        float screenW{1920}, screenH{1080};
        float bandTop{0}, bandBottom{0};
        bool bandVisible{false};
        Rect chat, minimap, inventory, party, equip, dps;
        Rect dock;     // Ember Dock: the glass dock holding the band modules (w = 0 when off)
        Rect buffLane; // Ember Dock: party effects lane between the DPS column and the party
        // Modern theme (the mockup's layout): the party's own frame at the bottom right, out of the dock, only as
        // tall as its rows and growing upward a row per member (ember::modern); w = 0 otherwise.
        Rect partyFrame;
        Rect targetbar, ticks, points;
        Rect castBar; // player cast bar; the same owner as the pill row (1080p logical, then floor)
        // Inner slots for those three pills. Same tokens, one track y when the row is unmoved.
        PillInner targetIn, ticksIn, pointsIn;
        float pillScale{1};          // screenH/1080
        float pillFit{1};            // UI scale; 1 is the spec row
        float nameFontPx{13};        // Inter SemiBold, floor(13 * pillScale), before the text-size setting
        float bodyFontPx{11};        // Inter Medium
        float numFontPx{12};         // Oxanium SemiBold
    };

    // Docked pills use the rects PlaceTopPills already filled. An undocked window builds
    // the same inner from its own glass so the track stays on the bottom of that window.
    inline auto DockPill(const Layout& L, const PillInner& owned, bool docked, const Rect& window, bool hasCap) -> PillInner
    {
        if (docked && owned.track.h >= 1.0f)
            return owned;
        const float scale = L.pillScale > 0.0f ? L.pillScale : 1.0f;
        const float fit = L.pillFit > 0.0f ? L.pillFit : 1.0f;
        return MakePillInner(window.valid() ? window : owned.pill, scale, fit, hasCap);
    }

    // Small D3DX texture cache for art PNGs (artkit/, assets/) and in-memory images (item icons).
    class TextureCache
    {
        struct Entry
        {
            IDirect3DTexture8* tex{nullptr};
            UINT w{0}, h{0};
            bool tried{false};
        };
        IDirect3DDevice8* device_{nullptr};
        std::map<std::string, Entry> files_;
        std::map<uint32_t, Entry> mem_;
        // Under(): sub folder -> file name -> files_ entry (std::map nodes don't move). Looked up with
        // string_view, so a hit allocates nothing.
        struct SvHash
        {
            using is_transparent = void;
            auto operator()(std::string_view s) const noexcept -> size_t { return std::hash<std::string_view>{}(s); }
        };
        using NameMap = std::unordered_map<std::string, Entry*, SvHash, std::equal_to<>>;
        using FolderMap = std::unordered_map<std::string, NameMap, SvHash, std::equal_to<>>;
        FolderMap under_;
        // Redirect(): Under() for a sub starting with redirectFrom_ first tries it under redirectTo_, cached in
        // redirected_ by the original sub so a hit builds no path either.
        std::string redirectFrom_, redirectTo_;
        FolderMap redirected_;
        static auto Cached(const FolderMap& folders, std::string_view sub, std::string_view name) -> const Entry*;
        auto Load(FolderMap& folders, const std::string& root, std::string_view sub, std::string_view fileSub, std::string_view name) -> const Entry*;
        static auto Out(const Entry& e, UINT* w, UINT* h) -> IDirect3DTexture8*;

    public:
        void Initialize(IDirect3DDevice8* device) { device_ = device; }
        void Release(void);
        // Loads once; returns nullptr if missing (callers fall back to color-only drawing).
        auto File(const std::string& path, UINT* w = nullptr, UINT* h = nullptr) -> IDirect3DTexture8*;
        // root + sub + name + ".png", for art drawn every frame: found by (sub, name) without building the path.
        // root must be the same on every call (the resource folder); the path is built only the first time.
        auto Under(const std::string& root, std::string_view sub, std::string_view name, UINT* w = nullptr, UINT* h = nullptr) -> IDirect3DTexture8*;
        // Under() looks in `to` before `from` for any sub starting with `from` (the Modern dock theme looks in its
        // modern_dock folder before ember_dock), so a theme replaces only the art it has. Empty `to` turns it off.
        void Redirect(std::string from, std::string to);
        // Image file bytes in memory (e.g. host::Item::Bitmap, a BMP), keyed by id.
        auto Memory(uint32_t key, const void* data, uint32_t size) -> IDirect3DTexture8*;
        auto LoadedFiles(void) const -> std::vector<std::pair<std::string, bool>>;
    };

    // Last perspective camera seen in the game's draw calls (captured by the host).
    struct Camera
    {
        D3DMATRIX view{}, proj{};
        D3DVIEWPORT8 viewport{};
        bool valid{false};
        int source{0};          // 0 none, 1 draw-hook capture, 2 device state at Present
        uint32_t captures{0};   // successful captures (debug)
        uint32_t rejected{0};   // world draws rejected by the checks below (debug; sum of the rej* counters)
        uint32_t rejProj{0};    // projection not perspective
        uint32_t rejView{0};    // identity or untranslated view
        uint32_t frame{0};      // Present counter
        uint32_t lastFrame{0};  // frame of the last good capture
        // Render target the world geometry was drawn into (the offscreen scene; compared, never used)
        // and the depth test the game used for it (the projection is reversed, so don't assume LESS).
        const void* sceneTarget{nullptr};
        DWORD zFunc{D3DCMP_LESSEQUAL};
        auto Fresh(void) const -> bool { return valid && frame - lastFrame <= 30; }
    };

    // Ground ring requested by the target module for the host to draw inside the 3D scene.
    // Position is in game world space (Ashita X, Z = height, Y); yaw as host::Entity reports it.
    struct WorldRing
    {
        bool want{false};
        float x{0}, y{0}, z{0};
        float radius{1.0f}, yaw{0};
        Rgba color{1, 1, 1, 1};
        bool arrow{true};
        // Ember ring (WIRING.md T1-T7); widths in screen px, converted with pxWorld (yalms per pixel).
        int style{0};                 // 0 hairline, 1 HP arc, 2 classic band
        float pxWorld{0.02f}, alpha{1.0f};
        float lineWidth{2.5f}, arcWidth{4.0f}, trackWidth{5.0f};
        int glowPasses{3};
        float glowStep{2.5f}, glowAlpha{120.0f / 255.0f}, innerAlpha{22.0f / 255.0f};
        float notch{0.1222f}, chevronLen{0.14f}, chevronWidth{0.11f}; // notch: 7 degrees
        bool rear{true}, rearIn{false};
        float rearArc{0.7854f}, rearAlpha{170.0f / 255.0f}, rearBoost{1.5f}; // 45 degrees
        float hp{1.0f}, hpGhost{1.0f}, ghostAlpha{0.0f};
        Rgba tickColor{1, 1, 1, 1};
        float pulseAge{-1.0f}, pulseHz{1.2f}, pulseGrow{0.25f};
        uint32_t drawnFrame{0xFFFFFFFFu}; // host: last frame the ring was drawn in 3D (0xFFFFFFFF = never)
        bool hooked{false};               // host: SetRenderTarget hook installed
        bool front{false};                // host: a scene copier is loaded, so the ring, quest pins and nameplates draw over the
                                          // finished scene (depth-tested when the scene's depth buffer allows)
    };

    // Utsusemi shadows around the player, requested by the shadows module and drawn inside the 3D scene
    // by the host (same pass as the ring). Position is game world space like WorldRing (up is -Y).
    struct WorldShadows
    {
        bool want{false};
        int style{0};                 // 1 wisps, 2 diamond, 3 rune ring, 4 smoke, 5 pips, 6 kanji, 7 holtzman (0 none)
        float x{0}, y{0}, z{0};       // feet
        float height{1.6f};           // yalms (race height x the per-race fit)
        float width{1.0f};            // Holtzman radius multiplier (per-race fit)
        float time{0};                // seconds, drives spin / drift
        int count{0}, maxShown{4};    // lit shadows, slots drawn
        int lostIdx{-1};              // slot that was just lost (flash), -1 none
        float lostA{0};               // 1 -> 0 over the lost flash
        float inA{1};                 // 0 -> 1 as new shadows appear (recast)
        float inT{99.0f};             // seconds since the count last rose (kanji ink-in)
        float outA{1}, outScale{1};   // whole effect fade / grow when the last shadow goes
        // Baked art (ember_dock_wisps / kanji / marker): wisps 0 violet 1 ember 2 teal 3 white;
        // kanji 0 ember 1 native 2 indigo 3 unified; holtzman tint 0 blue (shield) 1 amber 2 white.
        // variantSet: kanji 0 shinobi 1 kage 2 count 3 bunshin; holtzman 0 slabs 1 diamond.
        int variant{0};
        int variantSet{0};
        Rgba color{0.81f, 0.45f, 0.24f, 1.0f};
        float size{1.0f}, opacity{1.0f};
        bool glow{true};
        // Depth (WIRING.md D2-D6): 0 always on top, 1 split (in front of your body: no depth test; behind:
        // depth-tested, crossfaded at the sides), 2 everything depth-tested.
        int depthMode{1};
        float crossfade{0.15f};
        // Blink shimmer (K1-K4); drawn when blinkA > 0. The module resolves the phases into these.
        float blinkA{0};              // overall alpha (opacity, Utsusemi dim, fade-in)
        float blinkCondense{0};       // cast: 1 -> 0, motes start further out
        float blinkDissipate{0};      // wear-off: 0 -> 1, motes rise, spread, fade
        float blinkRipple{-1};        // hit: 0 -> 1 progress, -1 none
        float blinkFlash{0};          // ivory flash on cast
        float blinkTime{0};           // drift / twinkle clock
        int blinkMotes{200};
        float blinkSize{1.0f}, veilAlpha{0.08f};
        Rgba blinkColor{0.55f, 0.90f, 1.0f, 1.0f}, blinkAccent{0.95f, 0.94f, 0.90f, 1.0f};
    };

    // Cast ring around the player's feet (cast bar "Ring" style), drawn in the 3D scene by the host.
    struct WorldCast
    {
        bool want{false};
        float x{0}, y{0}, z{0};   // feet, game world (up is -Y)
        float radius{0.9f};       // yalms
        float progress{0};        // 0..1, filled clockwise from the direction you face
        float yaw{0};             // your facing, as host::Entity reports it
        float alpha{1}, grow{0};  // fade, and 0..1 expansion of the finish flash
        Rgba color{0.45f, 0.62f, 0.95f, 1.0f};
        bool flash{false};        // finished: full ring flashing out
    };

    // Quest pins drawn in the 3D scene so a wall in front of the NPC hides them. The quest module
    // fills this each Present; the scene pass draws it on the next world render. The tip is in the
    // same space as WorldRing (Ashita X, height, Y; up is -Y). `height` is the pin in yalms.
    struct QuestPin
    {
        float x{0}, y{0}, z{0};
        float height{1.0f};
        IDirect3DTexture8* tex{nullptr};
    };
    struct QuestPins
    {
        bool want{false};
        std::vector<QuestPin> pins;
    };

    // Textured quads placed in the world (nameplates, platebillboard.hpp), drawn by the scene pass with the scene's
    // depth test so walls and floors hide them. Filled each Present, drawn on the next world render, like QuestPins.
    // Corners are world positions, top-left, top-right, bottom-right, bottom-left.
    struct WorldSprite
    {
        float corner[4][3]{};
        IDirect3DTexture8* tex{nullptr};
        float u1{1}, v1{1};
        DWORD color{0xFFFFFFFFu}; // ARGB
    };
    struct WorldSprites
    {
        bool want{false};
        std::vector<WorldSprite> sprites;
    };

    // Ember Glow: monsters whose model gets an outline this frame (emberglow.hpp). The nameplate module fills it each
    // Present; the draw hook (Direct3DDrawIndexedPrimitive) reads it on the next frame's model draws, finds which of
    // these actors a mesh belongs to, and draws the outline around it. The renderer writes the stats back.
    struct GlowEntry
    {
        uintptr_t actor{0};  // host::Entity::GetActorPointer
        uint8_t ref{0};      // stencil value 1..255, unique per entry
        uint8_t state{0};    // glow::State: 0 walk-by, 1 sub-target, 2 target
        uint32_t rgb{0};     // 0xRRGGBB
        float alpha{1.0f};   // user alpha x distance fade, 0..1
    };
    struct GlowSet
    {
        static constexpr int kMax = 10; // 8 walk-by + target + sub-target
        bool on{false};
        GlowEntry e[kMax]{};
        int count{0};
        uintptr_t minActor{0}, maxActor{0}; // quick reject in the stack scan
        // Every nearby actor (you, party, pets, players, NPCs, monsters), sorted by pointer, with its glow-set entry or -1.
        // The stack scan takes the first actor it meets: a draw of you that has your target's pointer further up the stack
        // still finds you first, and is not outlined.
        struct Known
        {
            uintptr_t actor;
            int glow;
            float x, y; // ground position (entity X, Y; the scene's x and z)
        };
        static constexpr int kKnownMax = 512;
        Known known[kKnownMax]{};
        int knownCount{0};
        // The model-draw hook (modeldraw.hpp): 0 not tried yet, 1 in (exact owners), -1 not installed (hookWhy says why).
        int hook{0};
        char hookWhy[128]{};
        int quality{1};    // 0 low, 1 medium, 2 high (glow::TapsFor)
        bool bloom{true};
        float width{1.5f}; // walk-by ring radius in px at 1080p; the other rings scale with it
        // Written by the renderer (emberglow.cpp) for /fpui np glow status.
        struct Stats
        {
            uint32_t depthFormat{0};  // D3DFORMAT of the depth surface of the last candidate draw (0 = none seen)
            bool noStencil{false};    // that format has no stencil: outlines are off
            uint32_t draws{0};        // last frame: indexed draws the outline looked at
            uint32_t shaderDraws{0};  // last frame: of those, the ones with a declaration vertex shader
            uint32_t candidates{0};   // last frame: model draws that passed the mesh test
            uint32_t owned{0};        // last frame: of those, the ones whose owner was found (outlined)
            uint32_t otherOwner{0};   // last frame: candidates that belonged to someone not outlined
            uint32_t exact{0};        // last frame: candidates whose owner came from the model-draw hook
            uint32_t spatial{0};      // last frame: candidates whose owner came from their vertices' position
            uint32_t vbPool{0}, vbUsage{0}; // the last character vertex buffer looked at (why positions can't be read)
            uint32_t extraDraws{0};   // last frame: draws added
            uint32_t worldNotIdentity{0}; // last frame: declaration-shader draws rejected for a non-identity WORLD
            uint32_t faults{0};
        } stats;
    };

    // A spell or TP move another actor (monster, NPC, other player) is using, tracked from 0x028 action
    // packets by the target cast module (mod_targetcast.cpp). Times are steady-clock seconds.
    struct ActorCast
    {
        enum class Kind : uint8_t
        {
            Spell,
            TpMove,
        };
        enum class State : uint8_t
        {
            Casting,
            Interrupted,
            Done,
        };
        Kind kind{Kind::Spell};
        State state{State::Casting};
        uint32_t id{0};       // spell id, or ability / monster ability id
        uint32_t target{0};   // server id the action is aimed at (0 = unknown)
        std::string name;
        double start{0};      // when it started
        double length{0};     // estimated cast time in seconds (spells: resource cast time; TP moves: fixed)
        double endedAt{0};    // when it was interrupted / finished (0 while casting)
        uint32_t serial{0};   // Context::castSerial of the packet that last changed this cast
    };

    struct Context
    {
        Camera camera{};
        WorldRing ring{};
        WorldShadows shadows{};
        std::vector<WorldShadows> partyShadows; // party members' Copy Image (shadows module), drawn after yours
        WorldCast cast{};
        QuestPins questPins{};
        WorldSprites worldSprites{};
        GlowSet glow{};
        // The target that got a nameplate (mod_nameplates), and on which frame: the target module then leaves out its own
        // name pill, resist chips and HP pill under the ring, which the plate already shows.
        uint32_t plateTarget{0};
        uint32_t plateTargetFrame{0};
        // Cast bar shown in the strip panel that holds resting / auto-attack (cast bar style "Bar" or "Both").
        struct StripCast
        {
            bool want{false};
            std::string label, right;
            float frac{0};
            Rgba color{1, 1, 1, 1};
        } castStrip{};
        bool ticksPanel{false}; // that strip panel is showing (set by the ticks module every frame)
        float ticksTop{0};      // top of that panel as drawn this frame (it grows up while resting); 0 = not shown
        // The 0x028 action packet being delivered, decoded once by the host (action.hpp). Set only while
        // modules' IncomingPacket runs for an 0x028; null otherwise.
        const action::Packet* action{nullptr};
        // Casts by actor server id. The host updates this before modules see the packet.
        std::unordered_map<uint32_t, ActorCast> actorCasts;
        uint32_t castSerial{0};
        std::string castNote;
        int settingsSection{0}; // section selected in the settings window (IModule::SettingsSections)
        bool settingsOpen{false};                // the settings window is showing
        // A module sets these to open the settings window at its own page and section (the host clears it).
        const class IModule* openSettingsFor{nullptr};
        int openSettingsSection{0};
        bool takePacket{false}; // a module consumed this packet; the client should not see it
        bool commandMenuMoved{false};
        bool dialogsMoved{false};   // game menus over the chat are moved to the command menu frame
        Rect targetBarRect{};       // where the target bar was drawn this frame (empty: not shown)
        float compassTop{0};        // top of the compass / zone pill block this frame (screen px; 0 = not shown)
        bool worldInfoToggle{false}; // the clock pill's World Info button was clicked (mod_compass -> mod_worldinfo)
        bool resetLayout{false};     // Settings' Reset layout was confirmed (mod_mask -> the plugin, which owns every panel)
        // Buff timers on party members (mod_pbuffs.cpp, rebuilt every frame), drawn by the Timers module as its third group.
        struct PartyBuffRow
        {
            std::string member, spellName, tooltip;
            uint16_t spell{0}, buff{0};
            double left{0}, total{0};
            double age{0}; // seconds since it landed, so the Timers panel can tell who missed a recast
        };
        std::vector<PartyBuffRow> partyBuffs;
        // Every tracked party buff timer (mod_pbuffs.cpp, rebuilt every frame, whatever the Timers panel shows), for the
        // party list's buff lane: the game gives other members' icons but not their time left.
        struct PartyBuffTime
        {
            uint32_t memberId{0}; // server id
            uint16_t buff{0};
            double left{0}, total{0};
        };
        std::vector<PartyBuffTime> partyBuffTimes;
        // Render target tracking (worldring.cpp SetRenderTarget hook): the back buffer surface and
        // whether it is the current target. Lets the per-draw-call hooks avoid querying D3D.
        const void* backBuffer{nullptr};
        bool targetIsBackBuffer{true}, targetKnown{false};            // the command menu module is relocating the game's command menu
        const class IModule* settingsModule{nullptr}; // module selected in it
        std::string mapGrid;    // player's map grid square ("H-10"), set by the minimap; empty if unknown
        host::Core* core{nullptr};
        IDirect3DDevice8* device{nullptr};
        const Palette* palette{&kThemes[kDefaultTheme]};
        TextureCache* textures{nullptr};
        Layout layout{};
        std::string resourceDir; // <Ashita>\resources\farplaneui\  (trailing backslash)
        std::string alias;       // host::Config alias for the shared ini
        IDirect3DTexture8* hfade{nullptr};
        IDirect3DTexture8* white{nullptr};
        // The UI mask during module Render. Player status icons submit quads and timer labels here so they
        // draw under the game's menus and macro bar. Null outside that pass. Points at farplaneui::Mask.
        void* underUi{nullptr};

        // Provided by the host.
        void (*printFn)(void* host, const std::string& text){nullptr};
        bool (*commandFn)(void* host, const char* text){nullptr}; // direct /fpui routing (safety net)
        void (*dirtyFn)(void* host){nullptr};
        void* host{nullptr};

        void Print(const std::string& text) const
        {
            if (printFn != nullptr)
                printFn(host, text);
        }
        void MarkDirty(void) const
        {
            if (dirtyFn != nullptr)
                dirtyFn(host);
        }
        auto Art(const char* name, UINT* w = nullptr, UINT* h = nullptr) const -> IDirect3DTexture8*
        {
            return textures != nullptr ? textures->Under(resourceDir, "artkit\\", name, w, h) : nullptr;
        }
    };

    /**
     * Module interface. Override only what you need; every hook has a no-op default.
     *   Name()            short id, also the ini section and the /fpui <name> command prefix
     *   Initialize()      after the plugin loads (settings already loaded)
     *   Direct3DInit()    device available: create textures/fonts
     *   Load()/Save()     read/write your [section] through host::Config
     *   Frame()           once per frame before rendering (state updates)
     *   Render()          ImGui windows (inside Direct3DPresent)
     *   RenderSettings()  your part of the /fpui settings window (a tab)
     *   Command()         /fpui <Name()> args...  (args[0] is the first word after the module name)
     *   IncomingText()    return true to block the line from the native chat log
     *   IncomingPacket()  read-only packet tap
     */
    class IModule
    {
    public:
        virtual ~IModule(void) = default;
        virtual auto Name(void) const -> const char* = 0;
        virtual auto Title(void) const -> const char* { return Name(); }
        virtual void Initialize(Context& ctx) { (void)ctx; }
        virtual void Release(void) {}
        virtual void Direct3DInit(Context& ctx) { (void)ctx; }
        virtual void Load(host::Config* cfg, const char* alias) { (void)cfg; (void)alias; }
        virtual void Save(host::Config* cfg, const char* alias) const { (void)cfg; (void)alias; }
        virtual void Frame(Context& ctx) { (void)ctx; }
        virtual void Render(Context& ctx, host::Gui* gui) { (void)ctx; (void)gui; }
        // Reset layout: a panel that can dock goes back to how it ships (shown, docked or not, unlocked or not, its
        // free-floating place forgotten). Panels that cannot dock keep everything.
        virtual void ResetPlacement(void) {}
        // Settings window: sections listed in the second column (ctx.settingsSection = the selected one).
        virtual auto SettingsSections(void) const -> std::vector<const char*> { return {"General"}; }
        // False keeps the module out of the settings window (internal / not yet user-facing modules).
        virtual auto ShowInSettings(void) const -> bool { return true; }
        virtual void RenderSettings(Context& ctx, host::Gui* gui) { (void)ctx; (void)gui; }
        virtual auto Command(Context& ctx, const std::vector<std::string>& args) -> bool { (void)ctx; (void)args; return false; }
        virtual auto IncomingText(Context& ctx, int32_t mode, const char* message, bool injected) -> bool
        {
            (void)ctx; (void)mode; (void)message; (void)injected;
            return false;
        }
        // Also read lines another plugin / addon already blocked (read-only modules, e.g. the ready check).
        virtual auto ReadsBlockedText(void) const -> bool { return false; }
        // Incoming packets another plugin / addon blocked never reach the game, so modules don't see
        // them either (the UI stays in step with the game). Return true to observe them anyway.
        virtual auto ReadsBlockedPackets(void) const -> bool { return false; }
        // Injected packets (added by an addon) are delivered by default, as the game processes them.
        // Modules that count totals return true so a re-injected copy is not counted twice.
        virtual auto SkipsInjectedPackets(void) const -> bool { return false; }
        virtual void IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
        {
            (void)ctx; (void)id; (void)size; (void)data;
        }
    };

    // ---------------------------------------------------------------------------------------------
    // Shared helpers (ui.cpp)
    // ---------------------------------------------------------------------------------------------
    namespace ui
    {
        auto Lower(std::string s) -> std::string;
        auto ParseInt(const std::string& s, int& out) -> bool;
        auto ParseFloat(const std::string& s, float& out) -> bool;
        auto Join(const std::vector<std::string>& v, size_t from, const char* sep = " ") -> std::string;
        auto Tex(IDirect3DTexture8* t) -> ImTextureRef;
        void Tooltip(host::Gui* gui, const char* text);
        void Section(host::Gui* gui, const Palette& c, const char* label);
        void AccentLine(host::Gui* gui, const Context& ctx, const Rgba& color);
        void Bar(host::Gui* gui, const Palette& c, float frac, const Rgba& fill, float height, const char* overlay);
        // Image at an absolute screen position without disturbing the layout cursor.
        void ImageAt(host::Gui* gui, IDirect3DTexture8* tex, const ImVec2& pos, const ImVec2& size, const ImVec2& uv0, const ImVec2& uv1,
            const Rgba& tint, float alpha = 1.0f);
        // 9-slice frame over [pos, pos+size]; srcMargin in texture pixels, dstMargin on screen.
        auto NineSlice(host::Gui* gui, IDirect3DTexture8* tex, UINT tw, UINT th, const ImVec2& pos, const ImVec2& size, float srcMargin,
            float dstMargin, const Rgba& tint, float alpha = 1.0f) -> bool;
        // Applies a docked rect (Always) or the user rect (FirstUseEver), plus lock flags.
        // autoSize: the window has ImGuiWindowFlags_AlwaysAutoResize, so the user rect's size is not applied.
        auto DockWindow(host::Gui* gui, bool docked, const Rect& dock, const Rect& user, bool locked, bool autoSize = false) -> ImGuiWindowFlags;
        // Reads a free window's rect back so it can be persisted. Returns true if it changed.
        auto ReadBack(host::Gui* gui, Rect& user, bool movable = true, bool resizable = true) -> bool;
        void SaveRect(host::Config* cfg, const char* alias, const char* section, const char* prefix, const Rect& r);
        void LoadRect(host::Config* cfg, const char* alias, const char* section, const char* prefix, Rect& r);
        void SetF(host::Config* cfg, const char* alias, const char* section, const char* key, float v);
        void SetI(host::Config* cfg, const char* alias, const char* section, const char* key, int v);
        void SetB(host::Config* cfg, const char* alias, const char* section, const char* key, bool v);
        auto GetS(host::Config* cfg, const char* alias, const char* section, const char* key, const std::string& def) -> std::string;
        auto ColorToHex(const Rgba& c) -> std::string;
        auto HexToColor(const std::string& s, Rgba& out) -> bool;
    } // namespace ui

} // namespace farplaneui

#endif
