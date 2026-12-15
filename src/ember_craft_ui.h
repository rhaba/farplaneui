// src/ember_craft_ui.h - the Craft Guide pop-out. Draw-list + style helpers only (no ImGui:: globals).
// Registered with the EdgeRail manager as:  g_rail.Register({ "craft", "CRAFT GUIDE", rail::Side::Right, 2, rail::Icon::Craft, 440.f });
// Every length below is LOGICAL px at 1080p; multiply by Input::scale and floor.
#pragma once
#include "ember_craft.h"
#include "ember_rail.h"
#include "ember_style.h"

namespace farplaneui::ember::craft::ui {

// Baked 16 px icon sheet: textures/craft/craft_icons.png (+ @2x). 8 columns x 4 rows, index = Ico. White masks, tinted at draw time.
enum class Ico {
    Wood, Smith, Gold, Cloth, Leather, Bone, Alch, Cook,      // the eight crafts  (== data index)
    Fish, Gear, Path, Book, Rank, Search, Close, ChevR,
    ChevD, ChevL, Check, Warn, Stop, Play, Star, Bag,
    Coin, Plus, Minus, Clock, Skip, Lock, Hammer, Info,
    Count_
};
struct Atlas { IDirect3DTexture8* tex1x = nullptr; IDirect3DTexture8* tex2x = nullptr; static constexpr int kCell = 16, kCols = 8, kRows = 4; };
Atlas& GetAtlas();                                   // the plugin fills it from the TextureCache (VERIFY path: <resources>/textures/craft/)

// Baked art reused from the loot / config sets (same files, no copies) plus the three craft-only ones. Every entry is optional:
// when an id is 0 the panel falls back to a draw-list version, so a missing file never breaks the panel. VERIFY paths against TextureCache::File.
struct Tex { IDirect3DTexture8* id = nullptr; int w = 0, h = 0, slice = 0; };
struct Textures {
    Tex btn[3][4];                 // [primary, outline, danger][normal, hover, pressed, disabled]   textures/loot/btn_*  +  textures/craft/btn_danger_*   48x26, 3-slice x 13
    Tex tag[5];                    // rare ex danger ok dim                                          textures/loot/tag_*     28x14, 3-slice x 7
    Tex row[5];                    // open lead warn dim hover                                       textures/loot/row_*     32x32, 9-slice 11
    Tex toggleOn, toggleOff;       //                                                                textures/config/buttons/toggle_*_normal  52x22
    Tex plus[4], minus[4];         // normal hover pressed disabled                                  textures/config/buttons/{plus,minus}_*   22x22
    Tex checkOn, checkOff;         //                                                                textures/chrome/check_{on,off}_normal   (rank tests)
    Tex collapseR, collapseD;      //                                                                textures/config/buttons/collapse_*_normal 16x16
    Tex input;                     //                                                                textures/chrome/input_9slice            64x28, slice 14
};
Textures& GetTex();

struct Input {
    ImVec2 mouse{ -1.f, -1.f };
    bool   down = false, clicked = false, rightClicked = false;
    float  wheel = 0.f, dt = 0.016f, time = 0.f, scale = 1.f;
    bool   blocked = false;                          // a modal / popup owns the mouse
    // Search box: the plugin runs IGuiManager::InputTextWithHint at this screen rect (frame transparent: the baked input is already drawn).
    // Return true when the text changed. If empty, the box shows the text read-only.
    std::function<bool(ImVec2 a, ImVec2 b, char* buf, size_t n, const char* hint)> textInput;
    // Number field (Settings > Crystal prices): the plugin runs IGuiManager::InputText (digits only) at this screen rect.
    // `id` keeps it unique; *active is set while it has keyboard focus. Returns true when the text changed. Empty: steppers only.
    std::function<bool(ImVec2 a, ImVec2 b, char* buf, size_t n, const char* id, bool* active)> numberInput;
    bool   shift = false, ctrl = false;               // modifier keys held this frame (stepper increments)
    // The game's own 32x32 item icon (the plugin's icon cache; 0 = not available). The panel falls back to the craft glyph.
    std::function<IDirect3DTexture8*(uint16_t itemId)> itemIcon;
    std::function<ImVec2(ImVec2 mouse, ImVec2 size)> tooltipPos;   // rail::Manager::ClampTooltip
};

class Pen;

class Panel {
public:
    explicit Panel(Controller& c) : c_(c) {}
    // Height wanted for rail::Manager::GetPlacement(); the panel scrolls inside when the rail gives it less.
    float WantedHeightPx(float scale) const { return wanted_ * scale; }
    // Badge text for the rail: "N" while crafting, a dot when done / stopped.
    void  RailBadge(rail::Badge* b, std::string* subtitle) const;
    void  Draw(Pen* dl, ImVec2 a, ImVec2 b, ImVec2 clipA, ImVec2 clipB, const Input& in);

    int   tab = 0;                                   // 0..7 craft, 8 fishing, 9 settings  (persisted by Config::lastTab)

private:
    Controller& c_;
    struct Impl; friend struct Impl;
    float  wanted_ = 560.f, scroll_ = 0.f, contentH_ = 0.f;
    float  rowScroll_ = 0.f, rowMax_ = 0.f; ImVec2 rowA_{}, rowB_{}; bool rowLive_ = false;
    // recipes
    char   query_[48] = {}; bool fCan_ = false, fGain_ = false; int sort_ = 0, shown_ = 8;
    int    count_ = 1; double armedAt_ = -10; bool detail_ = false;
    // path / alternatives / fishing
    std::vector<int> openSeg_; int altLevel_ = -1; bool open_[6] = { false, false, true, false, false, false }; // 0 ranks 1 path 2 recipes 3 alternatives 4 isolate 5 fish-help
    char   fishQuery_[40] = {}; bool fishSkill_ = false, fishJunk_ = true; int fishSort_ = 0, fishShown_ = 14;
    int    drag_ = 0;
    // crystal price fields: the text being typed, and whether each field has focus (set by Input::numberInput)
    char   priceBuf_[data::kCraftCount][8] = {}; bool priceActive_[data::kCraftCount] = {};
    // per-frame caches
    Inventory inv_; double invAt_ = -10; std::vector<const data::Recipe*> list_; uint64_t listKey_ = 0;
    engine::Plan plan_; uint64_t planKey_ = 0; int planRev_ = 0;
    std::string tip_; ImVec2 tipAt_{ 0, 0 };
};

} // namespace
