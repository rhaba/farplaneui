/**
 * Farplane UI - panel keys: keyboard shortcuts for the side panels, for players who'd rather not reach for the mouse.
 * Each panel gets a key that opens or closes it, one key steps through them all, and one closes them. The keys are
 * bound through Ashita's keyboard binds (like the Items window's Ctrl+I), only while the chat line is closed, so
 * typing is never taken. Keys are written "ctrl+shift+q" (panelkeys.hpp) and kept under [panelkeys].
 */
#include "common.hpp"
#include "../cfgui.hpp"
#include "../ember.hpp"
#include "../ember_rail.h"
#include "../panelkeys.hpp"

namespace farplaneui
{
    namespace pk = panelkeys;

    namespace
    {
        // The defaults keep to Ctrl+Shift, which neither the game nor FarplaneUI's other keys use.
        const PanelKeysModule::Slot kSlots[PanelKeysModule::kSlotCount] = {
            {"treasure", "Treasure pool", "loot", "ctrl+shift+t"},
            {"dps", "DPS meter", "dps", "ctrl+shift+d"},
            {"tracker", "Tracker", "tracker", "ctrl+shift+r"},
            {"quests", "Quests", "quests", "ctrl+shift+q"},
            {"craft", "Craft guide", "craft", "ctrl+shift+c"},
            {"next", "Next panel", "", "ctrl+shift+n"},
            {"prev", "Previous panel", "", "ctrl+shift+b"},
            {"close", "Close all panels", "", "ctrl+shift+x"},
        };
        // FarplaneUI's own Items keys: a panel key can't take them.
        const pk::Key kReserved[] = {pk::Parse("ctrl+i"), pk::Parse("ctrl+e")};

        auto Keyboard(host::Core* core) -> host::Keyboard*
        {
            auto* input = core != nullptr ? core->GetInputManager() : nullptr;
            return input != nullptr ? input->GetKeyboard() : nullptr;
        }
        // The command a key runs: /fpui keys press <slot>, which acts without printing to chat.
        auto PressCommand(const char* name) -> std::string { return std::string("/fpui keys press ") + name; }
    } // namespace

    PanelKeysModule::PanelKeysModule()
    {
        for (int i = 0; i < kSlotCount; ++i)
            keys_[i] = pk::Parse(kSlots[i].def);
    }

    void PanelKeysModule::Bind(void)
    {
        host::Keyboard* kb = Keyboard(core_);
        if (kb == nullptr || !enabled_)
            return;
        for (int i = 0; i < kSlotCount; ++i)
        {
            const pk::Key& k = keys_[i];
            if (!k.Valid())
                continue;
            kb->Bind(k.dik, true, k.alt, false, k.ctrl, k.shift, false, true, false, PressCommand(kSlots[i].name).c_str());
            bound_[i] = k;
        }
    }

    void PanelKeysModule::Unbind(void)
    {
        host::Keyboard* kb = Keyboard(core_);
        for (auto& k : bound_)
        {
            if (kb != nullptr && k.Valid())
                kb->Unbind(k.dik, true, k.alt, false, k.ctrl, k.shift, false, true, false);
            k = pk::Key{};
        }
    }

    void PanelKeysModule::Rebind(void)
    {
        Unbind();
        Bind();
    }

    void PanelKeysModule::Initialize(Context& ctx)
    {
        core_ = ctx.core;
        Bind();
    }
    void PanelKeysModule::Release(void) { Unbind(); }

    void PanelKeysModule::Load(host::Config* cfg, const char* alias)
    {
        enabled_ = cfg->GetBool(alias, "panelkeys", "enabled", enabled_);
        for (int i = 0; i < kSlotCount; ++i)
        {
            const char* v = cfg->GetString(alias, "panelkeys", kSlots[i].name);
            if (v == nullptr)
                continue;
            const std::string s = ui::Lower(v);
            keys_[i] = s == "none" ? pk::Key{} : pk::Parse(s).Valid() ? pk::Parse(s) : pk::Parse(kSlots[i].def);
        }
        if (core_ != nullptr)
            Rebind();
    }
    void PanelKeysModule::Save(host::Config* cfg, const char* alias) const
    {
        ui::SetB(cfg, alias, "panelkeys", "enabled", enabled_);
        for (int i = 0; i < kSlotCount; ++i)
            cfg->SetValue(alias, "panelkeys", kSlots[i].name, ui::Lower(pk::Format(keys_[i])).c_str());
    }

    auto PanelKeysModule::Find(const std::string& name) const -> int
    {
        for (int i = 0; i < kSlotCount; ++i)
            if (name == kSlots[i].name || (kSlots[i].panel[0] != '\0' && name == kSlots[i].panel))
                return i;
        return -1;
    }

    void PanelKeysModule::Press(int slot)
    {
        auto& rail = ember::rail::Get();
        const Slot& s = kSlots[slot];
        if (s.panel[0] != '\0')
            rail.Toggle(s.panel);
        else if (std::string(s.name) == "close")
            rail.CloseAll();
        else
            rail.Cycle(std::string(s.name) == "next");
    }

    // A key for `slot`, refused if FarplaneUI already uses it. Another panel key with the same key gives it up.
    auto PanelKeysModule::Assign(int slot, const pk::Key& key) -> std::string
    {
        for (const pk::Key& r : kReserved)
            if (key == r)
                return pk::Format(key) + " opens FarplaneUI's Items or Equipment window. Pick another key.";
        std::string note;
        for (int i = 0; i < kSlotCount; ++i)
            if (i != slot && key.Valid() && keys_[i] == key)
            {
                keys_[i] = pk::Key{};
                note     = std::string(" (") + kSlots[i].label + " no longer has a key.)";
            }
        keys_[slot] = key;
        Rebind();
        return std::string(kSlots[slot].label) + ": " + pk::Format(key) + "." + note;
    }

    auto PanelKeysModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string("list") : ui::Lower(args[0]);
        if (sub == "press" && args.size() > 1)
        {
            const int i = Find(ui::Lower(args[1]));
            if (i >= 0)
                Press(i);
            return true;
        }
        if (sub == "on" || sub == "off")
        {
            enabled_ = sub == "on";
            Rebind();
            ctx.MarkDirty();
            ctx.Print(enabled_ ? "Panel keys on. /fpui keys lists them." : "Panel keys off.");
            return true;
        }
        if (sub == "set" && args.size() > 2)
        {
            const int i = Find(ui::Lower(args[1]));
            if (i < 0)
            {
                ctx.Print("No panel '" + args[1] + "'. /fpui keys lists them.");
                return true;
            }
            std::string key;
            for (size_t k = 2; k < args.size(); ++k)
                key += args[k];
            if (ui::Lower(key) == "none")
            {
                ctx.Print(Assign(i, pk::Key{}));
                ctx.MarkDirty();
                return true;
            }
            std::string err;
            const pk::Key parsed = pk::Parse(key, &err);
            if (!parsed.Valid())
            {
                ctx.Print("Can't use '" + key + "': " + err);
                return true;
            }
            ctx.Print(Assign(i, parsed));
            ctx.MarkDirty();
            return true;
        }
        if (sub == "reset")
        {
            for (int i = 0; i < kSlotCount; ++i)
                keys_[i] = pk::Parse(kSlots[i].def);
            Rebind();
            ctx.MarkDirty();
            ctx.Print("Panel keys back to their defaults.");
            return true;
        }
        if (sub == "list")
        {
            ctx.Print(std::string("Panel keys are ") + (enabled_ ? "on" : "off") + " (/fpui keys on|off):");
            for (int i = 0; i < kSlotCount; ++i)
                ctx.Print(std::string("  ") + kSlots[i].label + " - " + pk::Format(keys_[i]) + "   (" + kSlots[i].name + ")");
            ctx.Print("Esc closes the newest panel. Change one: /fpui keys set quests ctrl+shift+q (or none).");
            return true;
        }
        ctx.Print("/fpui keys [list|on|off|set <panel> <key>|reset]");
        return true;
    }

    void PanelKeysModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        g.Section("Panel keys");
        if (g.Toggle("Keyboard shortcuts", "Open and close the side panels without the mouse. The keys work only while the chat line is closed, "
                                           "so typing is never taken. They replace any /bind you had on the same keys.",
                enabled_))
        {
            Rebind();
            ctx.MarkDirty();
        }
        for (int i = 0; i < kSlotCount; ++i)
        {
            const std::string k = pk::Format(keys_[i]);
            g.Info(kSlots[i].label, k.c_str());
        }
        g.Info("Esc", "Closes the newest open panel.");
        if (g.Button("Change a key", "Type /fpui keys set <panel> <key>, for example /fpui keys set quests alt+q. Letters and digits need Ctrl "
                                     "or Alt; F1-F12 can be used alone. Use 'none' to clear one.",
                "Defaults"))
        {
            for (int i = 0; i < kSlotCount; ++i)
                keys_[i] = pk::Parse(kSlots[i].def);
            Rebind();
            ctx.MarkDirty();
        }
        g.Free();
    }
} // namespace farplaneui
