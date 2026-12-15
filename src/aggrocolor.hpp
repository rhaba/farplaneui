#pragma once

// What a monster will do about you, and the colour that says so. Shared by the nameplates, the target ring and the
// test (tools/test_aggrocolor.cpp). Header only, no Ashita types.
//
// The "too weak to attack you" rule is the server's, read from Phoenix (phoenixffxi/Phoenix, GPL-3.0, commit
// 978502097031e587dbc618392cc8b868e3cbe3ab):
//   src/map/zone_entities.cpp:881   validAggro = CheckMob(PChar->GetMLevel(), mob) > TooWeak || PChar->isSitting()
//                                                || mob has MobMod::AlwaysAggro
//   src/map/utils/charutils.cpp:4388  CheckMob: TooWeak when the base exp is 0, or below the lowest /check step
//                                     (60, scripts/globals/exp_difficulty_curve.lua) unless the base exp is at least
//                                     1 and the mob is level 56 or higher ("Incredibly Easy Prey" still aggroes).
//   src/map/utils/charutils.cpp:4430  GetBaseExp: row (mob - you + 44) clamped to 0..59, column (you - 1) / 5, your
//                                     level capped at 99, of the table in scripts/data/experience_table.lua.
// So it is not a fixed level gap: at 75 a level 55 mob still aggroes and a 54 does not; at 99 anything 56 or up does.

#include <algorithm>
#include <cstdint>

namespace farplaneui::aggro
{
    // scripts/data/experience_table.lua, rows for level difference -44 (first) to +15 (last), columns for your level
    // in steps of five (1-5, 6-10, ... 96-100).
    constexpr int kExpRows = 60, kExpColumns = 20, kRowOfEvenLevel = 44;
    constexpr uint16_t kBaseExp[kExpRows][kExpColumns] = {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},                    // -44
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 14, 14, 14, 14, 14},               // -43
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 15, 15, 15, 15},               // -42
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 16, 16, 16, 16},               // -41
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 17, 17, 17, 17, 17},               // -40
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 18, 18, 18, 18, 18},               // -39
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 19, 19, 19, 19, 19},               // -38
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 20, 20, 20, 20, 20},               // -37
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 22, 22, 22, 22, 22},               // -36
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 24, 24, 24, 24, 24},               // -35
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 26, 26, 26, 26, 26},               // -34
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 28, 28, 28, 28, 28},               // -33
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 30, 30, 30, 30, 30},               // -32
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 32, 32, 32, 32},               // -31
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 34, 34, 34, 34, 34},               // -30
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 36, 36, 36, 36, 36},               // -29
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 38, 38, 38, 38, 38},               // -28
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 40, 40, 40, 40, 40},               // -27
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 42, 42, 42, 42, 42},               // -26
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 45, 45, 45, 45, 45},               // -25
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 48, 48, 48, 48, 48},               // -24
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50},               // -23
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 55, 55, 55, 55, 55},               // -22
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 60, 60, 60, 60},               // -21
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 70, 70, 70, 70, 70},              // -20
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 80, 80, 80, 80, 80, 80},              // -19
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 90, 90, 90, 90, 90, 90},             // -18
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 80, 100, 100, 100, 100, 100, 100},      // -17
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 80, 80, 100, 106, 106, 106, 106, 106, 106},    // -16
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 80, 90, 100, 106, 112, 112, 112, 112, 112, 112},  // -15
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 60, 90, 100, 106, 112, 120, 120, 120, 120, 120, 120}, // -14
        {0, 0, 0, 0, 0, 0, 0, 0, 60, 80, 100, 106, 112, 120, 126, 126, 126, 126, 126, 126}, // -13
        {0, 0, 0, 0, 0, 0, 0, 60, 80, 100, 110, 112, 120, 126, 132, 132, 132, 132, 132, 132}, // -12
        {0, 0, 0, 0, 0, 0, 60, 80, 100, 110, 120, 120, 126, 132, 140, 140, 140, 140, 140, 140}, // -11
        {0, 0, 0, 0, 80, 80, 80, 100, 110, 120, 126, 126, 132, 140, 145, 145, 145, 145, 145, 145}, // -10
        {0, 0, 80, 80, 80, 80, 100, 110, 120, 126, 132, 132, 140, 144, 150, 150, 150, 150, 150, 150}, // -9
        {0, 60, 90, 90, 100, 100, 110, 120, 130, 132, 140, 140, 146, 150, 155, 155, 155, 155, 155, 155}, // -8
        {0, 80, 110, 110, 110, 110, 120, 130, 140, 140, 146, 146, 152, 154, 160, 160, 160, 160, 160, 160}, // -7
        {100, 100, 120, 120, 120, 120, 130, 140, 146, 146, 152, 152, 160, 160, 166, 166, 166, 166, 166, 166}, // -6
        {120, 120, 130, 130, 130, 130, 140, 146, 152, 152, 160, 160, 166, 166, 172, 172, 172, 172, 172, 172}, // -5
        {130, 130, 140, 140, 140, 140, 150, 152, 160, 160, 170, 170, 172, 172, 180, 180, 180, 180, 180, 180}, // -4
        {140, 140, 150, 150, 150, 150, 160, 160, 170, 170, 180, 180, 180, 180, 184, 184, 184, 184, 184, 185}, // -3
        {160, 160, 160, 160, 160, 160, 172, 172, 180, 180, 186, 186, 186, 186, 190, 190, 190, 190, 190, 190}, // -2
        {180, 180, 180, 180, 180, 180, 186, 192, 192, 192, 192, 192, 192, 192, 195, 195, 195, 195, 195, 195}, // -1
        {200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200, 200}, // 0
        {220, 220, 220, 220, 220, 220, 225, 225, 225, 225, 225, 230, 230, 230, 230, 240, 240, 240, 240, 300}, // +1
        {240, 240, 240, 240, 240, 240, 250, 250, 250, 250, 250, 260, 260, 260, 260, 280, 280, 280, 280, 400}, // +2
        {260, 260, 260, 260, 260, 260, 300, 300, 300, 300, 300, 300, 300, 300, 300, 320, 320, 320, 320, 500}, // +3
        {310, 310, 310, 310, 310, 310, 300, 300, 300, 310, 280, 280, 280, 280, 260, 260, 240, 240, 240, 600}, // +4
        {350, 350, 350, 350, 350, 350, 400, 400, 400, 340, 310, 280, 280, 280, 280, 260, 260, 260, 260, 700}, // +5
        {450, 450, 450, 450, 450, 450, 450, 450, 450, 400, 370, 330, 320, 320, 320, 300, 300, 300, 300, 800}, // +6
        {550, 550, 550, 550, 550, 550, 500, 500, 500, 470, 430, 380, 360, 360, 360, 340, 340, 340, 340, 900}, // +7
        {600, 600, 600, 600, 600, 600, 550, 550, 550, 530, 480, 430, 400, 400, 400, 380, 380, 380, 380, 1000}, // +8
        {720, 720, 720, 720, 720, 720, 600, 600, 600, 600, 530, 480, 440, 440, 440, 400, 400, 400, 400, 1100}, // +9
        {580, 580, 580, 580, 580, 580, 530, 530, 530, 530, 530, 530, 480, 480, 480, 480, 480, 480, 480, 1200}, // +10
        {630, 630, 630, 630, 630, 630, 580, 580, 580, 580, 580, 580, 530, 530, 530, 530, 530, 530, 530, 1300}, // +11
        {720, 720, 720, 720, 720, 720, 630, 630, 630, 630, 630, 630, 580, 580, 580, 580, 580, 580, 580, 1400}, // +12
        {800, 800, 800, 800, 800, 800, 720, 720, 720, 720, 720, 720, 630, 630, 630, 630, 630, 630, 630, 1500}, // +13
        {800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 720, 720, 720, 720, 720, 720, 720, 1500}, // +14
        {800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 800, 1500}, // +15
    };
    // The lowest /check step ("Easy Prey"); below it a mob is too weak unless the Incredibly Easy Prey rule saves it.
    constexpr int kEasyPreyExp = 60;
    // xi.expDifficultyCurve: a mob of this level or higher that gives at least this much exp is still a threat.
    constexpr int kIncrediblyEasyPreyLevel = 56, kIncrediblyEasyPreyExp = 1;
    constexpr int kMaxPlayerLevel = 99;

    // charutils::GetBaseExp. 0 when your level is unknown (0 or less).
    constexpr auto BaseExp(int playerLevel, int mobLevel) -> int
    {
        if (playerLevel <= 0)
            return 0;
        playerLevel   = std::min(playerLevel, kMaxPlayerLevel);
        const int row = std::clamp(mobLevel - playerLevel + kRowOfEvenLevel, 0, kExpRows - 1);
        return kBaseExp[row][(playerLevel - 1) / 5];
    }

    // charutils::CheckMob == TooWeak: the server's aggro check skips you. An unknown level (0) is never too weak, so a
    // nameplate errs towards "will attack".
    constexpr auto TooWeak(int playerLevel, int mobLevel) -> bool
    {
        if (playerLevel <= 0 || mobLevel <= 0)
            return false;
        const int exp = BaseExp(playerLevel, mobLevel);
        if (exp >= kEasyPreyExp)
            return false;
        return !(exp >= kIncrediblyEasyPreyExp && mobLevel >= kIncrediblyEasyPreyLevel);
    }

    // The /check rating (Phoenix charutils::CheckMob and scripts/globals/exp_difficulty_curve.lua, commit 9785020): the base
    // exp against thresholds 400 / 350 / 220 / 200 / 160 / 60; below 60 Too Weak, except a mob of level 56+ worth at
    // least 1 exp, which is Incredibly Easy Prey.
    enum class Con : uint8_t
    {
        Unknown,
        TooWeak,
        IncrediblyEasyPrey,
        EasyPrey,
        DecentChallenge,
        EvenMatch,
        Tough,
        VeryTough,
        IncrediblyTough,
    };
    constexpr auto ConOf(int playerLevel, int mobLevel) -> Con
    {
        if (playerLevel <= 0 || mobLevel <= 0)
            return Con::Unknown;
        const int exp = BaseExp(playerLevel, mobLevel);
        if (exp >= 400)
            return Con::IncrediblyTough;
        if (exp >= 350)
            return Con::VeryTough;
        if (exp >= 220)
            return Con::Tough;
        if (exp >= 200)
            return Con::EvenMatch;
        if (exp >= 160)
            return Con::DecentChallenge;
        if (exp >= kEasyPreyExp)
            return Con::EasyPrey;
        if (exp >= kIncrediblyEasyPreyExp && mobLevel >= kIncrediblyEasyPreyLevel)
            return Con::IncrediblyEasyPrey;
        return Con::TooWeak;
    }
    // Upper case, for the plate's level line.
    constexpr auto ConName(Con c) -> const char*
    {
        switch (c)
        {
        case Con::TooWeak: return "TOO WEAK";
        case Con::IncrediblyEasyPrey: return "INCREDIBLY EASY PREY";
        case Con::EasyPrey: return "EASY PREY";
        case Con::DecentChallenge: return "DECENT CHALLENGE";
        case Con::EvenMatch: return "EVEN MATCH";
        case Con::Tough: return "TOUGH";
        case Con::VeryTough: return "VERY TOUGH";
        case Con::IncrediblyTough: return "INCREDIBLY TOUGH";
        case Con::Unknown: break;
        }
        return "";
    }
    // 0xRRGGBBAA, the Ember Glow con legend (glow pack np_glow_1080.png).
    constexpr auto ConColor(Con c) -> uint32_t
    {
        switch (c)
        {
        case Con::TooWeak: return 0x8a8478ff;
        case Con::IncrediblyEasyPrey: return 0x86a6c4ff;
        case Con::EasyPrey: return 0x6fa8e8ff;
        case Con::DecentChallenge: return 0x7cc98aff;
        case Con::EvenMatch: return 0xf3e9d8ff;
        case Con::Tough: return 0xf2c45aff;
        case Con::VeryTough: return 0xf08a3cff;
        case Con::IncrediblyTough: return 0xe5604aff;
        case Con::Unknown: break;
        }
        return 0xa9a39aff;
    }

    // How a monster notices you (the mob data's detection flags), as MobFacts::detect bits.
    enum Detect : uint16_t
    {
        kSight = 1, kSound = 2, kScent = 4, kBlood = 8, kMagic = 16, kJa = 32, kTrueSight = 64, kLink = 128,
    };

    // What our data says about one monster.
    struct MobFacts
    {
        bool known{false};       // found in the zone's mob data
        bool aggressive{false};  // aggroes at all (mobdb's Aggro)
        bool notorious{false};   // an NM
        bool placeholder{false}; // a placeholder (or lottery spawn) for an NM
        bool links{false}, trueSight{false}; // shown as a mark; not part of the colour
        uint16_t detect{0}; // Detect bits (how it notices you), for the plate's glyph row
        int minLevel{0}, maxLevel{0}; // 0: unknown
    };

    // Grey not in our data, red will attack you, green won't, orange an NM that will, gold an NM that won't,
    // purple a placeholder.
    enum class Stance : uint8_t
    {
        Unknown,
        Attacks,
        Ignores,
        NmAttacks,
        NmIgnores,
        Placeholder,
    };

    // Resting (or sitting) cancels "too weak" on the server: validAggro is true for a sitting player whatever the level.
    // A level range uses its top: if the strongest it can be is too weak, none of them will attack.
    constexpr auto Classify(const MobFacts& mob, int playerLevel, bool playerSitting) -> Stance
    {
        if (!mob.known)
            return Stance::Unknown;
        const bool weak    = !playerSitting && TooWeak(playerLevel, mob.maxLevel);
        const bool attacks = mob.aggressive && !weak;
        if (mob.notorious)
            return attacks ? Stance::NmAttacks : Stance::NmIgnores;
        if (mob.placeholder)
            return Stance::Placeholder;
        return attacks ? Stance::Attacks : Stance::Ignores;
    }

    // 0xRRGGBBAA, for ember::Hex.
    constexpr auto ColorOf(Stance s) -> uint32_t
    {
        switch (s)
        {
        case Stance::Attacks: return 0xe5604aff;
        case Stance::Ignores: return 0x7cc98aff;
        case Stance::NmAttacks: return 0xf08a3cff;
        case Stance::NmIgnores: return 0xf2c45aff;
        case Stance::Placeholder: return 0xb48ae6ff;
        case Stance::Unknown: break;
        }
        return 0xa9a39aff;
    }
} // namespace farplaneui::aggro
