/**
 * Farplane UI - player status effects (top-left, where the game draws its own).
 *
 * The player's status icons in game order, each with its time left underneath in the native style
 * ("5h", "15m", "42"). Read from memory through mod::PlayerBuffs; hovering an icon shows its name.
 * Right-clicking a cancellable effect cancels it, the same request the statustimers addon sends
 * (packet 0x0F1 with the status id; the game's own "cancel" for an effect).
 * The game's own status icon cursor (keyboard F / controller, game menu "menu    buff", position 1..n at
 * menu object +0x4C) is mirrored here: confirm (the controller's Confirm button or Enter) cancels it.
 * The game's icons are hidden, and a hidden window doesn't take the game's confirm.
 *
 * Icons and timers are submitted to the UI mask and drawn before the game's interface, so a delivery box,
 * map, or macro bar covers them. The ImGui window is only the hover / right-click target, and only while
 * no game window overlaps the grid and the macro palette is not held open.
 */
#include "common.hpp"
#include "../mask.hpp"
#include "../pad.hpp"

namespace farplaneui
{
    namespace
    {
        // Native-style short time: whole hours, then whole minutes, then seconds.
        // Enter only counts while the game window is in front, not when it is pressed in another program.
        auto GameHasFocus(void) -> bool
        {
            DWORD pid = 0;
            ::GetWindowThreadProcessId(::GetForegroundWindow(), &pid);
            return pid == ::GetCurrentProcessId();
        }
        // Ctrl or Alt brings up the game's macro palette. That bar is not always a named menu, so the key
        // is the signal that it is on screen. Tooltips and right-click yield until it closes.
        auto MacroPaletteHeld(void) -> bool
        {
            if (!GameHasFocus())
                return false;
            return (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 || (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        }
        auto Pack(const Rgba& c) -> uint32_t
        {
            const auto ch = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            return 0xFF000000u | (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
        }
        // The nth icon the game shows (same filter as mod::PlayerBuffs, but expired timers are kept).
        auto GameIconAt(Context& ctx, int n) -> uint16_t
        {
            auto* mm     = ctx.core->GetMemoryManager();
            auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
            const int16_t* icons = player != nullptr ? player->GetStatusIcons() : nullptr;
            for (uint32_t i = 0; icons != nullptr && i < 32; ++i)
            {
                const int16_t sid = icons[i];
                if (sid <= 0 || sid == 255)
                    continue;
                if (n-- == 0)
                    return static_cast<uint16_t>(sid);
            }
            return 0;
        }
        auto Short(double s) -> std::string
        {
            char b[16]{};
            const int t = static_cast<int>(std::ceil(s));
            if (t >= 3600)
                ::sprintf_s(b, "%dh", t / 3600);
            else if (t >= 60)
                ::sprintf_s(b, "%dm", t / 60);
            else
                ::sprintf_s(b, "%d", t);
            return b;
        }
        // The game marks which effects the player may cancel (IStatusIcon::CanCancel; statustimers' check).
        auto CanCancel(Context& ctx, uint16_t id) -> bool
        {
            if (id == 0 || id >= 0x400 || id == 255)
                return false;
            auto* rm = ctx.core->GetResourceManager();
            const IStatusIcon* s = rm != nullptr ? rm->GetStatusIconByIndex(id) : nullptr;
            return s != nullptr && s->CanCancel != 0;
        }
        void Cancel(Context& ctx, uint16_t id)
        {
            // 0x0F1 (8 bytes): header (id, size in 4-byte words, sync), then the status id at +4.
            uint8_t p[8] = {0xF1, 0x04, 0, 0, static_cast<uint8_t>(id & 0xFF), static_cast<uint8_t>(id >> 8), 0, 0};
            ctx.core->GetPacketManager()->AddOutgoingPacket(0xF1, sizeof(p), p);
        }
        auto Long(double s) -> std::string
        {
            char b[24]{};
            const int t = static_cast<int>(std::ceil(s));
            if (t >= 3600)
                ::sprintf_s(b, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
            else
                ::sprintf_s(b, "%d:%02d", t / 60, t % 60);
            return b;
        }
    } // namespace

    void StatusModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_)
            return;
        const auto buffs = mod::PlayerBuffs(ctx);
        if (buffs.empty())
            return;
        const float size = iconSize_, gap = gap_, textSize = std::max(10.0f, size * 0.46f);
        const float cellW = size + gap, cellH = size + textSize + 3.0f;
        const int perRow  = std::max(1, perRow_);
        const int count   = static_cast<int>(buffs.size());
        const int rows    = (count + perRow - 1) / perRow;
        const float gridW = cellW * static_cast<float>(std::min(count, perRow));
        const float gridH = cellH * static_cast<float>(rows);
        // Draw with the mask, before the game's interface. ImGui runs after that, so a picture here would sit
        // on top of the delivery box and the macro bar.
        auto* mask = static_cast<Mask*>(ctx.underUi);
        if (mask != nullptr)
        {
            mask->labelPx_ = std::max(mask->labelPx_, static_cast<int>(textSize + 0.5f));
            for (int i = 0; i < count; ++i)
            {
                const auto& b = buffs[static_cast<size_t>(i)];
                const float x = x_ + static_cast<float>(i % perRow) * cellW;
                const float y = y_ + static_cast<float>(i / perRow) * cellH;
                if (IDirect3DTexture8* tex = mod::StatusIcon(ctx, b.id); tex != nullptr)
                    mask->overlay_.push_back(SpriteQuad{tex, x, y, size, size, 0.0f, 0.0f, 1.0f, 1.0f, Rgba{1, 1, 1, 1}});
                if (b.seconds > 0)
                {
                    OverlayLabel lb{};
                    lb.x = x;
                    lb.y = y + size;
                    lb.w = size;
                    lb.argb = b.seconds < 60 ? Pack(art::gold_hi) : 0xFFF5F2E6u;
                    ::sprintf_s(lb.text, "%s", Short(b.seconds).c_str());
                    mask->labels_.push_back(lb);
                }
            }
        }
        // The game's status icon cursor: which of our icons it is on, and confirm = cancel it. This does not
        // need the ImGui window; the game's own selector is the thing on screen.
        if (mod::TopMenuName() == "menu    buff")
        {
            const uintptr_t obj = mod::TopMenuObject();
            const int cursor = obj != 0 ? static_cast<int>(host::SafeRead<uint32_t>(obj + 0x4C, 0u)) - 1 : -1;
            if (obj != 0 && cursor != lastCursor_) // /fpui status align: the game's window rect per cursor move, to a file
                LogAlign(ctx, obj, cursor, count);
            lastCursor_ = cursor;
            const bool enter = GameHasFocus() && (::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
            const bool confirm = pad::Pressed(pad::Confirm) || (enter && !enterDown_);
            enterDown_ = enter;
            // The cursor counts the game's icons, which keep a buff whose timer just ran out until the
            // server removes it; our list drops those. Use the game's list so the cursor buff is cancelled.
            if (confirm && cursor >= 0)
            {
                const uint16_t id = GameIconAt(ctx, cursor);
                if (id != 0 && CanCancel(ctx, id))
                    Cancel(ctx, id);
            }
        }
        else
            enterDown_ = (::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0, lastCursor_ = -2;
        // No hit target over a menu or the macro palette, or the click lands on us instead of the game.
        if (MacroPaletteHeld() || mod::GameUiCovers(x_, y_, gridW, gridH, ctx.layout.screenW, ctx.layout.screenH))
            return;
        gui->SetNextWindowPos(ImVec2(x_, y_), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(gridW + 4.0f, gridH + 4.0f), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags wf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove;
        if (gui->Begin("##fpui_status", nullptr, wf))
        {
            // Unlocked: the whole grid is a drag handle (outlined so it's easy to find).
            if (!locked_)
            {
                gui->SetCursorScreenPos(ImVec2(x_, y_));
                gui->InvisibleButton("##drag", ImVec2(gridW, gridH));
                if (gui->IsItemActive())
                {
                    const ImVec2 d = gui->GetIO().MouseDelta;
                    x_ = std::max(0.0f, x_ + d.x), y_ = std::max(0.0f, y_ + d.y);
                    ctx.MarkDirty();
                }
                if (ctx.white != nullptr)
                    ui::ImageAt(gui, ctx.white, ImVec2(x_ - 2, y_ - 2), ImVec2(gridW + 4, gridH + 4), ImVec2(0, 0), ImVec2(1, 1), art::gold_hi, 0.18f);
            }
            const ImVec2 mouse = gui->GetIO().MousePos;
            if (mask == nullptr)
                gui->PushFont(nullptr, textSize);
            for (int i = 0; i < count; ++i)
            {
                const auto& b = buffs[static_cast<size_t>(i)];
                const float x = x_ + static_cast<float>(i % perRow) * cellW;
                const float y = y_ + static_cast<float>(i / perRow) * cellH;
                // Fallback only: the mask draws these underneath the game. Drawing them here puts them back on top.
                if (mask == nullptr)
                {
                    if (IDirect3DTexture8* tex = mod::StatusIcon(ctx, b.id); tex != nullptr)
                        ui::ImageAt(gui, tex, ImVec2(x, y), ImVec2(size, size), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                    if (b.seconds > 0)
                    {
                        const std::string t = Short(b.seconds);
                        const float tw = gui->CalcTextSize(t.c_str()).x;
                        const ImVec4 col = b.seconds < 60 ? ToVec4(art::gold_hi) : ImVec4(0.96f, 0.95f, 0.9f, 1.0f);
                        const ImVec2 at(x + (size - tw) * 0.5f, y + size);
                        gui->SetCursorScreenPos(ImVec2(at.x + 1, at.y + 1));
                        gui->TextColored(ImVec4(0, 0, 0, 0.85f), "%s", t.c_str());
                        gui->SetCursorScreenPos(at);
                        gui->TextColored(col, "%s", t.c_str());
                    }
                }
                if (mouse.x >= x && mouse.y >= y && mouse.x < x + size && mouse.y < y + size)
                {
                    const bool cancel = CanCancel(ctx, b.id);
                    const char* hint  = cancel ? "\n(right click to cancel)" : "";
                    if (b.seconds > 0)
                        gui->SetTooltip("%s  (%s)%s", mod::BuffName(ctx, b.id).c_str(), Long(b.seconds).c_str(), hint);
                    else
                        gui->SetTooltip("%s%s", mod::BuffName(ctx, b.id).c_str(), hint);
                    if (cancel && gui->IsMouseClicked(ImGuiMouseButton_Right))
                        Cancel(ctx, b.id);
                }
            }
            if (mask == nullptr)
                gui->PopFont();
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
    }

    // The game's (hidden) status window and cursor, next to our own layout: lines our icons up with the game's
    // selector. int16 words of the menu object around its rect (+0x42 x1, +0x44 y1, +0x46 x2, +0x48 y2).
    void StatusModule::LogAlign(Context& ctx, uintptr_t obj, int cursor, int count) const
    {
        if (!alignLog_.On())
            return;
        char b[256]{};
        ::_snprintf_s(b, _TRUNCATE, "cursor %d of %d icons; ours at %.0f,%.0f size %.0f gap 3 perRow %d; screen %.0fx%.0f\r\n    obj int16 +0x38..+0x5E:", cursor + 1,
            count, static_cast<double>(x_), static_cast<double>(y_), static_cast<double>(iconSize_), perRow_, static_cast<double>(ctx.layout.screenW),
            static_cast<double>(ctx.layout.screenH));
        std::string line = b;
        for (uintptr_t o = 0x38; o < 0x60; o += 2)
            line += " " + std::to_string(static_cast<int>(host::SafeRead<int16_t>(obj + o, static_cast<int16_t>(0))));
        alignLog_.Write(::GetTickCount64(), line);
    }

    void StatusModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "status";
        show_     = cfg->GetBool(alias, S, "show", show_);
        iconSize_ = std::clamp(cfg->GetFloat(alias, S, "iconSize2", iconSize_), 16.0f, 48.0f);
        perRow_   = std::clamp(cfg->GetInt32(alias, S, "perRow", perRow_), 4, 32);
        gap_      = std::clamp(cfg->GetFloat(alias, S, "gap", gap_), 0.0f, 24.0f);
        x_        = cfg->GetFloat(alias, S, "x", x_);
        y_        = cfg->GetFloat(alias, S, "y", y_);
        locked_   = cfg->GetBool(alias, S, "locked", locked_);
    }
    void StatusModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "status";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetF(cfg, alias, S, "iconSize2", iconSize_);
        ui::SetI(cfg, alias, S, "perRow", perRow_);
        ui::SetF(cfg, alias, S, "gap", gap_);
        ui::SetF(cfg, alias, S, "x", x_);
        ui::SetF(cfg, alias, S, "y", y_);
        ui::SetB(cfg, alias, S, "locked", locked_);
    }
    auto StatusModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
        {
            show_ = sub == "toggle" ? !show_ : sub == "show";
            ctx.MarkDirty();
            return true;
        }
        if ((sub == "pos" || sub == "move") && args.size() >= 3)
        {
            x_ = std::max(0.0f, static_cast<float>(std::atof(args[1].c_str())));
            y_ = std::max(0.0f, static_cast<float>(std::atof(args[2].c_str())));
            ctx.MarkDirty();
            return true;
        }
        if (sub == "align")
        {
            ctx.Print(tracelog::Switch(alignLog_, ui::OnOff(args.size() > 1 ? args[1] : std::string(), alignLog_.On()),
                tracelog::LogPath(ctx.core->GetInstallPath(), "farplaneui_status.log"), "Status align log",
                "The game's status window while its cursor moves. /fpui status align again to stop."));
            return true;
        }
        if (sub == "lock" || sub == "unlock")
        {
            locked_ = sub == "lock";
            ctx.MarkDirty();
            return true;
        }
        if (sub == "reset")
        {
            x_ = 6.0f, y_ = 6.0f;
            ctx.MarkDirty();
            return true;
        }
        ctx.Print("/fpui status [show|hide] | pos <x> <y> | unlock (drag to move) | lock | reset");
        return true;
    }
    void StatusModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Your status effects in the top-left corner, with time left under each icon.", show_);
        ch |= g.Slider("Icon size", "Icon size in pixels.", iconSize_, 16.0f, 48.0f, "%.0f");
        ch |= g.Slider("Icons per row", "Wrap to a new row after this many.", perRow_, 4, 32);
        ch |= g.Slider("Icon spacing", "Space between icons in pixels. Open the game's status icon cursor (F twice, or the controller) and adjust until each "
                                       "icon sits centred in the game's selector box.", gap_, 0.0f, 24.0f, "%.1f");
        ch |= g.Toggle("Locked", "Turn off, then drag the icons on screen to move them.", locked_);
        ch |= g.Slider("Horizontal position", "Pixels from the left edge of the screen.", x_, 0.0f, ctx.layout.screenW - 40.0f, "%.0f");
        ch |= g.Slider("Vertical position", "Pixels from the top of the screen.", y_, 0.0f, ctx.layout.screenH - 40.0f, "%.0f");
        if (g.Button("Position", "Back to the top-left corner.", "Reset"))
            x_ = 6.0f, y_ = 6.0f, ch = true;
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
