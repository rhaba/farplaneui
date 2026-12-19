/**
 * Farplane UI - Copyright (c) 2026
 *
 * Holistic refined/ornate UI replacement for Final Fantasy XI, as one Ashita v4 C++ plugin.
 * v0.3: module host. Each feature is an IModule (module.hpp); see README "Adding a module".
 */

#include "farplaneui.hpp"
#include "cfgui.hpp"
#include "pad.hpp"
#include "modules/common.hpp"
#include "ember.hpp"
#include "ember_rail.h"
#include "usability/ember_access.h"
#include "usability/usab_host.hpp"
#include "version.hpp"
#include "cfgrecorder.hpp"
#include "iniwriter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kAlias = "farplaneui";

        // [layout] key of one theme's text colour: text_ember_text, text_modern_hint...
        auto TextKey(ember::DockTheme theme, ember::TextRole role) -> std::string
        {
            return std::string("text_") + ember::DockThemeName(theme) + "_" + ember::TextRoleName(role);
        }

        auto Tokens(const char* command) -> std::vector<std::string>
        {
            std::vector<std::string> out;
            std::istringstream in(command != nullptr ? command : "");
            std::string tok;
            while (in >> tok)
                out.push_back(tok);
            return out;
        }
        auto NowSeconds(void) -> double
        {
            return static_cast<double>(::GetTickCount64()) / 1000.0;
        }
        void HostPrint(void* host, const std::string& text) { static_cast<plugin*>(host)->Print(text); }
        void HostDirty(void* host) { static_cast<plugin*>(host)->MarkDirty(); }
        plugin* g_host = nullptr; // for the chat publish hook, which is called from client code
    } // namespace

    void ChatAcceptPublished(int mode, const char* text)
    {
        if (g_host != nullptr)
            g_host->AcceptPublishedChat(mode, text);
    }

    plugin::plugin(void)
        : core_{nullptr}
        , log_{nullptr}
        , device_{nullptr}
        , id_{0}
    {
        auto mask = std::make_unique<MaskModule>();
        auto chat = std::make_unique<ChatModule>();
        mask_     = mask.get();
        chat_     = chat.get();
        modules_.push_back(std::move(mask));
        modules_.push_back(std::move(chat));
        modules_.push_back(std::make_unique<MinimapModule>());
        modules_.push_back(std::make_unique<InventoryModule>());
        modules_.push_back(std::make_unique<PartyModule>());
        modules_.push_back(std::make_unique<EquipModule>());
        modules_.push_back(std::make_unique<ItemsModule>());
        modules_.push_back(std::make_unique<TargetModule>());
        modules_.push_back(std::make_unique<TargetBarModule>());
        modules_.push_back(std::make_unique<TargetCastModule>()); // after the target bar: uses ctx.targetBarRect
        modules_.push_back(std::make_unique<NameplateModule>()); // after the target bar; plates under the game's menus
        modules_.push_back(std::make_unique<PointsModule>());
        modules_.push_back(std::make_unique<TicksModule>());
        modules_.push_back(std::make_unique<NotifyModule>());
        modules_.push_back(std::make_unique<RecastModule>());
        modules_.push_back(std::make_unique<CastBarModule>());
        modules_.push_back(std::make_unique<StatusModule>());
        modules_.push_back(std::make_unique<EnemyModule>());
        modules_.push_back(std::make_unique<ReadyCheckModule>());
        modules_.push_back(std::make_unique<AllianceModule>());
        modules_.push_back(std::make_unique<CompassModule>());
        modules_.push_back(std::make_unique<WorldInfoModule>()); // after the compass: reads its button click
        modules_.push_back(std::make_unique<UpdateModule>()); // daily check against farplane.org
        modules_.push_back(std::make_unique<FishBarModule>()); // fatigue bar while fishing (reads the client's fishing struct)
        modules_.push_back(std::make_unique<PanelKeysModule>()); // keyboard shortcuts for the side panels
        {
            auto cmdmenu = std::make_unique<CommandMenuModule>();
            cmdmenu_     = cmdmenu.get();
            modules_.push_back(std::move(cmdmenu));
        }
        modules_.push_back(std::make_unique<BarStyleModule>());
        modules_.push_back(std::make_unique<DpsModule>());
        modules_.push_back(std::make_unique<QuestModule>());
        modules_.push_back(std::make_unique<TrackerModule>()); // after quests: its window is drawn on top of that panel
        modules_.push_back(std::make_unique<CraftModule>());
        modules_.push_back(std::make_unique<FrameFontModule>());
        modules_.push_back(std::make_unique<TreasureModule>());
        modules_.push_back(std::make_unique<LootModule>()); // after the treasure pool: it sits below that panel
        modules_.push_back(std::make_unique<ShadowModule>());
        modules_.push_back(std::make_unique<PadModule>());
        modules_.push_back(std::make_unique<MobDebuffModule>());
        modules_.push_back(std::make_unique<PartyBuffModule>());
        modules_.push_back(std::make_unique<SkillchainModule>());
        modules_.push_back(std::make_unique<CorModule>());
        modules_.push_back(std::make_unique<CombatTextModule>());
        modules_.push_back(std::make_unique<CrankWatchModule>());
        {
            auto gs   = std::make_unique<GearSwapModule>();
            gearswap_ = gs.get();
            modules_.push_back(std::move(gs));
        }
        auto native = std::make_unique<NativeUiModule>(chat_->HideNativeFlag());
        native_     = native.get();
        modules_.push_back(std::move(native));
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            if (modules_[i].get() == chat_)
                chatIndex_ = i;
            if (modules_[i].get() == gearswap_)
                gearswapIndex_ = i;
            if (modules_[i].get() == native_)
                nativeIndex_ = i;
            if (modules_[i].get() == cmdmenu_)
                cmdmenuIndex_ = i;
        }
        health_.resize(modules_.size());
        for (const auto& m : modules_)
            anyReadsBlockedPackets_ |= m->ReadsBlockedPackets();
    }

    plugin::~plugin(void) {}

    auto plugin::GetName(void) const -> const char* { return "FarplaneUI"; }
    auto plugin::GetAuthor(void) const -> const char* { return "Farplane Team"; }
    auto plugin::GetDescription(void) const -> const char* { return "A holistic refined/ornate UI replacement for Final Fantasy XI."; }
    auto plugin::GetLink(void) const -> const char* { return ""; }
    auto plugin::GetVersion(void) const -> double { return kPluginVersion; }
    auto plugin::GetInterfaceVersion(void) const -> double { return ASHITA_INTERFACE_VERSION; }
    auto plugin::GetPriority(void) const -> int32_t { return 0; }
    auto plugin::GetFlags(void) const -> uint32_t
    {
        return (uint32_t)(Ashita::PluginFlags::UseDirect3D | Ashita::PluginFlags::UseCommands | Ashita::PluginFlags::UseText | Ashita::PluginFlags::UsePackets);
    }

    auto plugin::Initialize(host::Core* core, host::Log* logger, const uint32_t id) -> bool
    {
        core_ = core;
        log_  = logger;
        id_   = id;

        ctx_.core        = core;
        ctx_.textures    = &textures_;
        ctx_.resourceDir = std::string(core->GetInstallPath()) + "\\resources\\farplaneui\\";
        ctx_.alias       = kAlias;
        ctx_.printFn     = &HostPrint;
        ctx_.commandFn   = [](void* h, const char* t) -> bool { return static_cast<plugin*>(h)->HandleCommand(1, t, false); };
        ctx_.dirtyFn     = &HostDirty;
        ctx_.host        = this;

        Ashita::ErrorHandling::ScopedTranslator seTranslator; // crash guard: see guard.hpp
        g_host = this; // before the chat module installs its publish hook
        LoadAll();
        for (size_t i = 0; i < modules_.size(); ++i)
            Guarded(i, "Initialize", nullptr, [&](bool) { modules_[i]->Initialize(ctx_); });
        return true;
    }

    auto plugin::Release(void) -> void
    {
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        if (perf_.on)
            PerfFinish("plugin unloaded");
        if (dirty_ && core_ != nullptr)
            SaveAll();
        dirty_ = false;
        SharedIniWriter().Stop(); // waits for the file to be written; its thread must end before the DLL unloads
        ::InterlockedExchangePointer(&pendingDevice_, nullptr);
        // Every module gets its Release, even one that was turned off, so it frees what it holds.
        for (size_t i = 0; i < modules_.size(); ++i)
            Guarded(i, "Release", nullptr, [&](bool) { modules_[i]->Release(); }, true);
        ember::usab::host::Uninstall(core_);
        g_host = nullptr;
        worldRing_.Uninstall();
        modeldraw::Remove();
        textures_.Release();
        host::DiffShutdown(); // last: modules may read settings while they release
    }

    // Called from inside the client's chat publish, so a fault is not reported here (no chat line from
    // inside the chat code); it turns the chat module off and is reported at the next Present.
    void plugin::AcceptPublishedChat(const int mode, const char* text)
    {
        guard::Health& h = health_[chatIndex_];
        if (h.faulted || chat_ == nullptr)
            return;
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        const bool fireTest = h.testPhase != nullptr && std::strcmp(h.testPhase, "Hook") == 0;
        if (fireTest)
            h.testPhase = nullptr;
        guard::Fault fault;
        if (guard::Run(fault, [&] {
                if (fireTest)
                    guard::FireTest(h.testAccessViolation);
                chat_->AcceptGameLine(mode, text);
            }))
            return;
        h.faulted              = true;
        chat_->SetInputAvailable(false);
        h.phase                = "Hook";
        h.fault                = fault;
        chatHookReportPending_ = true;
    }

    void plugin::ApplyDockTheme(const ember::DockTheme theme)
    {
        ember::UseDockTheme(theme);
        textures_.Redirect("ember_dock\\", ember::DockThemeFolder(theme));
    }

    void plugin::LoadAll(void)
    {
        SharedIniWriter().Drain(5000); // a reload reads the file: let queued changes reach it first
        mask_->settings.Load(core_);   // creates/loads the ini file, reads [settings]
        SharedIniWriter().SetPath(std::string(core_->GetInstallPath()) + "\\config\\farplaneui\\farplaneui.ini");
        const int t = FindTheme(mask_->settings.theme.c_str());
        mask_->theme  = t >= 0 ? t : kDefaultTheme;
        ctx_.palette  = &kThemes[mask_->theme];
        auto* cfg     = host::ConfigOf(core_);
        if (cfg == nullptr)
            return;
        chatWidth_ = std::clamp(cfg->GetFloat(kAlias, "layout", "chatWidth", chatWidth_), 0.15f, 0.8f);
        ember::On() = cfg->GetBool(kAlias, "layout", "emberDock", true);
        ember::T().dockH = std::clamp(cfg->GetFloat(kAlias, "layout", "dockSize", ember::T().dockH), 140.0f, 600.0f);
        // Text colours, per theme: text_<theme>_<role> = RRGGBB, or empty for the default.
        for (int th = 0; th < ember::kDockThemes; ++th)
            for (int r = 0; r < ember::kTextRoles; ++r)
            {
                const auto theme = static_cast<ember::DockTheme>(th);
                const auto role  = static_cast<ember::TextRole>(r);
                ember::ColourSetting& s = ember::TextSetting(theme, role);
                s.custom = ui::HexToColor(ui::GetS(cfg, kAlias, "layout", TextKey(theme, role).c_str(), ""), s.colour);
            }
        ember::DockTheme look = ember::DockTheme::Ember;
        ember::ParseDockTheme(ui::GetS(cfg, kAlias, "layout", "dockTheme", "ember"), look); // unknown: Ember
        ApplyDockTheme(look);
        cfg::LoadCards(ui::GetS(cfg, kAlias, "config", "collapsedCards", "").c_str()); // settings cards left collapsed
        ember::rail::Install();
        for (size_t i = 0; i < modules_.size(); ++i)
            Guarded(i, "Load", nullptr, [&](bool) { modules_[i]->Load(cfg, kAlias); });
        // The rail section wins when it exists. A module Load only seeds the first open.
        ember::rail::LoadIni(cfg, kAlias);
        ember::usab::host::Install(core_, cfg, kAlias);
    }

    void plugin::SaveAll(void)
    {
        PerfScope timing(*this, perf_.save);
        auto* real = host::ConfigOf(core_);
        if (real == nullptr)
            return;
        // The recorder notes every value and the file is written once, off the render thread, by IniWriter. Nothing goes
        // to Ashita: its Save and its SetValue each froze some PCs for seconds here (cfgrecorder.hpp).
        RecordingConfig recorder(real, kAlias);
        host::Config* cfg = &recorder;
        ui::SetF(cfg, kAlias, "layout", "chatWidth", chatWidth_);
        ui::SetB(cfg, kAlias, "layout", "emberDock", ember::On());
        ui::SetF(cfg, kAlias, "layout", "dockSize", ember::T().dockH);
        cfg->SetValue(kAlias, "layout", "dockTheme", ember::DockThemeName(ember::CurrentDockTheme()));
        for (int th = 0; th < ember::kDockThemes; ++th)
            for (int r = 0; r < ember::kTextRoles; ++r)
            {
                const auto theme = static_cast<ember::DockTheme>(th);
                const auto role  = static_cast<ember::TextRole>(r);
                const ember::ColourSetting& s = ember::TextSetting(theme, role);
                cfg->SetValue(kAlias, "layout", TextKey(theme, role).c_str(), s.custom ? ui::ColorToHex(s.colour).substr(0, 6).c_str() : "");
            }
        cfg->SetValue(kAlias, "config", "collapsedCards", cfg::SaveCards().c_str());
        // A module that was turned off is not saved: the ini keeps its last good values. A fault while
        // saving turns that one module off and the others are still saved.
        for (size_t i = 0; i < modules_.size(); ++i)
            Guarded(i, "Save", nullptr, [&](bool) { modules_[i]->Save(cfg, kAlias); });
        ember::rail::SaveIni(cfg, kAlias);
        ember::usab::host::Save(cfg, kAlias);
        mask_->settings.Save(cfg); // [settings]
        SharedIniWriter().Queue(recorder.Take());
        if (const std::string err = SharedIniWriter().TakeError(); !err.empty())
            Print("FarplaneUI: settings: " + err + " (will try again)");
    }

    void plugin::MarkDirty(void)
    {
        mask_->settings.Clamp();
        ctx_.palette = &kThemes[mask_->theme];
        dirty_       = true;
        dirty_at_    = NowSeconds();
    }

    void plugin::Print(const std::string& text) const
    {
        if (core_ == nullptr || core_->GetChatManager() == nullptr)
            return;
        const std::string line = Ashita::Chat::Header("farplaneui") + Ashita::Chat::Message(text);
        core_->GetChatManager()->Write(1, false, line.c_str());
    }

    // Crash guard. fn receives fireTest = true once when /fpui faults test armed this module and phase;
    // the caller fires the test fault inside fn so the guard catches it like a real one.
    template <class F>
    auto plugin::Guarded(const size_t i, const char* phase, const char* detail, F&& fn, const bool evenIfOff) -> bool
    {
        auto& h = health_[i];
        if (h.faulted && !evenIfOff)
            return false;
        const bool fireTest = h.testPhase != nullptr && std::strcmp(h.testPhase, phase) == 0;
        if (fireTest)
            h.testPhase = nullptr; // one shot
        guard::Fault fault;
        if (guard::Run(fault, [&] { fn(fireTest); }))
            return true;
        OnFault(h, modules_[i]->Name(), modules_[i]->Title(), phase, detail, fault);
        return false;
    }

    void plugin::OnFault(guard::Health& h, const char* name, const char* title, const char* phase, const char* detail, const guard::Fault& fault)
    {
        h.faulted = true;
        if (chat_ != nullptr && std::strcmp(name, "chat") == 0)
            chat_->SetInputAvailable(false);
        h.phase   = phase;
        h.fault   = fault;
        if (core_ == nullptr)
            return;
        const std::string dir = std::string(core_->GetInstallPath()) + "\\logs";
        ::CreateDirectoryA(dir.c_str(), nullptr);
        const std::string path = dir + "\\farplaneui_fault.log";
        char head[240];
        char ver[8]{};
        FormatPluginVersion(ver, sizeof ver);
        ::sprintf_s(head, "FarplaneUI %s (built %s %s), frame %u: %s turned off after a fault in %s%s%s: ", ver, __DATE__, __TIME__,
                    ctx_.camera.frame, name, phase, detail != nullptr ? " " : "", detail != nullptr ? detail : "");
        guard::AppendLog(path, head + guard::Describe(fault), !faultLogStarted_);
        faultLogStarted_ = true;
        // One chat line until the next /fpui faults reset; later faults go to the log only.
        if (!faultReported_)
        {
            faultReported_ = true;
            Print(std::string("FarplaneUI: ") + title + " hit an error and was turned off. Details: " + path);
        }
    }

    // Best-effort retry of a module that was turned off: free what it holds, reload its settings from the
    // ini (its in-memory state may be broken), then start it again as at load time.
    auto plugin::ResetModule(const size_t i) -> bool
    {
        Guarded(i, "Release", nullptr, [&](bool) { modules_[i]->Release(); }, true);
        // The mask owns the shared white / fade textures. Its Release frees them, so drop our pointers now: if the
        // re-init below faults, Direct3DInit never hands out new ones, and every user already skips null.
        if (modules_[i].get() == mask_)
            ctx_.white = nullptr, ctx_.hfade = nullptr;
        health_[i] = guard::Health{};
        if (i == nativeIndex_)
            nativeChatFreed_ = false;
        if (i == chatIndex_)
            chatHookReportPending_ = false;
        auto* cfg  = host::ConfigOf(core_);
        if (cfg != nullptr)
        {
            SharedIniWriter().Drain(5000); // the module reads its settings from the file: let queued changes reach it
            if (!Settings::Refresh(cfg))
                return false; // defaults would be saved over the player's settings
        }
        if (cfg != nullptr && !Guarded(i, "Load", nullptr, [&](bool) { modules_[i]->Load(cfg, kAlias); }))
            return false;
        if (!Guarded(i, "Initialize", nullptr, [&](bool) { modules_[i]->Initialize(ctx_); }))
            return false;
        if (d3dInit_ && !Guarded(i, "Direct3DInit", nullptr, [&](bool) { modules_[i]->Direct3DInit(ctx_); }))
            return false;
        if (i == chatIndex_ && active_ && !Guarded(i, "Initialize", "(game chat hooks)", [&](bool) { chat_->ArmGameChat(ctx_); }))
            return false;
        return true;
    }

    auto plugin::GuardedCommand(const size_t i, const std::vector<std::string>& args) -> bool
    {
        if (health_[i].faulted)
        {
            Print(std::string("FarplaneUI: ") + modules_[i]->Title() + " is turned off after an error (see logs\\farplaneui_fault.log).");
            return true;
        }
        const bool firstReport = !faultReported_;
        bool handled           = false;
        if (Guarded(i, "Command", nullptr, [&](const bool fireTest) {
                if (fireTest)
                    guard::FireTest(health_[i].testAccessViolation);
                handled = modules_[i]->Command(ctx_, args);
            }))
            return handled;
        if (!firstReport) // the session's first fault already printed its line
            Print(std::string("FarplaneUI: ") + modules_[i]->Title() + " failed and was turned off. Details: logs\\farplaneui_fault.log");
        return true;
    }

    void plugin::SafeOnDraw(void)
    {
        if (drawHealth_.faulted)
            return;
        guard::Fault f;
        if (guard::RunSeh(
                f,
                [](void* p) {
                    auto* self = static_cast<plugin*>(p);
                    if (self->drawHealth_.testPhase != nullptr)
                    {
                        self->drawHealth_.testPhase = nullptr;
                        guard::FireTest(self->drawHealth_.testAccessViolation);
                    }
                    self->OnDraw();
                },
                this))
            return;
        drawHealth_.faulted = true;
        drawHealth_.phase   = "Draw";
        drawHealth_.fault   = f;
        drawReportPending_  = true;
    }

    // The outline draw (EmberGlow) under the guard. A fault puts the device states back and turns the outline off until
    // the plugin is reloaded; the nameplates' status line says so.
    void plugin::SafeGlow(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount)
    {
        struct Args
        {
            plugin* self;
            D3DPRIMITIVETYPE type;
            UINT minIndex, numVertices, startIndex, primCount;
        } args{this, type, minIndex, numVertices, startIndex, primCount};
        guard::Fault f;
        if (guard::RunSeh(
                f,
                [](void* p) {
                    auto* a = static_cast<Args*>(p);
                    a->self->glow_.OnDrawIndexed(a->self->ctx_.glow, a->type, a->minIndex, a->numVertices, a->startIndex, a->primCount);
                },
                &args))
            return;
        glow_.Recover();
        glowFaulted_ = true;
    }

    void plugin::SafeEndScene(const bool isRenderingBackBuffer)
    {
        if (drawHealth_.faulted || !drawMaskEnabled_)
            return;
        PerfScope timing(*this, perf_.endScene);
        struct Args
        {
            plugin* self;
            bool backBuffer;
        } args{this, isRenderingBackBuffer};
        guard::Fault f;
        if (guard::RunSeh(
                f,
                [](void* p) {
                    auto* a = static_cast<Args*>(p);
                    a->self->mask_->mask.OnEndScene(a->backBuffer, a->self->mask_->settings, *a->self->ctx_.palette, a->self->mask_->hidden);
                },
                &args))
            return;
        drawHealth_.faulted = true;
        drawHealth_.phase   = "EndScene";
        drawHealth_.fault   = f;
        drawReportPending_  = true;
    }

    void plugin::ReportDeferredFaults(void)
    {
        if (chatHookReportPending_)
        {
            chatHookReportPending_ = false;
            guard::Health& h       = health_[chatIndex_];
            const guard::Fault f   = h.fault;
            OnFault(h, chat_->Name(), chat_->Title(), "Hook", "(game chat publish)", f);
        }
        if (drawReportPending_)
        {
            drawReportPending_   = false;
            const guard::Fault f = drawHealth_.fault;
            OnFault(drawHealth_, "draw hooks", "Background drawing", drawHealth_.phase, nullptr, f);
        }
        guard::Fault rf;
        if (worldRing_.TakeFault(rf))
            OnFault(ringHealth_, "worldring", "3D target ring", "SetRenderTarget", nullptr, rf);
    }

    // /fpui faults test <module> frame|render|packet|text|command|settings|begin|hook [throw|av]
    // /fpui faults test draw|ring [throw|av]
    auto plugin::FaultCommand(const std::vector<std::string>& args) -> bool
    {
        constexpr const char* kUsage =
            "Usage: /fpui faults [status] | /fpui faults reset [name] | /fpui faults test <module> frame|render|packet|text|command|settings|begin|hook [throw|av] | "
            "/fpui faults test draw|ring [throw|av]";
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);

        // /fpui faults [status]: one line with everything that is turned off.
        if (sub.empty() || sub == "status")
        {
            std::string list;
            int off  = 0;
            auto add = [&](const char* who, const guard::Health& h) {
                if (!h.faulted)
                    return;
                list += (off++ > 0 ? "; " : "") + std::string(who) + " (" + (h.phase != nullptr ? h.phase : "?") + ", " + guard::Describe(h.fault) + ")";
            };
            for (size_t i = 0; i < modules_.size(); ++i)
                add(modules_[i]->Name(), health_[i]);
            add("draw", drawHealth_);
            add("ring", ringHealth_);
            Print(off == 0 ? std::string("FarplaneUI faults: none; everything is running.")
                           : "FarplaneUI faults: " + std::to_string(off) + " turned off: " + list + ". /fpui faults reset [name] to retry.");
            return true;
        }

        // /fpui faults reset [name]: retry everything that is off, or one module / draw / ring.
        if (sub == "reset")
        {
            const std::string name = args.size() > 1 ? ui::Lower(args[1]) : std::string();
            int tried = 0, back = 0;
            std::string failed;
            auto result = [&](const std::string& who, const bool ok) {
                ++tried;
                if (ok)
                    ++back;
                else
                    failed += (failed.empty() ? "" : ", ") + who;
            };
            faultReported_ = true; // a module that fails again during the reset is reported by the summary below
            for (size_t i = 0; i < modules_.size(); ++i)
                if (health_[i].faulted && (name.empty() || name == modules_[i]->Name()))
                    result(modules_[i]->Name(), ResetModule(i));
            if (drawHealth_.faulted && (name.empty() || name == "draw"))
            {
                drawHealth_        = guard::Health{};
                drawReportPending_ = false;
                result("draw", true);
            }
            if (ringHealth_.faulted && (name.empty() || name == "ring"))
            {
                const bool ok = worldRing_.Reenable();
                if (ok)
                    ringHealth_ = guard::Health{};
                result("ring", ok);
            }
            faultReported_ = false; // the next new fault gets its one chat line again
            if (tried == 0)
                Print(name.empty() ? std::string("FarplaneUI faults: nothing is turned off.")
                                   : "FarplaneUI faults: " + name + " is not turned off (or there is no such name).");
            else
                Print("FarplaneUI faults: " + std::to_string(back) + " of " + std::to_string(tried) + " back on" +
                      (failed.empty() ? std::string(".") : "; failed again: " + failed + " (details in logs\\farplaneui_fault.log)."));
            return true;
        }

        if (args.size() >= 2 && sub == "test")
        {
            const std::string name = ui::Lower(args[1]);
            if (name == "draw" || name == "ring")
            {
                const bool av = args.size() > 2 && ui::Lower(args[2]) == "av";
                if (name == "draw")
                {
                    if (drawHealth_.faulted)
                    {
                        Print("FarplaneUI: background drawing is already turned off.");
                        return true;
                    }
                    drawHealth_.testAccessViolation = av;
                    drawHealth_.testPhase           = "Draw";
                }
                else if (!worldRing_.ArmTest(av))
                {
                    Print("FarplaneUI: the 3D target ring is not hooked or is already turned off.");
                    return true;
                }
                Print("FarplaneUI: fault test armed for " + name + " (" + (av ? "access violation" : "C++ exception") + "); it fires on the next draw.");
                return true;
            }
            if (args.size() < 3)
            {
                Print(kUsage);
                return true;
            }
            const std::string phase = ui::Lower(args[2]);
            const char* p           = phase == "frame"      ? "Frame"
                                      : phase == "render"   ? "Render"
                                      : phase == "packet"   ? "Packet"
                                      : phase == "text"     ? "Text"
                                      : phase == "command"  ? "Command"
                                      : phase == "settings" ? "Settings"
                                      : phase == "begin"    ? "BeginScene"
                                      : phase == "hook"     ? "Hook"
                                                            : nullptr;
            const bool av           = args.size() > 3 && ui::Lower(args[3]) == "av";
            if (p == nullptr)
            {
                Print(kUsage);
                return true;
            }
            for (size_t i = 0; i < modules_.size(); ++i)
            {
                if (name != modules_[i]->Name())
                    continue;
                if (health_[i].faulted)
                {
                    Print("FarplaneUI: " + name + " is already turned off.");
                    return true;
                }
                health_[i].testPhase           = p;
                health_[i].testAccessViolation = av;
                Print("FarplaneUI: fault test armed for " + name + " " + phase + " (" + (av ? "access violation" : "C++ exception") +
                      "); it fires on that module's next " + phase + " call.");
                return true;
            }
            Print("FarplaneUI: no module named " + name + ".");
            return true;
        }
        Print(kUsage);
        return true;
    }

    auto plugin::InCutscene(void) const -> bool
    {
        if (core_ == nullptr)
            return false;
        auto* mm = core_->GetMemoryManager();
        if (mm == nullptr || mm->GetParty() == nullptr || mm->GetEntity() == nullptr)
            return false;
        const uint32_t idx = mm->GetParty()->GetMemberTargetIndex(0);
        if (idx == 0 || idx >= 2304)
            return false;
        if (mm->GetEntity()->GetStatus(idx) != 4)
            return false;
        // In an event (status 4): only a cutscene when the game has hidden its own interface too. Talking to an
        // NPC is an event as well, but the game keeps its UI then, and so does FarplaneUI (the chat stays readable).
        return mod::GameInterfaceHidden() != 0; // unknown (-1): the old rule, any event
    }

    auto plugin::SuppressUi(void) const -> bool
    {
        if (mask_ == nullptr)
            return false;
        if (mask_->settings.hideInCutscenes && InCutscene())
            return true;
        return mask_->settings.hideOnMap && mod::MapOnScreen();
    }

    // One owner for the pill row and the default cast bar. Tokens are 1080p logical pixels.
    // scale = screenH/1080. Every screen edge is floor(token * scale). No 1080-vs-1440 branch.
    // anchorTop is the dock top (ember) or the band top, already in screen pixels.
    // A per-character edit rect is also 1080p logical (screen/scale). It is used only after a real move.
    // DrawScale is screen * ui * panel once the edit layout exists, and just screen before that.
    // The row tokens use screen scale. UI scale and a per-panel wheel scale multiply size only.
    auto SizeMul(const char* id, float scale) -> float
    {
        const float ui = ember::usab::access::UiScale();
        if (!(scale > 0.0f) || !(ui > 0.0f))
            return ui > 0.0f ? ui : 1.0f;
        const float d = ember::usab::host::DrawScale(id, scale);
        if (std::fabs(d - scale) < 0.001f)
            return ui;
        return d / scale; // ui * panel
    }

    void PlaceTopPills(Layout& L, float scale, float anchorTop)
    {
        const auto fl = [](float v) { return std::floor(v); };
        if (!(scale > 0.0f))
            scale = 1.0f;
        const float fit = SizeMul("target", scale);
        const float rowFit = ember::usab::access::UiScale() > 0.0f ? ember::usab::access::UiScale() : 1.0f;
        const float h   = fl(46.0f * scale * rowFit);
        const float gap = fl(12.0f * scale * rowFit);
        // 450 / 210 / 450. The 575 / 260 / 575 tokens drew 766 / 346 / 766 at 1440 and read too wide.
        // Height, gap, and rise stay. A saved drag still uses that width. Stock {243, 784, 575, 46} still means "not moved".
        float tw  = fl(450.0f * scale * fit);
        float vw  = fl(210.0f * scale * rowFit);
        float xw  = fl(450.0f * scale * rowFit);
        float row = tw + gap + vw + gap + xw;
        // Modern (the mockup's layout): the row starts into the dock, clear of the compass and its ribbon, and ends
        // before the party frame, its three bars narrowed to fit (to no less than ember::modern::statusRowMinFit).
        // Where even that does not fit (a narrow screen), it moves left rather than run into the party.
        // Otherwise it is centred on the screen.
        float x0 = fl((L.screenW - row) * 0.5f);
        if (L.partyFrame.w > 0.0f)
        {
            x0 = fl(L.dock.x + ember::modern::statusRowStart * scale);
            const float bars = tw + vw + xw, room = L.partyFrame.x - gap - x0 - 2 * gap;
            if (bars > room)
            {
                const float k = std::max(ember::modern::statusRowMinFit, room / bars);
                tw = fl(tw * k), vw = fl(vw * k), xw = fl(xw * k);
                row = tw + gap + vw + gap + xw;
                x0 = std::max(L.dock.x, std::min(x0, fl(L.partyFrame.x - gap - row)));
            }
        }
        // floor(anchor - S(61)), not floor(anchor - floor(S(61))). dock.y is already scaled.
        const float py  = fl(anchorTop - 61.0f * scale);
        L.targetbar = Rect{x0, py, tw, h};
        L.ticks     = Rect{x0 + tw + gap, py, vw, h};
        L.points    = Rect{x0 + tw + gap + vw + gap, py, xw, h};

        // Stock edit rect from Register. Still equal to this means the player has not moved the target.
        float tx = 243.0f, ty = 784.0f, twL = 575.0f, thL = 46.0f;
        if (ember::usab::host::PanelLogical("target", tx, ty, twL, thL))
        {
            // 390,826,432x46 is the old 575px bar divided by 4/3. Same rect DropBakedTarget clears on load.
            // Ignore it here too, so the row is right on the frame the session is restored.
            auto closeTo = [](float a, float b) { return std::fabs(a - b) < 1.0f; };
            const bool baked = closeTo(tx, 390.0f) && closeTo(ty, 826.0f) && closeTo(twL, 432.0f) && closeTo(thL, 46.0f);
            const bool edited = !baked && (std::fabs(tx - 243.0f) >= 0.5f || std::fabs(ty - 784.0f) >= 0.5f || std::fabs(twL - 575.0f) >= 0.5f ||
                                            std::fabs(thL - 46.0f) >= 0.5f);
            // Height stays the row height. A saved drag moves x/y and can change width.
            if (edited)
                L.targetbar = Rect{fl(tx * scale), fl(ty * scale), std::max(1.0f, fl(twL * scale * fit)), h};
        }

        // Cast bar: same scale. Default sits floor(S(130)) above the row and stays centred on its own width.
        // (800, 653) is the stock edit value, not a second layout. A drag or /fpui castbar pos replaces it.
        float lx = 800.0f, ly = 653.0f, lw = 320.0f, lh = 40.0f;
        ember::usab::host::PanelLogical("castbar", lx, ly, lw, lh);
        (void)lh;
        if (lw < 160.0f || lw > 640.0f)
            lw = 320.0f;
        const float castFit = SizeMul("castbar", scale);
        const float cw = fl(lw * scale * castFit);
        const float ch = fl(40.0f * scale * castFit);
        const bool posEdited = std::fabs(lx - 800.0f) >= 0.5f || std::fabs(ly - 653.0f) >= 0.5f;
        float cx = 0.0f, cy = 0.0f;
        if (posEdited)
        {
            cx = fl(lx * scale);
            cy = fl(ly * scale);
        }
        else
        {
            const float clearance = fl(130.0f * scale);
            const float minGap    = fl(24.0f * scale);
            cx = fl((L.screenW - cw) * 0.5f);
            cy = py - clearance - ch;
            if (cy + ch > py - minGap)
                cy = py - minGap - ch;
        }
        L.castBar = Rect{cx, cy, std::max(1.0f, cw), std::max(1.0f, ch)};

        // Inner slots. Fonts are floor(token * screen scale); the text-size setting is applied at draw.
        // Track, pad, and the book use the UI scale too, so a larger UI keeps the same rhythm.
        // At UI scale 1 this is the spec: track 8 at y+25 (1080) and 10 at y+34 (1440).
        L.pillScale = scale;
        L.pillFit = rowFit;
        L.nameFontPx = fl(13.0f * scale);
        L.bodyFontPx = fl(11.0f * scale);
        L.numFontPx = fl(12.0f * scale);
        L.targetIn = MakePillInner(L.targetbar, scale, rowFit, true);
        L.ticksIn = MakePillInner(L.ticks, scale, rowFit, false);
        L.pointsIn = MakePillInner(L.points, scale, rowFit, false);
    }

    // Layout inside the mask band, left to right:
    //   [chat][minimap][bags] ...(buffs, later)... [party][equip]
    void plugin::ComputeLayout(void)
    {
        Layout& L  = ctx_.layout;
        L.screenW  = static_cast<float>(mask_->mask.ScreenW());
        L.screenH  = static_cast<float>(mask_->mask.ScreenH());
        mask_->Band(L.bandTop, L.bandBottom);
        L.bandVisible = mask_->settings.enabled;
        L.dock = Rect{};
        if (ember::On())
        {
            ComputeEmberLayout();
            return;
        }
        const float m = 8.0f;
        const float top = L.bandTop + m, h = std::max(40.0f, L.bandBottom - L.bandTop - 2 * m);
        L.chat      = Rect{m, top, std::floor(L.screenW * chatWidth_), h};
        // The minimap's frame sits flush against the chat and spans the chat's full height.
        L.minimap   = Rect{L.chat.x + L.chat.w + 2.0f, top, h, h};
        // Column to its right: the DPS box, with the one-line inventory box along the bottom.
        const float colW = 330.0f, invH = 30.0f;
        L.dps       = Rect{L.minimap.x + L.minimap.w + m, top, colW, h - invH - m * 0.5f};
        L.inventory = Rect{L.dps.x, top + h - invH, colW, invH};
        const float eq = std::min(h, 4 * 44.0f + 28.0f);
        L.equip     = Rect{L.screenW - m - eq, top, eq, h};
        L.party     = Rect{L.equip.x - m - 300.0f, top, 300.0f, h};
        // Target | resting | points, authored at 1080p and floored. Resting keeps its own show/hide.
        PlaceTopPills(L, L.screenH / 1080.0f, L.bandTop);
    }

    // Ember Dock (incoming/ember_dock/WIRING.md section 2): one glass dock along the bottom,
    // chat | minimap | DPS (bag gauges under it) | party | equipment; the strip panels sit above it.
    // The modern UI mockup's layout (Modern theme only). The party leaves the dock for its own frame at the bottom
    // right (ember::modern): its bottom level with the dock's, only as tall as its rows (a row per member, growing
    // upward); its rows under the tab, its buff lane still on their left. The dock ends left of it; the
    // DPS meter takes the room the party and lane leave.
    void ModernLayout(Layout& L, float eqW, float laneReserve, float laneGapLeft, float laneGapRight)
    {
        const auto& t = ember::T();
        const float M = t.S(t.margin), P = t.S(t.padding), G = t.S(t.gap);
        const int rows     = std::clamp(PartyModule::Rows(), 1, ember::style::partyRow::membersMax);
        const float rowH   = std::floor(t.S(ember::modern::rowH));
        const float rowsW  = t.S(ember::modern::partyW) - 2 * P;
        const float frameW = t.S(ember::modern::partyW) + laneReserve;
        // Only as tall as its rows: under the tab, a row per member, a margin below.
        const float frameH = std::floor(t.S(ember::modern::rowTop) + static_cast<float>(rows) * rowH + t.S(ember::modern::rowBottom));
        const float bottom = L.dock.y + L.dock.h;
        L.partyFrame = Rect{L.screenW - M - frameW, bottom - frameH, frameW, frameH};
        L.party      = Rect{L.partyFrame.x + frameW - P - rowsW, L.partyFrame.y + t.S(ember::modern::rowTop), rowsW, static_cast<float>(rows) * rowH};
        const float rowsH = L.party.h;
        const float laneL = L.partyFrame.x + P + laneGapLeft;
        L.buffLane   = Rect{laneL, L.party.y, std::max(0.0f, L.party.x - laneGapRight - laneL), rowsH};
        // The dock, and what is in it, stop short of the party frame.
        L.dock.w  = std::max(0.0f, L.partyFrame.x - G - L.dock.x);
        L.equip.x = L.dock.x + L.dock.w - P - eqW;
        L.dps.w   = std::max(L.dps.w, L.equip.x - G - L.dps.x);
        L.inventory.w = L.dps.w;
    }

    void plugin::ComputeEmberLayout(void)
    {
        Layout& L = ctx_.layout;
        auto& t   = ember::T();
        // 1080p is the reference pixel. 1440p is the same 16:9 frame at 4/3, so a size stored here
        // is the same fraction of the screen at both. A length measured on a 1440p screen is stored
        // as measured * 1080/1440, not the raw pixel count.
        t.scale   = L.screenH / 1080.0f;
        const float M = t.S(t.margin), P = t.S(t.padding), G = t.S(t.gap);
        const float dockY = L.screenH - t.S(t.dockH);
        L.dock = Rect{M, dockY, L.screenW - 2 * M, L.screenH - dockY - M};
        const float top = L.dock.y + P, ih = L.dock.h - 2 * P;
        // Equipment: four square cells plus the gil row fill the dock's height (any resolution, aspect or dock
        // height); the width follows. Never smaller than the theme's cell, never past 2x it.
        const float cellGap = t.S(t.cellGap);
        const float eqCell  = std::clamp((ih - (t.S(t.gilH) + 2.0f) - 3 * cellGap) / 4.0f, t.S(t.cell), t.S(t.cell) * 2.0f);
        const float eqW     = 4 * eqCell + 3 * cellGap;
        // The lane is only as wide as the party's icon count. Extra width goes to chat below.
        const int slots = std::clamp(PartyModule::BuffSlots(), 0, 16);
        const float laneInnerPx = slots > 0 ? static_cast<float>(slots) * (t.iconSize + t.iconGap) - t.iconGap : 0.0f;
        const float laneReserve = slots > 0 ? t.S(t.laneGapLeft) + t.S(laneInnerPx) + t.S(t.laneGapRight) : G;
        const float fixed = ih + t.S(t.dpsW) + t.S(t.partyW) + eqW + 3 * G + laneReserve + 2 * P + 2 * M;
        const float chatW = std::max(t.S(420), std::min(std::floor(L.screenW * chatWidth_), L.screenW - fixed));
        L.chat      = Rect{L.dock.x + P, top, chatW, ih};
        L.minimap   = Rect{L.chat.x + L.chat.w + G, top, ih, ih};
        L.dps       = Rect{L.minimap.x + L.minimap.w + G, top, t.S(t.dpsW), ih};
        const float invBlock = 2 * t.S(t.invH) + t.S(t.invStackGap); // two stacked gauges
        L.inventory = Rect{L.dps.x, top + ih - invBlock, L.dps.w, invBlock};
        L.equip     = Rect{L.dock.x + L.dock.w - P - eqW, top, eqW, ih};
        L.party     = Rect{L.equip.x - G - t.S(t.partyW), top, t.S(t.partyW), ih};
        const float laneLeftGap = slots > 0 ? t.S(t.laneGapLeft) : 0.0f;
        const float laneRight = slots > 0 ? L.party.x - t.S(t.laneGapRight) : L.party.x - G;
        L.buffLane = Rect{L.dps.x + L.dps.w + laneLeftGap, top, 0, ih};
        float gap = laneRight - L.buffLane.x;
        const float want = t.S(laneInnerPx);
        if (gap > want)
        {
            const float extra = gap - want;
            L.chat.w += extra;
            L.minimap.x += extra;
            L.dps.x += extra;
            L.inventory.x += extra;
            L.buffLane.x += extra;
            gap = want;
        }
        L.buffLane.w = std::max(0.0f, gap);
        L.partyFrame = Rect{};
        // A hidden or undocked party has no frame to fill: the dock keeps its stock layout.
        if (ember::CurrentDockTheme() == ember::DockTheme::Modern && PartyModule::Framed())
            ModernLayout(L, eqW, laneReserve, slots > 0 ? t.S(t.laneGapLeft) : 0.0f, slots > 0 ? t.S(t.laneGapRight) : G);
        // Target | resting | points above the dock. Sizes are 1080p logical px, then floor(v * scale).
        // rise 61 is dock.top - pill.y (about 15 px of air under a 46 px pill). Resting is not auto-hidden.
        PlaceTopPills(L, t.scale, L.dock.y);
    }

    void plugin::ResetLayout(void)
    {
        for (auto& m : modules_)
            m->ResetPlacement();
        (void)ember::usab::host::Command("edit", "reset all");
        MarkDirty();
        Print("FarplaneUI: layout reset. Every panel is shown, docked as it ships and back in its place. /fpui edit undo puts the layout "
              "editor's moves back.");
    }

    auto plugin::HandleEvent(const char*, const void*, const uint32_t) -> void {}

    auto plugin::HandleCommand(int32_t mode, const char* command, bool injected) -> bool
    {
        UNREFERENCED_PARAMETER(mode);
        UNREFERENCED_PARAMETER(injected);
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        auto args = Tokens(command);
        if (args.empty())
            return false;
        const std::string cmd = ui::Lower(args[0]);
        if (cmd == "/readycheck") // same command XIUI uses
        {
            args.erase(args.begin());
            for (size_t i = 0; i < modules_.size(); ++i)
                if (std::string(modules_[i]->Name()) == "readycheck")
                    return GuardedCommand(i, args);
            return false;
        }
        if (cmd == "/gs" || cmd == "/gearswap") // Windower's GearSwap commands (mod_gearswap.cpp)
        {
            args[0] = "/gs";
            return gearswap_ != nullptr && GuardedCommand(gearswapIndex_, args);
        }
        if (cmd == "/fpgs") // a key GearSwap bound (Windower bind): run the line in its console emulation
        {
            if (gearswap_ == nullptr)
                return false;
            Guarded(gearswapIndex_, "Command", "(key bind)", [&](bool) { gearswap_->BoundCommand(ctx_, command); });
            return true;
        }
        if (cmd != "/farplane" && cmd != "/fpui" && cmd != "/farplaneui")
        {
            // Every other command (typed, from a macro, or queued by an addon) goes to GearSwap as
            // Windower's 'outgoing text': it blocks the action commands it handles itself.
            if (!active_ || gearswap_ == nullptr)
                return false;
            bool block = false;
            Guarded(gearswapIndex_, "Command", nullptr, [&](bool) { block = gearswap_->OutgoingCommand(ctx_, command, injected); });
            return block;
        }
        args.erase(args.begin());
        if (args.empty())
        {
            show_settings_window_ = !show_settings_window_;
            return true;
        }
        const std::string sub = ui::Lower(args[0]);
        if (!active_)
        {
            Print("FarplaneUI starts once your character is logged in.");
            return true;
        }
        if (sub == "host") // /fpui host gui [ashita|tsunagi]: which GUI draws FarplaneUI (comparison builds)
        {
            if (args.size() >= 2 && ui::Lower(args[1]) == "probe")
                Print("FarplaneUI: " + host::ProbeGameState(core_));
            else if (args.size() < 2 || ui::Lower(args[1]) != "gui")
                Print("FarplaneUI: usage: /fpui host gui [ashita|tsunagi]  or  /fpui host probe");
            else
                Print("FarplaneUI: " + host::GuiCommand(core_, args.size() > 2 ? ui::Lower(args[2]) : std::string()));
            return true;
        }
        if (sub == "faults")
            return FaultCommand(std::vector<std::string>(args.begin() + 1, args.end()));
        if (sub == "reset")
        {
            if (args.size() > 1 && ui::Lower(args[1]) == "layout")
                ResetLayout();
            else
                Print("/fpui reset layout: every panel shown, docked as it ships and back in its place, and the layout editor's moves undone. "
                      "Theme, colours and other settings stay.");
            return true;
        }
        // "theme ember" / "theme modern" pick the dock's look; "theme" with no argument, on/off or height (and
        // "theme ember on|off") turn the Ember Dock on or off; "theme <name>" is the mask palette, handled below.
        const std::string arg1 = args.size() > 1 ? ui::Lower(args[1]) : std::string();
        if (sub == "drawmask")
        {
            if (arg1 == "on" || arg1 == "off")
            {
                if (perf_.on) PerfWrite(PerfExtraReport());
                drawMaskEnabled_ = arg1 == "on";
                if (perf_.on) PerfWrite("Mask switch at scene frame " + std::to_string(ctx_.camera.frame) + ": " + (drawMaskEnabled_ ? "on" : "off") + "\r\n");
            }
            else if (!arg1.empty() && arg1 != "status")
            {
                Print("Usage: /fpui drawmask on|off|status (session-only mask/dock draw bypass)");
                return true;
            }
            Print(std::string("Mask/dock draw path: ") + (drawMaskEnabled_ ? "on" : "off (panels and camera capture stay active)"));
            return true;
        }
        if (sub == "renderer")
        {
            if (arg1 == "on" || arg1 == "off")
            {
                if (perf_.on) PerfWrite(worldRing_.ProfileReport()); // close the previous mode's counters
                worldRing_.SetEnabled(arg1 == "on");
                if (perf_.on) PerfWrite("Renderer switch at frame " + std::to_string(ctx_.camera.frame) + ": " + worldRing_.Status() + "\r\n");
            }
            else if (!arg1.empty() && arg1 != "status")
            {
                Print("Usage: /fpui renderer on|off|status (session only; off bypasses 3D target/cast/shadow effects)");
                return true;
            }
            Print(worldRing_.Status());
            return true;
        }
        // "theme modern" / "theme ember" (nothing after it) pick the dock's look and turn the dock on.
        if (ember::DockTheme look{}; sub == "theme" && args.size() == 2 && ember::ParseDockTheme(arg1, look))
        {
            ApplyDockTheme(look);
            ember::On() = true;
            MarkDirty();
            Print(std::string("FarplaneUI: dock theme ") + (look == ember::DockTheme::Modern ? "Modern." : "Ember."));
            return true;
        }
        const bool dockTheme   = arg1.empty() || arg1 == "on" || arg1 == "off" || arg1 == "height" || arg1 == "ember";
        if (sub == "ember" || (sub == "theme" && dockTheme))
        {
            float h = 0;
            if (args.size() > 2 && ui::Lower(args[1]) == "height" && ui::ParseFloat(args[2], h))
            {
                ember::T().dockH = std::clamp(h, 140.0f, 600.0f);
                MarkDirty();
                Print("FarplaneUI: dock height " + std::to_string(static_cast<int>(ember::T().dockH)) + " (at 1080p).");
                return true;
            }
            const std::string a = args.size() > 1 ? ui::Lower(args[args.size() - 1]) : std::string();
            ember::On() = ui::OnOff(a, ember::On());
            MarkDirty();
            Print(std::string("FarplaneUI: Ember Dock ") + (ember::On() ? "on." : "off (classic frames)."));
            return true;
        }
        if (sub == "perf")
        {
            const std::string arg = args.size() > 1 ? ui::Lower(args[1]) : std::string();
            if (arg == "stop" || arg == "off")
            {
                if (perf_.on)
                    PerfFinish("stopped");
                else
                    Print("FarplaneUI perf: not running.");
                return true;
            }
            if (perf_.on)
            {
                Print("FarplaneUI perf: already logging to " + perf_.file + " (/fpui perf stop)");
                return true;
            }
            PerfStart(arg.empty() ? 5.0 : std::clamp(std::atof(arg.c_str()), 0.1, 60.0));
            return true;
        }
        if (sub == "status")
        {
            char b[256]{};
            char ver[8]{};
            FormatPluginVersion(ver, sizeof ver);
            ::sprintf_s(b, "FarplaneUI v%s build %s %s | camera valid=%d captures=%u rejected=%u", ver, __DATE__, __TIME__,
                ctx_.camera.valid ? 1 : 0, ctx_.camera.captures, ctx_.camera.rejected);
            Print(b);
            ReportStatus();
            return true;
        }
        if (sub == "save")
        {
            SaveAll();
            dirty_ = false;
            Print("Settings saved.");
            return true;
        }
        if (sub == "chatwidth" && args.size() > 1)
        {
            float f = 0;
            if (ui::ParseFloat(args[1], f))
            {
                chatWidth_ = std::clamp(f > 1.0f ? f / 100.0f : f, 0.15f, 0.8f);
                MarkDirty();
                Print("Chat width: " + std::to_string(static_cast<int>(chatWidth_ * 100)) + "% of the screen.");
                return true;
            }
        }
        if (sub == "fonts")
        {
            std::string rest;
            for (size_t i = 1; i < args.size(); ++i)
                rest += (i > 1 ? " " : "") + args[i];
            ember::style::FontsCommand(core_ != nullptr ? host::GuiOf(core_) : nullptr, rest.c_str(),
                [](void* host, const char* line) { static_cast<plugin*>(host)->Print(line); }, this);
            return true;
        }
        if (sub == "fxdemo")
            for (size_t i = 0; i < modules_.size(); ++i)
                if (std::string(modules_[i]->Name()) == "party")
                    return GuardedCommand(i, {"fxdemo"});
        // /fpui style ... is the short name for the shadow-style commands (quiet, gain, wisps, kanji, holtzman).
        if (sub == "style")
        {
            std::vector<std::string> rest(args.begin() + 1, args.end());
            for (size_t i = 0; i < modules_.size(); ++i)
                if (std::string(modules_[i]->Name()) == "shadows")
                {
                    if (!GuardedCommand(i, rest))
                        Print("Unknown shadows command.");
                    return true;
                }
        }
        if (sub == "rail")
        {
            std::string rest;
            for (size_t i = 1; i < args.size(); ++i)
                rest += (i > 1 ? " " : "") + args[i];
            const std::string reply = ember::rail::Get().Command(rest);
            std::string line;
            for (const char c : reply)
            {
                if (c == '\n')
                {
                    if (!line.empty())
                        Print(line);
                    line.clear();
                }
                else
                    line.push_back(c);
            }
            if (!line.empty())
                Print(line);
            const std::string verb = args.size() > 1 ? ui::Lower(args[1]) : std::string("list");
            if (verb != "open" && verb != "close" && verb != "toggle" && verb != "closeall" && verb != "list")
                MarkDirty();
            return true;
        }
        if (ember::usab::host::Handles(sub))
        {
            std::string rest;
            for (size_t i = 1; i < args.size(); ++i)
                rest += (i > 1 ? " " : "") + args[i];
            bool global = false;
            for (const std::string& line : ember::usab::host::Command(sub, rest, &global))
                Print(line);
            if (global)
                MarkDirty(); // SaveAll saves these with the rest
            return true;
        }
        // /fpui mobdb calls the same window the target-bar book toggles (infoOpen_ in TargetBarModule).
        if (sub == "mobdb")
        {
            const std::string verb = args.size() > 1 ? ui::Lower(args[1]) : std::string("toggle");
            const char* mapped = verb == "open" ? "infoopen" : verb == "close" ? "infoclose" : verb == "toggle" ? "info" : nullptr;
            if (mapped == nullptr)
            {
                Print("Usage: /fpui mobdb [toggle|open|close]");
                return true;
            }
            for (size_t i = 0; i < modules_.size(); ++i)
                if (std::string(modules_[i]->Name()) == "targetbar")
                    return GuardedCommand(i, {mapped});
            return true;
        }
        // /fpui <module> ... ("worldinfo" is the World Info module's old name, still accepted)
        const std::string target = sub == "worldinfo" ? std::string("world") : sub == "np" ? std::string("nameplates") : sub == "ready" ? std::string("readycheck") : sub;
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            if (target == modules_[i]->Name() && modules_[i].get() != mask_)
            {
                std::vector<std::string> rest(args.begin() + 1, args.end());
                if (!GuardedCommand(i, rest))
                    Print(std::string("Unknown ") + modules_[i]->Name() + " command.");
                return true;
            }
        }
        // Top-level mask commands (Lua-compatible): on/off/lines/bottom/top/layer/setup/theme
        for (size_t i = 0; i < modules_.size(); ++i)
            if (modules_[i].get() == mask_ && GuardedCommand(i, args))
                return true;
        Print("Usage: /fpui (settings) | status | save | chatwidth <%> | on|off | lines <n> | bottom <px|auto> | top <px> | "
              "layer [under|over] | setup | theme <name> | fonts [test|report] | rail ... | chat|party|minimap|inventory|equip|target|native ...");
        return true;
    }

    auto plugin::HandleIncomingText(int32_t mode, bool, const char* message, int32_t*, bool*, char* modifiedMessage, bool injected, bool blocked) -> bool
    {
        if (!active_)
            return false;
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        // Another plugin/addon may already have rewritten the line; show what the game would show.
        const char* text = (modifiedMessage != nullptr && modifiedMessage[0] != '\0') ? modifiedMessage : message;
        bool block = false;
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            // A line someone else blocked only goes to read-only modules (the ready check), never to the chat.
            if (blocked && !modules_[i]->ReadsBlockedText())
                continue;
            const bool timed = perf_.on;
            const double t0  = timed ? Qpc() : 0;
            // A fault counts as "don't block": the line still reaches the game's chat log.
            bool wants = false;
            Guarded(i, "Text", nullptr, [&](const bool fireTest) {
                if (fireTest)
                    guard::FireTest(health_[i].testAccessViolation);
                wants = modules_[i]->IncomingText(ctx_, mode, text, injected);
            });
            block |= wants;
            if (timed && perf_.on)
                perf_.text[i] += Qpc() - t0;
        }
        return block;
    }
    auto plugin::HandleOutgoingText(int32_t, const char*, int32_t*, char*, bool, bool) -> bool { return false; }
    // Packet filter. Blocked packets (stopped by an earlier plugin / addon) never reach the game, so modules
    // skip them unless they opt in with ReadsBlockedPackets(); nothing is decoded when nobody wants one.
    // Injected packets are still delivered, as the game processes those, except to modules that count
    // totals (DPS, points: SkipsInjectedPackets()), where a re-injected copy would be counted twice.
    // (XIUI skips injected packets for everything.)
    auto plugin::HandleIncomingPacket(uint16_t id, uint32_t size, const uint8_t* data, uint8_t*, uint32_t sizeChunk, const uint8_t* dataChunk, bool injected, bool blocked) -> bool
    {
        PerfScope timing(*this, perf_.ingress, id, true);
        if (perf_.on) perf_.packetBytes += size;
        host::ComparePacket(core_, true, id, size, data, sizeChunk, dataChunk, injected, blocked); // comparison builds only
        if (!active_)
            return false;
        // Observe tells and pool adds even when an earlier addon already blocked the packet. Never swallow it.
        ember::usab::host::OnPacket(id, size, data, NowSeconds());
        if (blocked && !anyReadsBlockedPackets_)
            return false;
        ctx_.takePacket = false;
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        // Action packets: decode once here instead of in every module.
        if (id == 0x028)
        {
            action::Decode(data, size, actionPacket_);
            ctx_.action = &actionPacket_;
            // Before the module loop: party bars and the target ring read this on the same packet.
            mod::ApplyActorCasts(ctx_);
        }
        // "0x028" for the fault log; formatted by hand because this runs for every packet.
        constexpr char kHex[] = "0123456789ABCDEF";
        const char packetId[6] = {'0', 'x', kHex[(id >> 8) & 0xF], kHex[(id >> 4) & 0xF], kHex[id & 0xF], '\0'};
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            if (blocked && !modules_[i]->ReadsBlockedPackets())
                continue;
            if (injected && modules_[i]->SkipsInjectedPackets())
                continue;
            const bool timed = perf_.on;
            const double t0  = timed ? Qpc() : 0;
            Guarded(i, "Packet", packetId, [&](const bool fireTest) {
                if (fireTest)
                    guard::FireTest(health_[i].testAccessViolation);
                modules_[i]->IncomingPacket(ctx_, id, size, data);
            });
            if (timed && perf_.on)
                perf_.packet[i] += Qpc() - t0;
        }
        ctx_.action = nullptr;
        // Zone-out / zone-in. The target-cast module also clears, and logs how many it dropped.
        // This still runs when that module skips a blocked packet.
        if (id == 0x00A || id == 0x00B)
            ctx_.actorCasts.clear();
        return ctx_.takePacket;
    }
    auto plugin::HandleOutgoingPacket(uint16_t id, uint32_t size, const uint8_t* data, uint8_t*, uint32_t sizeChunk, const uint8_t* dataChunk, bool injected, bool blocked) -> bool
    {
        host::ComparePacket(core_, false, id, size, data, sizeChunk, dataChunk, injected, blocked); // comparison builds only
        // Only GearSwap reads outgoing packets (Windower's 'outgoing chunk': it tracks the equip
        // packets it sent from these).
        if (!active_ || gearswap_ == nullptr || !gearswap_->Running())
            return false;
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        bool block = false;
        Guarded(gearswapIndex_, "OutgoingPacket", nullptr, [&](bool) { block = gearswap_->OutgoingPacket(ctx_, id, size, data, injected, blocked); });
        return block;
    }

    auto plugin::Direct3DInitialize(IDirect3DDevice8* device) -> bool
    {
        // The device is not used here. The first BeginScene takes this pointer and creates resources.
        ::InterlockedExchangePointer(&pendingDevice_, device);
        return true;
    }

    void plugin::HandOffDevice(IDirect3DDevice8* device)
    {
        if (device == nullptr)
            return;
        device_     = device;
        ctx_.device = device;
        glow_.Initialize(device);
        textures_.Initialize(device);
        // Fonts first. Chat's Direct3DInit reuses these faces instead of adding a second copy.
        {
            ember::style::FontLoadOptions fo;
            fo.resourceDir = ctx_.resourceDir.c_str();
            fo.installPath = core_ != nullptr ? core_->GetInstallPath() : nullptr;
            // The full trace stays in logs\farplaneui_fonts.log. Chat only hears about a real failure.
            fo.log         = [](void* host, const char* line) {
                if (line == nullptr)
                    return;
                if (std::strstr(line, "FAIL") == nullptr && std::strstr(line, "WARN") == nullptr && std::strstr(line, "NOT LOADED") == nullptr)
                    return;
                static_cast<plugin*>(host)->Print(line);
            };
            fo.logUser     = this;
            ember::style::LoadFonts(core_ != nullptr ? host::GuiOf(core_) : nullptr, fo);
        }
        cfg::LoadFonts(ctx_); // point the settings faces at the atlas fonts just loaded
        for (size_t i = 0; i < modules_.size(); ++i)
            Guarded(i, "Direct3DInit", nullptr, [&](bool) { modules_[i]->Direct3DInit(ctx_); });
        // Target ring inside the 3D scene. Install validates the live Ashita/D3D8 method owner.
        // The target module then keeps the flat ring.
        worldRing_.Install(device, &ctx_);
        mask_->mask.beforeDrawUser_ = this;
        mask_->mask.beforeDraw_     = [](void* host) {
            auto* self = static_cast<plugin*>(host);
            self->worldRing_.DrawFront();
        };
        d3dInit_ = true;
    }

    auto plugin::Direct3DBeginScene(bool isRenderingBackBuffer) -> void
    {
        if (host::GuiDrawing())
            return; // the scene the host opens to draw its own GUI, not a game scene
        IDirect3DDevice8* pending = static_cast<IDirect3DDevice8*>(::InterlockedExchangePointer(&pendingDevice_, nullptr));
        if (pending != nullptr)
        {
            Ashita::ErrorHandling::ScopedTranslator seTranslator;
            HandOffDevice(pending);
        }
        // The UI scene starts here, before the game draws it. Present is after that draw.
        if (!isRenderingBackBuffer)
            return;
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        // Resolve visibility before the game draws, rather than using the preceding Present's state.
        mask_->hidden = SuppressUi();
        const bool chatLive = active_ && !health_[chatIndex_].faulted && !mask_->hidden && core_ != nullptr && host::GuiOf(core_) != nullptr;
        if (chat_ != nullptr)
            chat_->SetInputAvailable(chatLive);
        if (!active_)
            return;
        if (cmdmenu_ != nullptr)
            Guarded(cmdmenuIndex_, "BeginScene", nullptr, [&](const bool) { cmdmenu_->PinBeforeDraw(); });
        if (native_ == nullptr)
            return;
        guard::Health& nh = health_[nativeIndex_];
        if (nh.faulted)
        {
            // A module that is off must not keep the game's chat log shut: put the show bytes back once.
            if (!nativeChatFreed_)
            {
                nativeChatFreed_ = true;
                guard::Fault ignored;
                guard::Run(ignored, [&] { native_->PinChatBeforeDraw(false); });
            }
            return;
        }
        // A hidden replacement or failed filter scan must leave the native log available.
        Guarded(nativeIndex_, "BeginScene", nullptr, [&](const bool fireTest) {
            if (fireTest)
                guard::FireTest(nh.testAccessViolation);
            native_->PinChatBeforeDraw(chatLive && chat_ != nullptr && chat_->CanHideNative());
        });
    }

    auto plugin::Direct3DEndScene(bool isRenderingBackBuffer) -> void
    {
        if (!active_ || host::GuiDrawing())
            return;
        SafeEndScene(isRenderingBackBuffer);
    }

    auto plugin::Direct3DPresent(const RECT*, const RECT*, HWND, const RGNDATA*) -> void
    {
        const double earlyStart = perf_.on ? Qpc() : 0;
        if (core_ == nullptr)
            return;
        // Structured exceptions (access violations etc.) in module Frame/Render reach guard::Run as
        // C++ exceptions while this is alive; the previous translator is restored on return.
        Ashita::ErrorHandling::ScopedTranslator seTranslator;
        ReportDeferredFaults(); // faults caught inside the game's draw calls since the last frame
        glow_.NewFrame(ctx_.glow);
        // The model-draw hook goes in at the first Present with the outline on: a render boundary, no model draw open.
        if (ctx_.glow.on && ctx_.glow.hook == 0)
        {
            std::string why;
            ctx_.glow.hook = modeldraw::Install(why) ? 1 : -1;
            ::strncpy_s(ctx_.glow.hookWhy, why.c_str(), _TRUNCATE);
        }
        if (glowFaulted_)
            ctx_.glow.stats.faults = std::max<uint32_t>(ctx_.glow.stats.faults, 1u);
        // Comparison builds only: one chat line the first time Ashita and Tsunagi disagree.
        if (const std::string notice = host::DiffNotice(); !notice.empty())
            Print("FarplaneUI: " + notice);
        worldRing_.FlushDiagnostics();
        worldRing_.CheckSceneCopiers();
        // Start once the character is logged in (nothing drawn, nothing hidden, no hooks acting before);
        // checked every 2 seconds. The Farplane linkshell gate (lsgate.hpp) is off for now.
        if (!active_)
        {
            const double now = NowSeconds();
            if (now - gateCheckedAt_ < 2.0)
                return;
            gateCheckedAt_ = now;
            auto* party = core_->GetMemoryManager() != nullptr ? core_->GetMemoryManager()->GetParty() : nullptr;
            const bool loggedIn = party != nullptr && party->GetMemberName(0) != nullptr && party->GetMemberName(0)[0] != '\0' &&
                                  core_->GetMemoryManager()->GetInventory()->GetContainerCountMax(0) > 0;
            if (!loggedIn)
                return;
            active_ = true;
            Guarded(chatIndex_, "Initialize", "(game chat hooks)", [&](bool) { chat_->ArmGameChat(ctx_); });
        }
        // A /load while already logged in can Present before the first BeginScene.
        // Reporting then prints a failed sprite and seven missing PNGs against the
        // mask's empty defaults. Wait until HandOffDevice has created it.
        if (!reported_ && d3dInit_)
        {
            reported_ = true;
            ReportStatus();
        }
        host::CompareGameState(core_); // comparison builds: Tsunagi's game-state readers against Ashita's
        host::CompareChatInput(core_); // comparison builds: Tsunagi's chat input reader against Ashita's
        host::CompareResources(core_); // comparison builds: Tsunagi's data-file readers against Ashita's resource manager
        mask_->mask.NewFrame();
        if (device_ != nullptr)
        {
            IDirect3DSurface8* bb = nullptr;
            if (SUCCEEDED(device_->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb != nullptr)
            {
                ctx_.backBuffer = bb; // compared only
                bb->Release();
            }
            ctx_.targetIsBackBuffer = true; // Present: drawing restarts on the back buffer
        }
        // Fallback: if no draw call this frame had a usable perspective camera, use the device's
        // current transforms (what world-drawing addons such as boussole rely on at present time).
        // (v0.3.4: no Present-time fallback - device state at Present belongs to UI passes.)
        cameraThisFrame_ = false;
        ++ctx_.camera.frame;
        if (ctx_.camera.valid && ctx_.camera.frame - ctx_.camera.lastFrame > 30)
            ctx_.camera.valid = false; // stale
        mask_->hidden = SuppressUi();
        if (chat_ != nullptr)
            chat_->SetInputAvailable(!health_[chatIndex_].faulted && !mask_->hidden && host::GuiOf(core_) != nullptr);
        if (dirty_ && NowSeconds() - dirty_at_ > 0.75)
        {
            SaveAll();
            dirty_ = false;
        }
        if (ctx_.resetLayout)
        {
            ctx_.resetLayout = false;
            ResetLayout();
        }
        ComputeLayout();
        {
            auto* earlyGui = host::GuiOf(core_);
            ember::usab::host::BeforeFrame(ctx_, earlyGui, earlyGui != nullptr && !mask_->hidden, NowSeconds());
        }
        // The editor moves logical rects inside BeforeFrame. Run the owner again so this frame's drag
        // is the rect the pills and the cast bar draw, and so Push cannot leave a second target rect behind.
        if (ember::On())
            PlaceTopPills(ctx_.layout, ember::T().scale, ctx_.layout.dock.y);
        else if (ctx_.layout.screenH > 1.0f)
            PlaceTopPills(ctx_.layout, ctx_.layout.screenH / 1080.0f, ctx_.layout.bandTop);
        if (ember::On())
            ember::BuildDock(ctx_, mask_->mask.overlay_);
        else
            mask_->mask.overlay_.clear();
        // Status timers are refilled in Render. Clearing here drops them during a cutscene, when Render is skipped.
        mask_->mask.labels_.clear();
        mask_->mask.labelPx_ = 0;
        ctx_.ring.want    = false; // the target module re-requests the 3D ring every frame
        ctx_.shadows.want = false; // and the shadows module its shadows
        ctx_.partyShadows.clear();
        ctx_.cast.want    = false; // and the cast bar its ring
        ctx_.questPins.want = false;
        ctx_.questPins.pins.clear();
        ctx_.worldSprites.want = false;
        ctx_.worldSprites.sprites.clear();
        const double presentStart = perf_.on ? Qpc() : 0;
        if (earlyStart != 0 && perf_.on) perf_.prePresent.Add(presentStart - earlyStart, ctx_.camera.frame);
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            if (health_[i].faulted)
                continue;
            const bool timed = perf_.on;
            const double t0  = timed ? Qpc() : 0;
            Guarded(i, "Frame", nullptr, [&](const bool fireTest) {
                if (fireTest)
                    guard::FireTest(health_[i].testAccessViolation);
                modules_[i]->Frame(ctx_);
            });
            if (timed && perf_.on)
            {
                const double dt = Qpc() - t0;
                perf_.frame[i] += dt, perf_.cur[i] += dt;
            }
        }
        struct PerfEnd // count the frame however this function returns
        {
            plugin* self;
            double start;
            ~PerfEnd()
            {
                auto& p = self->perf_;
                if (!p.on || start == 0)
                    return; // not running, or started during this frame
                const double now = Qpc(), ours = now - start;
                p.present += ours, p.presentMax = std::max(p.presentMax, ours), p.frames += 1;
                if (p.lastPresent > 0)
                {
                    const double gap = now - p.lastPresent; // time between our frames = the game's frame time
                    if (gap > p.gapMax) { p.gapMax = gap; p.gapFrame = self->ctx_.camera.frame; }
                    if (gap > 0.050)
                        ++p.hitches;
                }
                p.lastPresent = now;
                for (size_t i = 0; i < p.cur.size(); ++i)
                    p.peak[i] = std::max(p.peak[i], p.cur[i]), p.cur[i] = 0;
                if (now - p.startedAt >= 5.0)
                    self->PerfWindow();
            }
        } perfEnd{this, presentStart};

        auto* gui = host::GuiOf(core_);
        // Comparison builds: opens Tsunagi's frame when its GUI is the active one; closed when this
        // function returns, after everything below has drawn.
        host::GuiFrame guiFrame(core_, device_);
        ember::style::SetGui(gui);
        if (gui == nullptr || mask_->hidden)
        {
            if (gui != nullptr)
            {
                RenderSettingsWindow(gui);
                ember::style::RenderFontTestWindow(gui);
            }
            ember::rail::PersistOpen(core_, kAlias);
            return;
        }
        ctx_.underUi = &mask_->mask;
        {
            ScopedTheme theme(gui, *ctx_.palette);
            for (size_t i = 0; i < modules_.size(); ++i)
            {
                if (health_[i].faulted)
                    continue;
                const bool timed = perf_.on;
                const double t0  = timed ? Qpc() : 0;
                Guarded(i, "Render", nullptr, [&](const bool fireTest) {
                    if (fireTest)
                    {
                        // Leave a window open, like a module failing between Begin and End, so the
                        // test also checks that ImGui recovers its window stack at the end of the frame.
                        gui->Begin("FarplaneUI fault test", nullptr, ImGuiWindowFlags_NoSavedSettings);
                        guard::FireTest(health_[i].testAccessViolation);
                    }
                    modules_[i]->Render(ctx_, gui);
                });
                if (timed && perf_.on)
                {
                    const double dt = Qpc() - t0;
                    perf_.render[i] += dt, perf_.cur[i] += dt;
                }
            }
            if (chat_ != nullptr)
                chat_->PaintFullLog(ctx_, gui);
            ember::rail::Paint(ctx_, gui);
        }
        ctx_.underUi = nullptr;
        RenderSettingsWindow(gui);
        ember::style::RenderFontTestWindow(gui);
        {
            PerfScope timing(*this, perf_.usability);
            ember::usab::host::Draw(ctx_, gui);
        }
        ember::rail::PersistOpen(core_, kAlias);
    }

    auto plugin::Direct3DSetRenderState(D3DRENDERSTATETYPE, DWORD*) -> bool { return false; }

    void plugin::OnDraw(void)
    {
        if (worldRing_.Drawing() || !active_ || host::GuiDrawing())
            return; // our own ring or GUI draw, or not logged in yet
        const double t0 = perf_.on ? Qpc() : 0;
        struct DrawTime
        {
            Perf& p;
            double t0;
            ~DrawTime()
            {
                if (p.on && t0 != 0)
                    p.draw += Qpc() - t0, p.drawCalls += 1;
            }
        } drawTime{perf_, t0};
        if (drawMaskEnabled_)
        {
            PerfScope timing(*this, perf_.maskCall);
            mask_->mask.OnDrawCall(mask_->settings, *ctx_.palette, mask_->hidden,
                ctx_.targetKnown ? (ctx_.targetIsBackBuffer ? 1 : 0) : -1);
        }
        const double tMask = perf_.on && t0 != 0 ? Qpc() : 0;
        if (tMask != 0)
            perf_.drawMask += tMask - t0;
        // Capture the world camera once per frame: the first draw whose projection is perspective
        // (w taken from view-space z: _44 == 0, _34 != 0, either handedness / any z scale) and whose
        // viewport covers most of the screen (skips shadow / reflection / portrait passes).
        if (!cameraThisFrame_)
        {
            TryCaptureCamera(1);
            if (tMask != 0)
                perf_.drawCamera += Qpc() - tMask;
        }
    }
    auto plugin::Qpc(void) -> double
    {
        static const double freq = [] {
            LARGE_INTEGER f{};
            ::QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart);
        }();
        LARGE_INTEGER c{};
        ::QueryPerformanceCounter(&c);
        return static_cast<double>(c.QuadPart) / freq;
    }

    void plugin::PerfStart(double minutes)
    {
        const size_t n = modules_.size();
        perf_              = Perf{};
        perf_.on           = true;
        worldRing_.SetProfiling(true);
        perf_.sessionStart = perf_.startedAt = Qpc();
        perf_.sessionLen   = minutes * 60.0;
        for (auto* v : {&perf_.frame, &perf_.render, &perf_.text, &perf_.packet, &perf_.cur, &perf_.peak, &perf_.totalModule, &perf_.worstModule})
            v->assign(n, 0.0);
        const std::string dir = std::string(core_->GetInstallPath()) + "\\logs";
        ::CreateDirectoryA(dir.c_str(), nullptr);
        SYSTEMTIME t{};
        ::GetLocalTime(&t);
        char name[96]{};
        ::sprintf_s(name, "\\farplaneui_perf_%04u-%02u-%02u_%02u%02u%02u.log", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        perf_.file = dir + name;
        char b[512]{};
        char ver[8]{};
        FormatPluginVersion(ver, sizeof ver);
        ::sprintf_s(b, "FarplaneUI v%s perf log - %.1f minutes, one entry per 5 seconds. Times in ms.\r\n"
                       "gap = time between frames (over 50 ms counts as a hitch). ours = module Frame/Render and settings UI only; see separate callback/renderer timings.\r\n"
                       "modules: average / worst single frame (Frame + Render; text and packet time are in the average).\r\n\r\n",
            ver, minutes);
        PerfWrite(b);
        char m[160]{};
        ::sprintf_s(m, "FarplaneUI perf: logging for %.1f minutes to ", minutes);
        Print(m + perf_.file + " (/fpui perf stop to end early)");
    }

    void plugin::PerfWrite(const std::string& text)
    {
        PerfScope timing(*this, perf_.logWrite);
        FILE* f = nullptr;
        if (::fopen_s(&f, perf_.file.c_str(), "ab") == 0 && f != nullptr)
        {
            ::fwrite(text.data(), 1, text.size(), f);
            ::fclose(f);
        }
    }

    auto plugin::PerfExtraReport(void) -> std::string
    {
        std::string report = std::string("    mask/dock draw=") + (drawMaskEnabled_ ? "on" : "off") + " | callback ms avg/max (nested; do not sum)\r\n";
        char b[220]{};
        auto add = [&](const char* name, renderprobe::Sample& p) {
            if (p.calls != 0)
            {
                ::sprintf_s(b, "      %s calls=%llu avg=%.3f max=%.3f frame=%u\r\n", name, static_cast<unsigned long long>(p.calls),
                    p.total * 1000.0 / static_cast<double>(p.calls), p.peak * 1000.0, p.peakFrame);
                report += b;
            }
            p = {};
        };
        add("mask-OnDrawCall", perf_.maskCall);
        add("mask-EndScene", perf_.endScene);
        add("early-Present", perf_.prePresent);
        add("settings-save", perf_.save);
        {
            const IniWriter::WriteStats w = SharedIniWriter().TakeStats();
            if (w.writes > 0)
            {
                ::sprintf_s(b, "      settings-file-write (background thread, not a hitch) writes=%u avg=%.3f max=%.3f\r\n", w.writes,
                    w.total * 1000.0 / static_cast<double>(w.writes), w.peak * 1000.0);
                report += b;
            }
        }
        add("usability (incl. session.ini save)", perf_.usability);
        add("packet-whole-callback", perf_.ingress);
        add("profiler-file-write", perf_.logWrite);
        ::sprintf_s(b, "      incoming callback bytes=%llu slowest-id=0x%03X (includes injected/blocked; not network throughput)\r\n",
            static_cast<unsigned long long>(perf_.packetBytes), static_cast<unsigned>(perf_.peakPacketId));
        report += b;
        perf_.packetBytes = 0;
        perf_.peakPacketId = 0;
        return report;
    }

    // One log entry for the last 5 seconds, then reset the window.
    void plugin::PerfWindow(void)
    {
        auto& p             = perf_;
        const double now    = Qpc();
        const double frames = std::max(1.0, p.frames);
        SYSTEMTIME t{};
        ::GetLocalTime(&t);
        char b[512]{};
        ::sprintf_s(b, "[%02u:%02u:%02u] fps %5.1f | gap max %6.1f, hitches %d | ours avg %.3f max %.3f | draw hook %.3f/frame (%.0f calls; mask %.3f, camera %.3f)\r\n",
            t.wHour, t.wMinute, t.wSecond, p.frames / std::max(0.001, now - p.startedAt), p.gapMax * 1000.0, p.hitches, p.present * 1000.0 / frames,
            p.presentMax * 1000.0, p.draw * 1000.0 / frames, p.drawCalls / frames, p.drawMask * 1000.0 / frames, p.drawCamera * 1000.0 / frames);
        std::string line = b;
        line += "    gap ending Present frame=" + std::to_string(p.gapFrame) + " (preceding renderer scene frame=" +
            std::to_string(p.gapFrame > 0 ? p.gapFrame - 1 : 0) + ")\r\n";
        line += PerfExtraReport();
        line += worldRing_.ProfileReport();
        ::sprintf_s(b, "%.0f fps, worst frame %.0f ms, %d hitches | FarplaneUI %.2f ms/frame + draw hook %.2f ms/frame", p.frames / std::max(0.001, now - p.startedAt),
            p.gapMax * 1000.0, p.hitches, p.present * 1000.0 / frames, p.draw * 1000.0 / frames);
        perfLastWindow_ = b;
        std::vector<size_t> order(modules_.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        auto total = [&](size_t i) { return p.frame[i] + p.render[i] + p.text[i] + p.packet[i]; };
        std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return total(x) > total(y); });
        line += "    ";
        for (size_t k = 0; k < order.size() && k < 6; ++k)
        {
            const size_t i = order[k];
            ::sprintf_s(b, "%s %.3f/%.2f  ", modules_[i]->Name(), total(i) * 1000.0 / frames, p.peak[i] * 1000.0);
            line += b;
        }
        line += "\r\n";
        PerfWrite(line);

        // Session totals, then a fresh window.
        p.totalFrames += p.frames, p.totalPresent += p.present, p.totalHitches += p.hitches, ++p.windows;
        p.worstGap = std::max(p.worstGap, p.gapMax), p.worstOurs = std::max(p.worstOurs, p.presentMax);
        for (size_t i = 0; i < modules_.size(); ++i)
        {
            p.totalModule[i] += total(i);
            p.worstModule[i] = std::max(p.worstModule[i], p.peak[i]);
        }
        p.startedAt = now;
        p.frames = p.present = p.presentMax = p.draw = p.drawCalls = p.gapMax = p.drawMask = p.drawCamera = 0;
        p.hitches = 0;
        p.gapFrame = 0;
        for (auto* v : {&p.frame, &p.render, &p.text, &p.packet, &p.peak})
            std::fill(v->begin(), v->end(), 0.0);
        if (now - p.sessionStart >= p.sessionLen)
            PerfFinish("finished");
    }

    // Session summary to the log and chat.
    void plugin::PerfFinish(const char* why)
    {
        auto& p = perf_;
        if (!p.on)
            return;
        p.on                = false;
        const std::string rendererTail = worldRing_.ProfileReport();
        worldRing_.SetProfiling(false);
        const double frames = std::max(1.0, p.totalFrames);
        char b[512]{};
        ::sprintf_s(b, "\r\n== %s: %d windows, %.0f frames | hitches (over 50 ms) %d, worst gap %.1f | ours avg %.3f, worst %.3f ==\r\n", why,
            p.windows, p.totalFrames, p.totalHitches, p.worstGap * 1000.0, p.totalPresent * 1000.0 / frames, p.worstOurs * 1000.0);
        std::string text = b;
        text += PerfExtraReport();
        text += "Renderer counters since last window:\r\n" + rendererTail;
        std::vector<size_t> order(modules_.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return p.totalModule[x] > p.totalModule[y]; });
        for (const size_t i : order)
        {
            ::sprintf_s(b, "  %-11s avg %.3f  worst frame %.2f\r\n", modules_[i]->Name(), p.totalModule[i] * 1000.0 / frames, p.worstModule[i] * 1000.0);
            text += b;
        }
        text += "'ours' measures module Frame/Render work, not all plugin paths. Compare renderer phases and draw-hook costs; small 'ours' cannot rule out FarplaneUI.\r\n";
        PerfWrite(text);
        ::sprintf_s(b, "FarplaneUI perf %s: %d hitches, worst gap %.0f ms, our avg %.2f ms/frame (worst %.1f ms). Log: ", why, p.totalHitches,
            p.worstGap * 1000.0, p.totalPresent * 1000.0 / frames, p.worstOurs * 1000.0);
        perfLastSummary_ = b + p.file;
        Print(perfLastSummary_);
    }

    // Settings > Theme & Layout: the looks every panel shares, and Reset layout.
    void plugin::RenderThemeSettings(host::Gui* gui)
    {
        cfg::Grid g(gui, ctx_, "Theme & Layout");
        g.Section("Colour theme");
        mask_->ThemeSetting(g, ctx_);

        g.Section("Ember Dock");
        bool on = ember::On();
        if (g.Toggle("Ember Dock", "One glass dock for the bottom modules (off: the classic framed panels). /fpui theme ember on|off", on))
        {
            ember::On() = on;
            MarkDirty();
        }
        if (ember::On())
        {
            static constexpr const char* kLooks[] = {"Ember", "Modern"};
            int look = static_cast<int>(ember::CurrentDockTheme());
            if (g.Choice("Dock theme", "The dock's look: Ember's warm glass and brass, or Modern's deep blue glass, pale brass and crystal blue. /fpui theme ember|modern",
                    look, kLooks, 2))
            {
                ApplyDockTheme(static_cast<ember::DockTheme>(look));
                MarkDirty();
            }
            // This theme's text colours. Text defaults to the FFXI client's white.
            static constexpr const char* kRoleLabels[] = {"Text colour", "Secondary text colour", "Hint colour"};
            static constexpr const char* kRoleDescs[]  = {
                "Names, values and headings on the dock and in Settings. Default: the FFXI client's white.",
                "Labels and descriptions. Default: this theme's grey.",
                "Hints and dim text. Default: this theme's dim grey."};
            const ember::DockTheme cur = ember::CurrentDockTheme();
            for (int r = 0; r < ember::kTextRoles; ++r)
            {
                const auto role = static_cast<ember::TextRole>(r);
                if (g.Color(kRoleLabels[r], kRoleDescs[r], ember::TextSetting(cur, role), ember::TextDefault(cur, role), "Default"))
                {
                    ApplyDockTheme(cur);
                    MarkDirty();
                }
            }
        }
        if (ember::On() && g.Slider("Dock height", "Height of the Ember dock in pixels at 1080p (scales with the screen).", ember::T().dockH, 140.0f, 600.0f, "%.0f"))
            MarkDirty();

        g.Section("Panel layout");
        mask_->ResetLayoutSetting(g, ctx_);
    }

    // Settings > Performance: start / stop the logger, live numbers, recent logs.
    void plugin::RenderPerfSettings(host::Gui* gui)
    {
        cfg::Grid g(gui, ctx_);
        const std::string dir = std::string(core_->GetInstallPath()) + "\\logs";
        g.Section("Performance log");
        if (perf_.on)
        {
            const double el = Qpc() - perf_.sessionStart;
            char b[160]{};
            ::sprintf_s(b, "Logging: %d:%02d of %d:%02d, %d hitches so far", static_cast<int>(el) / 60, static_cast<int>(el) % 60,
                static_cast<int>(perf_.sessionLen) / 60, static_cast<int>(perf_.sessionLen) % 60, perf_.totalHitches + perf_.hitches);
            g.Info("Status", b);
            g.Info("File", perf_.file.c_str());
            if (g.Button("Stop", "End the log now and write the summary.", "Stop"))
                PerfFinish("stopped");
        }
        else
        {
            g.Info("Status", "Idle");
            g.Slider("Duration", "How long to record, in minutes.", perfMinutes_, 1.0f, 60.0f, "%.0f min");
            if (g.Button("Start", "Record frame times and per-module cost to the logs folder (every 5 seconds).", "Start"))
                PerfStart(perfMinutes_);
        }
        g.Info("Last 5 seconds", perfLastWindow_.empty() ? "-" : perfLastWindow_.c_str());
        g.Info("Last result", perfLastSummary_.empty() ? "-" : perfLastSummary_.c_str());

        g.Section("Logs");
        if (g.Button("Folder", dir.c_str(), "Open logs folder"))
            ::ShellExecuteA(nullptr, "open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        // Most recent logs first (names sort by date and time). The folder is listed every 2 s and when a log
        // starts or ends, not every frame the page is open.
        std::vector<std::string>& logs = perfLogList_;
        const ULONGLONG nowMs          = ::GetTickCount64();
        if (nowMs >= perfLogListAt_ || perf_.on != perfLogListOn_)
        {
            perfLogListAt_ = nowMs + 2000;
            perfLogListOn_ = perf_.on;
            logs.clear();
            WIN32_FIND_DATAA fd{};
            if (HANDLE h = ::FindFirstFileA((dir + "\\farplaneui_perf_*.log").c_str(), &fd); h != INVALID_HANDLE_VALUE)
            {
                do
                    logs.emplace_back(fd.cFileName);
                while (::FindNextFileA(h, &fd));
                ::FindClose(h);
            }
            std::sort(logs.rbegin(), logs.rend());
        }
        for (size_t i = 0; i < logs.size() && i < 8; ++i)
        {
            gui->PushID(static_cast<int>(i));
            if (g.Button(logs[i].c_str(), "Open in your text editor.", "Open"))
                ::ShellExecuteA(nullptr, "open", (dir + "\\" + logs[i]).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            gui->PopID();
        }
        if (logs.empty())
            g.Info("Logs", "None yet. Start a log above, or type /fpui perf.");
    }

    auto plugin::TryCaptureCamera(int source) -> bool
    {
        if (device_ == nullptr)
            return false;
        // Only take the camera from opaque world geometry: depth test + depth write on, alpha blending
        // off, and either fixed-function XYZ+NORMAL vertices or the game's position/normal model shader.
        // Shadow, sky, particle and UI passes fail this, so they can't hand us a wrong camera.
        // (Same draw filter xiuinative uses; not counted as "rejected" since most draws fail it.)
        {
            DWORD zEnable = 0, zWrite = 0, alpha = 0, vs = 0;
            if (FAILED(device_->GetRenderState(D3DRS_ZENABLE, &zEnable)) || FAILED(device_->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite)) ||
                FAILED(device_->GetRenderState(D3DRS_ALPHABLENDENABLE, &alpha)) || zEnable == 0 || zWrite == 0 || alpha != 0)
                return false;
            if (FAILED(device_->GetVertexShader(&vs)))
                return false;
            if ((vs & 1) == 0)
            {
                if ((vs & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || (vs & D3DFVF_NORMAL) == 0)
                    return false;
            }
            else
            {
                static const DWORD kWorldDecl[] = {
                    D3DVSD_STREAM(0),
                    D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
                    D3DVSD_REG(D3DVSDE_NORMAL, D3DVSDT_FLOAT3),
                    D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR),
                    D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2),
                    D3DVSD_REG(D3DVSDE_POSITION2, D3DVSDT_FLOAT3),
                    D3DVSD_END(),
                };
                DWORD decl[16]{};
                DWORD size = sizeof(decl);
                if (FAILED(device_->GetVertexShaderDeclaration(vs, decl, &size)) || size != sizeof(kWorldDecl) ||
                    std::memcmp(decl, kWorldDecl, sizeof(kWorldDecl)) != 0)
                    return false;
            }
        }
        D3DMATRIX proj{};
        if (FAILED(device_->GetTransform(D3DTS_PROJECTION, &proj)))
            return false;
        // Perspective: w = +-z_view (_44 == 0, _34 != 0), no ortho / UI matrices.
        if (!(std::abs(proj._44) < 0.001f && std::abs(proj._34) > 0.001f && std::abs(proj._11) > 0.05f && std::abs(proj._22) > 0.05f))
        {
            ++ctx_.camera.rejProj;
            ++ctx_.camera.rejected;
            return false;
        }
        D3DMATRIX view{};
        D3DVIEWPORT8 vp{};
        if (FAILED(device_->GetTransform(D3DTS_VIEW, &view)) || FAILED(device_->GetViewport(&vp)) || vp.Width == 0 || vp.Height == 0)
            return false;
        // No render-target / aspect test: the 3D scene is drawn into an offscreen target whose size is
        // FFXI's Background Resolution (often square, e.g. 4096x4096), then stretched to the screen.
        // Shadow / sky / UI passes are already excluded by the opaque-geometry filter above.
        // Reject identity / untranslated views (UI or sky passes).
        {
            const bool ident = std::abs(view._11 - 1) < 1e-4f && std::abs(view._22 - 1) < 1e-4f && std::abs(view._33 - 1) < 1e-4f &&
                               std::abs(view._41) < 1e-3f && std::abs(view._42) < 1e-3f && std::abs(view._43) < 1e-3f;
            const bool noTrans = std::abs(view._41) + std::abs(view._42) + std::abs(view._43) < 0.01f;
            if (ident || noTrans)
            {
                ++ctx_.camera.rejView;
                ++ctx_.camera.rejected;
                return false;
            }
        }
        ctx_.camera.lastFrame = ctx_.camera.frame;
        ctx_.camera.proj     = proj;
        ctx_.camera.view     = view;
        ctx_.camera.viewport = vp;
        ctx_.camera.valid    = true;
        ctx_.camera.source   = source;
        ++ctx_.camera.captures;
        cameraThisFrame_ = true;
        // Remember the scene target and the game's depth test for the 3D ring (worldring.cpp).
        IDirect3DSurface8* scene = nullptr;
        if (SUCCEEDED(device_->GetRenderTarget(&scene)) && scene != nullptr)
        {
            ctx_.camera.sceneTarget = scene;
            scene->Release();
        }
        DWORD zFunc = D3DCMP_LESSEQUAL;
        if (SUCCEEDED(device_->GetRenderState(D3DRS_ZFUNC, &zFunc)))
            ctx_.camera.zFunc = zFunc;
        return true;
    }
    auto plugin::Direct3DDrawPrimitive(D3DPRIMITIVETYPE, UINT, UINT) -> bool
    {
        SafeOnDraw();
        return false;
    }
    auto plugin::Direct3DDrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount) -> bool
    {
        if (glow_.Busy())
            return false; // the outline's own draws: straight to the game's device
        SafeOnDraw();
        if (active_ && !glowFaulted_ && ctx_.glow.on && ctx_.glow.count > 0)
            SafeGlow(type, minIndex, numVertices, startIndex, primCount);
        return false;
    }
    auto plugin::Direct3DDrawPrimitiveUP(D3DPRIMITIVETYPE, UINT, CONST void*, UINT) -> bool
    {
        SafeOnDraw();
        return false;
    }
    auto plugin::Direct3DDrawIndexedPrimitiveUP(D3DPRIMITIVETYPE, UINT, UINT, UINT, CONST void*, D3DFORMAT, CONST void*, UINT) -> bool
    {
        SafeOnDraw();
        return false;
    }

    // Configuration window: header bar, module list on the left, the module's sections next to it,
    // and the selected section's settings as a two-column grid of cards (cfgui.hpp).
    void plugin::RenderSettingsWindow(host::Gui* gui)
    {
        // Controller: the Open button (touchpad) opens / closes the settings; any controller action while they
        // are open hands the window to the controller (and holds its buttons from the game) until it closes.
        if (pad::Pressed(pad::Open))
        {
            show_settings_window_ = !show_settings_window_;
            padNav_               = show_settings_window_;
            cfg::Nav().focus      = 0;
        }
        else if (show_settings_window_ && !padNav_)
            for (int a = 0; a < pad::kActions; ++a)
                padNav_ |= pad::Pressed(static_cast<pad::Action>(a));
        // A module asked to show its own page (e.g. /fpui gearswap sets -> GearSwap > Sets).
        if (ctx_.openSettingsFor != nullptr)
        {
            for (size_t i = 0; i < modules_.size(); ++i)
                if (modules_[i].get() == ctx_.openSettingsFor)
                {
                    show_settings_window_ = true;
                    settingsModule_       = static_cast<int>(i);
                    settingsSection_      = ctx_.openSettingsSection;
                }
            ctx_.openSettingsFor = nullptr;
        }
        // Settings pages in sidebar order, grouped by what they're for (CFG1 tree nav), by module name. "@" names are
        // the host's own pages. A module not listed here goes last, under System, so list new ones.
        struct NavGroup
        {
            const char* title;
            std::vector<int> pages;
        };
        struct NavDef
        {
            const char* title;
            std::vector<const char*> names;
        };
        static const NavDef kNav[] = {
            {"LOOK & LAYOUT", {"@theme", "mask", "bars", "framefont", "native"}},
            {"CHAT & ALERTS", {"chat", "@alerts", "notify"}},
            {"CONTROLS", {"cmdmenu", "keys", "pad"}},
            {"PARTY", {"party", "alliance", "pbuffs", "cor", "readycheck"}},
            {"TARGETS & ENEMIES", {"target", "targetbar", "mobfx", "enemies", "nameplates"}},
            {"COMBAT", {"castbar", "status", "recast", "ticks", "shadows", "skillchain", "combattext", "crankwatch", "dps"}},
            {"GEAR & ITEMS", {"inventory", "equip", "items", "gearswap", "treasure", "loot"}},
            {"MAP & WORLD", {"minimap", "compass", "world", "quests"}},
            {"ACTIVITIES", {"tracker", "points", "craft", "fishbar"}},
            {"SYSTEM", {"update", "@perf"}},
        };
        const int perfPage   = static_cast<int>(modules_.size());
        const int alertsPage = perfPage + 1; // not a module: party death and the other banners
        const int themePage  = perfPage + 2; // not a module: colour theme, Ember Dock, Reset layout
        std::vector<NavGroup> nav;
        if (show_settings_window_) // only while the window is up (L1 / R1 and the sidebar use it)
        {
            std::vector<bool> placed(modules_.size(), false);
            for (const NavDef& def : kNav)
            {
                NavGroup& grp = nav.emplace_back(NavGroup{def.title, {}});
                for (const char* name : def.names)
                {
                    if (name[0] == '@')
                    {
                        grp.pages.push_back(std::strcmp(name, "@theme") == 0 ? themePage : std::strcmp(name, "@alerts") == 0 ? alertsPage : perfPage);
                        continue;
                    }
                    for (size_t i = 0; i < modules_.size(); ++i)
                        if (!placed[i] && modules_[i]->ShowInSettings() && std::strcmp(modules_[i]->Name(), name) == 0)
                            grp.pages.push_back(static_cast<int>(i)), placed[i] = true;
                }
            }
            for (size_t i = 0; i < modules_.size(); ++i)
                if (!placed[i] && modules_[i]->ShowInSettings())
                    nav.back().pages.push_back(static_cast<int>(i));
        }
        auto PageTitle = [&](int idx) -> const char* {
            if (idx == themePage)
                return "Theme & Layout";
            if (idx == alertsPage)
                return "Alerts";
            if (idx == perfPage)
                return "Performance";
            return modules_[static_cast<size_t>(idx)]->Title();
        };

        bool padPage = false; // the controller changed the category / sub-tab this frame
        if (show_settings_window_ && padNav_)
        {
            if (pad::Pressed(pad::Cancel))
                show_settings_window_ = false;
            // L1 / R1 step through the pages in sidebar order.
            const int dir = pad::Pressed(pad::NextPage) ? 1 : pad::Pressed(pad::PrevPage) ? -1 : 0;
            if (dir != 0 && !nav.empty())
            {
                std::vector<int> order;
                for (const auto& grp : nav)
                    order.insert(order.end(), grp.pages.begin(), grp.pages.end());
                const int n   = static_cast<int>(order.size());
                const auto it = std::find(order.begin(), order.end(), settingsModule_);
                const int at  = it == order.end() ? 0 : static_cast<int>(it - order.begin());
                settingsModule_  = order[static_cast<size_t>((at + dir + n) % n)];
                settingsSection_ = 0;
                padPage          = true;
            }
            if (pad::Pressed(pad::NextSection))
                ++settingsSection_, padPage = true;
            if (pad::Pressed(pad::PrevSection))
                settingsSection_ = std::max(0, settingsSection_ - 1), padPage = true;
            if (padPage)
                cfg::Nav().focus = 0;
        }
        if (!show_settings_window_)
            padNav_ = false;
        pad::SetCapture(show_settings_window_ && padNav_);
        ctx_.settingsOpen = show_settings_window_;
        if (!show_settings_window_)
        {
            ctx_.settingsModule = nullptr;
            cfg::NavFrame(false);
            return;
        }
        const Palette& c = *ctx_.palette;
        ScopedTheme theme(gui, c);
        settingsModule_ = std::clamp(settingsModule_, 0, themePage);
        const bool alertsOn = settingsModule_ == alertsPage;
        const bool perfOn   = settingsModule_ == perfPage;
        const bool themeOn  = settingsModule_ == themePage;
        IModule* mod        = (alertsOn || perfOn || themeOn) ? nullptr : modules_[static_cast<size_t>(settingsModule_)].get();
        // The page drawn this frame: a sidebar click changes settingsModule_ before the content draws, so
        // the content uses this index (with `mod`), not settingsModule_ (Performance has no health_ entry).
        const size_t shownIdx = static_cast<size_t>(settingsModule_);
        const auto sections = mod != nullptr ? mod->SettingsSections() : std::vector<const char*>{};
        settingsSection_    = std::clamp(settingsSection_, 0, std::max(0, static_cast<int>(sections.size()) - 1));

        // Ember Glass config window (incoming/ember_dock_wiring11 WIRING.md CFG1, mockup config_polished.png).
        using ember::Hex;
        const Rgba ivory = Hex(0xf3e9d8ff), navText = Hex(0xdcd2c2ff), dim = Hex(0x9a8f80ff);
        cfg::WindowStyle style(gui); // pops at the end of this function, after End

        gui->SetNextWindowSize(ImVec2(1000, 596), ImGuiCond_FirstUseEver);
        gui->SetNextWindowSizeConstraints(ImVec2(680, 380), ImVec2(100000, 100000)); // the content column never collapses to nothing
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool open = gui->Begin("##fpui_config", &show_settings_window_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
                                                                                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        gui->PopStyleVar();
        if (open)
        {
            cfg::PushFont(gui, cfg::Font::Body, 14.0f); // the whole window in Inter (module pages included)
            const ImVec2 wp = gui->GetWindowPos();
            const float ww = gui->GetWindowSize().x, wh = gui->GetWindowSize().y, hh = 46.0f;

            // ---- Header: FARPLANE UI, version pill, round close (cfg::Header); Reload pill left of the close.
            char ver[8]{};
            FormatPluginVersion(ver, sizeof ver);
            const float closeX = cfg::Header(gui, ctx_, "Farplane UI", ver, nullptr, show_settings_window_, hh);
            const float rw = cfg::ReloadSpan(gui, ctx_), rh = 22.0f;
            gui->SetCursorScreenPos(ImVec2(std::floor(closeX - 8.0f - rw), std::floor(wp.y + (hh - rh) * 0.5f)));
            if (cfg::ReloadButton(gui, ctx_))
            {
                LoadAll();
                dirty_ = false;
                Print("Settings reloaded from the config file.");
            }

            // ---- Sidebar: one grouped column; labels are never clipped (it widens instead).
            const float footH = 30.0f, bodyY = wp.y + hh + 12.0f, bodyH = wh - (bodyY - wp.y) - footH - 8.0f;
            float navW = 236.0f;
            cfg::PushFont(gui, cfg::Font::Medium, 13.5f);
            for (const auto& grp : nav)
                for (const int idx : grp.pages)
                    navW = std::max(navW, gui->CalcTextSize(PageTitle(idx)).x + 14.0f + 24.0f);
            cfg::PopFont(gui);
            gui->SetCursorScreenPos(ImVec2(wp.x + 16.0f, bodyY));
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 10));
            gui->PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            gui->PushStyleColor(ImGuiCol_ChildBg, ToVec4(Hex(0x101324c8)));
            gui->PushStyleColor(ImGuiCol_Border, ToVec4(Hex(0xe6b47930)));
            if (gui->BeginChild("##fpui_cfg_nav", ImVec2(navW + 20.0f, bodyH), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding))
            {
                for (size_t g = 0; g < nav.size(); ++g)
                {
                    const ImVec2 hp = gui->GetCursorScreenPos();
                    const float gy  = hp.y + (g > 0 ? 8.0f : 2.0f);
                    cfg::PushFont(gui, cfg::Font::Caps, 10.5f);
                    cfg::TrackedText(gui, ImVec2(hp.x + 6.0f, gy), Hex(0xd2a46cd0), nav[g].title, 1.5f);
                    cfg::PopFont(gui);
                    gui->SetCursorScreenPos(ImVec2(hp.x, gy + 20.0f));
                    for (const int idx : nav[g].pages)
                    {
                        const ImVec2 rp2 = gui->GetCursorScreenPos();
                        const float w = gui->GetContentRegionAvail().x, h = 22.0f;
                        const bool sel = idx == settingsModule_;
                        gui->PushID(idx);
                        const bool hit = gui->InvisibleButton("##nav", ImVec2(w, h));
                        const bool hov = gui->IsItemHovered();
                        gui->PopID();
                        if (sel && padPage)
                            gui->SetScrollHereY(0.5f);
                        if (sel)
                        {
                            // Selected pill: a soft ember glow, translucent fill, faint outline, amber edge on the left.
                            for (int i = 3; i >= 1; --i)
                            {
                                const float e = static_cast<float>(i) * 2.0f;
                                ember::RoundRect(gui, ImVec2(rp2.x - e, rp2.y - e), ImVec2(w + 2 * e, h + 2 * e), Rgba{224 / 255.0f, 138 / 255.0f, 74 / 255.0f, 0.07f * static_cast<float>(i)},
                                    Rgba{0, 0, 0, 0}, 8.0f + e, 0.0f);
                            }
                            ember::RoundRect(gui, rp2, ImVec2(w, h), Hex(0xcf733e80), Hex(0xe6b47946), 8.0f, 1.0f);
                            ember::RoundRect(gui, ImVec2(rp2.x + 3.0f, rp2.y + 5.0f), ImVec2(3.0f, h - 10.0f), Hex(0xe6b479e6), Rgba{0, 0, 0, 0}, 1.5f, 0.0f);
                        }
                        else if (hov)
                            ember::RoundRect(gui, rp2, ImVec2(w, h), Hex(0xf3e9d81c), Rgba{0, 0, 0, 0}, 8.0f, 0.0f);
                        cfg::PushFont(gui, sel ? cfg::Font::Medium : cfg::Font::Body, 13.5f);
                        ember::Text(gui, ImVec2(rp2.x + 14.0f, rp2.y + (h - gui->GetTextLineHeight()) * 0.5f), sel ? ivory : navText, PageTitle(idx));
                        cfg::PopFont(gui);
                        if (hit && !sel)
                        {
                            settingsModule_  = idx;
                            settingsSection_ = 0;
                            cfg::Nav().focus = 0;
                        }
                        gui->SetCursorScreenPos(ImVec2(rp2.x, rp2.y + h));
                    }
                }
                gui->Dummy(ImVec2(0, 4));
            }
            gui->EndChild();
            gui->PopStyleColor(2);
            gui->PopStyleVar(2);
            const float sepX = wp.x + 16.0f + navW + 20.0f + 9.0f;
            ui::ImageAt(gui, ctx_.white, ImVec2(sepX, bodyY + 6.0f), ImVec2(1, bodyH - 12.0f), ImVec2(0, 0), ImVec2(1, 1), Hex(0xe6b47930));

            // ---- Content: segmented sub-tabs on top, then the page (cards from cfg::Grid).
            const float cx = sepX + 10.0f, cw = std::max(120.0f, wp.x + ww - 16.0f - cx);
            float cy = bodyY;
            const IModule* shownMod = mod;
            if (sections.size() > 1)
            {
                gui->SetCursorScreenPos(ImVec2(cx, cy));
                const int n    = static_cast<int>(sections.size());
                const float sw = std::min(cw, cfg::SegmentedWidth(gui, sections.data(), n, 96.0f, 13.0f));
                int s          = settingsSection_;
                if (cfg::Segmented(gui, "##fpui_tabs", sections.data(), n, s, ImVec2(sw, 32.0f), 13.0f))
                    settingsSection_ = s, cfg::Nav().focus = 0;
                cy += 32.0f + 12.0f;
            }
            ctx_.settingsModule = mod;
            gui->SetCursorScreenPos(ImVec2(cx, cy));
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2, 2));
            if (gui->BeginChild("##fpui_cfg_content", ImVec2(cw, bodyY + bodyH - cy), ImGuiChildFlags_AlwaysUseWindowPadding))
            {
                ctx_.settingsSection = settingsSection_;
                cfg::NavFrame(padNav_);
                if (alertsOn)
                    ember::usab::host::RenderAlertsSettings(ctx_, gui);
                else if (themeOn)
                    RenderThemeSettings(gui);
                else if (shownMod != nullptr)
                {
                    const size_t mi = shownIdx;
                    if (health_[mi].faulted) // only after a crash: the page says why it is empty
                        gui->TextDisabled("This module was turned off after an error. Details: logs\\farplaneui_fault.log");
                    else
                        Guarded(mi, "Settings", nullptr, [&](const bool fireTest) {
                            if (fireTest)
                                guard::FireTest(health_[mi].testAccessViolation);
                            mod->RenderSettings(ctx_, gui);
                        });
                }
                else
                    RenderPerfSettings(gui);
                if (mod == chat_ && settingsSection_ == 0)
                {
                    cfg::Grid g(gui, ctx_);
                    g.Section("Docked size");
                    float pct = chatWidth_ * 100.0f;
                    if (g.Slider("Docked width", "Chat panel width when docked, as a share of the screen.", pct, 15.0f, 80.0f, "%.0f%%"))
                    {
                        chatWidth_ = pct / 100.0f;
                        MarkDirty();
                    }
                }
            }
            gui->EndChild();
            gui->PopStyleVar();

            // ---- Footer.
            ui::ImageAt(gui, ctx_.white, ImVec2(wp.x + 16, wp.y + wh - footH - 4.0f), ImVec2(ww - 32, 1), ImVec2(0, 0), ImVec2(1, 1), Hex(0xe6b4792d));
            cfg::PushFont(gui, cfg::Font::Body, 11.5f);
            const char* foot = padNav_ ? "D-pad: move / change  \xC2\xB7  Confirm: toggle / press  \xC2\xB7  L1 / R1: page  \xC2\xB7  L2 / R2: tab  \xC2\xB7  Cancel: close"
                                       : "Hold - / + to repeat  \xC2\xB7  Shift = \xC3\x97" "10  \xC2\xB7  Ctrl+click a slider to type a value";
            ember::TextCenter(gui, wp.x + ww * 0.5f, wp.y + wh - footH + (footH - gui->GetTextLineHeight()) * 0.5f - 3.0f, dim, foot);
            cfg::PopFont(gui);
            cfg::PopFont(gui); // body font
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
    }

    void plugin::ReportStatus(void)
    {
        char ver[8]{};
        FormatPluginVersion(ver, sizeof ver);
        Print(std::string("FarplaneUI v") + ver + " build " + __DATE__ + " " + __TIME__ + " loaded (/fpui status for diagnostics). /fpui opens the settings. Modules: mask, chat, minimap, inventory, party, equip, target, targetbar, points, ticks, notify, recast, castbar, status, enemies, readycheck, alliance, compass, cmdmenu, bars, dps, quests, shadows, native.");
        mask_->Report(ctx_);
        std::string missingArt;
        int ok = 0, total = 0;
        for (const char* n : {"panel_9slice", "bar_trough_9slice", "fill_hp_green", "fill_hp_red", "fill_mp_blue", "fill_tp_gold"})
        {
            ++total;
            if (ctx_.Art(n) != nullptr)
                ++ok;
            else
                missingArt += (missingArt.empty() ? "" : ", ") + std::string(n);
        }
        Print("art kit: " + std::to_string(ok) + "/" + std::to_string(total) + " PNGs in " + ctx_.resourceDir + "artkit\\" +
              (missingArt.empty() ? std::string() : " (missing: " + missingArt + " -> color-only fallback)"));
    }
} // namespace farplaneui

__declspec(dllexport) auto __stdcall expCreatePlugin(const char* args) -> IPlugin*
{
    UNREFERENCED_PARAMETER(args);
    return new farplaneui::plugin();
}

__declspec(dllexport) auto __stdcall expDestroyPlugin(void* instance) -> void
{
    delete static_cast<farplaneui::plugin*>(instance);
}

__declspec(dllexport) auto __stdcall expGetInterfaceVersion(void) -> double
{
    return ASHITA_INTERFACE_VERSION;
}
