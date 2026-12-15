/**
 * Farplane UI - compass and Vana'diel clock (far left, sitting on the chat panel's top edge).
 *
 * Compass: a flattened ring with N / E / S / W that turns with the camera (heading from the captured
 * world camera: forward = -(view _13, _23, _33); game X is east, game Z north), the player as the
 * centre dot.
 * Clock: Vana'diel time from the game's clock. Vana'diel runs 25x Earth time and Earth
 * 2002-01-01 00:00 JST (Unix 1009810800) is 0886/01/01 00:00, a Firesday; weeks are 8 days
 * Firesday .. Darksday.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../fishbar.hpp"

#include <cmath>

#include <cstring>

namespace farplaneui
{
    namespace
    {
        constexpr const char* kDays[8] = {"Firesday", "Earthsday", "Watersday", "Windsday", "Iceday", "Lightningday", "Lightsday", "Darksday"};
        constexpr Rgba kDayColors[8] = {{0.92f, 0.30f, 0.22f, 1}, {0.86f, 0.70f, 0.32f, 1}, {0.35f, 0.58f, 0.95f, 1}, {0.40f, 0.82f, 0.45f, 1},
            {0.62f, 0.86f, 0.96f, 1}, {0.70f, 0.45f, 0.92f, 1}, {0.97f, 0.96f, 0.90f, 1}, {0.45f, 0.42f, 0.52f, 1}};
        // Weather ids 0..19 (single / double of each element after the first four).
        constexpr const char* kWeather[20] = {"Clear", "Sunshine", "Clouds", "Fog", "Hot spell", "Heat wave", "Rain", "Squall", "Dust storm", "Sand storm",
            "Wind", "Gales", "Snow", "Blizzards", "Thunder", "Thunderstorms", "Auroras", "Stellar glare", "Gloom", "Darkness"};
        // Icon files (dock wiring 7: ember_dock/weather, days, moon; @2x above 1.25x scale).
        constexpr const char* kWeatherFile[20] = {"clear", "sunshine", "clouds", "fog", "hot_spell", "heat_wave", "rain", "squall", "dust_storm",
            "sand_storm", "wind", "gales", "snow", "blizzard", "thunder", "thunderstorms", "auroras", "stellar_glare", "gloom", "darkness"};
        constexpr const char* kDayFile[8] = {"0_firesday", "1_earthsday", "2_watersday", "3_windsday", "4_iceday", "5_lightningday", "6_lightsday", "7_darksday"};
        constexpr const char* kMoonFile[8] = {"0_new", "1_waxing_crescent", "2_first_quarter", "3_waxing_gibbous", "4_full", "5_waning_gibbous",
            "6_last_quarter", "7_waning_crescent"};
        constexpr const char* kMoonName[8] = {"New Moon", "Waxing Crescent", "First Quarter", "Waxing Gibbous", "Full Moon", "Waning Gibbous",
            "Last Quarter", "Waning Crescent"};
        // Moon: an 84-day cycle. Day i = (Vana day + 38) % 84.
        // 0 full, 42 new; percent = |42 - i| / 42. Eight phase bands across that cycle.
        struct Moon
        {
            int percent, phase;
        };
        auto MoonOf(int64_t days) -> Moon
        {
            const int i = static_cast<int>(((days + 38) % 84 + 84) % 84) + 1; // 1..84
            const int pct = static_cast<int>(std::lround(std::fabs(43.0 - i) * 100.0 / 42.0));
            const int phase = i <= 3 ? 4 : i <= 17 ? 5 : i <= 25 ? 6 : i <= 38 ? 7 : i <= 45 ? 0 : i <= 58 ? 1 : i <= 66 ? 2 : i <= 80 ? 3 : 4;
            return {pct, phase};
        }

        struct VanaTime
        {
            int year, month, day, hour, minute, weekday;
            int64_t days;
        };
        auto Vana(uint32_t earth) -> VanaTime
        {
            const int64_t secs = (static_cast<int64_t>(earth) - 1009810800LL) * 25;
            const int64_t mins = secs / 60;
            const int64_t days = mins / (24 * 60);
            VanaTime v{};
            v.minute  = static_cast<int>(mins % 60);
            v.hour    = static_cast<int>((mins / 60) % 24);
            v.weekday = static_cast<int>(((days % 8) + 8) % 8);
            v.day     = static_cast<int>(days % 30) + 1;
            v.month   = static_cast<int>((days / 30) % 12) + 1;
            v.year    = 886 + static_cast<int>(days / 360);
            v.days    = days;
            return v;
        }
    } // namespace

    void CompassModule::Render(Context& ctx, host::Gui* gui)
    {
        ctx.compassTop = 0;
        if (!show_)
            return;
        const float w = 150.0f * scale_, rxFull = 52.0f * scale_, ryFull = 26.0f * scale_;
        const float lineH = gui->GetTextLineHeight();
        const float k      = ctx.layout.screenH / 1080.0f * scale_; // pill scale (22 px tall at 1080p)
        const float pillH  = std::round(22.0f * k);
        const float clockH = showClock_ ? pillH + 6.0f : 0.0f;
        const float h = (showCompass_ ? ryFull * 2.0f + lineH + 8.0f : 0.0f) + clockH;
        // Far left, on the chat panel's top edge (it follows the chat as the band grows or shrinks).
        const float x = (ctx.layout.chat.valid() ? ctx.layout.chat.x : 8.0f) + offsetX_;
        const float y = (ctx.layout.chat.valid() ? ctx.layout.chat.y : ctx.layout.screenH * 0.7f) - h - 8.0f + offsetY_;
        ctx.compassTop = y; // game boxes lifted off the dock stop above this (mod_cmdmenu)
        gui->SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        gui->SetNextWindowSize(ImVec2(ctx.layout.screenW, ctx.layout.screenH), ImGuiCond_Always);
        gui->SetNextWindowBgAlpha(0.0f);
        const ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                   ImGuiWindowFlags_NoBackground;
        Rect wiButton{}; // the pill's weather icon opens World Info (its click is taken by a window of its own below)
        std::string wiTip;
        if (gui->Begin("##fpui_compass", nullptr, f))
        {
            auto shadowed = [&](const ImVec2& p, const Rgba& c, const char* text, float alpha = 1.0f) {
                gui->SetCursorScreenPos(ImVec2(p.x + 1, p.y + 1));
                gui->TextColored(ImVec4(0, 0, 0, 0.8f * alpha), "%s", text);
                gui->SetCursorScreenPos(p);
                gui->TextColored(ImVec4(c.r, c.g, c.b, c.a * alpha), "%s", text);
            };
            // The game folds its compass into itself while you fish and opens it again when you can cast; so does this.
            bool fishing = false;
            if (foldFishing_)
                if (auto* mm = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr; mm != nullptr && mm->GetParty() != nullptr && mm->GetEntity() != nullptr)
                {
                    const uint32_t me = mm->GetParty()->GetMemberTargetIndex(0);
                    fishing           = me != 0 && me < 2304 && fishbar::IsFishingStatus(mm->GetEntity()->GetStatus(me));
                }
            fold_            = fishbar::StepFold(fold_, fishing, gui->GetIO().DeltaTime);
            const float open = 1.0f - fishbar::Ease(fold_);
            if (showCompass_ && open > 0.01f)
            {
                const ImVec2 c(x + w * 0.5f, y + lineH * 0.5f + 4.0f + ryFull);
                const float rx = rxFull * open, ry = ryFull * open; // folds toward its centre
                // Camera heading: 0 facing north, increasing clockwise (toward east).
                float heading = 0.0f;
                if (ctx.camera.valid)
                {
                    const auto& v = ctx.camera.view;
                    heading = std::atan2(-v._13, -v._33);
                }
                // Ring (soft ellipse), then the four letters around it; up on screen = where the camera looks.
                // Modern: the supplied rose (its drawn letters cleared; ours turn around it, just outside its oval, as
                // in the mockup). Its oval is about 80 of its 97 pixels wide, centred 52% down. Ember: a soft ring.
                UINT roseW = 0, roseH = 0;
                if (IDirect3DTexture8* rose = ember::CompassRose(ctx, &roseW, &roseH); rose != nullptr && roseW > 0)
                {
                    const float roseDw = rx * 2.0f * (97.0f / 80.0f) * 0.85f, roseDh = roseDw * static_cast<float>(roseH) / static_cast<float>(roseW);
                    ui::ImageAt(gui, rose, ImVec2(c.x - roseDw * 0.5f, c.y - roseDh * 0.52f), ImVec2(roseDw, roseDh), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, open);
                }
                else if (IDirect3DTexture8* ring = ctx.textures->File(ctx.resourceDir + "ring.png"); ring != nullptr)
                    ui::ImageAt(gui, ring, ImVec2(c.x - rx, c.y - ry), ImVec2(rx * 2, ry * 2), ImVec2(0, 0), ImVec2(1, 1), Rgba{0.85f, 0.88f, 0.95f, 1}, 0.35f * open);
                ui::ImageAt(gui, ctx.white, ImVec2(c.x - rx, c.y - 0.5f), ImVec2(rx * 2, 1), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1}, 0.0f);
                const char* letters[4] = {"N", "E", "S", "W"};
                for (int i = 0; i < 4; ++i)
                {
                    const float a  = static_cast<float>(i) * 1.5707963f - heading; // angle from screen-up, clockwise
                    const float lx = c.x + std::sin(a) * rx, ly = c.y - std::cos(a) * ry;
                    const ImVec2 ts = gui->CalcTextSize(letters[i]);
                    // Letters behind the centre (lower half) are dimmer, like a ring lying on the ground.
                    const float depth = 0.55f + 0.45f * (0.5f - 0.5f * std::cos(a) * -1.0f);
                    shadowed(ImVec2(lx - ts.x * 0.5f, ly - ts.y * 0.5f), i == 0 ? Rgba{0.95f, 0.45f, 0.40f, 1} : Rgba{0.92f, 0.92f, 0.95f, 1}, letters[i], depth * open);
                }
                ui::ImageAt(gui, ctx.white, ImVec2(c.x - 2.5f * open, c.y - 2.5f * open), ImVec2(5 * open, 5 * open), ImVec2(0, 0), ImVec2(1, 1), art::orb_cyan, open);
            }
            // Zone pill under the compass (dock wiring Z1 v2), Ember Glass like the No target / Resting pills:
            //   Zone (grid) | day icon | [] HH:MM | moon icon NN% | weather icon      (each icon names itself on hover)
            if (showClock_)
            {
                const VanaTime v = Vana(mod::EarthTime());
                const Moon moon  = MoonOf(v.days);
                const int wx     = showWeather_ ? mod::CurrentWeather() : -1;
                const float isz = std::round(16.0f * k), pad = std::round(10.0f * k), gap = std::round(9.0f * k);
                const char* res = k > 1.25f ? "@2x" : "";
                auto icon = [&](const char* dir, const char* name) -> IDirect3DTexture8* {
                    char file[128]{};
                    ::sprintf_s(file, "ember_dock\\%s\\%s_%s_16%s.png", dir, dir[0] == 'w' ? "wx" : dir[0] == 'd' ? "day" : "moon", name, res);
                    return ctx.textures->File(ctx.resourceDir + file);
                };
                const Rgba ivory{0.953f, 0.914f, 0.847f, 1}, muted{0.725f, 0.678f, 0.612f, 1}, amber{0.902f, 0.706f, 0.475f, 1};
                struct Seg
                {
                    std::string text;
                    Rgba color;
                    IDirect3DTexture8* tex{nullptr};
                    std::string tip;
                    bool clockDot{false};
                    float w{0};
                    bool worldInfo{false}; // the weather icon: click to open World Info
                };
                std::vector<Seg> segs;
                // Zone (grid)
                {
                    const uint32_t zone = ctx.core->GetMemoryManager()->GetParty()->GetMemberZone(0);
                    const char* zn = zone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", zone) : nullptr;
                    std::string text = zn != nullptr && zn[0] != '\0' && showZone_ ? zn : "";
                    if (!ctx.mapGrid.empty())
                        text += (text.empty() ? "(" : " (") + ctx.mapGrid + ")";
                    if (!text.empty())
                    {
                        std::string tip = (zn != nullptr ? std::string(zn) : std::string()) + (ctx.mapGrid.empty() ? "" : "  " + ctx.mapGrid);
                        // host::Player::GetHomepoint() is the home point's zone id (checked in game: 234 Bastok Mines while in zone 115).
                        const host::Player* pl     = ctx.core->GetMemoryManager()->GetPlayer();
                        const uint16_t hpZone = pl != nullptr ? pl->GetHomepoint() : 0;
                        const char* hp        = hpZone != 0 ? ctx.core->GetResourceManager()->GetString("zones.names", hpZone) : nullptr;
                        if (hp != nullptr && hp[0] != '\0')
                            tip += std::string(tip.empty() ? "" : "\n") + "Home point: " + hp;
                        segs.push_back({text, ivory, nullptr, tip});
                    }
                }
                segs.push_back({showDay_ ? kDays[v.weekday] : "", kDayColors[v.weekday], icon("days", kDayFile[v.weekday]), kDays[v.weekday]});
                {
                    char b[48]{};
                    ::sprintf_s(b, "%d:%02d", v.hour, v.minute);
                    std::string t = b;
                    if (showDate_)
                    {
                        ::sprintf_s(b, "  %d/%d/%d", v.year, v.month, v.day);
                        t += b;
                    }
                    Seg s{t, amber, nullptr, ""};
                    s.clockDot = true;
                    segs.push_back(s);
                }
                if (showMoon_)
                {
                    char b[16]{};
                    ::sprintf_s(b, "%d%%", moon.percent);
                    char tip[48]{};
                    ::sprintf_s(tip, "%s %d%%", kMoonName[moon.phase], moon.percent);
                    segs.push_back({b, muted, icon("moon", kMoonFile[moon.phase]), tip});
                }
                {
                    // Always shown (clear sky when the weather isn't known yet): it is the World Info button.
                    Seg s{"", ivory, icon("weather", kWeatherFile[wx >= 0 ? wx : 0]), wx >= 0 ? kWeather[wx] : ""};
                    s.worldInfo = true;
                    segs.push_back(s);
                }

                gui->PushFont(nullptr, std::max(10.0f, std::round(12.0f * k)));
                const float textH = gui->GetTextLineHeight();
                const float dot   = std::round(7.0f * k);
                float total = pad * 2;
                for (auto& s : segs)
                {
                    s.w = (s.tex != nullptr ? isz : 0.0f) + (s.clockDot ? dot + 5.0f * k : 0.0f);
                    if (!s.text.empty())
                        s.w += (s.w > 0 ? 5.0f * k : 0.0f) + gui->CalcTextSize(s.text.c_str()).x;
                    total += s.w;
                }
                total += static_cast<float>(segs.size() - 1) * (gap * 2 + 1);
                const float py = y + h - pillH;
                // The weather pill is not part of the top row. Once the target recenters it starts
                // near screen x=325 at 1440p, so a long zone name has to stop short of that bar.
                float pillX = x;
                {
                    const Rect& bar = ctx.targetBarRect;
                    const float screen = ctx.layout.screenH > 1.0f ? ctx.layout.screenH / 1080.0f : 1.0f;
                    const float clear = std::floor(12.0f * screen);
                    const bool vert = bar.valid() && py < bar.y + bar.h + clear && py + pillH > bar.y - clear;
                    const float limit = bar.x - clear;
                    auto measure = [&]() {
                        total = pad * 2.0f;
                        for (auto& s : segs)
                        {
                            s.w = (s.tex != nullptr ? isz : 0.0f) + (s.clockDot ? dot + 5.0f * k : 0.0f);
                            if (!s.text.empty())
                                s.w += (s.w > 0.0f ? 5.0f * k : 0.0f) + gui->CalcTextSize(s.text.c_str()).x;
                            total += s.w;
                        }
                        if (segs.size() > 1)
                            total += static_cast<float>(segs.size() - 1) * (gap * 2.0f + 1.0f);
                    };
                    auto hits = [&]() { return vert && pillX + total > limit; };
                    // Compare drawn width. Adding "..." is three characters, so a one-character
                    // pop makes a long zone name longer and the old length check gave up immediately.
                    int guard = 0;
                    while (hits() && guard < 64)
                    {
                        ++guard;
                        int zi = -1;
                        if (!segs.empty() && segs[0].text.size() > 3)
                            zi = 0; // zone name first; the clock and moon stay
                        else
                        {
                            float best = 0.0f;
                            for (int i = 0; i < static_cast<int>(segs.size()); ++i)
                            {
                                if (segs[i].text.size() <= 3)
                                    continue;
                                const float tw = gui->CalcTextSize(segs[i].text.c_str()).x;
                                if (tw > best)
                                {
                                    best = tw;
                                    zi = i;
                                }
                            }
                        }
                        if (zi < 0)
                            break;
                        std::string& text = segs[zi].text;
                        const float oldW = gui->CalcTextSize(text.c_str()).x;
                        std::string body = text;
                        if (body.size() >= 3 && body.compare(body.size() - 3, 3, "...") == 0)
                            body.resize(body.size() - 3);
                        bool shorter = false;
                        for (int step = 0; step < 16 && !body.empty(); ++step)
                        {
                            body.pop_back();
                            while (!body.empty() && (static_cast<unsigned char>(body.back()) & 0xC0u) == 0x80u)
                                body.pop_back();
                            const std::string next = body + "...";
                            if (gui->CalcTextSize(next.c_str()).x < oldW - 0.5f)
                            {
                                text = next;
                                shorter = true;
                                break;
                            }
                        }
                        if (!shorter)
                        {
                            if (text.empty())
                                break;
                            text.clear();
                        }
                        const float beforeTotal = total;
                        measure();
                        if (total >= beforeTotal - 0.5f)
                            break;
                    }
                    if (hits())
                    {
                        const float shift = pillX + total - limit;
                        if (shift > 0.0f)
                            pillX = std::max(4.0f, pillX - shift);
                    }
                }
                if (!ember::RibbonFrame(ctx, gui, ImVec2(pillX, py), ImVec2(total, pillH))) // Modern: the supplied ribbon
                    ember::RoundRect(gui, ImVec2(pillX, py), ImVec2(total, pillH), ember::T().glass, ember::T().edge, pillH * 0.5f, 1.0f);
                const ImVec2 m = gui->GetIO().MousePos;
                float cx = pillX + pad;
                for (size_t i = 0; i < segs.size(); ++i)
                {
                    const auto& s = segs[i];
                    if (i > 0)
                    {
                        ui::ImageAt(gui, ctx.white, ImVec2(cx + gap, py + pillH * 0.22f), ImVec2(1, pillH * 0.56f), ImVec2(0, 0), ImVec2(1, 1), amber, 70.0f / 255.0f);
                        cx += gap * 2 + 1;
                    }
                    const float x0 = cx;
                    if (s.worldInfo)
                    {
                        // Hit area: this cell to the pill's end, at least 28 logical px square, centred on the pill.
                        const float minHit = std::floor(28.0f * ctx.layout.screenH / 1080.0f);
                        const float right  = std::floor(pillX + total);
                        const float left   = std::floor(std::min(x0 - gap, right - minHit));
                        const float hh     = std::max(std::floor(pillH), minHit);
                        wiButton           = Rect{left, std::floor(py + (pillH - hh) * 0.5f), right - left, hh};
                        const bool hot     = m.x >= wiButton.x && m.x < wiButton.x + wiButton.w && m.y >= wiButton.y && m.y < wiButton.y + wiButton.h;
                        if (hot)
                        {
                            const float d = std::floor(isz + 8.0f * k);
                            ember::RoundRect(gui, ImVec2(std::floor(cx + (isz - d) * 0.5f), std::floor(py + (pillH - d) * 0.5f)), ImVec2(d, d), ember::T().tabIdle, amber, d * 0.5f, 1.0f);
                        }
                        wiTip = s.tip.empty() ? std::string("Click to open the World Info window") : s.tip + "\nClick to open the World Info window";
                    }
                    if (s.clockDot)
                    {
                        ui::ImageAt(gui, ctx.white, ImVec2(cx, py + (pillH - dot) * 0.5f), ImVec2(dot, dot), ImVec2(0, 0), ImVec2(1, 1), art::orb_cyan);
                        cx += dot + 5.0f * k;
                    }
                    if (s.tex != nullptr)
                    {
                        ui::ImageAt(gui, s.tex, ImVec2(cx, std::round(py + (pillH - isz) * 0.5f)), ImVec2(isz, isz), ImVec2(0, 0), ImVec2(1, 1), Rgba{1, 1, 1, 1});
                        cx += isz + (s.text.empty() ? 0.0f : 5.0f * k);
                    }
                    if (!s.text.empty())
                    {
                        ember::Text(gui, ImVec2(cx, py + (pillH - textH) * 0.5f), s.color, s.text.c_str());
                        cx += gui->CalcTextSize(s.text.c_str()).x;
                    }
                    if (!s.worldInfo && !s.tip.empty() && m.x >= x0 && m.x < cx && m.y >= py && m.y < py + pillH)
                        gui->SetTooltip("%s", s.tip.c_str());
                }
                gui->PopFont();
            }
        }
        gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        gui->End();
        // The compass window takes no input, so the button gets a small window of its own to catch the click.
        if (wiButton.valid())
        {
            gui->SetNextWindowPos(ImVec2(wiButton.x, wiButton.y), ImGuiCond_Always);
            gui->SetNextWindowSize(ImVec2(wiButton.w, wiButton.h), ImGuiCond_Always);
            const ImGuiWindowFlags bf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse;
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            gui->PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
            if (gui->Begin("##fpui_worldinfo_button", nullptr, bf))
            {
                gui->SetCursorScreenPos(ImVec2(wiButton.x, wiButton.y));
                if (gui->InvisibleButton("##wi", ImVec2(wiButton.w, wiButton.h)))
                    ctx.worldInfoToggle = true;
                if (gui->IsItemHovered())
                    gui->SetTooltip("%s", wiTip.c_str());
            }
            gui->End();
            gui->PopStyleVar(2);
        }
    }

    void CompassModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "compass";
        show_        = cfg->GetBool(alias, S, "show", show_);
        showCompass_ = cfg->GetBool(alias, S, "compass", showCompass_);
        showClock_   = cfg->GetBool(alias, S, "clock", showClock_);
        showDate_    = cfg->GetBool(alias, S, "date", showDate_);
        showDay_     = cfg->GetBool(alias, S, "day", showDay_);
        showWeather_ = cfg->GetBool(alias, S, "weather", showWeather_);
        showMoon_    = cfg->GetBool(alias, S, "moon", showMoon_);
        showZone_    = cfg->GetBool(alias, S, "zone", showZone_);
        foldFishing_ = cfg->GetBool(alias, S, "foldFishing", foldFishing_);
        scale_       = std::clamp(cfg->GetFloat(alias, S, "scale", scale_), 0.6f, 2.0f);
        offsetX_     = cfg->GetFloat(alias, S, "offsetX", offsetX_);
        offsetY_     = cfg->GetFloat(alias, S, "offsetY", offsetY_);
    }
    void CompassModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "compass";
        ui::SetB(cfg, alias, S, "show", show_);
        ui::SetB(cfg, alias, S, "compass", showCompass_);
        ui::SetB(cfg, alias, S, "clock", showClock_);
        ui::SetB(cfg, alias, S, "date", showDate_);
        ui::SetB(cfg, alias, S, "day", showDay_);
        ui::SetB(cfg, alias, S, "weather", showWeather_);
        ui::SetB(cfg, alias, S, "moon", showMoon_);
        ui::SetB(cfg, alias, S, "zone", showZone_);
        ui::SetB(cfg, alias, S, "foldFishing", foldFishing_);
        ui::SetF(cfg, alias, S, "scale", scale_);
        ui::SetF(cfg, alias, S, "offsetX", offsetX_);
        ui::SetF(cfg, alias, S, "offsetY", offsetY_);
    }
    auto CompassModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        if (sub == "show" || sub == "hide" || sub == "toggle")
        {
            show_ = sub == "toggle" ? !show_ : sub == "show";
            ctx.MarkDirty();
            return true;
        }
        if (sub == "time")
        {
            const VanaTime v = Vana(mod::EarthTime());
            char b[96]{};
            ::sprintf_s(b, "Vana'diel %d/%d/%d %s %02d:%02d", v.year, v.month, v.day, kDays[v.weekday], v.hour, v.minute);
            ctx.Print(b);
            return true;
        }
        if (sub == "weather")
        {
            const int wx = mod::CurrentWeather();
            ctx.Print(wx >= 0 ? std::string("Weather: ") + kWeather[wx] + " (" + std::to_string(wx) + ")" : std::string("Weather: unknown (game value not found)."));
            return true;
        }
        ctx.Print("/fpui compass [show|hide] | time | weather");
        return true;
    }
    void CompassModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = g.Toggle("Enabled", "Compass and clock at the far left, on the chat panel.", show_);
        ch |= g.Toggle("Compass", "Ring with N/E/S/W that turns with the camera.", showCompass_);
        ch |= g.Toggle("Fold while fishing", "Like the game's compass: it folds into its centre while you fish and opens again when you can cast.",
            foldFishing_);
        ch |= g.Toggle("Zone pill", "Under the compass: zone (map grid) | day | Vana'diel time | moon | weather. Hover an icon for its name.", showClock_);
        ch |= g.Toggle("Zone name", "The zone's name before the map grid square.", showZone_);
        ch |= g.Toggle("Weekday name", "The weekday's name after its icon.", showDay_);
        ch |= g.Toggle("Date", "Vana'diel date after the time.", showDate_);
        ch |= g.Toggle("Moon", "Moon phase icon and percent.", showMoon_);
        ch |= g.Toggle("Weather", "Current weather icon (hover for its name).", showWeather_);
        ch |= g.Slider("Scale", "Compass size.", scale_, 0.6f, 2.0f, "%.2f");
        ch |= g.Slider("Horizontal offset", "Move left (-) or right (+).", offsetX_, -400.0f, 1200.0f, "%.0f");
        ch |= g.Slider("Vertical offset", "Move up (-) or down (+).", offsetY_, -600.0f, 200.0f, "%.0f");
        if (ch)
            ctx.MarkDirty();
    }
} // namespace farplaneui
