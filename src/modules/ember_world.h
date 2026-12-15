// FarplaneUI - World Info, Ember Glass layout (Prompt G, ember_dock_world pack).
//
// Rules (same as every Ember pack):
//   * Every size below is 1080p logical px. k = screenH / 1080 (ctx.layout.screenH). F(v) = floor(v * k).
//   * Every rect is floored once, in MakeWorldLayout or the row layout. Draw code and hit code read the SAME Rect.
//   * Hit targets are >= 28x28 logical (never below 24 after scaling). HitRect() asserts it in debug.
//   * Text is centered in its band: y = band.y + floor((band.h - lineH) * 0.5) via TextInBand.
//   * The window chrome is the shared Popout frame once Prompt E's DrawFrame lands; until then WorldFrame()
//     paints the same tokens through ember::Glass + ember::RoundRect (1 px brass rim, radius 8 -> 10 at 1440p).
//   * Nothing in Render allocates per frame: WorldCache rebuilds on Vana'diel day / hour / element changes.
#pragma once

#include "../cfgui.hpp"
#include "../ember.hpp"
#include "../module.hpp"
#include "../worldinfo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace farplaneui::world
{
    namespace wi = worldinfo;

    // ---- tokens (1080p logical) ---------------------------------------------------------------------------
    struct Tokens
    {
        float winW{680}, winH{640}, minW{600}, minH{560};
        float pad{16}, headH{48}, tabY{60}, tabH{32}, bodyY{104}, footH{32};
        float radius{8};
        float tileRadius{6};
        float chipH{28}, chipGap{6}, chipPadL{10}, chipPadR{12}, chipIcon{16};
        float closeSize{28}, headChipH{28};
        float rowH{28}, headRowH{24};
        float forecastH{164}, dayGap{8};
        float guildListW{168}, guildRowH{30}, guildRowGap{2};
        float shopRowH{52}, badgeW{64}, badgeH{20}, timelineW{132}, countdownW{76};
        float routeRowH{54}, routeIcon{24}, cycleH{4};
        float cardHeadH{32}, cardGap{12};
        float minHit{28}, hardMinHit{24};
        float fTitle{15}, fTab{13}, fBody{13}, fSmall{11}, fCaps{11}, fCapsSmall{10}, fNum{12}, fNumMid{15}, fNumBig{17}, fClock{34};
    };
    inline constexpr Tokens kTok{};

    // Element tints (kElementNames order: Fire, Ice, Wind, Earth, Lightning, Water, Light, Dark) and their glyphs.
    inline constexpr Rgba kElementTint[wi::kElements] = {hex(0xf08a5d), hex(0x8fd3ff), hex(0x8fe08a), hex(0xe0c36a), hex(0xc79bff), hex(0x6fa8ff),
        hex(0xf4f1e6), hex(0xa8a0c0)};
    inline constexpr const char* kElementGlyph[wi::kElements] = {"fire", "ice", "wind", "earth", "lightning", "water", "light", "dark"};
    inline constexpr const char* kElementChip[wi::kElements]  = {"Fire", "Ice", "Wind", "Earth", "Thunder", "Water", "Light", "Dark"};
    // Day -> element (Firesday Fire, Earthsday Earth, Watersday Water, Windsday Wind, Iceday Ice,
    // Lightningday Lightning, Lightsday Light, Darksday Dark), in kElementNames order.
    inline constexpr int kDayElement[8] = {0, 3, 5, 2, 1, 4, 6, 7};

    // ---- geometry -----------------------------------------------------------------------------------------
    struct Geo
    {
        float k{1.0f};
        auto F(float v) const -> float { return std::floor(v * k); }
        auto Stroke(void) const -> float { return std::max(1.0f, std::floor(k)); }
    };
    inline auto GeoFor(const Context& ctx) -> Geo { return Geo{ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f}; }

    enum class Tab : int { Weather = 0, Guilds = 1, Travel = 2, Calendar = 3, Count = 4 };

    struct WorldLayout
    {
        Rect win, head, title, close, tabs, tab[4], body, foot;
    };
    // Window rect from ImGui (pos/size). Everything else derives from it; floored once.
    auto MakeWorldLayout(const Geo& g, const ImVec2& pos, const ImVec2& size) -> WorldLayout;

    // ---- caches (no per-frame allocation) -------------------------------------------------------------------
    struct DayForecast
    {
        int64_t day{0};
        int count{0};
        wi::Chance c[3]{}; // likeliest first
    };
    struct RollRow
    {
        uint16_t zone{0};
        uint8_t today{0}, tomorrow{0};       // summed % of the element's weathers
        uint8_t wToday[2]{}, wTomorrow[2]{}; // weather ids; n* says how many are set
        uint8_t nToday{0}, nTomorrow{0};
        bool instanced{false};
    };
    struct WorldCache
    {
        int64_t day{-1};
        uint16_t zone{0xFFFF};
        int element{-1};
        bool openOnly{true};
        bool hasCalendar{false}; // the player's zone has a weather calendar
        DayForecast forecast[5]{};
        std::vector<RollRow> rolls;         // rebuilt only on day / element / filter change
        std::vector<std::string> zoneNames; // index = zone id, filled lazily from the resource manager once
        int64_t shopHour{-1};
        double shopAt{0};                   // Earth time shopHours was built; changeIn - (now - shopAt) is live
        std::vector<wi::Hours> shopHours;   // one per kGuildShops entry, rebuilt when the Vana'diel hour changes
        void Update(Context& ctx, double now, uint16_t zone, int element, bool openOnly);
        auto ZoneName(Context& ctx, uint16_t zone) -> const std::string&;
        auto ChangeIn(size_t shop, double now) const -> double { return shop < shopHours.size() ? std::max(0.0, shopHours[shop].changeIn - (now - shopAt)) : 0.0; }
    };
    // Instanced / battlefield zones you cannot farm weather in (Cloisters, Dynamis, Limbus, Assault, Nyzul,
    // Riverne, BCNM arenas). Display-only (the "Open zones only" filter).
    auto IsInstancedZone(uint16_t zone) -> bool;

    // ---- moon -----------------------------------------------------------------------------------------------
    // Baked texture index 0..15 (0 new, 8 full, 1..7 waxing, 9..15 waning). MoonDay 0 is full, 42 new.
    inline auto MoonIndex(int64_t day) -> int
    {
        const int m = wi::MoonDay(day);
        return static_cast<int>(std::lround(((m + 42) % 84) / 84.0 * 16.0)) % 16;
    }
    inline auto MoonWaxing(int64_t day) -> bool { return wi::MoonDay(day) > 42; }
    auto MoonPhaseName(int64_t day) -> const char*;

    // ---- text into caller buffers (no std::string) ----------------------------------------------------------
    void SpanTo(char* out, size_t n, double seconds);         // "4:38", "1:40:36", "6d 19:55"
    void VanaClockTo(char* out, size_t n, double unix);       // Vana'diel "HH:MM"
    void LocalClockTo(char* out, size_t n, double unix);      // the PC's clock, "Sun 9:00 AM"
    void LocalTimeTo(char* out, size_t n, double unix);       // the PC's clock, "9:00 AM"
    auto RouteTitle(size_t route) -> const char*;             // "Bastok → Jeuno" (built once)
    auto RouteKind(const wi::Route& r) -> const char*;        // "Airship", "Boat", "Manaclipper", "Barge"
    auto RouteGlyph(const wi::Route& r) -> const char*;       // "airship", "boat", "clipper", "barge"
    auto WeatherGlyph(int weather) -> const char*;            // the element's glyph, or clear / sun / cloud / fog

    // ---- draw + hit helpers (IGuiManager, absolute screen coords) -----------------------------------------
    auto HitRect(IGuiManager* gui, const char* id, const Rect& r, bool* hovered = nullptr) -> bool;
    void TextInBand(IGuiManager* gui, cfg::Font f, float px, const Rect& band, const Rgba& c, const char* s, int align /*-1 L, 0 C, 1 R*/);
    auto TextW(IGuiManager* gui, cfg::Font f, float px, const char* s) -> float;
    void WorldFrame(Context& ctx, IGuiManager* gui, const Rect& r, float radius, bool deep);
    void Card(Context& ctx, IGuiManager* gui, const Geo& g, const Rect& r);
    void CardHead(IGuiManager* gui, const Geo& g, const Rect& card, const char* titleCaps, const char* right);
    void Hairline(Context& ctx, IGuiManager* gui, float x, float y, float w, const Rgba& c);
    auto Chip(Context& ctx, IGuiManager* gui, const Geo& g, const char* id, const Rect& r, const char* label, const char* glyph, bool on) -> bool;
    auto ChipWidth(IGuiManager* gui, const Geo& g, const char* label, bool hasIcon) -> float;
    void Badge(IGuiManager* gui, const Geo& g, const Rect& r, const Rgba& c, const char* label);
    void Timeline24(Context& ctx, IGuiManager* gui, const Rect& r, int opens, int closes, bool holiday, double vanaHour);
    void CycleTrack(Context& ctx, IGuiManager* gui, const Rect& r, const wi::Route& route, double pos, bool boarding);
    void StackBar(Context& ctx, IGuiManager* gui, const Rect& r, const DayForecast& f);
    void FillBar(Context& ctx, IGuiManager* gui, const Rect& r, float frac, const Rgba& c);
    // A baked glyph at logicalPx (16/20/24 -> 21/27/32 at 1440p), left edge x, centred on cy. Never stretched up.
    void Icon(Context& ctx, IGuiManager* gui, const char* name, float logicalPx, const Geo& g, float x, float cy);
    void MoonIcon(Context& ctx, IGuiManager* gui, int index, float logicalPx, const Geo& g, float x, float cy);

    // ---- slash commands ---------------------------------------------------------------------------------------
    enum class Verb { Toggle, Show, Hide, Reset, Refresh, OpenTab, Where, Next, Shop, TurnIns, Rse, Moon, Conquest, Time, Help };
    struct WorldCmd
    {
        Verb verb{Verb::Toggle};
        Tab tab{Tab::Weather};
        int element{-1}; // 0..7 (kElementNames order) or -1
        int guild{-1};   // index into kGuildNames
        int travel{-2};  // -2 not given, -1 all, 0..3 kTravelGroups
        std::string text;
    };
    // The Guilds tab's list, in this order (12 entries; the first 9 craft guilds map to wi::kCraftGuildNames by name).
    inline constexpr const char* kGuildNames[] = {"Alchemy", "Bonecraft", "Clothcraft", "Cooking", "Fishing", "Goldsmithing", "Leathercraft", "Smithing",
        "Woodworking", "Tenshodo", "Linkshell", "Chips"};
    inline constexpr int kGuildCount = 12;
    inline constexpr const char* kTravelGroups[] = {"Airships", "Boats", "Manaclipper", "Barge"};
    auto ParseWorldCmd(const std::vector<std::string>& args) -> WorldCmd;
    auto ParseElement(const std::string& s) -> int; // fire, ice, wind, earth, thunder|lightning, water, light, dark (prefixes ok)
    // Chat lines (computed only when a command runs).
    auto LinesWhere(Context& ctx, WorldCache& c, double now, int element, int maxRows) -> std::vector<std::string>;
    auto LinesNext(double now, const std::string& text) -> std::vector<std::string>;
    auto LinesShop(Context& ctx, WorldCache& c, double now, const char* guild) -> std::vector<std::string>;
    auto LinesCalendar(double now, Verb v) -> std::vector<std::string>;
} // namespace farplaneui::world
