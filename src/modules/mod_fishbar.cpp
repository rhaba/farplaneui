/**
 * Farplane UI - fishing fatigue bar. The game draws its fatigue gauge inside its party window, so with that window
 * hidden by Native UI there is no gauge. This draws our own in the cast bar's slot while a fish is on the line.
 *
 * READ ONLY: it reads the client's fishing struct each frame and never writes game memory or sends anything.
 *
 * Where the numbers live (our own Ghidra analysis of FFXiMain.dll, a memory dump from 2026-11-07; RVAs):
 *   - The 0x115 handler (0x09FD30, registered at 0x09472D) allocates a 0x38-byte struct of int32s when a fight
 *     starts and stores its pointer in a global (0x487EE8): max, live and shown stamina from packet +4, regen,
 *     arrow damage / regen, time (packet +0x10 * 60). An 8-byte struct (global 0x487EE4) holds intuition and the
 *     "gold arrow" flag at +4.
 *   - The fight update (0x089850) subtracts arrow damage from `live`, adds regen per tick, clamps it to 0..max and
 *     eases `shown` toward it for the gauge.
 *   - The struct is freed and the global zeroed when the fight ends, the fishing status ends, or you zone.
 * Pattern A is at the start of 0x089850 (MOV EAX,[global]); pattern B is in the 0x115 handler, which stores the
 * same global (and loads the intuition one). Both must match exactly once and agree, else the bar stays off: a
 * client update that moved things gives "not supported", never a wrong read. /fpui fishbar status says which.
 */
#include "common.hpp"
#include "../cfgui.hpp"
#include "../ember.hpp"
#include "../fishbar.hpp"

#include <cstdio>

namespace farplaneui
{
    namespace fb = fishbar;

    namespace
    {
        // A: fight update prologue, MOV EAX,[fish global] at +1.
        constexpr const char* kPatternA = "A1????????83EC0853568BF18B480433DB3BCB750E6A018BCEE8";
        // B: 0x115 handler, MOV EAX,[intuition global] at +1 ... MOV [fish global],EAX at +0x2C.
        constexpr const char* kPatternB = "A1????????85C00F85????????6A08E8????????6A38A3????????E8????????8B0D????????83C40885C9A3";

        auto Image(uintptr_t& base, uintptr_t& size) -> bool
        {
            const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
            if (m == nullptr)
                return false;
            base          = reinterpret_cast<uintptr_t>(m);
            const auto* d = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* n = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(d->e_lfanew));
            size          = n->OptionalHeader.SizeOfImage;
            return size > 64;
        }
        // The address the pattern's 4-byte operand at `offset` holds, only if the pattern occurs exactly once.
        auto Operand(uintptr_t base, uintptr_t size, const char* pattern, uintptr_t offset, int* matches) -> uintptr_t
        {
            const uintptr_t at = host::FindPattern(base, size, pattern, 0, 0);
            if (at == 0)
            {
                *matches = 0;
                return 0;
            }
            *matches = host::FindPattern(base, size, pattern, 0, 1) == 0 ? 1 : 2;
            if (*matches != 1)
                return 0;
            const uintptr_t v = host::SafeRead<uint32_t>(at + offset, 0u);
            return v >= base && v < base + size ? v : 0; // a global inside FFXiMain's image, nothing else
        }
    } // namespace

    void FishBarModule::Resolve(void)
    {
        resolved_ = true;
        uintptr_t base = 0, size = 0;
        if (!Image(base, size))
        {
            status_ = "FFXiMain.dll isn't loaded.";
            return;
        }
        int ma = 0, mb = 0;
        const uintptr_t a = Operand(base, size, kPatternA, 1, &ma);
        const uintptr_t b = Operand(base, size, kPatternB, 0x2C, &mb);
        fish_             = fb::Agree(a, b);
        gold_             = fish_ != 0 ? Operand(base, size, kPatternB, 1, &mb) : 0;
        char s[160];
        if (fish_ != 0)
            std::snprintf(s, sizeof s, "Found the fishing data (FFXiMain+0x%X).", static_cast<unsigned>(fish_ - base));
        else
            std::snprintf(s, sizeof s, "Not supported by this game client (pattern A %s, pattern B %s%s). The bar stays off.",
                ma == 1 ? "found" : ma == 0 ? "missing" : "not unique", mb == 1 ? "found" : mb == 0 ? "missing" : "not unique",
                ma == 1 && mb == 1 ? ", and they disagree" : "");
        status_ = s;
    }

    void FishBarModule::Frame(Context& ctx)
    {
        (void)ctx;
        if (!resolved_ && ::GetModuleHandleA("FFXiMain.dll") != nullptr)
            Resolve();
    }

    void FishBarModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!show_ || fish_ == 0 || mod::Zoning(ctx))
            return;
        const uintptr_t f = host::SafeRead<uint32_t>(fish_, 0u);
        if (f == 0)
            return; // no fight
        int32_t raw[fb::kFieldCount];
        for (int i = 0; i < fb::kFieldCount; ++i)
            raw[i] = host::SafeRead<int32_t>(f + static_cast<uintptr_t>(i) * 4u, -1);
        const uintptr_t gs = gold_ != 0 ? host::SafeRead<uint32_t>(gold_, 0u) : 0u;
        const bool gold    = gs != 0 && host::SafeRead<int32_t>(gs + 4u, 0) != 0;
        const fb::View v   = fb::Interpret(raw, fb::kFieldCount, gold);
        if (!v.valid)
            return;

        // The cast bar's slot (PlaceTopPills owns it); you don't cast while fishing.
        const float screen = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
        float x = ctx.layout.castBar.x, y = ctx.layout.castBar.y, w = ctx.layout.castBar.w, h = ctx.layout.castBar.h;
        if (w < 1.0f || h < 1.0f)
        {
            w = std::floor(320.0f * screen);
            h = std::floor(40.0f * screen);
            x = std::floor((ctx.layout.screenW - w) * 0.5f);
            const float row = ctx.layout.targetbar.h > 1.0f ? ctx.layout.targetbar.y : std::floor(823.0f * screen);
            y = row - std::floor(130.0f * screen) - h;
        }
        const float u = h / 40.0f;
        auto fl       = [&](float logical) { return std::floor(logical * u); };
        const auto& t = ember::T();

        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(ctx.layout.screenW, ctx.layout.screenH), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                       ImGuiWindowFlags_NoBackground;
        if (gui->Begin("##fpui_fishbar", nullptr, flags))
        {
            ember::RoundRect(gui, ImVec2(x, y), ImVec2(w, h), t.glass, v.gold ? t.amber : t.edge, std::max(1.0f, fl(8.0f)), v.gold ? std::max(1.0f, fl(2.0f)) : 1.0f);
            const float inset = std::max(1.0f, fl(10.0f)), trackH = std::max(1.0f, fl(8.0f));
            const float tx = std::floor(x + inset), ty = std::floor(y + h - inset - trackH), tw = std::max(1.0f, std::floor(w - inset * 2.0f));
            // Green while the fish is strong, ember as it tires, gold on a gold arrow.
            const Rgba fill = v.gold ? t.amber : v.exhausted ? t.ok : v.shown > 0.5f ? t.ember : t.amber;
            mod::DrawBar(ctx, gui, ImVec2(tx, ty), ImVec2(tw, trackH), v.shown, fill, 1.0f, false);

            const float bandH = std::max(1.0f, ty - y);
            gui->PushFont(nullptr, std::max(10.0f, fl(13.0f)));
            const float th = gui->GetTextLineHeight();
            const float ly = std::floor(y + (bandH - th) * 0.5f);
            const char* label = v.exhausted ? "Fish tired - reel it in" : v.gold ? "Gold arrow!" : "Fish stamina";
            ember::Text(gui, ImVec2(tx, ly), v.exhausted ? t.ok : v.gold ? t.amber : t.ivory, label);
            char right[48];
            const int secs = static_cast<int>(v.secondsLeft + 0.999);
            std::snprintf(right, sizeof right, "%d%%   %d:%02d", static_cast<int>(v.live * 100.0f + 0.5f), secs / 60, secs % 60);
            ember::TextRight(gui, tx + tw, ly, v.warning ? t.bad : t.muted, right);
            gui->PopFont();
        }
        gui->End();
    }

    void FishBarModule::Load(host::Config* cfg, const char* alias) { show_ = cfg->GetBool(alias, "fishbar", "show", show_); }
    void FishBarModule::Save(host::Config* cfg, const char* alias) const { ui::SetB(cfg, alias, "fishbar", "show", show_); }

    auto FishBarModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string a = args.empty() ? std::string("status") : ui::Lower(args[0]);
        if (a == "on" || a == "off")
        {
            show_ = a == "on";
            ctx.MarkDirty();
            ctx.Print(std::string("Fishing bar ") + (show_ ? "on." : "off."));
        }
        else if (a == "status")
        {
            if (!resolved_)
                Resolve();
            ctx.Print(std::string("Fishing bar: ") + status_);
        }
        else
            ctx.Print("Usage: /fpui fishbar [on|off|status]");
        return true;
    }

    void FishBarModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        g.Section("Fishing bar");
        if (g.Toggle("Show the fishing bar", "A fatigue bar in the cast bar's place while a fish is on the line, for when the game's party window "
                                             "(where its own gauge lives) is hidden. Read only: it reads the game's fishing data, nothing else.",
                show_))
            ctx.MarkDirty();
        g.Info("Status", resolved_ ? status_.c_str() : "Not checked yet.");
        g.Free();
    }
} // namespace farplaneui
