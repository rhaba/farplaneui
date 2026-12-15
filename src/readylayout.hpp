/**
 * Farplane UI - Ready Check popout layout (READYCHECK.md, Prompt I) and its command words. Pure: no ImGui, no Ashita,
 * so tools/test_readylayout.cpp checks it headless. Rect is the caller's (farplaneui::Rect in the plugin).
 *
 * Every size is a 1080p logical px. k = screenH / 1080; every piece is floored once here, and the module draws and
 * hit-tests the same Rect. The window height is the sum of the floored pieces, so nothing drifts by a pixel.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace farplaneui::ready
{
    struct Tokens
    {
        float winW{320}, pad{16}, headH{48}, radius{8};
        float closeSize{28}, closeRight{14}, chipH{24}, chipGap{8};
        float promptGap{8}, promptH{22}, tallyGap{6}, tallyH{28}, listGap{8}, rowH{28};
        float voteGap{10}, btn{44}, btnGap{20}, labelGap{4}, labelH{16}, bottom{16};
        float nameX{16}, nameW{112}, jobX{136}, jobW{36}, stateX{184}, icon{16}, iconGap{6};
        float fTitle{15}, fBody{13}, fJob{12}, fState{12}, fTally{12}, fNum{15}, fChip{14}, fLabel{11}, titleTrack{1.6f};
    };
    inline constexpr Tokens kTok{};

    // Rows shown without scrolling: the whole party (1-6); an alliance shows 12 and scrolls past that.
    inline auto VisibleRows(int members) -> int { return members <= 6 ? std::max(1, members) : std::min(members, 12); }

    template<class Rect>
    struct Layout
    {
        Rect win, head, close, prompt, tally[3], list, voteUp, voteDown, labelUp, labelDown;
        float rowH{0}, nameX{0}, nameW{0}, jobX{0}, jobW{0}, stateX{0}; // row columns, absolute x
    };

    // The popout at (x, y) for `rows` visible rows.
    template<class Rect>
    auto MakeLayout(float k, float x, float y, int rows) -> Layout<Rect>
    {
        const Tokens& t = kTok;
        auto F          = [k](float v) { return std::floor(v * k); };
        auto R          = [](float rx, float ry, float rw, float rh) {
            Rect r;
            r.x = std::floor(rx), r.y = std::floor(ry), r.w = std::floor(rw), r.h = std::floor(rh);
            return r;
        };
        Layout<Rect> L{};
        x = std::floor(x), y = std::floor(y);
        const float w = F(t.winW), pad = F(t.pad);
        L.head  = R(x, y, w, F(t.headH));
        const float cs = std::max(24.0f, F(t.closeSize)); // never under 24 px, even below 1080p
        L.close = R(x + w - F(t.closeRight) - cs, y + std::floor((L.head.h - cs) * 0.5f), cs, cs);
        float cy = y + L.head.h + F(t.promptGap);
        L.prompt = R(x + pad, cy, w - pad * 2.0f, F(t.promptH));
        cy += L.prompt.h + F(t.tallyGap);
        const float tw = std::floor((w - pad * 2.0f) / 3.0f);
        for (int i = 0; i < 3; ++i)
            L.tally[i] = R(x + pad + tw * static_cast<float>(i), cy, tw, F(t.tallyH));
        cy += F(t.tallyH) + F(t.listGap);
        L.rowH = F(t.rowH);
        L.list = R(x, cy, w, L.rowH * static_cast<float>(std::max(1, rows)));
        L.nameX = x + F(t.nameX), L.nameW = F(t.nameW), L.jobX = x + F(t.jobX), L.jobW = F(t.jobW), L.stateX = x + F(t.stateX);
        cy += L.list.h + F(t.voteGap);
        const float btn = F(t.btn), bx = std::floor(x + (w - (btn * 2.0f + F(t.btnGap))) * 0.5f);
        L.voteUp   = R(bx, cy, btn, btn);
        L.voteDown = R(bx + btn + F(t.btnGap), cy, btn, btn);
        cy += btn + F(t.labelGap);
        L.labelUp   = R(L.voteUp.x - F(20), cy, btn + F(40), F(t.labelH));
        L.labelDown = R(L.voteDown.x - F(20), cy, btn + F(40), F(t.labelH));
        cy += L.labelUp.h + F(t.bottom);
        L.win = R(x, y, w, cy - y);
        return L;
    }

    // The baked size to draw for a slot `target` px across: the largest of `sizes` (ascending) that fits, else the
    // smallest. Textures are drawn at their own size, centred, never stretched.
    template<size_t N>
    auto PickSize(float target, const int (&sizes)[N]) -> int
    {
        int best = sizes[0];
        for (const int s : sizes)
            if (static_cast<float>(s) <= target + 0.5f)
                best = s;
        return best;
    }

    // /readycheck, /fpui readycheck and /fpui ready words. No word: start a check.
    enum class Verb { Start, Up, Down, Close, Test, Reset, Unknown };
    inline auto ParseVerb(const std::string& lower) -> Verb
    {
        if (lower.empty() || lower == "start" || lower == "check")
            return Verb::Start;
        if (lower == "up" || lower == "yes" || lower == "ready" || lower == "y")
            return Verb::Up;
        if (lower == "down" || lower == "no" || lower == "notready" || lower == "not" || lower == "n")
            return Verb::Down;
        if (lower == "close" || lower == "hide")
            return Verb::Close;
        if (lower == "test")
            return Verb::Test;
        if (lower == "reset")
            return Verb::Reset;
        return Verb::Unknown;
    }
} // namespace farplaneui::ready
