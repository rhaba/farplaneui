/**
 * Farplane UI - TrueFPS and TrueFont settings.
 *
 * Both plugins keep their renderers and their ini files. This page reads the character ini so the
 * controls show the current values, then sends the plugin's own chat command. It never writes
 * either ini. A command that has no chat form (group weight, outline, engine, and the rest of the
 * TrueFont look) stays in that plugin's window.
 *
 * TrueFPS: config\truefps\<Name>_<id>\truefps.ini, or config\truefps\truefps.ini before login.
 * TrueFont: config\truefont\<Name>_<id>\settings.ini. When share_all is 1, group on/off and
 * chat_font come from config\truefont\shared\settings.ini. enabled stays on the character file.
 * Show Original is session-only, so this page does not read it back.
 */
#include "common.hpp"

#include <cctype>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kGroups[] = {"chat", "labels", "plates", "names", "damage", "headings", "jobs", "compass"};
        constexpr const char* kGroupTitles[] = {"Chat/Items", "Labels", "Nameplates", "HUD", "Damage", "Headings", "Job Tags", "Compass"};
        constexpr const char* kRateItems[] = {"Max", "30", "60", "Uncapped", "Custom"};
        constexpr const char* kBgItems[] = {"Off", "Max", "Uncapped", "Custom"};
        constexpr const char* kCsItems[] = {"Off", "2x", "3x", "4x", "5x", "6x"};

        auto Now(void) -> double { return static_cast<double>(::GetTickCount64()) / 1000.0; }
        auto Trim(std::string s) -> std::string
        {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0)
                s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0)
                s.pop_back();
            return s;
        }
        auto LowerKey(std::string s) -> std::string
        {
            for (char& c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
        auto Install(host::Core* core) -> std::string
        {
            std::string dir = core != nullptr ? core->GetInstallPath() : "";
            while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
                dir.pop_back();
            return dir.empty() ? std::string() : dir + "\\";
        }
        // section/key -> value. Keys are folded; values are not (font names).
        auto ReadIni(const std::string& path) -> std::map<std::string, std::string>
        {
            std::map<std::string, std::string> out;
            std::ifstream f(path);
            if (!f)
                return out;
            std::string section, line;
            while (std::getline(f, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                line = Trim(line);
                if (line.empty() || line[0] == ';' || line[0] == '#')
                    continue;
                if (line.front() == '[' && line.back() == ']')
                {
                    section = LowerKey(line.substr(1, line.size() - 2));
                    continue;
                }
                const size_t eq = line.find('=');
                if (eq == std::string::npos || section.empty())
                    continue;
                out[section + "/" + LowerKey(Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
            }
            return out;
        }
        auto FindValue(const std::map<std::string, std::string>& ini, const char* key) -> const std::string*
        {
            const auto it = ini.find(key);
            return it == ini.end() ? nullptr : &it->second;
        }
        auto IniInt(const std::map<std::string, std::string>& ini, const char* key, int fallback) -> int
        {
            const std::string* s = FindValue(ini, key);
            return s != nullptr ? std::atoi(s->c_str()) : fallback;
        }
        auto IniBool(const std::map<std::string, std::string>& ini, const char* key, bool fallback) -> bool
        {
            const std::string* s = FindValue(ini, key);
            if (s == nullptr)
                return fallback;
            const std::string v = LowerKey(*s);
            if (v == "1" || v == "true" || v == "on" || v == "yes")
                return true;
            if (v == "0" || v == "false" || v == "off" || v == "no")
                return false;
            return fallback;
        }
        // config\<plugin>\<Name>_<digits>\  — newest write wins when more than one folder matches.
        auto CharacterDir(const std::string& root, const char* plugin, const char* name) -> std::string
        {
            if (root.empty() || name == nullptr || name[0] == '\0')
                return {};
            const std::string pattern = root + "config\\" + plugin + "\\" + name + "_*";
            WIN32_FIND_DATAA fd{};
            const HANDLE h = ::FindFirstFileA(pattern.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE)
                return {};
            std::string best;
            FILETIME bestTime{};
            do
            {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    continue;
                const std::string folder = fd.cFileName;
                const size_t us         = folder.rfind('_');
                if (us == std::string::npos || us == 0 || folder.compare(0, us, name) != 0)
                    continue;
                bool digits = us + 1 < folder.size();
                for (size_t i = us + 1; digits && i < folder.size(); ++i)
                    digits = std::isdigit(static_cast<unsigned char>(folder[i])) != 0;
                if (!digits)
                    continue;
                if (best.empty() || ::CompareFileTime(&fd.ftLastWriteTime, &bestTime) > 0)
                {
                    best     = root + "config\\" + plugin + "\\" + folder + "\\";
                    bestTime = fd.ftLastWriteTime;
                }
            } while (::FindNextFileA(h, &fd));
            ::FindClose(h);
            return best;
        }
        auto RateChoice(int rate) -> int
        {
            if (rate == -1)
                return 0;
            if (rate == 30)
                return 1;
            if (rate == 60)
                return 2;
            if (rate == 0)
                return 3;
            return 4;
        }
        auto BgChoice(int rate) -> int
        {
            if (rate == 0)
                return 0;
            if (rate == -1)
                return 1;
            if (rate == -2)
                return 2;
            return 3;
        }
        auto CsChoice(int speed) -> int { return speed >= 2 && speed <= 6 ? speed - 1 : 0; }
        auto Loaded(Context& ctx, const char* a, const char* b) -> bool
        {
            auto* pm = ctx.core != nullptr ? ctx.core->GetPluginManager() : nullptr;
            return pm != nullptr && (pm->IsLoaded(a) || pm->IsLoaded(b));
        }
    } // namespace

    void FrameFontModule::Send(Context& ctx, const char* command)
    {
        auto* chat = ctx.core != nullptr ? ctx.core->GetChatManager() : nullptr;
        if (chat != nullptr && command != nullptr)
            chat->QueueCommand(-1, command);
    }
    auto FrameFontModule::Ready(Context& ctx, bool fps) -> bool
    {
        if (Loaded(ctx, fps ? "truefps" : "truefont", fps ? "TrueFPS" : "TrueFont"))
            return true;
        double& at = fps ? warnFpsAt_ : warnFontAt_;
        const double now = Now();
        if (now - at >= 2.0)
        {
            at = now;
            ctx.Print(fps ? "TrueFPS is not loaded. Turn it on from Tsunagi's Plugins page."
                          : "TrueFont is not loaded. Turn it on from Tsunagi's Plugins page.");
        }
        return false;
    }
    void FrameFontModule::Arm(Pend kind, int value)
    {
        pend_      = kind;
        pendValue_ = value;
        const double now = Now();
        pendAt_     = now + 0.15;
        holdUntil_  = now + 1.35; // the file write trails the command; don't paint the old value over the drag
    }
    void FrameFontModule::SendLimit(Context& ctx)
    {
        if (pend_ == Pend::Limit)
            pend_ = Pend::None;
        char buf[48]{};
        switch (rateChoice_)
        {
        case 0: Send(ctx, "/truefps limit max"); break;
        case 1: Send(ctx, "/truefps limit 30"); break;
        case 2: Send(ctx, "/truefps limit 60"); break;
        case 3: Send(ctx, "/truefps limit off"); break;
        default:
            ::sprintf_s(buf, "/truefps limit %d", customRate_);
            Send(ctx, buf);
            break;
        }
        holdUntil_ = Now() + 1.2;
    }
    void FrameFontModule::SendBackground(Context& ctx)
    {
        if (pend_ == Pend::Background)
            pend_ = Pend::None;
        char buf[48]{};
        switch (bgChoice_)
        {
        case 0: Send(ctx, "/truefps background off"); break;
        case 1: Send(ctx, "/truefps background max"); break;
        case 2: Send(ctx, "/truefps background uncapped"); break;
        default:
            ::sprintf_s(buf, "/truefps background %d", customBg_);
            Send(ctx, buf);
            break;
        }
        holdUntil_ = Now() + 1.2;
    }
    void FrameFontModule::CommitFont(Context& ctx)
    {
        std::string name = Trim(fontBuf_);
        if (name.empty())
        {
            ::strncpy_s(fontBuf_, chatFont_.c_str(), _TRUNCATE);
            familyDirty_ = false;
            return;
        }
        if (name.find('"') != std::string::npos || name.find('\\') != std::string::npos)
        {
            ctx.Print("TrueFont: the font name can't include a quote.");
            return;
        }
        if (!Ready(ctx, false))
        {
            ::strncpy_s(fontBuf_, chatFont_.c_str(), _TRUNCATE);
            familyDirty_ = false;
            return;
        }
        if (name != chatFont_)
        {
            const std::string cmd = "/tfont font \"" + name + "\"";
            Send(ctx, cmd.c_str());
            chatFont_  = name;
            holdUntil_ = Now() + 1.2;
        }
        ::strncpy_s(fontBuf_, chatFont_.c_str(), _TRUNCATE);
        familyDirty_ = false;
    }
    void FrameFontModule::Refresh(Context& ctx)
    {
        const std::string root = Install(ctx.core);
        auto* party            = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        const char* me         = party != nullptr ? party->GetMemberName(0) : nullptr;
        if (me != nullptr && me[0] == '\0')
            me = nullptr;

        std::string fpsPath = CharacterDir(root, "truefps", me);
        fpsPath             = fpsPath.empty() ? root + "config\\truefps\\truefps.ini" : fpsPath + "truefps.ini";
        if (const auto fps = ReadIni(fpsPath); !fps.empty() || std::ifstream(fpsPath).good())
        {
            if (FindValue(fps, "truefps/rate") != nullptr)
            {
                const int rate = IniInt(fps, "truefps/rate", -1);
                rateChoice_    = RateChoice(rate);
                if (rateChoice_ == 4)
                    customRate_ = std::clamp(rate, 5, 1000);
            }
            if (FindValue(fps, "truefps/background") != nullptr)
            {
                const int bg = IniInt(fps, "truefps/background", 0);
                bgChoice_    = BgChoice(bg);
                if (bgChoice_ == 3)
                    customBg_ = std::clamp(bg, 1, 1000);
            }
            if (FindValue(fps, "smooth/on") != nullptr)
                smooth_ = IniBool(fps, "smooth/on", true);
            if (FindValue(fps, "cutscene/speed") != nullptr)
                csChoice_ = CsChoice(IniInt(fps, "cutscene/speed", 1));
            if (FindValue(fps, "overlay/visible") != nullptr)
                ovVisible_ = IniBool(fps, "overlay/visible", true);
            if (FindValue(fps, "overlay/locked") != nullptr)
                ovLock_ = IniBool(fps, "overlay/locked", false);
            if (FindValue(fps, "overlay/detail") != nullptr)
                ovDetail_ = IniBool(fps, "overlay/detail", false);
            if (FindValue(fps, "overlay/bands") != nullptr)
                ovBands_ = IniBool(fps, "overlay/bands", false);
        }

        const std::string fontDir = CharacterDir(root, "truefont", me);
        if (fontDir.empty())
            return;
        auto character = ReadIni(fontDir + "settings.ini");
        if (character.empty() && !std::ifstream(fontDir + "settings.ini").good())
            return;
        shareAll_ = IniBool(character, "truefont/share_all", false);
        if (shareAll_)
        {
            const auto shared = ReadIni(root + "config\\truefont\\shared\\settings.ini");
            for (const auto& [key, value] : shared)
            {
                if (key == "truefont/enabled" || key == "truefont/share_all")
                    continue;
                const bool group = key.size() > 3 && key.compare(key.size() - 3, 3, "_on") == 0;
                if (group || key == "truefont/chat_font")
                    character[key] = value;
            }
        }
        if (FindValue(character, "truefont/enabled") != nullptr)
            enabled_ = IniBool(character, "truefont/enabled", false);
        for (int i = 0; i < 8; ++i)
        {
            const std::string key = std::string("truefont/") + kGroups[i] + "_on";
            if (FindValue(character, key.c_str()) != nullptr)
                groupOn_[i] = IniBool(character, key.c_str(), false);
        }
        if (const std::string* font = FindValue(character, "truefont/chat_font"); font != nullptr)
        {
            std::string name = *font;
            if (name.size() >= sizeof(fontBuf_))
                name.resize(sizeof(fontBuf_) - 1);
            if (!familyDirty_ && !fontActive_)
            {
                chatFont_ = name;
                ::strncpy_s(fontBuf_, chatFont_.c_str(), _TRUNCATE);
            }
            else if (name == fontBuf_)
            {
                chatFont_     = name;
                familyDirty_ = false;
            }
        }
    }

    void FrameFontModule::Frame(Context& ctx)
    {
        const double now = Now();
        if (pend_ != Pend::None && now >= pendAt_)
        {
            if (Ready(ctx, true))
            {
                char buf[48]{};
                if (pend_ == Pend::Limit)
                    ::sprintf_s(buf, "/truefps limit %d", pendValue_);
                else
                    ::sprintf_s(buf, "/truefps background %d", pendValue_);
                Send(ctx, buf);
                holdUntil_ = now + 1.2;
            }
            pend_ = Pend::None;
        }
        if (ctx.settingsOpen && ctx.settingsModule == this && now >= holdUntil_ && now - readAt_ >= 0.6)
        {
            readAt_ = now;
            Refresh(ctx);
        }
    }

    void FrameFontModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        const double now = Now();
        if (now >= holdUntil_ && now - readAt_ >= 0.6)
        {
            readAt_ = now;
            Refresh(ctx);
        }
        cfg::Grid g(gui, ctx);
        if (ctx.settingsSection == 0)
        {
            const bool on = Loaded(ctx, "truefps", "TrueFPS");
            g.Info("TrueFPS", on ? "Loaded. A change is sent as a /truefps command. This page does not write TrueFPS's ini."
                                 : "Not loaded. Turn it on from Tsunagi's Plugins page.");
            g.Section("Frame rate");
            const int rateWas = rateChoice_;
            if (g.Choice("Limit", "Max follows the monitor. Uncapped removes the cap. Custom is 5 to 1000.", rateChoice_, kRateItems, 5))
            {
                if (!Ready(ctx, true))
                    rateChoice_ = rateWas;
                else
                    SendLimit(ctx);
            }
            if (rateChoice_ == 4)
            {
                const int was = customRate_;
                if (g.Slider("Custom limit", "Frames per second. The command is sent when the slider settles.", customRate_, 5, 1000))
                {
                    if (!Ready(ctx, true))
                        customRate_ = was;
                    else
                        Arm(Pend::Limit, customRate_);
                }
            }
            const bool smoothWas = smooth_;
            if (g.Toggle("Smooth", "Keeps the game at normal speed at the frame rate above.", smooth_))
            {
                if (!Ready(ctx, true))
                    smooth_ = smoothWas;
                else
                {
                    Send(ctx, smooth_ ? "/truefps smooth on" : "/truefps smooth off");
                    holdUntil_ = Now() + 1.2;
                }
            }
            const int bgWas = bgChoice_;
            if (g.Choice("Background", "Used while the FFXI window is in the background. Off keeps the limit above.", bgChoice_, kBgItems, 4))
            {
                if (!Ready(ctx, true))
                    bgChoice_ = bgWas;
                else
                    SendBackground(ctx);
            }
            if (bgChoice_ == 3)
            {
                const int was = customBg_;
                if (g.Slider("Custom background", "Background frames per second. The command is sent when the slider settles.", customBg_, 1, 1000))
                {
                    if (!Ready(ctx, true))
                        customBg_ = was;
                    else
                        Arm(Pend::Background, customBg_);
                }
            }
            const int csWas = csChoice_;
            if (g.Choice("Cutscene", "Off is normal speed. 2x through 6x play the scene faster.", csChoice_, kCsItems, 6))
            {
                if (!Ready(ctx, true))
                    csChoice_ = csWas;
                else
                {
                    char buf[40]{};
                    if (csChoice_ <= 0)
                        Send(ctx, "/truefps cutscene off");
                    else
                    {
                        ::sprintf_s(buf, "/truefps cutscene %d", csChoice_ + 1);
                        Send(ctx, buf);
                    }
                    holdUntil_ = Now() + 1.2;
                }
            }
            g.Section("Counter");
            auto overlay = [&](const char* label, const char* desc, bool& value, const char* verb) {
                const bool was = value;
                if (!g.Toggle(label, desc, value))
                    return;
                if (!Ready(ctx, true))
                {
                    value = was;
                    return;
                }
                char buf[64]{};
                ::sprintf_s(buf, "/truefps overlay %s%s", verb, value ? "on" : "off");
                Send(ctx, buf);
                holdUntil_ = Now() + 1.2;
            };
            overlay("Visible", "The frames-per-second counter.", ovVisible_, "");
            overlay("Lock", "Keeps the counter where it is.", ovLock_, "lock ");
            overlay("Detail", "Shows the longest frame.", ovDetail_, "detail ");
            overlay("Bands", "Colours the counter from the frame rate.", ovBands_, "bands ");
            if (g.Button("Panel", "Position, size and colours stay in TrueFPS's own window.", "Open"))
            {
                if (Ready(ctx, true))
                    Send(ctx, "/truefps");
            }
            return;
        }

        const bool on = Loaded(ctx, "truefont", "TrueFont");
        g.Info("TrueFont", on ? "Loaded. A change is sent as a /tfont command. This page does not write TrueFont's ini."
                              : "Not loaded. Turn it on from Tsunagi's Plugins page.");
        const bool enWas = enabled_;
        if (g.Toggle("Enabled", "Master switch. Turning it on also retries textures that failed to load.", enabled_))
        {
            if (!Ready(ctx, false))
                enabled_ = enWas;
            else
            {
                Send(ctx, enabled_ ? "/tfont on" : "/tfont off");
                holdUntil_ = Now() + 1.2;
            }
        }
        const bool origWas = original_;
        if (g.Toggle("Show original", "Restores the game's fonts until you turn this off. TrueFont does not save it, so the switch can drift if you change it there.", original_))
        {
            if (!Ready(ctx, false))
                original_ = origWas;
            else
            {
                Send(ctx, original_ ? "/tfont original on" : "/tfont original off");
                holdUntil_ = Now() + 1.2;
            }
        }
        g.Free();
        gui->PushItemWidth(std::max(180.0f, gui->GetContentRegionAvail().x));
        const bool enter = gui->InputTextWithHint("##fpui_tfont", "Chat/Items font family", fontBuf_, sizeof(fontBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        fontActive_      = gui->IsItemActive();
        if (std::strcmp(fontBuf_, chatFont_.c_str()) != 0)
            familyDirty_ = true;
        if (enter || gui->IsItemDeactivatedAfterEdit())
            CommitFont(ctx);
        gui->PopItemWidth();
        gui->TextDisabled(shareAll_ ? "Enter applies the Chat/Items font. Every Character is on, so this font is the shared one. The master switch stays on this character."
                                    : "Enter applies the Chat/Items font. The other groups keep their own fonts.");
        g.Section("Groups");
        for (int i = 0; i < 8; ++i)
        {
            std::string line = groupOn_[i] ? "On" : "Off";
            if (i == 0 && !chatFont_.empty())
                line += ", " + chatFont_;
            g.Info(kGroupTitles[i], line.c_str());
        }
        g.Info("Look", "Weight, outline, size, engine, hinting and Japanese text are edited in TrueFont's panel. Those have no command from here.");
        g.Section("Actions");
        if (g.Button("Fonts", "Reads the installed fonts and the fonts folder again.", "Rescan") && Ready(ctx, false))
            Send(ctx, "/tfont fonts rescan");
        if (g.Button("Rebuild", "Rebuilds the fonts from the settings TrueFont already has in memory. It does not reread settings.ini.", "Rebuild") && Ready(ctx, false))
            Send(ctx, "/tfont rebuild");
        if (g.Button("Reset", "Resets every group's look and the quality settings. The master switch stays as it is.", "Reset") && Ready(ctx, false))
        {
            Send(ctx, "/tfont reset");
            holdUntil_ = Now() + 1.2;
        }
        if (g.Button("Panel", "Opens TrueFont's own window.", "Open") && Ready(ctx, false))
            Send(ctx, "/truefont");
    }

    auto FrameFontModule::Command(Context& ctx, const std::vector<std::string>&) -> bool
    {
        ctx.Print("Frame and font settings are on the Frame & Font page in /fpui.");
        return true;
    }
} // namespace farplaneui
