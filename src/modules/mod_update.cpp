/**
 * Farplane UI - update check. Asks farplane.org which FarplaneUI is current (updatecheck.hpp has the rules):
 * 30 seconds after loading, then once a day, on a background thread, only while the check is on. When a newer
 * version is out it says so once in chat each session, and once per version in the alerts window (the banner's version
 * is saved, so it is not shown again); /fpui update opens the members' download page.
 *
 *   /fpui update          newer version known: open the download page; otherwise check now
 *   /fpui update check    check now and say what came back
 *   /fpui update on|off   turn the daily check on or off
 */
#include "common.hpp"
#include "../cfgui.hpp"
#include "../httpget.hpp"
#include "../updatecheck.hpp"
#include "../usability/usab_host.hpp"
#include "../version.hpp"

#include <shellapi.h>

#include <atomic>
#include <ctime>
#include <mutex>
#include <thread>

namespace farplaneui
{
    namespace
    {
        constexpr const wchar_t* kHost = L"farplane.org";
        constexpr const wchar_t* kPath = L"/api/farplaneui/latest";
        constexpr const char* kPage    = "https://farplane.org/portal/#farplaneui";

        auto Now(void) -> double { return static_cast<double>(std::time(nullptr)); }
        auto Installed(void) -> std::string
        {
            char v[8]{};
            FormatPluginVersion(v, sizeof v);
            return v;
        }
    } // namespace

    struct UpdateModule::Impl
    {
        bool enabled{true};
        double lastCheck{0};     // wall clock of the last answer (saved)
        double nextTry{0};       // after a failure: not before this
        double loadedAt{0};      // the first check waits kFirstDelay after this
        std::string latest;      // the site's version text (saved), '' = never heard
        std::string released;    // its release date
        std::string status;      // the settings page's line
        std::string told;        // the version already announced in chat this session
        std::string bannered;    // the version already shown in the alerts window (saved)
        bool manual{false};      // a command asked: report the answer even when there is nothing new

        std::thread worker;
        std::atomic<bool> busy{false};
        std::mutex mu;
        bool done{false};
        std::string body, error;
        http::HttpCancel cancel; // Release aborts a check in flight instead of waiting out its timeouts

        ~Impl()
        {
            cancel.Cancel();
            Join();
        }
        void Join(void)
        {
            if (worker.joinable())
                worker.join();
        }

        auto Download(std::string* out, std::string* err) -> bool { return http::Get(kHost, kPath, 16 * 1024, out, err, &cancel); }

        void Start(void)
        {
            if (busy.load())
                return;
            Join();
            busy   = true;
            status = "Checking farplane.org...";
            worker = std::thread([this] {
                std::string b, e;
                const bool ok = Download(&b, &e);
                std::lock_guard<std::mutex> lock(mu);
                body  = ok ? std::move(b) : std::string();
                error = ok ? std::string() : (e.empty() ? std::string("the check failed") : e);
                done  = true;
                busy  = false;
            });
        }

        // Main thread: take a finished check. Returns true when the saved state changed.
        auto Take(Context& ctx) -> bool
        {
            std::string b, e;
            {
                std::lock_guard<std::mutex> lock(mu);
                if (!done)
                    return false;
                done = false;
                b.swap(body);
                e.swap(error);
            }
            const std::string v = update::JsonString(b, "version");
            if (!e.empty() || update::Hundredths(v) < 0)
            {
                status  = "Couldn't check: " + (e.empty() ? std::string("the answer wasn't readable") : e) + ". Trying again in an hour.";
                nextTry = Now() + update::kRetry;
                if (manual)
                    ctx.Print("FarplaneUI: " + status);
                manual = false;
                return false;
            }
            latest    = v;
            released  = update::JsonString(b, "released");
            lastCheck = Now();
            status.clear();
            Announce(ctx);
            return true;
        }

        // One chat line per new version per session; a manual check always answers.
        void Announce(Context& ctx)
        {
            if (update::IsNewer(latest, kPluginVersion))
            {
                if (told != latest || manual)
                    ctx.Print("FarplaneUI " + latest + " is out (you have " + Installed() + "). Type /fpui update to open the download page.");
                told = latest;
            }
            else if (manual)
                ctx.Print("FarplaneUI " + Installed() + " is the latest version.");
            manual = false;
        }
    };

    UpdateModule::UpdateModule() : impl_(std::make_unique<Impl>()) {}
    UpdateModule::~UpdateModule() = default;

    void UpdateModule::Initialize(Context& ctx)
    {
        (void)ctx;
        impl_->loadedAt = Now();
    }
    void UpdateModule::Release(void)
    {
        impl_->cancel.Cancel();
        impl_->Join();
    }

    void UpdateModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "update";
        Impl& m                 = *impl_;
        m.enabled               = cfg->GetBool(alias, S, "check", m.enabled);
        if (const char* v = cfg->GetString(alias, S, "latest"); v != nullptr && update::Hundredths(std::string(v)) >= 0)
            m.latest = v;
        if (const char* v = cfg->GetString(alias, S, "released"); v != nullptr && std::strlen(v) <= 32)
            m.released = v;
        if (const char* v = cfg->GetString(alias, S, "last"); v != nullptr)
            m.lastCheck = std::atof(v);
        if (const char* v = cfg->GetString(alias, S, "bannered"); v != nullptr && std::strlen(v) <= 32)
            m.bannered = v;
    }
    void UpdateModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "update";
        const Impl& m           = *impl_;
        ui::SetB(cfg, alias, S, "check", m.enabled);
        cfg->SetValue(alias, S, "latest", m.latest.c_str());
        cfg->SetValue(alias, S, "released", m.released.c_str());
        cfg->SetValue(alias, S, "last", std::to_string(static_cast<long long>(m.lastCheck)).c_str());
        cfg->SetValue(alias, S, "bannered", m.bannered.c_str());
    }

    void UpdateModule::Frame(Context& ctx)
    {
        Impl& m = *impl_;
        if (m.Take(ctx))
            ctx.MarkDirty();
        if (!m.enabled || m.busy.load() || ctx.core == nullptr || mod::Zoning(ctx))
            return;
        const double now = Now();
        // The alerts banner: once per newer version, after the same first delay as the chat line. The alerts load late,
        // so this waits until they are there.
        if (now - m.loadedAt >= update::kFirstDelay && m.bannered != m.latest && update::IsNewer(m.latest, kPluginVersion) &&
            ember::usab::host::AlertUpdate(m.latest, Installed()))
        {
            m.bannered = m.latest;
            ctx.MarkDirty();
        }
        if (now - m.loadedAt < update::kFirstDelay || now < m.nextTry)
            return;
        if (update::Due(m.lastCheck, now))
            m.Start();
        else if (m.told.empty() && update::IsNewer(m.latest, kPluginVersion))
            m.Announce(ctx); // known from an earlier session: say it once without asking again
    }

    auto UpdateModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        Impl& m             = *impl_;
        const std::string a = args.empty() ? std::string() : ui::Lower(args[0]);
        if (a == "on" || a == "off")
        {
            m.enabled = a == "on";
            ctx.Print(std::string("FarplaneUI: the daily update check is ") + (m.enabled ? "on." : "off."));
            ctx.MarkDirty();
            return true;
        }
        if (a.empty() && update::IsNewer(m.latest, kPluginVersion))
        {
            ::ShellExecuteA(nullptr, "open", kPage, nullptr, nullptr, SW_SHOWNORMAL);
            ctx.Print("FarplaneUI: opening the download page. Sign in with Discord, then download FarplaneUI " + m.latest + ". Close the game before you run it.");
            return true;
        }
        if (a.empty() || a == "check")
        {
            m.manual  = true;
            m.nextTry = 0;
            m.Start();
            ctx.Print("FarplaneUI: checking for updates...");
            return true;
        }
        ctx.Print("FarplaneUI: /fpui update [check|on|off]");
        return true;
    }

    void UpdateModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        Impl& m = *impl_;
        cfg::Grid g(gui, ctx);
        if (g.Toggle("Check for updates", "Once a day, ask farplane.org whether a newer FarplaneUI is out, and say so in chat.", m.enabled))
            ctx.MarkDirty();
        g.Section("Versions");
        g.Info("Installed", Installed().c_str());
        std::string latest = m.latest.empty() ? std::string("not checked yet") : m.latest + (m.released.empty() ? "" : ", released " + m.released);
        if (update::IsNewer(m.latest, kPluginVersion))
            latest += "  (newer than yours)";
        g.Info("Latest", latest.c_str());
        if (!m.status.empty())
            g.Info("Status", m.status.c_str());
        if (g.Button("Check now", "Ask farplane.org now.", "Check"))
            Command(ctx, {"check"});
        if (g.Button("Download page", "The members' FarplaneUI page on farplane.org (sign in with Discord). Close the game before you run the installer.", "Open"))
            ::ShellExecuteA(nullptr, "open", kPage, nullptr, nullptr, SW_SHOWNORMAL);
    }
} // namespace farplaneui
