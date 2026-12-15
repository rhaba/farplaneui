/**
 * Farplane UI - helpers shared by the built-in modules.
 */
#ifndef FARPLANEUI_MODULES_COMMON_HPP_INCLUDED
#define FARPLANEUI_MODULES_COMMON_HPP_INCLUDED
#pragma once

#include <functional>
#include "../cfgui.hpp"
#include "../ember_style.h"
#include "../modules.hpp"
#include "../aggrocolor.hpp"

namespace farplaneui::mod
{
    // Action messages, shared so the combat modules agree (they had drifted apart).
    // A skillchain landing: 288-302 and the 385-399 absorb variants, plus the 767-770 newer chains.
    constexpr auto IsSkillchainMessage(uint32_t m) -> bool { return (m >= 288 && m <= 302) || (m >= 385 && m <= 399) || (m >= 767 && m <= 770); }
    // A weapon skill that missed (188) or had no effect (189, 324): an open skillchain is left as it was.
    constexpr auto IsWsNoEffect(uint32_t m) -> bool { return m == 188 || m == 189 || m == 324; }

    // Begins a themed, art-framed window. Always pair with EndPanel() (even when this returns false).
    // Frame: art kit panel_9slice when the PNG loads, otherwise a 1px ember border (color-only fallback).
    struct Panel
    {
        host::Gui* gui{nullptr};
        bool open{false};
        int colors{0}, vars{0};
        bool movable{false}, resizable{false};
        bool baseFont{false}; // Inter pushed for this panel
    };
    // fullRect: padding 0, so the glass is the whole layout rect (the top pills and anything else that must not sit inset).
    auto BeginPanel(Context& ctx, host::Gui* gui, const char* id, bool* show, bool docked, const Rect& dock, const Rect& user, bool locked,
        float bgAlpha, bool useArt, ImGuiWindowFlags extra = 0, bool border = true, bool fullRect = false) -> Panel;
    // section writes that panel's rect after a drag (one flush). A null section still marks the card dirty.
    void EndPanel(Panel& p, Rect* user, bool docked, Context& ctx, const char* section = nullptr, const char* prefix = "win");
    // Strip panels above the band (target bar, points) share one look so they line up: a text row
    // over a thin bar. StripBar draws the bar across the content width at the cursor.
    constexpr float kStripBarH = 6.0f;
    void StripBar(Context& ctx, host::Gui* gui, float frac, const Rgba& fill);

    // Bar styles (bars.cpp): one place draws every progress bar so the Bar Style page restyles them all.
    struct BarStyle
    {
        int shape{0}; // 0 classic, 1 framed, 2 pill, 3 chamfer
        int fill{0};  // ember, twilight, gilded, misty, hatch, stone
        bool tint{true}, animate{true};
        bool timers{true}, meters{false};
    };
    auto Bars(void) -> BarStyle&;
    // meter = HP/MP/TP-style bar (vs timers / cast bar); `color` is the bar's meaning colour.
    void DrawBar(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float frac, const Rgba& color, float alpha, bool meter);
    // One of the ready-made strips (combos\<shape>_track + <shape>_<fill>), cropped to frac.
    void ComboBar(Context& ctx, host::Gui* gui, const ImVec2& pos, const ImVec2& size, float frac, const char* shape, const char* fill, float alpha = 1.0f);
    void LoadBars(host::Config* cfg, const char* alias);
    void SaveBars(host::Config* cfg, const char* alias);
    void BarSettings(Context& ctx, host::Gui* gui);
    // The player's status effects, read from memory (host::Player status icons + timers). A timer is the
    // expiry in 1/60 s on the game's UTC clock: seconds left = (raw - (utc - 0x3C307D70) * 60) / 60;
    // 0x7FFFFFFF = permanent (seconds < 0).
    struct Buff
    {
        uint16_t id{0};
        uint32_t slot{0};
        double seconds{-1};
    };
    // Earth time (Unix seconds) from the game's own clock; the PC clock if that can't be read.
    auto EarthTime(void) -> uint32_t;
    // Fixed objects (doors, counters, home points, moogles, ???, elevators: entity type 2+) that aren't
    // monsters or players. Target overlays skip them unless ShowObjects() is on (Target settings).
    auto IsObject(host::Entity* ent, uint32_t index) -> bool;
    auto ShowObjects(void) -> bool&;
    auto PlayerBuffs(Context& ctx) -> std::vector<Buff>;
    // A party member's buff ids (slot 0 is you; others from the party status icons the game shares, matched by server id).
    auto MemberBuffs(Context& ctx, uint32_t slot, uint32_t serverId) -> std::vector<uint16_t>;
    // True while the client is between zones (host::Player::GetIsZoning).
    auto Zoning(const Context& ctx) -> bool;
    // Entity indices (1..0x3FF) that are monsters (spawn flag 0x10). Rescanned at most 5x a second and
    // shared by the minimap and enemy list, so neither walks the whole entity table every frame.
    // Callers still check render flags / HP per frame on this short list.
    auto NearbyMobs(Context& ctx) -> const std::vector<uint16_t>&;
    // A world point (game X, height, Y; up is -Y) through the captured camera to screen pixels, the projection combat
    // text and quest marks use. False behind the camera or well off screen.
    inline auto ProjectToScreen(const Camera& cam, float screenW, float screenH, float x, float y, float z, ImVec2& out) -> bool
    {
        const auto& v  = cam.view;
        const auto& p  = cam.proj;
        const float vx = x * v._11 + y * v._21 + z * v._31 + v._41;
        const float vy = x * v._12 + y * v._22 + z * v._32 + v._42;
        const float vz = x * v._13 + y * v._23 + z * v._33 + v._43;
        const float vw = x * v._14 + y * v._24 + z * v._34 + v._44;
        const float cx = vx * p._11 + vy * p._21 + vz * p._31 + vw * p._41;
        const float cy = vx * p._12 + vy * p._22 + vz * p._32 + vw * p._42;
        const float cw = vx * p._14 + vy * p._24 + vz * p._34 + vw * p._44;
        if (cw <= 0.01f)
            return false;
        const float nx = cx / cw, ny = cy / cw;
        if (std::abs(nx) > 1.3f || std::abs(ny) > 1.3f)
            return false;
        out = ImVec2((nx + 1.0f) * 0.5f * screenW, (1.0f - ny) * 0.5f * screenH);
        return true;
    }
    // The zone's mob data for a monster (MobDb::Shared, loaded for your zone) as aggro facts. Cached by entity index and
    // server id, so per-frame callers (nameplates, the target ring) do not repeat the name lookups. Unknown outside
    // indices 1..0x3FF or when the zone has no entry.
    auto MobFactsOf(Context& ctx, uint16_t index) -> aggro::MobFacts;
    // What that monster will do about you: your main job level, and resting (status 33), which the server's too-weak
    // check ignores. One answer for the nameplate and the target ring, so the two agree.
    auto MobStance(Context& ctx, uint16_t index) -> aggro::Stance;
    // Someone in your party (slots 0-5, not the alliance; you and trusts included) has `job` as their main job. What
    // Phoenix's hasPartyJob checks for a Corsair roll's job bonus. False for job 0.
    auto PartyHasMainJob(Context& ctx, uint8_t job) -> bool;
    // "WAR", "COR", ...; "" for an unknown id.
    auto JobAbbrev(uint8_t job) -> const char*;
    // Updates Context::actorCasts from the packet the host already decoded. Call before modules.
    void ApplyActorCasts(Context& ctx);
    // Name of the top-most native game menu ("menu    cmdmenu " style, trimmed), empty when none is open
    // (e.g. the command menu, trade, item lists). Signature used by many Ashita addons (XITools).
    auto TopMenuName(void) -> std::string;
    // True while a zone map (/map) or a full region map (the conquest frame) is actually on screen.
    auto MapOnScreen(void) -> bool;
    // True when an open game window (delivery box, macro bar, map, ...) overlaps this screen rectangle.
    // The always-on HUD we replace (status icons, party, chat log, target) does not count. Unknown manager: a
    // named menu other than the status cursor counts as covering.
    auto GameUiCovers(float x, float y, float w, float h, float screenW, float screenH) -> bool;
    // The left-edge popout has two tabs, Treasure Pool and Loot (the user's choice, 2026-11-24:
    // one popout, not two). The treasure module owns the panel; the loot module fills this in so
    // the panel can show its tab. `content` draws the feed from (x, y) at width w, skipping what
    // lies outside [clipTop, clipBottom], and returns the y below the last thing drawn.
    struct LootTab
    {
        bool enabled{false};
        size_t count{0};
        std::function<float(Context&, host::Gui*, float x, float y, float w, float clipTop, float clipBottom)> content;
        int request{0}; // 1: a command asked for the loot tab; 2: for the treasure tab (taken by the panel)
        int density{0}; // 1 compact, 2 full, 3 chip. Treasure applies it, then clears it.
    };
    inline LootTab lootTab;
    // Right-edge popouts share one open panel. 0 shut, 1 quests, 2 the tracker.
    // The tab rects are in screen pixels, written by each panel before it draws.
    struct EdgePop
    {
        int open{0};
        float questTabX{0}, questTabY{0}, questTabW{0}, questTabH{0};
        bool questLive{false};
        float trackTabX{0}, trackTabY{0}, trackTabW{0}, trackTabH{0};
        bool trackLive{false};
    };
    inline EdgePop edgePop;
    // The client's expanded log (fulllog), sampled each Present before we hide it.
    // known: the slot was readable at least once. open: the client wanted it shown
    // this frame and we are the ones hiding it, so our log follows that.
    struct GameLog
    {
        bool known{false};
        bool open{false};
    };
    inline GameLog gameLog;
    // FarplaneUI's chat line can take input this frame (ChatModule writes it each frame). The native UI module
    // hides the game's own input bar only while this is true, so the game's bar is never gone with nothing in its place.
    struct ChatLine
    {
        bool usable{false};
    };
    inline ChatLine chatLine;
    // Clear strip at the screen edge, at 1080p. The open panel stops short of it.
    // Pop-out tab size is ember::style::EdgeTab (16x56), not a per-panel constant.
    inline constexpr float kEdgeGutter = 28.0f;
    // The game has hidden its own interface (cutscenes): 1 yes, 0 no, -1 unknown (pattern not found).
    auto GameInterfaceHidden(void) -> int;
    auto CurrentWeather(void) -> int; // 0 clear .. 19 darkness, -1 unknown
    // Address of that menu's header (name at +0x46), 0 when none is open. Debug / experiments.
    auto TopMenuHeader(void) -> uintptr_t;
    // The live menu object (header pointer at +4), 0 when none is open. Debug / experiments.
    auto TopMenuObject(void) -> uintptr_t;
    auto BuffName(Context& ctx, uint16_t id) -> std::string;
    auto StatusIcon(Context& ctx, uint16_t id) -> IDirect3DTexture8*;
    // Common docked/lock/show subcommands. Returns true if handled.
    auto DockCommand(Context& ctx, const char* name, const std::vector<std::string>& args, bool& show, bool& docked, bool& locked) -> bool;
    void DockSettings(cfg::Grid& g, Context& ctx, bool& show, bool& docked, bool& locked);
    void LoadDock(host::Config* cfg, const char* alias, const char* sec, bool& show, bool& docked, bool& locked, Rect& user);
    void SaveDock(host::Config* cfg, const char* alias, const char* sec, bool show, bool docked, bool locked, const Rect& user);
} // namespace farplaneui::mod

#endif
