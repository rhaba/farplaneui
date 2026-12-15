/**
 * Farplane UI - tick counter (centre of the strip, between the target bar and points).
 *
 * Resting: our own implementation of the game's healing mechanics. While resting (entity status 33)
 * the first HP/MP tick lands 20 seconds after you sit down, then every 10 seconds. The timer re-syncs
 * to every tick it actually sees (HP or MP rising while resting), and the gains shown are the ones
 * measured on the last tick - gear, food and traits are all included without having to model them.
 *
 * Engaged: auto-attack rounds are our own melee action packets (0x028, category 1). Swing time and
 * TP per round are rolling averages of the last rounds, so haste and gear changes are picked up.
 */
#include "common.hpp"
#include "../ember.hpp"

#include <chrono>
#include <numeric>

namespace farplaneui
{
    namespace
    {
        constexpr uint32_t kStatusEngaged = 1;
        constexpr uint32_t kStatusResting = 33;
        constexpr double kFirstTick       = 20.0;
        constexpr double kTickInterval    = 10.0;
        constexpr size_t kAverageOver     = 8;

        auto Now(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        // Seconds -> "45s" / "2m 05s"
        auto Clock(double s) -> std::string
        {
            const int t = static_cast<int>(std::ceil(std::max(0.0, s)));
            char b[24]{};
            if (t >= 60)
                ::sprintf_s(b, "%dm %02ds", t / 60, t % 60);
            else
                ::sprintf_s(b, "%ds", t);
            return b;
        }
        template <typename T>
        auto Average(const std::deque<T>& v) -> double
        {
            return v.empty() ? 0.0 : static_cast<double>(std::accumulate(v.begin(), v.end(), T{})) / static_cast<double>(v.size());
        }
        template <typename T>
        void PushCapped(std::deque<T>& v, T x)
        {
            v.push_back(x);
            if (v.size() > kAverageOver)
                v.pop_front();
        }
        const Rgba kDim{art::amber.r, art::amber.g, art::amber.b, 0.75f};
        const Rgba kFull{0.55f, 0.82f, 0.62f, 1.0f};

        // "MP full in Ns" under a rest. Empty when HP and MP are already full, so the pill does not grow.
        auto RestingNote(Context& ctx, double left, uint32_t hp, uint32_t mp, uint32_t hpGain, uint32_t mpGain) -> std::string
        {
            auto* mm = ctx.core->GetMemoryManager();
            auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
            const uint32_t hpMax = player != nullptr ? player->GetHPMax() : 0;
            const uint32_t mpMax = player != nullptr ? player->GetMPMax() : 0;
            if (hp >= hpMax && (mpMax == 0 || mp >= mpMax))
                return {};
            const bool useMp = mpMax > 0;
            const uint32_t cur = useMp ? mp : hp;
            const uint32_t max = useMp ? mpMax : hpMax;
            const uint32_t gain = useMp ? mpGain : hpGain;
            char b[48]{};
            if (cur >= max)
                ::sprintf_s(b, "%s full", useMp ? "MP" : "HP");
            else if (gain == 0)
                ::sprintf_s(b, "%s full in ...", useMp ? "MP" : "HP");
            else
            {
                const double ticksLeft = std::ceil(static_cast<double>(max - cur) / static_cast<double>(gain));
                const int secs = static_cast<int>(std::ceil((ticksLeft - 1.0) * kTickInterval + std::max(0.0, left)));
                ::sprintf_s(b, "%s full in %ds", useMp ? "MP" : "HP", secs);
            }
            return b;
        }

        auto Ellipsize(host::Gui* gui, std::string t, float maxW) -> std::string
        {
            if (t.empty() || gui->CalcTextSize(t.c_str()).x <= maxW)
                return t;
            while (t.size() > 1 && gui->CalcTextSize((t + "...").c_str()).x > maxW)
            {
                t.pop_back();
                while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0u) == 0x80u)
                    t.pop_back();
            }
            t += "...";
            return t;
        }

        // One line in the band above the track. Left label, optional middle, right figures on the same top.
        void DrawOnBand(host::Gui* gui, const Context& ctx, const PillInner& in, float textTop,
            const std::string& left, const Rgba& leftC, const std::string& mid, const Rgba& midC,
            const std::string& right, const Rgba& rightC)
        {
            const float namePx = std::max(1.0f, ctx.layout.nameFontPx);
            const float bodyPx = std::max(1.0f, ctx.layout.bodyFontPx);
            const float numPx = std::max(1.0f, ctx.layout.numFontPx);
            const float gap = 8.0f;
            float rightW = 0.0f;
            if (!right.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, numPx);
                rightW = gui->CalcTextSize(right.c_str()).x;
            }
            float midW = 0.0f;
            if (!mid.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, bodyPx);
                midW = gui->CalcTextSize(mid.c_str()).x;
            }
            const float room = std::max(8.0f, in.text.w - rightW - (right.empty() ? 0.0f : gap) - midW - (mid.empty() ? 0.0f : gap));
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, namePx);
                const std::string shown = Ellipsize(gui, left, room);
                ember::Text(gui, ImVec2(in.text.x, textTop), leftC, shown.c_str());
                if (!mid.empty())
                {
                    // Width was measured in the body font; place it after the name.
                    const float nx = in.text.x + gui->CalcTextSize(shown.c_str()).x + gap;
                    ember::style::ScopedFont midFont(gui, ember::style::EmberFont::Body, bodyPx);
                    ember::Text(gui, ImVec2(nx, textTop), midC, mid.c_str());
                }
            }
            if (!right.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Number, numPx);
                ember::Text(gui, ImVec2(in.text.x + in.text.w - rightW, textTop), rightC, right.c_str());
            }
        }
    } // namespace

    void TicksModule::Load(host::Config* cfg, const char* alias)
    {
        mod::LoadDock(cfg, alias, "ticks", show_, docked_, locked_, user_);
    }
    void TicksModule::Save(host::Config* cfg, const char* alias) const
    {
        mod::SaveDock(cfg, alias, "ticks", show_, docked_, locked_, user_);
    }
    auto TicksModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        if (mod::DockCommand(ctx, "ticks", args, show_, docked_, locked_))
            return true;
        ctx.Print("/fpui ticks [show|hide|dock|undock|lock|unlock]");
        return true;
    }
    void TicksModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        mod::DockSettings(g, ctx, show_, docked_, locked_);
        g.Info("Resting", "First tick at 20s, then every 10s; re-synced to each tick seen. Gains are measured.");
        char b[96]{};
        ::sprintf_s(b, "Swing time and TP per round averaged over your last %u rounds.", static_cast<unsigned>(kAverageOver));
        g.Info("Auto-attack", b);
    }

    // Our melee rounds. Action packet: actor id at bit 40 (32 bits), category at bit 82 (4 bits).
    void TicksModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (id != 0x028 || data == nullptr || size < 0x0B)
            return;
        auto* mm    = ctx.core->GetMemoryManager();
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        if (party == nullptr)
            return;
        const uint32_t actor    = static_cast<uint32_t>(data[5] | (data[6] << 8) | (data[7] << 16)) | (static_cast<uint32_t>(data[8]) << 24);
        const uint32_t category = (data[0x0A] >> 2) & 0x0Fu;
        if (category != 1 || actor != party->GetMemberServerId(0))
            return;
        const double now  = Now();
        const uint32_t tp = party->GetMemberTP(0);
        if (lastRound_ != 0)
        {
            const double gap = now - lastRound_;
            if (gap > 0.5 && gap < 12.0) // ignore breaks (disengage, stuns, out of range)
                PushCapped(swingGaps_, gap);
            if (tp > roundTp_ && tp - roundTp_ < 400) // a weapon skill spends TP; skip those rounds
                PushCapped(tpGains_, tp - roundTp_);
        }
        lastRound_ = now;
        roundTp_   = tp;
        ++rounds_;
    }

    void TicksModule::Frame(Context& ctx)
    {
        auto* mm     = ctx.core->GetMemoryManager();
        auto* party  = mm != nullptr ? mm->GetParty() : nullptr;
        auto* ent    = mm != nullptr ? mm->GetEntity() : nullptr;
        if (party == nullptr || ent == nullptr)
            return;
        const uint32_t idx    = party->GetMemberTargetIndex(0);
        const uint32_t status = idx != 0 ? ent->GetStatus(idx) : 0;
        const uint32_t hp = party->GetMemberHP(0), mp = party->GetMemberMP(0);
        const bool resting = status == kStatusResting;
        const bool engaged = status == kStatusEngaged;
        const double now   = Now();
        if (engaged && !engaged_)
            rounds_ = 0; // count rounds per engagement; swing/TP averages carry over
        engaged_ = engaged;
        if (resting && !resting_)
        {
            // Sat down: first tick after 20s. Gains from a previous rest are kept until the next tick.
            startedAt_ = now;
            nextTick_  = now + kFirstTick;
            ticks_     = 0;
        }
        else if (resting)
        {
            // A tick we can see: HP or MP rose. Re-sync the schedule to it.
            if (hp > lastHp_ || mp > lastMp_)
            {
                lastHpGain_ = hp > lastHp_ ? hp - lastHp_ : 0;
                lastMpGain_ = mp > lastMp_ ? mp - lastMp_ : 0;
                ++ticks_;
                nextTick_ = now + kTickInterval;
            }
            // At full HP and MP ticks still happen but change nothing: keep the 10s rhythm.
            while (now >= nextTick_)
                nextTick_ += kTickInterval;
        }
        resting_ = resting;
        lastHp_  = hp;
        lastMp_  = mp;
    }

    void TicksModule::Render(Context& ctx, host::Gui* gui)
    {
        ctx.ticksPanel = show_;
        ctx.ticksTop   = 0.0f;
        if (!show_)
            return;
        // The second rest line ("MP full in 42s") grows the glass upward. "Full" has no second line,
        // so that word stays inside the pill instead of sitting on the rim.
        const bool casting = ctx.castStrip.want;
        const double left = nextTick_ - Now();
        const std::string below = resting_ && !casting ? RestingNote(ctx, left, lastHp_, lastMp_, lastHpGain_, lastMpGain_) : std::string();
        Rect dock = ctx.layout.ticks;
        if (!below.empty())
        {
            const float extra = std::ceil(std::max(1.0f, ctx.layout.bodyFontPx) * ember::style::TextScaleNow()) + 6.0f;
            dock.y -= extra;
            dock.h += extra;
        }
        auto p = mod::BeginPanel(ctx, gui, "##fpui_ticks", nullptr, docked_, dock, user_, locked_, 0.82f, false, 0, true, true);
        if (p.open)
        {
            ctx.ticksTop = gui->GetWindowPos().y; // GearSwap's mode box sits above this (mod_gearswap.cpp)
            const ImVec2 wp = gui->GetWindowPos(), ws = gui->GetWindowSize();
            const PillInner in = DockPill(ctx.layout, ctx.layout.ticksIn, docked_, Rect{wp.x, wp.y, ws.x, ws.y}, false);
            float textH = std::max(1.0f, ctx.layout.nameFontPx);
            float textTop = in.band.y;
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::BodyBold, textH);
                textH = gui->GetTextLineHeight();
                textTop = TextTopInBand(in.band, textH);
            }
            float frac = 0.0f;
            Rgba barColor = art::orb_cyan;
            if (casting)
            {
                const auto& c = ctx.castStrip;
                DrawOnBand(gui, ctx, in, textTop, c.label, c.color, {}, kDim, c.right, art::gold_hi);
                frac = c.frac;
                barColor = c.color;
            }
            else if (engaged_)
            {
                RenderAttack(ctx, gui, in, textTop, frac);
                barColor = art::ember;
            }
            else if (resting_)
            {
                RenderResting(ctx, gui, in, textTop, frac);
                barColor = art::orb_cyan;
            }
            else
                DrawOnBand(gui, ctx, in, textTop, "Resting  -", kDim, {}, kDim, {}, kDim);
            if (in.track.w >= 1.0f && in.track.h >= 1.0f)
                mod::DrawBar(ctx, gui, ImVec2(in.track.x, in.track.y), ImVec2(in.track.w, in.track.h), frac, barColor, 1.0f, true);
            if (!below.empty())
            {
                ember::style::ScopedFont font(gui, ember::style::EmberFont::Body, std::max(1.0f, ctx.layout.bodyFontPx));
                const float th = gui->GetTextLineHeight();
                float by = in.pill.y - th - 2.0f;
                const float winTop = gui->GetWindowPos().y;
                if (by < winTop)
                    by = winTop + 2.0f;
                ember::Text(gui, ImVec2(in.text.x, by), kDim, below.c_str());
            }
        }
        mod::EndPanel(p, &user_, docked_, ctx, "ticks");
    }

    // [next tick] on the shared line. The "full in" line is drawn above the pill by Render.
    void TicksModule::RenderResting(Context& ctx, host::Gui* gui, const PillInner& in, float textTop, float& frac)
    {
        auto* mm = ctx.core->GetMemoryManager();
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        const double left = nextTick_ - Now();
        const double cycle = ticks_ == 0 ? kFirstTick : kTickInterval;
        frac = static_cast<float>(1.0 - std::clamp(left / cycle, 0.0, 1.0));
        const uint32_t hpMax = player != nullptr ? player->GetHPMax() : 0;
        const uint32_t mpMax = player != nullptr ? player->GetMPMax() : 0;
        const bool full = lastHp_ >= hpMax && (mpMax == 0 || lastMp_ >= mpMax);
        char gains[48]{};
        if (lastHpGain_ > 0 || lastMpGain_ > 0)
            ::sprintf_s(gains, "+%u HP  +%u MP", lastHpGain_, lastMpGain_);
        if (full)
            DrawOnBand(gui, ctx, in, textTop, "Full", kFull, {}, kDim, gains, art::gold_hi);
        else
            DrawOnBand(gui, ctx, in, textTop, Clock(left), art::orb_cyan, {}, kDim, gains, art::gold_hi);
    }

    // [next swing]  Round N                 1k in Ns
    void TicksModule::RenderAttack(Context& ctx, host::Gui* gui, const PillInner& in, float textTop, float& frac)
    {
        auto* mm = ctx.core->GetMemoryManager();
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        const uint32_t tp = party != nullptr ? party->GetMemberTP(0) : 0;
        const double swing = Average(swingGaps_);
        const double now = Now();
        double left = 0.0;
        std::string lead = "Swing ...";
        Rgba leadC = kDim;
        if (swing > 0 && lastRound_ != 0 && now - lastRound_ < 12.0)
        {
            left = std::max(0.0, lastRound_ + swing - now);
            frac = static_cast<float>(1.0 - std::clamp(left / swing, 0.0, 1.0));
            char b[24]{};
            ::sprintf_s(b, "%.1fs", left);
            lead = b;
            leadC = art::orb_cyan;
        }
        char round[32]{};
        ::sprintf_s(round, "Round %u", rounds_);
        char right[48]{};
        const double perRound = Average(tpGains_);
        if (tp >= 1000)
            ::sprintf_s(right, "WS ready");
        else if (perRound > 0 && swing > 0)
        {
            const double roundsLeft = std::ceil((1000.0 - tp) / perRound);
            ::sprintf_s(right, "1k in %ds", static_cast<int>(std::ceil((roundsLeft - 1.0) * swing + left)));
        }
        DrawOnBand(gui, ctx, in, textTop, lead, leadC, round, kDim, right, tp >= 1000 ? art::ember : art::gold_hi);
    }
} // namespace farplaneui
