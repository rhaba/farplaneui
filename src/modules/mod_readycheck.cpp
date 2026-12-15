/**
 * Farplane UI - ready check, wire-compatible with XIUI's party-chat ready check.
 *
 * Everything travels as plain party chat, so members running XIUI or FarplaneUI see the same check:
 *   start      "/p Ready Check! Are you ready? Answer Yes, No, or /"  (a member's line starting "Ready Check!")
 *   ready      a member's line equal to "yes" (any case) or starting with "/" or "\"
 *   not ready  a member's line equal to "no" (any case)
 *   summary    optional "/p Players not ready: ..." from the starter when the check ends
 * Party lines arrive as "(Name) text" in chat modes 5 / 13, possibly after a prefix another addon adds
 * (timestamps): the "(Name) " is looked for anywhere in the line.
 *
 * The popout (READYCHECK.md, Prompt I): header with the countdown and a 28 px close, the tally, the members in fixed
 * columns, and thumbs up / down vote buttons. Layout is readylayout.hpp (1080p tokens, floored once; the same Rect is
 * drawn and hit). Art in ember_dock\textures\readycheck\. The thumbs are Phosphor Icons (fill weight,
 * github.com/phosphor-icons/core, MIT License, (c) 2023 Phosphor Icons; LICENSE-phosphor.txt beside the textures).
 * Votes for macros: /fpui ready up|down|close (also /readycheck ... and /fpui readycheck ...).
 */
#include "common.hpp"
#include "ember_world.h"
#include "../readylayout.hpp"

#include <cctype>
#include <chrono>
#include <cmath>
#include <iterator>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kStartText = "Ready Check! Are you ready? Answer Yes, No, or /";
        constexpr double kDuration       = 30.0;
        constexpr double kLinger         = 8.0; // results stay up after the check ends

        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        auto Same(const std::string& a, const std::string& b) -> bool { return ui::Lower(a) == ui::Lower(b); }
        // First "(Name) " in the line (letters only, as player names are): sender and the text after it.
        auto SplitSender(const std::string& t, std::string& sender, std::string& text) -> bool
        {
            for (size_t open = t.find('('); open != std::string::npos; open = t.find('(', open + 1))
            {
                size_t j = open + 1;
                while (j < t.size() && std::isalpha(static_cast<unsigned char>(t[j])))
                    ++j;
                if (j > open + 1 && t.compare(j, 2, ") ") == 0)
                {
                    sender = t.substr(open + 1, j - open - 1);
                    text   = t.substr(j + 2);
                    return true;
                }
            }
            return false;
        }
        auto Trim(std::string s) -> std::string
        {
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
                s.pop_back();
            size_t i = 0;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
                ++i;
            return s.substr(i);
        }
        constexpr const char* kJobs[] = {"---", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM", "NIN", "DRG",
            "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};
        namespace W = world;

        // A pack texture (textures\readycheck\<stem>_<state>_<px>.png) at its own size, centred in r.
        void Baked(Context& ctx, host::Gui* gui, const char* stem, const char* state, int px, const Rect& r)
        {
            char file[96];
            std::snprintf(file, sizeof file, "textures\\readycheck\\%s_%s_%d", stem, state, px);
            if (IDirect3DTexture8* tex = ember::Tex(ctx, file); tex != nullptr)
            {
                const float s = static_cast<float>(px);
                ui::ImageAt(gui, tex, ImVec2(std::floor(r.x + (r.w - s) * 0.5f), std::floor(r.y + (r.h - s) * 0.5f)), ImVec2(s, s), ImVec2(0, 0), ImVec2(1, 1),
                    Rgba{1, 1, 1, 1});
            }
        }
        // A state glyph (textures\readycheck\<stem>_<px>.png), left edge x, centred on cy.
        void Glyph(Context& ctx, host::Gui* gui, const char* stem, int px, float x, float cy)
        {
            char file[96];
            std::snprintf(file, sizeof file, "textures\\readycheck\\%s_%d", stem, px);
            if (IDirect3DTexture8* tex = ember::Tex(ctx, file); tex != nullptr)
            {
                const float s = static_cast<float>(px);
                ui::ImageAt(gui, tex, ImVec2(std::floor(x), std::floor(cy - s * 0.5f)), ImVec2(s, s), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
            }
        }
    } // namespace

    void ReadyCheckModule::Begin(Context& ctx, const std::string& initiator)
    {
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        members_.clear();
        for (uint32_t s = 0; s < 18; ++s)
            if (party->GetMemberIsActive(s) != 0 && party->GetMemberName(s) != nullptr && party->GetMemberName(s)[0] != '\0')
                members_.push_back({party->GetMemberName(s), party->GetMemberMainJob(s), Same(party->GetMemberName(s), initiator) ? 1 : 0});
        initiator_ = initiator;
        preview_   = false;
        startedAt_ = Now();
        active_    = true;
        open_      = true;
        popFront_  = true;
        mine_      = party->GetMemberName(0) != nullptr && Same(party->GetMemberName(0), initiator);
        summarySent_ = false;
    }

    void ReadyCheckModule::Send(Context& ctx, const std::string& text)
    {
        if (auto* chat = ctx.core->GetChatManager(); chat != nullptr)
            chat->QueueCommand(-1, ("/p " + text).c_str());
    }

    void ReadyCheckModule::Answer(Context& ctx, bool ready)
    {
        if (preview_)
        {
            // Preview: answer locally, never to party chat.
            if (auto* party = ctx.core->GetMemoryManager()->GetParty(); party != nullptr && party->GetMemberName(0) != nullptr)
                for (auto& m : members_)
                    if (Same(m.name, party->GetMemberName(0)))
                        m.state = ready ? 1 : 2;
            return;
        }
        Send(ctx, ready ? "Yes" : "No");
    }

    auto ReadyCheckModule::IncomingText(Context& ctx, int32_t mode, const char* message, bool) -> bool
    {
        if (!enabled_ || message == nullptr || chat::Categorize(mode) != chat::Cat::Party)
            return false;
        for (const auto& line : chat::Decode(ctx.core->GetChatManager(), message))
        {
            // "(Name) text", maybe after a timestamp
            std::string sender, rest;
            if (!SplitSender(chat::PlainText(line), sender, rest))
                continue;
            const std::string text = Trim(rest);
            // Only a line that starts with it (the protocol above); "did you see the Ready Check!" is chat.
            if (text.rfind("Ready Check!", 0) == 0)
            {
                Begin(ctx, sender);
                if (!mine_)
                    ctx.Print("Ready check from " + sender + ": answer in the box, with /readycheck yes|no, or type Yes or No in party chat.");
                continue;
            }
            if (!active_)
                continue;
            // "Yes" / "No" (any case, "y" / "n", trailing punctuation ok); a line starting with / or \ is ready (XIUI).
            std::string word = ui::Lower(text);
            while (!word.empty() && (word.back() == '.' || word.back() == '!' || word.back() == ' '))
                word.pop_back();
            int state = 0;
            if (word == "yes" || word == "y" || (!text.empty() && (text[0] == '/' || text[0] == '\\')))
                state = 1;
            else if (word == "no" || word == "n")
                state = 2;
            if (state != 0)
                for (auto& m : members_)
                    if (Same(m.name, sender))
                        m.state = state;
        }
        return false;
    }

    void ReadyCheckModule::Frame(Context& ctx)
    {
        if (!active_)
            return;
        bool all = !members_.empty();
        for (const auto& m : members_)
            all &= m.state != 0;
        if (all || Now() - startedAt_ > kDuration)
        {
            active_   = false;
            endedAt_  = Now();
            if (mine_ && summary_ && !summarySent_)
            {
                std::string names;
                for (const auto& m : members_)
                    if (m.state != 1)
                        names += (names.empty() ? "" : ", ") + m.name;
                if (!names.empty())
                    Send(ctx, "Players not ready: " + names);
                summarySent_ = true;
            }
        }
    }

    void ReadyCheckModule::Render(Context& ctx, host::Gui* gui)
    {
        if (!open_)
            return;
        const double now = Now();
        if (!active_ && now - endedAt_ > kLinger)
        {
            open_ = false;
            return;
        }
        const W::Geo g    = W::GeoFor(ctx);
        const ember::Theme& th = ember::T();
        const int count   = static_cast<int>(members_.size());
        const int rows    = ready::VisibleRows(count);
        const auto size   = ready::MakeLayout<Rect>(g.k, 0, 0, rows).win; // only its size: placement comes first
        if (user_.x < 0)
            user_ = Rect{std::floor(ctx.layout.screenW * 0.16f), std::floor(ctx.layout.screenH * 0.18f), size.w, size.h}, placed_ = false;
        gui->SetNextWindowPos(ImVec2(user_.x, user_.y), placed_ ? ImGuiCond_FirstUseEver : ImGuiCond_Always);
        placed_ = true;
        gui->SetNextWindowSize(ImVec2(size.w, size.h), ImGuiCond_Always);
        if (popFront_)
        {
            gui->SetNextWindowFocus(); // pop in front of the other windows when a check starts
            popFront_ = false;
        }
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        const bool shown = gui->Begin("##fpui_readycheck", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        gui->PopStyleVar(2);
        if (shown)
        {
            if (ui::ReadBack(gui, user_, true, false))
                ctx.MarkDirty();
            const ImVec2 wp = gui->GetWindowPos();
            const auto L    = ready::MakeLayout<Rect>(g.k, wp.x, wp.y, rows);
            W::WorldFrame(ctx, gui, L.win, g.F(ready::kTok.radius), false);

            int ready = 0, notReady = 0, waiting = 0, mine = -1;
            const char* me = nullptr;
            if (auto* party = ctx.core->GetMemoryManager()->GetParty(); party != nullptr)
                me = party->GetMemberName(0);
            for (int i = 0; i < count; ++i)
            {
                const Member& m = members_[static_cast<size_t>(i)];
                (m.state == 1 ? ready : m.state == 2 ? notReady : waiting)++;
                if (me != nullptr && Same(m.name, me))
                    mine = i;
            }
            const int myState = mine >= 0 ? members_[static_cast<size_t>(mine)].state : 0;

            // ---- header: READY CHECK, countdown chip, close ----
            cfg::PushFont(gui, cfg::Font::Title, g.F(ready::kTok.fTitle));
            cfg::TrackedText(gui, ImVec2(L.head.x + g.F(ready::kTok.pad), L.head.y + std::floor((L.head.h - gui->GetTextLineHeight()) * 0.5f)), th.amber,
                "READY CHECK", std::floor(g.k * ready::kTok.titleTrack * 10.0f) / 10.0f);
            cfg::PopFont(gui);
            char chip[24]{};
            if (active_)
                ::sprintf_s(chip, "%ds", static_cast<int>(std::ceil(std::max(0.0, kDuration - (now - startedAt_)))));
            else
                ::sprintf_s(chip, "%s", waiting == 0 && notReady == 0 ? "All ready" : "Done");
            const cfg::Font chipFont = active_ ? cfg::Font::Num : cfg::Font::Medium;
            const float chipH = g.F(ready::kTok.chipH), chipW = W::TextW(gui, chipFont, g.F(ready::kTok.fChip), chip) + g.F(20);
            const Rect chipR{std::floor(L.close.x - g.F(ready::kTok.chipGap) - chipW), L.head.y + std::floor((L.head.h - chipH) * 0.5f), chipW, chipH};
            ember::RoundRect(gui, ImVec2(chipR.x, chipR.y), ImVec2(chipR.w, chipR.h), th.track, th.edgeDim, std::floor(chipH * 0.5f), g.Stroke());
            W::TextInBand(gui, chipFont, g.F(ready::kTok.fChip), chipR, th.amber, chip, 0);

            bool closeHov = false;
            if (W::HitRect(gui, "##rc_close", L.close, &closeHov))
                open_ = false; // dismiss only: no vote, and the check keeps counting
            static const int kClose[] = {22, 28, 44, 56};
            Baked(ctx, gui, "close", closeHov ? (gui->IsItemActive() ? "pressed" : "hover") : "normal", ready::PickSize(L.close.w, kClose), L.close);
            W::Hairline(ctx, gui, L.win.x + g.F(16), L.head.y + L.head.h, L.win.w - g.F(32), ember::Hex(0xe6b4793c));

            // ---- prompt: "<initiator> asks: are you ready?" ----
            W::TextInBand(gui, cfg::Font::SemiBold, g.F(ready::kTok.fBody), L.prompt, th.ivory, initiator_.c_str(), -1);
            const float iw = W::TextW(gui, cfg::Font::SemiBold, g.F(ready::kTok.fBody), initiator_.c_str());
            const Rect rest{L.prompt.x + iw, L.prompt.y, std::max(0.0f, L.prompt.w - iw), L.prompt.h};
            W::TextInBand(gui, cfg::Font::Medium, g.F(ready::kTok.fBody), rest, th.muted, " asks: are you ready?", -1);

            // ---- tally: labels stay put, only the numbers change ----
            char num[3][16]{};
            ::sprintf_s(num[0], "%d/%d", ready, count);
            ::sprintf_s(num[1], "%d", notReady);
            ::sprintf_s(num[2], "%d", waiting);
            static const char* const kTally[3] = {"Ready", "Not ready", "Waiting"};
            const Rgba tallyCol[3]             = {th.ok, th.bad, th.muted};
            for (int i = 0; i < 3; ++i)
            {
                const Rect& band = L.tally[i];
                W::TextInBand(gui, cfg::Font::Body, g.F(ready::kTok.fTally), band, th.muted, kTally[i], -1);
                const float lw = W::TextW(gui, cfg::Font::Body, g.F(ready::kTok.fTally), kTally[i]) + g.F(6);
                W::TextInBand(gui, cfg::Font::Num, g.F(ready::kTok.fNum), Rect{band.x + lw, band.y, std::max(0.0f, band.w - lw), band.h}, tallyCol[i], num[i], -1);
            }
            W::Hairline(ctx, gui, L.win.x + g.F(16), L.list.y - g.F(4), L.win.w - g.F(32), th.rowSep);

            // ---- members: fixed columns (name 112, job 36, state glyph + word) ----
            static const int kGlyph[] = {16, 20, 24, 28, 32, 44, 64};
            const int glyph = ready::PickSize(g.F(ready::kTok.icon), kGlyph);
            auto row = [&](int i, float y) {
                const Member& m = members_[static_cast<size_t>(i)];
                if (i == mine)
                    ember::RoundRect(gui, ImVec2(L.win.x + g.F(8), y), ImVec2(L.win.w - g.F(16), L.rowH), Rgba{th.amber.r, th.amber.g, th.amber.b, 0.08f},
                        Rgba{th.amber.r, th.amber.g, th.amber.b, 0.22f}, g.F(6), g.Stroke());
                const char* job = m.job < std::size(kJobs) ? kJobs[m.job] : "";
                W::TextInBand(gui, cfg::Font::SemiBold, g.F(ready::kTok.fBody), Rect{L.nameX, y, L.nameW, L.rowH}, th.ivory, m.name.c_str(), -1);
                W::TextInBand(gui, cfg::Font::Medium, g.F(ready::kTok.fJob), Rect{L.jobX, y, L.jobW, L.rowH}, th.amber, job, -1);
                const char* word  = m.state == 1 ? "Ready" : m.state == 2 ? "Not ready" : "Waiting";
                const char* stem  = m.state == 1 ? "thumb_up" : m.state == 2 ? "thumb_down" : "waiting";
                const Rgba col    = m.state == 1 ? th.ok : m.state == 2 ? th.bad : th.dim;
                const float gx    = L.stateX;
                Glyph(ctx, gui, stem, glyph, gx, y + std::floor(L.rowH * 0.5f));
                const float tx = gx + static_cast<float>(glyph) + g.F(ready::kTok.iconGap);
                W::TextInBand(gui, cfg::Font::Medium, g.F(ready::kTok.fState), Rect{tx, y, std::max(0.0f, L.win.x + L.win.w - g.F(12) - tx), L.rowH}, col, word, -1);
            };
            if (count > rows)
            {
                // An alliance past 12: the list scrolls inside its band.
                gui->SetCursorScreenPos(ImVec2(L.list.x, L.list.y));
                if (gui->BeginChild("##rc_list", ImVec2(L.list.w, L.list.h), false, ImGuiWindowFlags_NoBackground))
                {
                    const ImVec2 o = gui->GetCursorScreenPos();
                    for (int i = 0; i < count; ++i)
                        row(i, std::floor(o.y + L.rowH * static_cast<float>(i)));
                    gui->Dummy(ImVec2(L.list.w, L.rowH * static_cast<float>(count)));
                }
                gui->EndChild();
            }
            else
                for (int i = 0; i < count; ++i)
                    row(i, L.list.y + L.rowH * static_cast<float>(i));
            W::Hairline(ctx, gui, L.win.x + g.F(16), L.list.y + L.list.h + g.F(5), L.win.w - g.F(32), th.rowSep);

            // ---- vote: thumbs up / down; the chosen one stays lit and can still be changed ----
            const bool canVote = active_ && mine >= 0;
            static const int kBtn[] = {44, 59};
            const int bpx = ready::PickSize(L.voteUp.w, kBtn);
            for (int v = 0; v < 2; ++v)
            {
                const bool up       = v == 0;
                const Rect& r       = up ? L.voteUp : L.voteDown;
                const bool selected = myState == (up ? 1 : 2);
                bool hov            = false;
                const bool clicked  = W::HitRect(gui, up ? "##rc_up" : "##rc_down", r, &hov);
                const bool pressed  = hov && gui->IsItemActive();
                const char* state   = !canVote ? "disabled" : selected ? (hov ? "selected_hover" : "selected") : pressed ? "pressed" : hov ? "hover" : "normal";
                Baked(ctx, gui, up ? "btn_up" : "btn_down", state, bpx, r);
                if (hov)
                    gui->SetTooltip("%s", up ? "Ready  (/fpui ready up)" : "Not ready  (/fpui ready down)");
                if (clicked && canVote && !selected)
                    Answer(ctx, up);
                W::TextInBand(gui, cfg::Font::SemiBold, g.F(ready::kTok.fLabel), up ? L.labelUp : L.labelDown, selected ? (up ? th.ok : th.bad) : th.muted,
                    up ? "Ready" : "Not ready", 0);
            }
            gui->Dummy(ImVec2(0, 0)); // an item must follow SetCursorScreenPos before End
        }
        gui->End();
    }

    void ReadyCheckModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "readycheck";
        enabled_ = cfg->GetBool(alias, S, "enabled", enabled_);
        summary_ = cfg->GetBool(alias, S, "summary", summary_);
        ui::LoadRect(cfg, alias, S, "win", user_);
    }
    void ReadyCheckModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "readycheck";
        ui::SetB(cfg, alias, S, "enabled", enabled_);
        ui::SetB(cfg, alias, S, "summary", summary_);
        ui::SaveRect(cfg, alias, S, "win", user_);
    }
    auto ReadyCheckModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const ready::Verb verb = ready::ParseVerb(args.empty() ? std::string() : ui::Lower(args[0]));
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        if (verb == ready::Verb::Start)
        {
            if (!enabled_)
                ctx.Print("Ready check is disabled. Enable it under Ready Check in /fpui.");
            else if (active_ && open_)
                ctx.Print("A ready check is already active. Use /fpui ready close to dismiss it.");
            else
            {
                int members = 0;
                for (uint32_t s = 0; s < 18; ++s)
                    members += party->GetMemberIsActive(s) != 0 ? 1 : 0;
                if (members < 2)
                    ctx.Print("Join a party or alliance before starting a ready check.");
                else
                    Send(ctx, kStartText); // our own echo starts the check here, like everyone else's
            }
        }
        else if (verb == ready::Verb::Up || verb == ready::Verb::Down)
        {
            // Only while a check is running: a stray Yes / No in party chat would be counted by anyone with a
            // newer check open.
            if (active_)
                Answer(ctx, verb == ready::Verb::Up);
            else
                ctx.Print("No ready check is running.");
        }
        else if (verb == ready::Verb::Close)
            open_ = false; // dismiss only: no vote, and the check keeps counting
        else if (verb == ready::Verb::Test)
        {
            // Local preview only: nothing is sent.
            const char* me = party->GetMemberName(0) != nullptr ? party->GetMemberName(0) : "You";
            members_ = {{me, 5, 0}, {"Warrior", 1, 1}, {"Whitemage", 3, 1}, {"Bard", 10, 2}, {"Samurai", 12, 0}, {"Corsair", 17, 0}};
            initiator_ = "Warrior";
            startedAt_ = Now();
            active_ = open_ = true;
            mine_    = false;
            preview_ = true;
        }
        else if (verb == ready::Verb::Reset)
        {
            user_.x = -1;
            ctx.MarkDirty();
        }
        else
            ctx.Print("/fpui ready up|down|close  \xC2\xB7  /readycheck [start|up|down|close|test|reset]  (also /fpui readycheck ...)");
        return true;
    }
    void ReadyCheckModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Receive and start party-chat ready checks (works with XIUI users).", enabled_);
        ch |= g.Toggle("Send summary", "When your own check ends, send the players who weren't ready to party chat.", summary_);
        if (g.Button("Start", "Start a ready check for your party / alliance.", "Start"))
            Command(ctx, {"start"});
        if (g.Button("Preview", "Show a local sample (nothing is sent).", "Test"))
            Command(ctx, {"test"});
        g.Info("Answering", "The thumbs up / down buttons, /fpui ready up|down (for macros), or type Yes, No or / in party chat. "
                            "/fpui ready close hides the box without answering.");
        g.Info("Credits", "Thumbs icons: Phosphor Icons (phosphoricons.com), MIT License.");
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
