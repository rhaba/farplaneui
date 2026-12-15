/**
 * Farplane UI - Utsusemi shadows and Blink (incoming ember_dock_wiring WIRING.md "Utsusemi effect" U1-U7,
 * "Blink effect" K1-K6, "Depth" D2-D6).
 *
 * Your Copy Image count, drawn around your character inside the 3D scene by the host (worldring.cpp,
 * the same pass as the target ring): wisps, diamond, rune ring, smoke, pips, kanji, Holtzman, or none.
 * Wisps, kanji and Holtzman use the baked sprites in resources\farplaneui\ember_dock (wisps, shadows\kanji,
 * marker). Party members' Copy Image (from the party buff icons) can be drawn on them too, in their own style
 * (ctx.partyShadows). Blink is a shimmer of motes (cast flash-in, hit ripple, dissipate on wear-off). This module
 * reads both from your buffs (and the hit from 0x028 absorb messages), runs the animations and fills
 * ctx.shadows every frame. Settings live in [shadows], [shadows.<style>] and [shadows.blink].
 */
#include "common.hpp"
#include "../rendered.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace farplaneui
{
    namespace
    {
        auto NowS(void) -> double
        {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }
        constexpr int16_t kBlinkId    = 36;
        constexpr uint32_t kAbsorbMsg = 31; // "<n> of <target>'s shadows absorbs the damage" (Utsusemi and Blink)
        constexpr int kColors = 7;
        constexpr const char* kColorNames[kColors] = {"Ember", "Amber", "Violet", "Cyan", "Ivory", "Indigo", "Frost"};
        constexpr Rgba kColorValues[kColors] = {hex(0xcf733e), hex(0xe6b479), hex(0x9b7cf0), hex(0xbff4f0), hex(0xf3e8d8), hex(0x3a3570), hex(0x8ce6ff)};
        constexpr const char* kDesc[ShadowModule::kStyles] = {
            "No shadow display.",
            "Sprite wisps orbit your chest with a comet trail, one per shadow, over a rune ring on the ground.",
            "A slowly turning crystal around you; each side facet is one shadow and goes dark when it is hit.",
            "A circle on the ground with one rune per shadow. The easiest to read in a busy fight.",
            "Soft smoke clones beside you, one per shadow; a clone disperses when it takes a hit.",
            "A small row of diamonds above your head. The least visual noise.",
            "Brush-ink kanji orbit your chest, one per shadow. A hit shatters that glyph.",
            "A Holtzman shield of stacked panels. Each lit column is one shadow; a hit ripples and that column dims.",
        };
        constexpr const char* kWispKeys[4]   = {"violet", "ember", "teal", "white"};
        constexpr const char* kWispNames[4]  = {"Violet", "Ember", "Teal", "White"};
        constexpr const char* kKanjiKeys[4]  = {"ember", "native", "indigo", "unified"};
        constexpr const char* kKanjiNames[4] = {"Ember", "Native", "Indigo", "Unified"};
        constexpr const char* kSetKeys[4]    = {"shinobi", "kage", "count", "bunshin"};
        constexpr const char* kSetNames[4]   = {"Shinobi", "Kage", "Count", "Bunshin"};
        constexpr const char* kShieldKeys[2] = {"slabs", "diamond"};
        constexpr const char* kShieldNames[2]= {"Slabs", "Diamond"};
        constexpr const char* kTintKeys[3]   = {"blue", "amber", "white"};
        constexpr const char* kTintNames[3]  = {"Shield", "Amber", "White"};
        constexpr const char* kDepthNames[3] = {"Always on top", "Depth split", "Fully depth-tested"};
        constexpr const char* kDepthKeys[3]  = {"ontop", "split", "depth"};
        constexpr const char* kWhenNames[3]  = {"Dim", "Hide", "Both"};
        constexpr const char* kWhenKeys[3]   = {"dim", "hide", "both"};
        // Approximate standing height in yalms by race (1-2 Hume, 3-4 Elvaan, 5-6 Tarutaru, 7 Mithra, 8 Galka).
        auto RaceHeight(uint8_t race) -> float
        {
            switch (race)
            {
            case 3: case 4: return 1.75f;
            case 5: case 6: return 1.0f;
            case 7: return 1.5f;
            case 8: return 2.0f;
            default: return 1.6f;
            }
        }
        // Race id -> fit slot: 0 Hume, 1 Elvaan, 2 Tarutaru, 3 Mithra, 4 Galka (unknown ids use Hume).
        constexpr const char* kRaceKeys[5]  = {"hume", "elvaan", "tarutaru", "mithra", "galka"};
        constexpr const char* kRaceNames[5] = {"Hume", "Elvaan", "Tarutaru", "Mithra", "Galka"};
        auto RaceGroup(uint8_t race) -> int
        {
            switch (race)
            {
            case 3: case 4: return 1;
            case 5: case 6: return 2;
            case 7: return 3;
            case 8: return 4;
            default: return 0;
            }
        }
        auto Ease(float t) -> float { return 1.0f - (1.0f - t) * (1.0f - t); }
        constexpr uint32_t kMaxIndex = 0x900; // entity table size
        // The game is drawing the character at this entity index (not zoning, not in a cutscene, in range).
        auto Drawn(host::Entity* ent, uint32_t idx) -> bool
        {
            return idx != 0 && idx < kMaxIndex && ent->GetRawEntity(idx) != nullptr && rendered::IsRendered(ent->GetRenderFlags0(idx));
        }
        auto KeyIndex(const std::string& v, const char* const* keys, int n, int def) -> int
        {
            for (int i = 0; i < n; ++i)
                if (v == keys[i])
                    return i;
            return def;
        }
        constexpr float kFlashIn = 0.35f, kRippleTime = 0.45f, kZoneSuppress = 2.0f;
    } // namespace

    ShadowModule::ShadowModule(void)
    {
        // Per-style defaults: colour (kColorValues index), speed in rad/s (0 for styles that don't move).
        look_[1] = {2, 1.0f, 1.0f, 0.9f, true};  // wisps: violet
        look_[2] = {0, 1.0f, 1.0f, 0.35f, true}; // diamond: ember
        look_[3] = {0, 1.0f, 1.0f, 0.0f, true};  // rune ring
        look_[4] = {5, 1.0f, 1.0f, 0.5f, false}; // smoke: indigo
        look_[5] = {0, 1.0f, 1.0f, 0.0f, true};  // pips
        look_[6] = {0, 1.0f, 1.0f, 0.9f, false}; // kanji
        look_[7] = {0, 1.0f, 0.9f, 0.35f, true}; // holtzman
    }

    void ShadowModule::Load(host::Config* cfg, const char* alias)
    {
        constexpr const char* S = "shadows";
        style_           = KeyIndex(ui::Lower(ui::GetS(cfg, alias, S, "style", kKeys[style_])), kKeys, kStyles, style_);
        party_           = cfg->GetBool(alias, S, "party", party_);
        partyStyle_      = KeyIndex(ui::Lower(ui::GetS(cfg, alias, S, "partyStyle", kKeys[partyStyle_])), kKeys, kStyles, partyStyle_);
        lostTime_        = std::clamp(cfg->GetFloat(alias, S, "lostTime", lostTime_), 0.1f, 2.0f);
        outTime_         = std::clamp(cfg->GetFloat(alias, S, "outTime", outTime_), 0.1f, 3.0f);
        maxShown_        = std::clamp(cfg->GetInt32(alias, S, "maxShown", maxShown_), 3, 6);
        ichiReset_       = cfg->GetBool(alias, S, "ichiReset", ichiReset_);
        ichiAt_          = std::clamp(cfg->GetFloat(alias, S, "ichiAt", ichiAt_), 0.4f, 0.95f);
        hideFirstPerson_ = cfg->GetBool(alias, S, "hideFirstPerson", hideFirstPerson_);
        depthMode_       = KeyIndex(ui::Lower(ui::GetS(cfg, alias, S, "drawOverCharacter", kDepthKeys[depthMode_])), kDepthKeys, 3, depthMode_);
        crossfade_       = std::clamp(cfg->GetFloat(alias, S, "crossfade", crossfade_), 0.02f, 0.6f);
        for (int i = 1; i < kStyles; ++i)
        {
            const std::string sec = std::string("shadows.") + kKeys[i];
            Look& l               = look_[static_cast<size_t>(i)];
            l.color   = std::clamp(cfg->GetInt32(alias, sec.c_str(), "color", l.color), 0, kColors - 1);
            l.size    = std::clamp(cfg->GetFloat(alias, sec.c_str(), "size", l.size), 0.5f, 2.0f);
            l.opacity = std::clamp(cfg->GetFloat(alias, sec.c_str(), "opacity", l.opacity), 0.0f, 1.0f);
            l.speed   = std::clamp(cfg->GetFloat(alias, sec.c_str(), "speed", l.speed), 0.0f, 2.0f);
            l.glow    = cfg->GetBool(alias, sec.c_str(), "glow", l.glow);
        }
        wispVariant_  = KeyIndex(ui::Lower(ui::GetS(cfg, alias, "shadows.wisps", "variant", kWispKeys[wispVariant_])), kWispKeys, 4, wispVariant_);
        kanjiVariant_ = KeyIndex(ui::Lower(ui::GetS(cfg, alias, "shadows.kanji", "variant", kKanjiKeys[kanjiVariant_])), kKanjiKeys, 4, kanjiVariant_);
        kanjiSet_     = KeyIndex(ui::Lower(ui::GetS(cfg, alias, "shadows.kanji", "set", kSetKeys[kanjiSet_])), kSetKeys, 4, kanjiSet_);
        holtzShape_   = KeyIndex(ui::Lower(ui::GetS(cfg, alias, "shadows.holtzman", "shape", kShieldKeys[holtzShape_])), kShieldKeys, 2, holtzShape_);
        holtzTint_    = KeyIndex(ui::Lower(ui::GetS(cfg, alias, "shadows.holtzman", "tint", kTintKeys[holtzTint_])), kTintKeys, 3, holtzTint_);
        for (int r = 0; r < 5; ++r)
        {
            fitH_[r] = std::clamp(cfg->GetFloat(alias, "shadows.fit", (std::string(kRaceKeys[r]) + "Height").c_str(), fitH_[r]), 0.5f, 2.0f);
            fitW_[r] = std::clamp(cfg->GetFloat(alias, "shadows.fit", (std::string(kRaceKeys[r]) + "Width").c_str(), fitW_[r]), 0.5f, 2.0f);
        }
        combatQuiet_ = cfg->GetBool(alias, S, "combatQuiet", combatQuiet_);
        worldGain_   = std::clamp(cfg->GetFloat(alias, S, "worldGain", worldGain_), 0.3f, 1.0f);
        constexpr const char* B = "shadows.blink";
        blinkOn_          = cfg->GetBool(alias, B, "shimmer", blinkOn_);
        blinkColor_       = std::clamp(cfg->GetInt32(alias, B, "color", blinkColor_), 0, kColors - 1);
        blinkOpacity_     = std::clamp(cfg->GetFloat(alias, B, "opacity", blinkOpacity_), 0.0f, 1.0f);
        blinkSize_        = std::clamp(cfg->GetFloat(alias, B, "size", blinkSize_), 0.5f, 2.0f);
        blinkMotes_       = std::clamp(cfg->GetInt32(alias, B, "motes", blinkMotes_), 50, 300);
        blinkSpeed_       = std::clamp(cfg->GetFloat(alias, B, "speed", blinkSpeed_), 0.0f, 3.0f);
        blinkFadeOut_     = std::clamp(cfg->GetFloat(alias, B, "fadeOut", blinkFadeOut_), 0.2f, 3.0f);
        blinkFlashOnCast_ = cfg->GetBool(alias, B, "flashOnCast", blinkFlashOnCast_);
        blinkRipple_      = cfg->GetBool(alias, B, "hitRipple", blinkRipple_);
        whenUtsusemi_     = KeyIndex(ui::Lower(ui::GetS(cfg, alias, B, "whenUtsusemi", kWhenKeys[whenUtsusemi_])), kWhenKeys, 3, whenUtsusemi_);
    }
    void ShadowModule::Save(host::Config* cfg, const char* alias) const
    {
        constexpr const char* S = "shadows";
        cfg->SetValue(alias, S, "style", kKeys[style_]);
        ui::SetB(cfg, alias, S, "party", party_);
        cfg->SetValue(alias, S, "partyStyle", kKeys[partyStyle_]);
        ui::SetF(cfg, alias, S, "lostTime", lostTime_);
        ui::SetF(cfg, alias, S, "outTime", outTime_);
        ui::SetI(cfg, alias, S, "maxShown", maxShown_);
        ui::SetB(cfg, alias, S, "ichiReset", ichiReset_);
        ui::SetF(cfg, alias, S, "ichiAt", ichiAt_);
        ui::SetB(cfg, alias, S, "hideFirstPerson", hideFirstPerson_);
        cfg->SetValue(alias, S, "drawOverCharacter", kDepthKeys[depthMode_]);
        ui::SetF(cfg, alias, S, "crossfade", crossfade_);
        for (int i = 1; i < kStyles; ++i)
        {
            const std::string sec = std::string("shadows.") + kKeys[i];
            const Look& l         = look_[static_cast<size_t>(i)];
            ui::SetI(cfg, alias, sec.c_str(), "color", l.color);
            ui::SetF(cfg, alias, sec.c_str(), "size", l.size);
            ui::SetF(cfg, alias, sec.c_str(), "opacity", l.opacity);
            ui::SetF(cfg, alias, sec.c_str(), "speed", l.speed);
            ui::SetB(cfg, alias, sec.c_str(), "glow", l.glow);
        }
        cfg->SetValue(alias, "shadows.wisps", "variant", kWispKeys[wispVariant_]);
        cfg->SetValue(alias, "shadows.kanji", "variant", kKanjiKeys[kanjiVariant_]);
        cfg->SetValue(alias, "shadows.kanji", "set", kSetKeys[kanjiSet_]);
        cfg->SetValue(alias, "shadows.holtzman", "shape", kShieldKeys[holtzShape_]);
        cfg->SetValue(alias, "shadows.holtzman", "tint", kTintKeys[holtzTint_]);
        for (int r = 0; r < 5; ++r)
        {
            ui::SetF(cfg, alias, "shadows.fit", (std::string(kRaceKeys[r]) + "Height").c_str(), fitH_[r]);
            ui::SetF(cfg, alias, "shadows.fit", (std::string(kRaceKeys[r]) + "Width").c_str(), fitW_[r]);
        }
        ui::SetB(cfg, alias, S, "combatQuiet", combatQuiet_);
        ui::SetF(cfg, alias, S, "worldGain", worldGain_);
        constexpr const char* B = "shadows.blink";
        ui::SetB(cfg, alias, B, "shimmer", blinkOn_);
        ui::SetI(cfg, alias, B, "color", blinkColor_);
        ui::SetF(cfg, alias, B, "opacity", blinkOpacity_);
        ui::SetF(cfg, alias, B, "size", blinkSize_);
        ui::SetI(cfg, alias, B, "motes", blinkMotes_);
        ui::SetF(cfg, alias, B, "speed", blinkSpeed_);
        ui::SetF(cfg, alias, B, "fadeOut", blinkFadeOut_);
        ui::SetB(cfg, alias, B, "flashOnCast", blinkFlashOnCast_);
        ui::SetB(cfg, alias, B, "hitRipple", blinkRipple_);
        cfg->SetValue(alias, B, "whenUtsusemi", kWhenKeys[whenUtsusemi_]);
    }

    // Shadows on you now (U1), or the preview count.
    auto ShadowModule::Count(Context& ctx) const -> int
    {
        if (previewCount_ >= 0)
            return previewCount_;
        if (preview_ && ctx.settingsOpen)
            return 4 - static_cast<int>(std::fmod(NowS() - previewAt_, 7.5) / 1.5); // 4, 3, 2, 1, 0 every 1.5 s
        auto* mm     = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        const int16_t* b = player != nullptr ? player->GetBuffs() : nullptr;
        return b != nullptr ? copyimage::Count(b, b + 32) : 0;
    }
    // Blink up now (K1), or the preview's cast -> active -> hit -> off cycle.
    auto ShadowModule::HasBlink(Context& ctx) const -> bool
    {
        if (blinkPreview_)
            return previewBlinkUp_;
        auto* mm     = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        const int16_t* b = player != nullptr ? player->GetBuffs() : nullptr;
        for (int i = 0; b != nullptr && i < 32; ++i)
            if (b[i] == kBlinkId)
                return true;
        return false;
    }

    // K1 state machine plus the ripple and preview timing; fills the blink fields of ctx.shadows.
    void ShadowModule::FrameBlink(Context& ctx, float dt, int utsusemi)
    {
        const double now = NowS();
        if (blinkPreview_) // 6 s loop: cast at 0, hit at 2.5, wears off at 4
        {
            const double t   = std::fmod(now - blinkPreviewAt_, 6.0);
            const bool wasUp = previewBlinkUp_;
            previewBlinkUp_  = t < 4.0;
            if (wasUp && t >= 2.5 && t - dt < 2.5)
                rippleT_ = 0.0f;
        }
        const bool up = HasBlink(ctx);
        if (up && !blinkPrev_)
            phase_ = (blinkFlashOnCast_ && now - zoneAt_ > kZoneSuppress) ? Blink::FlashIn : Blink::Active, phaseT_ = 0.0f;
        if (!up && blinkPrev_)
            phase_ = Blink::FadeOut, phaseT_ = 0.0f;
        blinkPrev_ = up;
        phaseT_ += dt, rippleT_ += dt;
        if (phase_ == Blink::FlashIn && phaseT_ > kFlashIn)
            phase_ = Blink::Active;
        if (phase_ == Blink::FadeOut && phaseT_ > blinkFadeOut_)
            phase_ = Blink::Off;
        blinkClock_ += dt * blinkSpeed_;
        if (blinkClock_ > 10000.0f)
            blinkClock_ = std::fmod(blinkClock_, 6.2831853f);

        auto& s = ctx.shadows;
        s.blinkA = 0.0f;
        if (!blinkOn_ || phase_ == Blink::Off || (utsusemi > 0 && whenUtsusemi_ == 1))
            return;
        const float dim  = utsusemi > 0 && whenUtsusemi_ == 0 ? 0.5f : 1.0f;
        const float cast = phase_ == Blink::FlashIn ? 1.0f - std::min(1.0f, phaseT_ / kFlashIn) : 0.0f;
        s.blinkA         = blinkOpacity_ * dim;
        s.blinkCondense  = cast;
        s.blinkFlash     = cast;
        s.blinkDissipate = phase_ == Blink::FadeOut ? std::min(1.0f, phaseT_ / blinkFadeOut_) : 0.0f;
        s.blinkRipple    = blinkRipple_ && rippleT_ < kRippleTime ? rippleT_ / kRippleTime : -1.0f;
        s.blinkTime      = blinkClock_;
        s.blinkMotes     = blinkMotes_;
        s.blinkSize      = blinkSize_;
        s.blinkColor     = kColorValues[blinkColor_];
        s.blinkAccent    = hex(0xf3f0e6);
    }

    // Ichi over Ni / San shadows: once the cast is past ichiAt_, cancel the Copy Image buff (the same cancel packet as
    // right-clicking a buff) so Ichi replaces them instead of failing with "no effect".
    void ShadowModule::FrameIchi(Context& ctx, int count)
    {
        if (count == 0)
            shadowTier_ = 0;
        if (!ichiCasting_)
            return;
        if (NowS() - ichiStart_ > 8.0)
        {
            ichiCasting_ = false; // no finish seen
            return;
        }
        // Only over shadows we saw Ni or San make (tier 2 / 3). Tier 0 means they were cast before FarplaneUI
        // loaded: they may be Ichi's own, and cancelling those loses them if this cast is then interrupted.
        if (!ichiReset_ || ichiDone_ || count == 0 || shadowTier_ < 2)
            return; // nothing to clear, Ichi's own shadows (Ichi replaces those itself), or not known
        auto* bar = ctx.core->GetMemoryManager()->GetCastBar();
        float pct = bar != nullptr ? bar->GetPercent() : 0.0f;
        if (pct > 1.0f)
            pct /= 100.0f;
        if (pct < ichiAt_ || pct >= 1.0f)
            return;
        for (const auto& b : mod::PlayerBuffs(ctx))
            if (b.id == 66 || (b.id >= 444 && b.id <= 446))
            {
                uint8_t pk[8] = {0xF1, 0x04, 0, 0, static_cast<uint8_t>(b.id & 0xFF), static_cast<uint8_t>(b.id >> 8), 0, 0};
                ctx.core->GetPacketManager()->AddOutgoingPacket(0xF1, sizeof(pk), pk);
                break;
            }
        ichiDone_ = true;
    }

    void ShadowModule::Frame(Context& ctx)
    {
        const double now = NowS();
        const float dt   = static_cast<float>(std::clamp(now - lastAt_, 0.0, 0.1));
        lastAt_          = now;
        const int n      = std::min(Count(ctx), maxShown_);
        FrameIchi(ctx, Count(ctx));
        anim_.Step(n, dt); // U4
        auto turn = [dt](float& spin, float speed) {
            spin += dt * speed;
            if (spin > 6283.0f)
                spin = std::fmod(spin, 6.2831853f);
        };
        turn(spin_, look_[static_cast<size_t>(style_)].speed);
        turn(partySpin_, look_[static_cast<size_t>(partyStyle_)].speed);
        FrameBlink(ctx, dt, n);

        ctx.partyShadows.clear();
        auto* mm    = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* ent   = mm != nullptr ? mm->GetEntity() : nullptr;
        auto* party = mm != nullptr ? mm->GetParty() : nullptr;
        if (ent == nullptr || party == nullptr || !ctx.camera.Fresh())
            return;
        const uint32_t me = party->GetMemberTargetIndex(0);
        const bool meDrawn = Drawn(ent, me);
        // Combat quiet eases the world effect to 60% while you are engaged. The dock is not touched.
        if (combatQuiet_ && meDrawn)
        {
            const float goal = ent->GetStatus(me) == 1 ? 1.0f : 0.0f;
            const float step = dt / 0.6f;
            quiet_ += std::clamp(goal - quiet_, -step, step);
        }
        else if (!combatQuiet_)
            quiet_ = 0.0f;
        // worldGain is the idle strength (0.75 unified). Saved keys override these defaults.
        const float gain = worldGain_ * (1.0f - quiet_ * 0.40f);
        FramePartyMembers(ctx, dt, gain);

        auto& s               = ctx.shadows;
        const bool utsuOn     = style_ != 0 && anim_.Showing(outTime_);
        if ((!utsuOn && s.blinkA <= 0.0f) || !meDrawn)
            return; // nothing up, or you are not drawn by the game (zoning, cutscene)
        s.x      = ent->GetLocalPositionX(me), s.y = ent->GetLocalPositionZ(me), s.z = ent->GetLocalPositionY(me); // game world (X, height, Y)
        race_      = ent->GetRace(me);
        raceGroup_ = RaceGroup(static_cast<uint8_t>(race_));
        modelSize_ = ent->GetModelSize(me); // shown by /fpui shadows fit only
        s.height   = RaceHeight(static_cast<uint8_t>(race_)) * fitH_[raceGroup_];
        s.width    = fitW_[raceGroup_];
        if (hideFirstPerson_)
        {
            // Camera position from the view matrix; first person = the camera sits in your head.
            const auto& v  = ctx.camera.view;
            const float cx = -(v._41 * v._11 + v._42 * v._12 + v._43 * v._13);
            const float cy = -(v._41 * v._21 + v._42 * v._22 + v._43 * v._23);
            const float cz = -(v._41 * v._31 + v._42 * v._32 + v._43 * v._33);
            const float dx = cx - s.x, dy = cy - (s.y - s.height * 0.9f), dz = cz - s.z;
            if (dx * dx + dy * dy + dz * dz < 0.8f * 0.8f)
                return;
        }
        s.want = true;
        Dress(s, style_, spin_, anim_, gain);
        if (!utsuOn)
            s.style = 0; // Blink only: the look stays your style's
    }

    void ShadowModule::Dress(WorldShadows& s, int style, float spin, const copyimage::Anim& a, float gain) const
    {
        const Look& l = look_[static_cast<size_t>(style)];
        s.style      = style;
        s.time       = spin;
        s.count      = a.Shown();
        s.maxShown   = maxShown_;
        s.lostIdx    = a.LostIdx(lostTime_);
        s.lostA      = a.LostA(lostTime_);
        s.inA        = a.InA();
        const float o = a.OutFade(outTime_);
        s.outA       = 1.0f - o;
        s.outScale   = 1.0f + 0.12f * Ease(o);
        s.color      = kColorValues[l.color];
        s.size       = l.size;
        s.opacity    = l.opacity * gain;
        s.glow       = l.glow;
        s.depthMode  = depthMode_;
        s.crossfade  = crossfade_;
        s.inT        = a.InT();
        s.variant    = style == 1 ? wispVariant_ : style == 6 ? kanjiVariant_ : holtzTint_;
        s.variantSet = style == 6 ? kanjiSet_ : holtzShape_;
    }

    // Party members' Copy Image, from the buff icons the game shares for your party (alliance members and other
    // players send none). One WorldShadows each, in the party style, for members the game is drawing.
    void ShadowModule::FramePartyMembers(Context& ctx, float dt, float gain)
    {
        auto* mm    = ctx.core->GetMemoryManager();
        auto* ent   = mm->GetEntity();
        auto* party = mm->GetParty();
        for (uint32_t slot = 1; slot <= kOthers; ++slot)
        {
            Member& m = members_[slot - 1];
            const uint32_t id = party->GetMemberIsActive(slot) != 0 ? party->GetMemberServerId(slot) : 0;
            if (id != m.id || !party_ || partyStyle_ == 0)
                m = Member{id, {}}; // someone else in this slot, or turned off: start fresh
            if (id == 0 || !party_ || partyStyle_ == 0)
                continue;
            const auto ids = mod::MemberBuffs(ctx, slot, id);
            m.anim.Step(std::min(copyimage::Count(ids.begin(), ids.end()), maxShown_), dt);
            if (!m.anim.Showing(outTime_))
                continue;
            const uint32_t idx = party->GetMemberTargetIndex(slot);
            if (!Drawn(ent, idx) || ent->GetServerId(idx) != id)
                continue; // another zone (a stale index), out of range, or not drawn
            WorldShadows s;
            s.want = true;
            s.x = ent->GetLocalPositionX(idx), s.y = ent->GetLocalPositionZ(idx), s.z = ent->GetLocalPositionY(idx);
            const auto race = static_cast<uint8_t>(ent->GetRace(idx));
            s.height = RaceHeight(race) * fitH_[RaceGroup(race)];
            s.width  = fitW_[RaceGroup(race)];
            Dress(s, partyStyle_, partySpin_, m.anim, gain);
            s.depthMode = 2; // fully depth-tested: walls and other characters hide a member's shadows
            ctx.partyShadows.push_back(s);
        }
    }

    // K2: a shadow-absorb message on you while only Blink is up plays the Blink hit ripple (with Utsusemi up
    // the game uses Utsusemi first, and its count drop drives that animation instead).
    void ShadowModule::IncomingPacket(Context& ctx, uint16_t id, uint32_t size, const uint8_t* data)
    {
        if (id == 0x00A)
        {
            zoneAt_ = NowS(); // zoning re-sends the buffs: don't replay the cast flash
            return;
        }
        (void)size;
        if (id == 0x028 && data != nullptr && ctx.core != nullptr && ctx.action != nullptr)
        {
            // Your Utsusemi casts: category 8 start (24931; the spell in the first action's param) / interrupt (28787),
            // category 4 finish (the spell id): which tier made your shadows, and whether Ichi is on its way.
            const uint32_t me = ctx.core->GetMemoryManager()->GetParty()->GetMemberServerId(0);
            if (ctx.action->actor == me)
            {
                const uint32_t cat = ctx.action->category, act = ctx.action->paramWide;
                if (cat == 8)
                {
                    if (ctx.action->param == action::kStart && ctx.action->firstAction.param == 338)
                        ichiCasting_ = true, ichiDone_ = false, ichiStart_ = NowS();
                    else if (ctx.action->param == action::kInterrupted) // the 16-bit header param, as everywhere else
                        ichiCasting_ = false;
                }
                else if (cat == 4 && act >= 338 && act <= 340)
                {
                    shadowTier_  = static_cast<int>(act) - 337;
                    ichiCasting_ = false;
                }
            }
        }
        if (id != 0x028 || data == nullptr || ctx.action == nullptr || !blinkOn_ || !blinkRipple_ || phase_ == Blink::Off || phase_ == Blink::FadeOut)
            return;
        auto* party = ctx.core != nullptr && ctx.core->GetMemoryManager() != nullptr ? ctx.core->GetMemoryManager()->GetParty() : nullptr;
        const uint32_t me = party != nullptr ? party->GetMemberServerId(0) : 0;
        if (me == 0 || anim_.Shown() > 0)
            return;
        const action::Packet& p = *ctx.action;
        for (uint32_t t = 0; t < p.targetsDecoded; ++t)
        {
            const action::Target& tg = p.targets[t];
            for (uint32_t a = 0; a < tg.count; ++a)
                if (tg.id == me && p.ActionOf(tg, a).message == kAbsorbMsg)
                    rippleT_ = 0.0f;
        }
    }

    void ShadowModule::RenderSettings(Context& ctx, host::Gui* gui)
    {
        cfg::Grid g(gui, ctx);
        bool ch = false;
        switch (ctx.settingsSection)
        {
        default:
        case 0: // Style
        {
            int s = style_;
            if (g.Choice("Shadow display", kDesc[style_], s, kNames, kStyles))
                style_ = s, ch = true;
            if (g.Toggle("Preview", "While this window is open, cycle 4 -> 0 shadows every 1.5 s so you can try the styles outside combat.", preview_))
                previewAt_ = NowS();
            ch |= g.Toggle("Party members", "Also draw Copy Image on your party members. The game shares buffs only for your own party, so "
                                            "alliance members and other players can't be shown.", party_);
            if (party_)
            {
                int ps = partyStyle_;
                if (g.Choice("Party style", "How your party members' shadows look. Each style's colour and size are set under Look "
                                            "(pick that style for yourself to edit it).", ps, kNames, kStyles))
                    partyStyle_ = ps, ch = true;
            }
            break;
        }
        case 1: // Look
        {
            if (style_ == 0)
            {
                g.Info("Style", "Off. Pick a style under Style to change its look.");
                break;
            }
            Look& l = look_[static_cast<size_t>(style_)];
            g.Info("Editing", kNames[style_]);
            if (style_ == 1)
                ch |= g.Choice("Sprites", "Baked wisp art. White is tinted by the colour below; the others are already coloured.", wispVariant_, kWispNames, 4);
            if (style_ == 6)
            {
                ch |= g.Choice("Ink", "Ember is charcoal with a warm edge. Native matches the client's cast kanji. Indigo is violet ink. Unified is the Ember Glass set.", kanjiVariant_, kKanjiNames, 4);
                ch |= g.Choice("Glyphs", "Which characters orbit. Shinobi is the mixed set; Count shows the numerals.", kanjiSet_, kSetNames, 4);
            }
            else if (style_ == 7)
            {
                ch |= g.Choice("Shape", "Slabs hug the body. Diamond is the crystal, drawn with the shield facet texture.", holtzShape_, kShieldNames, 2);
                ch |= g.Choice("Tint", "Shield is the Holtzman blue. Amber is spice. White takes the colour below.", holtzTint_, kTintNames, 3);
            }
            {
                char lh[48], lw[48];
                ::sprintf_s(lh, "Height (%s)", kRaceNames[raceGroup_]);
                ::sprintf_s(lw, "Width (%s)", kRaceNames[raceGroup_]);
                ch |= g.Slider(lh, "Fits the effect to your character's race: 1.00 is the built-in height. Saved per race, so each of your characters keeps its own.", fitH_[raceGroup_], 0.5f, 2.0f, "%.2f");
                if (style_ == 7)
                    ch |= g.Slider(lw, "How far the shield sits from the body, per race. Raise it for a broad build.", fitW_[raceGroup_], 0.5f, 2.0f, "%.2f");
            }
            if (style_ != 6 && (style_ != 1 || wispVariant_ == 3) && (style_ != 7 || holtzTint_ == 2))
                ch |= g.Choice("Colour", "Main colour of this style.", l.color, kColorNames, kColors);
            ch |= g.Slider("Size", "Size around your character.", l.size, 0.5f, 2.0f, "%.2f");
            ch |= g.Slider("Opacity", "How strongly it draws.", l.opacity, 0.0f, 1.0f, "%.2f");
            if (style_ != 3 && style_ != 5) // rune ring and pips don't move
                ch |= g.Slider("Speed", "Spin / drift speed in radians per second.", l.speed, 0.0f, 2.0f, "%.2f");
            ch |= g.Toggle("Glow", "Soft glow around the lines and lit shapes.", l.glow);
            break;
        }
        case 2: // Behaviour
        {
            ch |= g.Slider("Lost flash", "How long a shadow flashes when it absorbs a hit (seconds).", lostTime_, 0.1f, 2.0f, "%.2f");
            ch |= g.Slider("Fade out", "How long the effect fades after the last shadow goes (seconds).", outTime_, 0.1f, 3.0f, "%.2f");
            ch |= g.Slider("Max shown", "Shadow slots drawn. The game reports 4 for four or more (Utsusemi: San).", maxShown_, 3, 6);
            ch |= g.Toggle("Ichi resets shadows", "Utsusemi: Ichi can't replace shadows from Ni or San (it lands with no effect). With this on, "
                                                  "the old shadows are cancelled late in an Ichi cast so Ichi always lands. Not done over Ichi's own "
                                                  "shadows, which it replaces anyway.", ichiReset_);
            if (ichiReset_)
            {
                float pctv = ichiAt_ * 100.0f;
                if (g.Slider("Cancel at", "How far into the Ichi cast the old shadows go (percent). Later keeps them longer; too late and the "
                                          "cancel may reach the server after Ichi has landed.", pctv, 40.0f, 95.0f, "%.0f%%"))
                    ichiAt_ = pctv / 100.0f, ch = true;
            }
            ch |= g.Toggle("Hide in first person", "Don't draw shadows or Blink while the camera is in your character's head.", hideFirstPerson_);
            ch |= g.Toggle("Quiet in combat", "Ease the shadow effect to 60% while you are engaged. The interface stays at full strength.", combatQuiet_);
            ch |= g.Slider("World strength", "Strength of the shadow effect around your character. 1 is full; 0.75 is the unified default.", worldGain_, 0.3f, 1.0f, "%.2f");
            break;
        }
        case 3: // Blink
        {
            ch |= g.Toggle("Shimmer", "Blink as a shimmer of motes around you: they condense when you cast it, ripple when it absorbs a hit and dissipate when it wears off.", blinkOn_);
            ch |= g.Choice("Colour", "Colour of the motes and veil.", blinkColor_, kColorNames, kColors);
            ch |= g.Slider("Opacity", "How strongly it draws.", blinkOpacity_, 0.0f, 1.0f, "%.2f");
            ch |= g.Slider("Size", "Size around your character.", blinkSize_, 0.5f, 2.0f, "%.2f");
            ch |= g.Slider("Motes", "Number of motes.", blinkMotes_, 50, 300);
            ch |= g.Slider("Speed", "Drift and twinkle speed.", blinkSpeed_, 0.0f, 3.0f, "%.2f");
            ch |= g.Toggle("Flash on cast", "Motes condense onto you with a soft flash when Blink goes up.", blinkFlashOnCast_);
            ch |= g.Toggle("Hit ripple", "The motes push outward and brighten when Blink absorbs a hit.", blinkRipple_);
            ch |= g.Slider("Fade out", "How long Blink takes to dissipate when it wears off (seconds).", blinkFadeOut_, 0.2f, 3.0f, "%.2f");
            if (g.Toggle("Preview", "Cycle cast -> active -> hit -> wear-off every 6 s so you can see it outside combat.", blinkPreview_))
                blinkPreviewAt_ = NowS(), previewBlinkUp_ = false;
            break;
        }
        case 4: // Layering
        {
            ch |= g.Choice("Draw over character",
                "Always on top: everything draws over your character. Depth split: the parts in front of you draw over your character and the "
                "parts behind are hidden by it. Fully depth-tested: the 3D scene decides everything.",
                depthMode_, kDepthNames, 3);
            if (depthMode_ == 1)
                ch |= g.Slider("Crossfade", "Width of the blend at your sides, as a share of the effect's radius.", crossfade_, 0.02f, 0.6f, "%.2f");
            ch |= g.Choice("Blink with Utsusemi", "When both are up: dim the Blink shimmer to half, hide it, or show both in full.", whenUtsusemi_, kWhenNames, 3);
            break;
        }
        }
        if (ch)
            ctx.MarkDirty();
    }

    auto ShadowModule::Command(Context& ctx, const std::vector<std::string>& args) -> bool
    {
        const std::string sub = args.empty() ? std::string() : ui::Lower(args[0]);
        const std::string a1  = args.size() > 1 ? ui::Lower(args[1]) : std::string();
        if (sub == "ichi")
        {
            ichiReset_ = ui::OnOff(a1, ichiReset_);
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: Ichi reset ") + (ichiReset_ ? "on (Ichi cancels Ni / San shadows late in its cast)." : "off."));
            return true;
        }
        if (sub == "style" && !a1.empty())
        {
            const int i = a1 == "off" ? 0 : KeyIndex(a1, kKeys, kStyles, -1);
            if (i < 0)
            {
                ctx.Print("FarplaneUI shadows: styles are none, wisps, diamond, runering, smoke, pips, kanji, holtzman.");
                return true;
            }
            style_ = i;
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: ") + kNames[i] + ".");
            return true;
        }
        // party [on|off|<style>]: party members' shadows; a style also turns them on.
        if (sub == "party")
        {
            if (a1 == "on" || a1 == "off" || a1.empty())
                party_ = ui::OnOff(a1, party_);
            else if (const int i = KeyIndex(a1, kKeys, kStyles, -1); i > 0)
                partyStyle_ = i, party_ = true;
            else
            {
                ctx.Print("FarplaneUI shadows: /fpui shadows party [on|off|wisps|diamond|runering|smoke|pips|kanji|holtzman].");
                return true;
            }
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: party members ") + (party_ ? std::string("on, ") + kNames[partyStyle_] + "." : std::string("off.")));
            return true;
        }
        if (sub == "depth" || sub == "over")
        {
            int i = KeyIndex(a1, kDepthKeys, 3, -1);
            if (sub == "over")
                i = a1 == "off" ? 1 : 0; // older command: on = always on top, off = depth split
            if (i < 0)
            {
                ctx.Print("FarplaneUI shadows: /fpui shadows depth ontop|split|depth");
                return true;
            }
            depthMode_ = i;
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: draw over character = ") + kDepthNames[i] + ".");
            return true;
        }
        if (sub == "blink")
        {
            if (a1 == "preview")
            {
                blinkPreview_ = !blinkPreview_, blinkPreviewAt_ = NowS(), previewBlinkUp_ = false;
                ctx.Print(blinkPreview_ ? "FarplaneUI Blink: preview on (/fpui shadows blink preview again to stop)." : "FarplaneUI Blink: preview off.");
                return true;
            }
            blinkOn_ = ui::OnOff(a1, blinkOn_);
            ctx.MarkDirty();
            ctx.Print(blinkOn_ ? "FarplaneUI Blink: shimmer on." : "FarplaneUI Blink: shimmer off.");
            return true;
        }
        if (sub == "kanji")
        {
            const std::string a2 = args.size() > 2 ? ui::Lower(args[2]) : std::string();
            if (a1 == "set")
            {
                const int i = KeyIndex(a2, kSetKeys, 4, -1);
                if (i < 0)
                {
                    ctx.Print("FarplaneUI shadows: /fpui shadows kanji set shinobi|kage|count|bunshin");
                    return true;
                }
                kanjiSet_ = i;
                style_    = 6;
            }
            else if (a1 == "variant" || KeyIndex(a1, kKanjiKeys, 4, -1) >= 0)
            {
                const std::string key = a1 == "variant" ? a2 : a1;
                const int i           = KeyIndex(key, kKanjiKeys, 4, -1);
                if (i < 0)
                {
                    ctx.Print("FarplaneUI shadows: /fpui shadows kanji variant ember|native|indigo|unified");
                    return true;
                }
                kanjiVariant_ = i;
                style_        = 6;
            }
            else
            {
                ctx.Print("FarplaneUI shadows: /fpui shadows kanji variant ember|native|indigo|unified | set shinobi|kage|count|bunshin");
                return true;
            }
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: kanji ") + kKanjiNames[kanjiVariant_] + ", set " + kSetNames[kanjiSet_] + ".");
            return true;
        }
        if (sub == "wisps")
        {
            const std::string key = a1 == "variant" ? (args.size() > 2 ? ui::Lower(args[2]) : std::string()) : a1;
            const int i           = KeyIndex(key, kWispKeys, 4, -1);
            if (i < 0)
            {
                ctx.Print("FarplaneUI shadows: /fpui shadows wisps variant violet|ember|teal|white");
                return true;
            }
            wispVariant_ = i;
            style_       = 1;
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: wisps ") + kWispNames[i] + ".");
            return true;
        }
        if (sub == "holtzman")
        {
            auto tintWord = [](std::string v) {
                if (v == "shield")
                    v = "blue";
                return v;
            };
            int shape = a1.empty() ? holtzShape_ : KeyIndex(a1, kShieldKeys, 2, -1);
            int tint  = holtzTint_;
            if (args.size() > 2)
                tint = KeyIndex(tintWord(ui::Lower(args[2])), kTintKeys, 3, -1);
            else if (shape < 0)
            {
                tint  = KeyIndex(tintWord(a1), kTintKeys, 3, -1);
                shape = holtzShape_;
            }
            if (shape < 0 || tint < 0)
            {
                ctx.Print("FarplaneUI shadows: /fpui shadows holtzman <slabs|diamond> [shield|amber|white]");
                return true;
            }
            holtzShape_ = shape;
            holtzTint_  = tint;
            style_      = 7;
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: Holtzman ") + kShieldNames[shape] + ", " + kTintNames[tint] + ".");
            return true;
        }
        if (sub == "fit")
        {
            // /fpui shadows fit                      : what the effect is sized from
            // /fpui shadows fit <height> [width]     : set this race's fit (0.5-2.0; 1 = built-in)
            // /fpui shadows fit reset                : this race back to 1 / 1
            const int r = raceGroup_;
            float h = 0, w = 0;
            if (a1 == "reset")
                fitH_[r] = fitW_[r] = 1.0f;
            else if (!a1.empty())
            {
                if (!ui::ParseFloat(a1, h) || (args.size() > 2 && !ui::ParseFloat(args[2], w)))
                {
                    ctx.Print("FarplaneUI shadows: /fpui shadows fit [<height 0.5-2> [width 0.5-2]] | fit reset");
                    return true;
                }
                fitH_[r] = std::clamp(h, 0.5f, 2.0f);
                if (args.size() > 2)
                    fitW_[r] = std::clamp(w, 0.5f, 2.0f);
            }
            if (!a1.empty())
                ctx.MarkDirty();
            char b[224]{};
            ::sprintf_s(b, "FarplaneUI shadows: race id %d (%s), model size %.2f. Effect height %.2f yalms (built-in %.2f x fit %.2f), shield width x%.2f.",
                race_, kRaceNames[r], modelSize_, RaceHeight(static_cast<uint8_t>(race_)) * fitH_[r], RaceHeight(static_cast<uint8_t>(race_)), fitH_[r], fitW_[r]);
            ctx.Print(b);
            return true;
        }
        if (sub == "quiet")
        {
            combatQuiet_ = ui::OnOff(a1, combatQuiet_);
            ctx.MarkDirty();
            ctx.Print(std::string("FarplaneUI shadows: combat quiet ") + (combatQuiet_ ? "on." : "off."));
            return true;
        }
        if (sub == "gain")
        {
            float g = 0;
            if (a1.empty() || !ui::ParseFloat(a1, g))
            {
                ctx.Print("FarplaneUI shadows: /fpui style gain <0.3-1.0>");
                return true;
            }
            worldGain_ = std::clamp(g, 0.3f, 1.0f);
            ctx.MarkDirty();
            char b[96]{};
            ::sprintf_s(b, "FarplaneUI shadows: world strength %.2f.", worldGain_);
            ctx.Print(b);
            return true;
        }
        if (sub == "preview")
        {
            int n = -1;
            if (args.size() > 1 && ui::ParseInt(args[1], n))
                previewCount_ = std::clamp(n, 0, 6);
            else
                previewCount_ = -1;
            ctx.Print(previewCount_ >= 0 ? "FarplaneUI shadows: previewing " + std::to_string(previewCount_) + " (/fpui shadows preview to stop)."
                                         : std::string("FarplaneUI shadows: preview off."));
            return true;
        }
        char gain[16]{};
        ::sprintf_s(gain, "%.2f", worldGain_);
        ctx.Print(std::string("FarplaneUI shadows: ") + kNames[style_] + ", party " + (party_ ? kNames[partyStyle_] : "off") + ", depth " + kDepthKeys[depthMode_] + ", Blink " + (blinkOn_ ? "on" : "off") +
                  ", quiet " + (combatQuiet_ ? "on" : "off") + ", gain " + gain +
                  ". /fpui shadows (or /fpui style) style <none|wisps|diamond|runering|smoke|pips|kanji|holtzman> | party [on|off|<style>] | kanji <ember|native|indigo|unified> | wisps <violet|ember|teal|white> | holtzman <slabs|diamond> [shield|amber|white] | fit [<height> [width]] | fit reset | quiet [on|off] | gain <0.3-1> | depth <ontop|split|depth> | blink [on|off|preview] | preview <0-6>.");
        return true;
    }
} // namespace farplaneui
