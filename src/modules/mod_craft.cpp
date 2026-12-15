/**
 * Craft Guide pop-out. Recipes, search, cheapest path, rank tests, fishing, and can-make
 * counts are a reference. This plugin does not define EMBER_CRAFT_ALLOW_SEND, so it never
 * injects synth packets. Craft the item in the game's own menu.
 */
#include "Ashita.h"

#include "../modules.hpp"
#include "../ember.hpp"
#include "../ember_craft_pen.hpp"
#include "../ember_craft_ui.h"
#include "../ember_rail.h"

#include <chrono>
#include <string>

namespace farplaneui::ember::craft {
Env MakeAshitaEnv(host::Core* core, std::function<void(const std::string&)> say);
}

namespace farplaneui {
namespace craft = ember::craft;
namespace {

constexpr const char* kSection = "ember_dock.craft";

auto Pick(Context& ctx, const char* sub, const char* name) -> IDirect3DTexture8* {
    if (ctx.textures == nullptr || sub == nullptr || name == nullptr)
        return nullptr;
    const bool hi = ctx.layout.screenH / 1080.0f >= 1.5f;
    if (hi) {
        const std::string at2 = std::string(name) + "@2x";
        if (IDirect3DTexture8* tex = ctx.textures->Under(ctx.resourceDir, sub, at2))
            return tex;
    }
    return ctx.textures->Under(ctx.resourceDir, sub, name);
}

void SetTex(Context& ctx, craft::ui::Tex& dst, const char* sub, const char* name, int w, int h, int slice) {
    dst.id = Pick(ctx, sub, name);
    dst.w = w;
    dst.h = h;
    dst.slice = slice;
}

// False until the atlas binds. The first Present can run before the device handoff, and Under
// does not keep a texture from that frame. Latching success there left every craft glyph blank.
auto LoadArt(Context& ctx) -> bool {
    if (ctx.textures == nullptr || ctx.device == nullptr)
        return false;
    auto& atlas = craft::ui::GetAtlas();
    atlas.tex1x = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\craft\\", "craft_icons");
    atlas.tex2x = ctx.textures->Under(ctx.resourceDir, "ember_dock\\textures\\craft\\", "craft_icons@2x");

    auto& tex = craft::ui::GetTex();
    const char* loot = "ember_dock\\textures\\loot\\";
    const char* craftDir = "ember_dock\\textures\\craft\\";
    const char* buttons = "ember_dock\\textures\\config\\buttons\\";
    const char* chrome = "ember_dock\\textures\\chrome\\";
    const char* kinds[3] = {"btn_primary_", "btn_outline_", "btn_danger_"};
    const char* subs[3] = {loot, loot, craftDir};
    const char* states[4] = {"normal", "hover", "pressed", "disabled"};
    for (int kind = 0; kind < 3; ++kind) {
        for (int state = 0; state < 4; ++state) {
            const std::string stem = std::string(kinds[kind]) + states[state];
            SetTex(ctx, tex.btn[kind][state], subs[kind], stem.c_str(), 48, 26, 13);
        }
    }
    const char* tags[5] = {"tag_rare", "tag_ex", "tag_danger", "tag_ok", "tag_dim"};
    const char* rows[5] = {"row_open", "row_lead", "row_warn", "row_dim", "row_hover"};
    for (int i = 0; i < 5; ++i) {
        SetTex(ctx, tex.tag[i], loot, tags[i], 28, 14, 7);
        SetTex(ctx, tex.row[i], loot, rows[i], 32, 32, 11);
    }
    SetTex(ctx, tex.toggleOn, buttons, "toggle_on_normal", 52, 22, 0);
    SetTex(ctx, tex.toggleOff, buttons, "toggle_off_normal", 52, 22, 0);
    for (int state = 0; state < 4; ++state) {
        const std::string plus = std::string("plus_") + states[state];
        const std::string minus = std::string("minus_") + states[state];
        SetTex(ctx, tex.plus[state], buttons, plus.c_str(), 22, 22, 0);
        SetTex(ctx, tex.minus[state], buttons, minus.c_str(), 22, 22, 0);
    }
    SetTex(ctx, tex.checkOn, chrome, "check_on_normal", 16, 16, 0);
    SetTex(ctx, tex.checkOff, chrome, "check_off_normal", 16, 16, 0);
    SetTex(ctx, tex.collapseR, buttons, "collapse_right_normal", 16, 16, 0);
    SetTex(ctx, tex.collapseD, buttons, "collapse_down_normal", 16, 16, 0);
    SetTex(ctx, tex.input, chrome, "input_9slice", 64, 28, 14);
    return atlas.tex1x != nullptr;
}

auto BlankEnv(std::vector<std::string>* lines) -> craft::Env {
    craft::Env env;
    env.now = [] {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    };
    env.rand01 = [] { return 0.0; };
    env.say = [lines](const std::string& text) {
        if (lines != nullptr)
            lines->push_back(text);
    };
    return env;
}

} // namespace

struct CraftModule::Impl {
    std::vector<std::string> lines;
    craft::Controller ctl;
    craft::ui::Panel panel;
    bool hinted = false;
    bool art = false;
    bool primed = false;
    int tabSeen = 0;
    uint64_t stamp = 0;

    Impl() : ctl(BlankEnv(&lines)), panel(ctl) {
        ctl.setPanelOpen = [](bool open) {
            if (open)
                ember::rail::Get().Open("craft");
            else
                ember::rail::Get().Close("craft");
        };
    }

    // Open is the rail's key. Tab is one profile write. Anything else still waits for the full save.
    void Note(Context& ctx) {
        ctl.cfg.lastTab = panel.tab;
        ctl.cfg.open = ember::rail::Get().IsOpen("craft");
        const int tab = panel.tab;
        const uint64_t now = craft::ConfigStamp(ctl.cfg);
        if (!primed) {
            primed = true;
            stamp = now;
            tabSeen = tab;
            return;
        }
        const bool settingsChanged = now != stamp;
        const bool tabChanged = tab != tabSeen;
        stamp = now;
        tabSeen = tab;
        if (settingsChanged)
            ctx.MarkDirty();
        else if (tabChanged && ctx.core != nullptr)
            ember::rail::WriteKey(ctx.core, ctx.alias.c_str(), kSection, "tab", std::to_string(tab).c_str());
    }
};

CraftModule::CraftModule() : impl_(std::make_unique<Impl>()) {}
CraftModule::~CraftModule() = default;

void CraftModule::Initialize(Context& ctx) {
    craft::SetItemNameResolver([core = ctx.core](uint16_t id) {
        if (core == nullptr || core->GetResourceManager() == nullptr)
            return std::string();
        host::Item* item = core->GetResourceManager()->GetItemById(id);
        if (item == nullptr || item->Name[0] == nullptr || item->Name[0][0] == '\0')
            return std::string();
        return std::string(item->Name[0]);
    });
    impl_->ctl.Rebind(craft::MakeAshitaEnv(ctx.core, [lines = &impl_->lines](const std::string& text) { lines->push_back(text); }));
}

void CraftModule::Load(host::Config* cfg, const char* alias) {
    if (cfg == nullptr || alias == nullptr)
        return;
    craft::LoadConfig(impl_->ctl.cfg, [&](const char* key) -> const char* {
        if (key == nullptr)
            return nullptr;
        const char* value = cfg->GetString(alias, kSection, key);
        return (value != nullptr && value[0] != '\0') ? value : nullptr;
    });
    impl_->panel.tab = impl_->ctl.cfg.lastTab;
    impl_->primed = false;
}

void CraftModule::Save(host::Config* cfg, const char* alias) const {
    if (cfg == nullptr || alias == nullptr)
        return;
    impl_->ctl.cfg.lastTab = impl_->panel.tab;
    impl_->ctl.cfg.open = ember::rail::Get().IsOpen("craft");
    craft::SaveConfig(impl_->ctl.cfg, [&](const char* key, const std::string& value) { cfg->SetValue(alias, kSection, key, value.c_str()); });
}

void CraftModule::Frame(Context& ctx) {
    Impl& im = *impl_;
#if !EMBER_CRAFT_ALLOW_SEND
    if (im.ctl.crafter.Running())
        im.ctl.crafter.Stop(craft::Abort::Disabled);
#endif
    im.ctl.Update();
    for (const std::string& line : im.lines)
        ctx.Print(line);
    im.lines.clear();
#if EMBER_CRAFT_ALLOW_SEND
    if (im.ctl.cfg.keyBind && !im.hinted) {
        im.hinted = true;
        ctx.Print("Craft Guide keys are not bound. If F9, F10, and F11 are free: /bind F9 /fpui craft all .   /bind F10 /fpui craft stop   /bind F11 /fpui craft next");
    }
#endif
    ember::rail::Get().SetShown("craft", ember::On());
    ember::rail::Badge badge;
    std::string subtitle;
    im.panel.RailBadge(&badge, &subtitle);
    ember::rail::Get().SetBadge("craft", badge);
    ember::rail::Get().SetSubtitle("craft", subtitle);
}

void CraftModule::Render(Context& ctx, host::Gui* gui) {
    if (gui == nullptr || !ember::On())
        return;
    Impl& im = *impl_;
    if (!im.art)
        im.art = LoadArt(ctx);
    ember::style::SetGui(gui);
    float scale = ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
    if (scale < 0.25f)
        scale = 1.0f;
    const ember::rail::PanelSlide slide = ember::rail::SlideOf("craft", im.panel.WantedHeightPx(scale));
    if (!slide.visible || slide.w < 1.0f || slide.h < 1.0f) {
        im.Note(ctx);
        return;
    }

    gui->SetNextWindowPos(ImVec2(slide.winX, slide.winY), ImGuiCond_Always);
    gui->SetNextWindowSize(ImVec2(std::max(1.0f, slide.winW), std::max(1.0f, slide.winH)), ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                             ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoMove;
    if (slide.e < 1.0f)
        flags |= ImGuiWindowFlags_NoInputs;
    gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    if (gui->Begin("##fpui_craft", nullptr, flags)) {
        const ImGuiIO& io = gui->GetIO();
        craft::ui::Input in;
        in.mouse = io.MousePos;
        in.down = io.MouseDown[0];
        in.clicked = gui->IsMouseClicked(ImGuiMouseButton_Left);
        in.rightClicked = gui->IsMouseClicked(ImGuiMouseButton_Right);
        in.wheel = io.MouseWheel;
        in.dt = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
        in.time = im.ctl.env.now ? static_cast<float>(im.ctl.env.now()) : 0.0f;
        in.scale = scale;
        in.blocked = slide.e < 1.0f;
        in.textInput = [gui](ImVec2 a, ImVec2 b, char* buf, size_t n, const char* hint) {
            if (buf == nullptr || n == 0)
                return false;
            gui->SetCursorScreenPos(a);
            gui->PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
            gui->PushItemWidth(std::max(8.0f, b.x - a.x));
            const std::string id = std::string("##craft_") + (hint != nullptr ? hint : "q");
            const bool changed = gui->InputTextWithHint(id.c_str(), hint != nullptr ? hint : "", buf, n);
            gui->PopItemWidth();
            gui->PopStyleColor(4);
            return changed;
        };
        in.shift = io.KeyShift;
        in.ctrl = io.KeyCtrl;
        in.numberInput = [gui](ImVec2 a, ImVec2 b, char* buf, size_t n, const char* id, bool* active) {
            if (buf == nullptr || n == 0 || id == nullptr)
                return false;
            gui->SetCursorScreenPos(a);
            gui->PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
            gui->PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
            gui->PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 1.0f));
            gui->PushItemWidth(std::max(8.0f, b.x - a.x));
            const bool changed = gui->InputText(id, buf, n, ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
            if (active != nullptr)
                *active = gui->IsItemActive();
            gui->PopItemWidth();
            gui->PopStyleVar();
            gui->PopStyleColor(4);
            return changed;
        };
        in.itemIcon = [&ctx](uint16_t id) -> IDirect3DTexture8* {
            if (ctx.core == nullptr || ctx.textures == nullptr || ctx.core->GetResourceManager() == nullptr || id == 0)
                return nullptr;
            host::Item* item = ctx.core->GetResourceManager()->GetItemById(id);
            if (item == nullptr || item->ImageSize == 0 || item->ImageSize > sizeof(item->Bitmap))
                return nullptr;
            return ctx.textures->Memory(id, item->Bitmap, item->ImageSize);
        };
        in.tooltipPos = [](ImVec2 mouse, ImVec2 size) { return ember::rail::Get().ClampTooltip(mouse, size); };

        craft::ui::Pen pen;
        pen.gui = gui;
        pen.ctx = &ctx;
        const ImVec2 a(slide.x, slide.y);
        const ImVec2 b(slide.x + slide.w, slide.y + slide.h);
        im.panel.Draw(&pen, a, b, a, b, in);
        gui->Dummy(ImVec2(0, 0));
        gui->End();
    } else
        gui->End();
    gui->PopStyleVar();
    im.Note(ctx);
}

void CraftModule::RenderSettings(Context& ctx, host::Gui* gui) {
    (void)ctx;
    if (gui == nullptr)
        return;
    gui->TextWrapped("Craft Guide is the right-rail panel. Open it with /fpui craft.");
    gui->TextWrapped("Search, the cheapest path, rank tests, fishing, and Can make counts are a reference. Craft the item in the game's own menu.");
}

void CraftModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data) {
    (void)ctx;
    if (data == nullptr)
        return;
    if (id == craft::kPktSynthAnim || id == craft::kPktSynthDone || id == craft::kPktZoneIn || id == craft::kPktZoneOut)
        impl_->ctl.crafter.OnPacketIn(id, data, size);
}

auto CraftModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool {
    const std::vector<std::string> lines = craft::Command(impl_->ctl, ui::Join(args, 0));
    for (const std::string& line : lines)
        ctx.Print(line);
    impl_->Note(ctx);
    return true;
}

} // namespace farplaneui
