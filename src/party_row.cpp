/**
 * Party and alliance row. Geometry matches PARTY_FIX.md / DrawPartyRow.
 * Drawn with host::Gui widgets. Ashita does not export ImDrawList methods.
 */
#include "ember_style.h"
#include "ember.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace farplaneui::ember::style {
namespace {

auto ToRgba(ImU32 c) -> Rgba
{
    return Rgba{static_cast<float>((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
        static_cast<float>((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f, static_cast<float>((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f};
}

void Flat(host::Gui* gui, const ImVec2& pos, const ImVec2& size, const Rgba& fill, float radius, int id)
{
    if (gui == nullptr || size.x < 1.0f || size.y < 1.0f)
        return;
    const ImVec2 keep = gui->GetCursorScreenPos();
    gui->PushID(id);
    gui->PushStyleVar(ImGuiStyleVar_FrameRounding, radius);
    gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(fill));
    gui->PushStyleColor(ImGuiCol_Border, ToVec4(Rgba{0, 0, 0, 0}));
    gui->PushStyleColor(ImGuiCol_PlotHistogram, ToVec4(fill));
    gui->SetCursorScreenPos(pos);
    gui->ProgressBar(1.0f, size, "##");
    gui->PopStyleColor(3);
    gui->PopStyleVar(2);
    gui->PopID();
    gui->SetCursorScreenPos(keep);
}

void Bar(host::Gui* gui, const ImVec2& pos, const ImVec2& size, float frac, ImU32 fill, int id)
{
    if (gui == nullptr || size.x < 1.0f || size.y < 1.0f)
        return;
    frac = std::clamp(frac, 0.0f, 1.0f);
    const float radius = size.y * 0.5f;
    const Rgba track   = ToRgba(kTrack);
    const Rgba edge    = ToRgba(WithAlpha(Alloy(0.40f), 0.25f));
    const ImVec2 keep  = gui->GetCursorScreenPos();
    gui->PushID(id);
    gui->PushStyleVar(ImGuiStyleVar_FrameRounding, radius);
    gui->PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    gui->PushStyleColor(ImGuiCol_FrameBg, ToVec4(track));
    gui->PushStyleColor(ImGuiCol_Border, ToVec4(edge));
    gui->PushStyleColor(ImGuiCol_PlotHistogram, ToVec4(ToRgba(fill)));
    gui->SetCursorScreenPos(pos);
    gui->ProgressBar(frac, size, "##");
    gui->PopStyleColor(3);
    gui->PopStyleVar(2);
    gui->PopID();
    gui->SetCursorScreenPos(keep);
}

void Anchored(host::Gui* gui, ImFont* font, float px, const ImVec2& pos, const char* text, ImU32 col, const char* anchor, bool shadow)
{
    if (gui == nullptr || text == nullptr || text[0] == '\0')
        return;
    gui->PushFont(font, px);
    const ImVec2 sz = gui->CalcTextSize(text);
    float x = pos.x;
    float y = pos.y;
    const char h = anchor != nullptr && anchor[0] != '\0' ? anchor[0] : 'l';
    const char v = anchor != nullptr && anchor[1] != '\0' ? anchor[1] : 'a';
    if (h == 'r')
        x -= sz.x;
    else if (h == 'm')
        x -= sz.x * 0.5f;
    if (v == 'm')
        y -= sz.y * 0.5f;
    else if (v == 's')
        y -= sz.y;
    if (shadow)
        ember::Text(gui, ImVec2(x, y + 0.8f), ToRgba(RGBA(0, 0, 0, 210)), text);
    ember::Text(gui, ImVec2(x, y), ToRgba(col), text);
    gui->PopFont();
}

void LeaderMark(host::Gui* gui, const ImVec2& c, float r, int id)
{
    if (r < 1.0f)
        return;
    Flat(gui, ImVec2(c.x - r, c.y - r), ImVec2(r * 2.0f, r * 2.0f), ToRgba(Alloy(0.90f)), r, id);
}

} // namespace

const char* Fmt(char* buf, int bufN, int value)
{
    if (buf == nullptr || bufN < 2)
        return "";
    const bool neg = value < 0;
    unsigned v     = neg ? static_cast<unsigned>(-value) : static_cast<unsigned>(value);
    char tmp[32];
    int n = 0;
    do
    {
        tmp[n++] = static_cast<char>('0' + (v % 10));
        v /= 10;
        if (v != 0 && (n % 4) == 3 && n < 30)
            tmp[n++] = ',';
    } while (v != 0 && n < 30);
    int o = 0;
    if (neg && o + 1 < bufN)
        buf[o++] = '-';
    while (n > 0 && o + 1 < bufN)
        buf[o++] = tmp[--n];
    buf[o] = '\0';
    return buf;
}

PartyAreaLayout LayoutPartyArea(ImVec2 moduleA, ImVec2 moduleB, float scale)
{
    const float S = scale > 0.0f ? scale : 1.0f;
    PartyAreaLayout a;
    a.moduleA  = moduleA;
    a.moduleB  = moduleB;
    a.scale    = S;
    a.areaH    = moduleB.y - moduleA.y;
    if (a.areaH < 0.0f)
        a.areaH = 0.0f;
    a.rowH     = FitPartyRowHeight(a.areaH, S);
    a.capacity = partyRow::membersMax;
    const float used     = a.rowH * static_cast<float>(a.capacity);
    const float leftover = a.areaH - used;
    a.padY = leftover > 0.0f ? leftover * 0.40f : 0.0f;
    return a;
}

PartyBuffStrip LayoutPartyBuffs(const PartyRowGeom& g, int buffCount)
{
    PartyBuffStrip s;
    s.left  = g.buffLeft;
    s.right = g.buffRight;
    s.y     = g.buffY;
    s.size  = g.buffSize;
    s.gap   = g.buffGap;
    if (buffCount < 0)
        buffCount = 0;
    const int maxVis = partyRow::buffMax;
    if (buffCount <= maxVis)
    {
        s.visible   = buffCount;
        s.overflow  = 0;
        s.overflowX = s.left;
    }
    else
    {
        s.visible   = maxVis - 1;
        s.overflow  = buffCount - s.visible;
        s.overflowX = s.right - static_cast<float>(s.visible) * (s.size + s.gap) - s.size;
        if (s.overflowX < s.left)
            s.overflowX = s.left;
    }
    return s;
}

void DrawPartyBuffOverflow(host::Gui* gui, const PartyBuffStrip& s, float scale)
{
    if (gui == nullptr || s.overflow <= 0 || s.size < 1.0f)
        return;
    const float S = scale > 0.0f ? scale : 1.0f;
    const ImVec2 a(s.overflowX, s.y);
    const float r = s.size * 0.5f;
    gui->PushID(static_cast<int>(s.overflowX) ^ (static_cast<int>(s.y) << 1));
    ember::RoundRect(gui, a, ImVec2(s.size, s.size), ToRgba(WithAlpha(kGlassDeep, 0.92f)), ToRgba(WithAlpha(Alloy(0.70f), 0.55f)), r, 1.0f);
    char buf[8]{};
    if (s.overflow > 9)
        std::snprintf(buf, sizeof(buf), "+9");
    else
        std::snprintf(buf, sizeof(buf), "+%d", s.overflow);
    Anchored(gui, NumFont(false), partyRow::overflowPx * S, ImVec2(a.x + s.size * 0.5f, a.y + s.size * 0.5f), buf, kMuted, "mm", false);
    gui->PopID();
}

PartyRowGeom LayoutPartyRow(ImVec2 rowA, ImVec2 rowB, float scale, bool reserveBuffLane)
{
    using namespace partyRow;
    const float S = scale > 0.0f ? scale : 1.0f;
    PartyRowGeom g;
    g.rowA  = rowA;
    g.rowB  = rowB;
    g.scale = S;
    g.rowH  = (rowB.y > rowA.y) ? (rowB.y - rowA.y) : height * S;
    const float V = g.rowH > 1.0f ? g.rowH / height : S;
    const float padS = pad * S;
    g.buffSize = buffSize * V;
    if (g.buffSize > g.rowH - 4.0f * S)
        g.buffSize = g.rowH - 4.0f * S;
    if (g.buffSize < 8.0f * S)
        g.buffSize = 8.0f * S;
    g.buffGap = buffGap * S;
    const float iconStep = g.buffSize + g.buffGap;
    g.buffLeft = rowA.x + padS;
    if (reserveBuffLane)
    {
        g.buffLaneW = static_cast<float>(buffMax) * iconStep + buffLaneExtra * S;
        g.buffRight = g.buffLeft + g.buffLaneW;
        if (g.buffRight > rowB.x - padS - 64.0f * S)
        {
            g.buffRight = rowB.x - padS - 64.0f * S;
            g.buffLaneW = g.buffRight - g.buffLeft;
        }
        if (g.buffLaneW < 0.0f)
        {
            g.buffLaneW = 0.0f;
            g.buffRight = g.buffLeft;
        }
        g.nameX = g.buffRight + nameGap * S;
    }
    else
    {
        g.buffLaneW = 0.0f;
        g.buffRight = g.buffLeft;
        g.nameX     = rowA.x + padS;
    }
    g.buffY  = rowA.y + (g.rowH - g.buffSize) * 0.5f;
    g.barX   = g.nameX + nameCol * S;
    g.barW   = rowB.x - padS - g.barX;
    if (g.barW < minBarW * S)
    {
        g.barX = rowB.x - padS - minBarW * S;
        const float minName = 64.0f * S;
        if (g.barX < g.nameX + minName)
            g.barX = g.nameX + minName;
        g.barW = rowB.x - padS - g.barX;
        if (g.barW < 0.0f)
            g.barW = 0.0f;
    }
    g.nameY   = rowA.y + nameY * V;
    g.jobY    = rowA.y + jobY * V;
    g.namePx  = namePx * V;
    g.jobPx   = jobPx * V;
    g.hpY0    = rowA.y + hpY0 * V;
    g.hpY1    = rowA.y + hpY1 * V;
    g.line2Y  = rowA.y + line2Y * V;
    g.leaderX = g.nameX;
    return g;
}

PartyRowGeom DrawPartyRow(host::Gui* gui, ImVec2 rowA, ImVec2 rowB, const PartyMemberDraw& m, float scale, bool firstRow)
{
    const bool reserve = m.reserveBuffLane;
    PartyRowGeom g     = LayoutPartyRow(rowA, rowB, scale, reserve);
    const float S      = g.scale;
    if (gui == nullptr)
        return g;

    gui->PushID(static_cast<int>(rowA.y) ^ static_cast<int>(rowA.x));
    int id = 1;
    const float y1 = rowA.y + g.rowH;
    if (m.selected)
    {
        const ImVec2 a(rowA.x + partyRow::selInsetX * S, rowA.y + partyRow::selY0 * S);
        const ImVec2 b(rowB.x - partyRow::selInsetX * S, y1 - partyRow::selY1off * S);
        const float rr = partyRow::selRadius * S;
        for (int i = 2; i >= 1; --i)
        {
            const float o = static_cast<float>(i) * 2.0f * S;
            const float aMul = 0.16f * static_cast<float>(i);
            Flat(gui, ImVec2(a.x - o, a.y - o), ImVec2((b.x - a.x) + o * 2.0f, (b.y - a.y) + o * 2.0f), ToRgba(WithAlpha(kEmber, aMul)), rr + o, id++);
        }
        ember::RoundRect(gui, a, ImVec2(b.x - a.x, b.y - a.y), ToRgba(WithAlpha(kEmber, 26.0f / 255.0f)), ToRgba(WithAlpha(kEmberHot, 0.55f)), rr, 1.0f);
    }
    else if (!firstRow)
    {
        const float x0 = rowA.x + partyRow::pad * S;
        const float x1 = rowB.x - partyRow::pad * S;
        const float w  = x1 - x0;
        if (w > 8.0f)
        {
            const float fade = w * 0.18f;
            const ImU32 col  = Alloy(0.70f);
            Flat(gui, ImVec2(x0, rowA.y), ImVec2(fade, 1.0f), ToRgba(WithAlpha(col, 0.06f)), 0.0f, id++);
            Flat(gui, ImVec2(x0 + fade, rowA.y), ImVec2(w - fade * 2.0f, 1.0f), ToRgba(WithAlpha(col, 0.22f)), 0.0f, id++);
            Flat(gui, ImVec2(x1 - fade, rowA.y), ImVec2(fade, 1.0f), ToRgba(WithAlpha(col, 0.06f)), 0.0f, id++);
        }
    }

    const ImU32 nameCol = !m.inZone ? kMuted : (m.selected ? kEmberHot : kIvory);
    const char* name    = m.name != nullptr && m.name[0] != '\0' ? m.name : "";
    Anchored(gui, BodyFont(true), g.namePx, ImVec2(g.nameX, g.nameY), name, nameCol, "la", false);
    const float nameW = MeasureText(BodyFont(true), g.namePx, name).x;
    g.leaderX         = g.nameX + nameW + 4.0f * S;
    if (m.leader)
    {
        const float r = 3.4f * (g.rowH / partyRow::height);
        LeaderMark(gui, ImVec2(g.leaderX + r, g.nameY + g.namePx * 0.45f), r, id++);
        g.leaderX += r * 2.0f + 3.0f * S;
    }
    if (m.job != nullptr && m.job[0] != '\0')
        Anchored(gui, BodyFont(false), g.jobPx, ImVec2(g.nameX, g.jobY), m.job, kMuted, "la", false);

    if (!m.inZone)
    {
        // The zone's name where the bars would be, shortened with "..." if the row is too narrow for it.
        std::string where = m.zone != nullptr && m.zone[0] != '\0' ? m.zone : "other zone";
        const float room  = std::max(g.barW, 24.0f * S);
        if (MeasureText(BodyFont(false), g.jobPx, where.c_str()).x > room)
        {
            while (where.size() > 1 && MeasureText(BodyFont(false), g.jobPx, (where + "...").c_str()).x > room)
            {
                where.pop_back();
                while (!where.empty() && (static_cast<unsigned char>(where.back()) & 0xC0) == 0x80)
                    where.pop_back(); // never split a multi-byte character
            }
            where += "...";
        }
        Anchored(gui, BodyFont(false), g.jobPx, ImVec2(g.barX, (g.hpY0 + g.hpY1) * 0.5f), where.c_str(), kDim, "lm", false);
        gui->PopID();
        return g;
    }
    if (g.barW <= 4.0f * S)
    {
        gui->PopID();
        return g;
    }

    const PartyResource& res = m.res;
    const float hpF          = res.hpMax > 0 ? static_cast<float>(res.hp) / static_cast<float>(res.hpMax) : 0.0f;
    Bar(gui, ImVec2(g.barX, g.hpY0), ImVec2(g.barW, g.hpY1 - g.hpY0), hpF, hpF >= 0.30f ? kHp : kDanger, id++);
    char hp[16]{};
    char pct[8]{};
    Fmt(hp, 16, res.hp);
    std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(hpF * 100.0f + 0.5f));
    const float mid = (g.hpY0 + g.hpY1) * 0.5f;
    const float pad = partyRow::hpTextPad * S;
    Anchored(gui, NumFont(false), partyRow::hpPctPx * S, ImVec2(g.barX + g.barW - pad, mid), pct, WithAlpha(kIvory, 230.0f / 255.0f), "rm", true);
    Anchored(gui, NumFont(false), partyRow::hpNumPx * S, ImVec2(g.barX + pad, mid), hp, kIvory, "lm", true);

    const float npx  = partyRow::mpTpNumPx * S;
    const float colW = MeasureText(NumFont(false), npx, "8,888").x + partyRow::colPad * S;
    const float barH = partyRow::mpTpHalfH * S;
    float tx0        = g.barX;
    const float numGap = 3.0f * S;
    if (res.mpMax > 0 || res.mpFrac >= 0.0f)
    {
        const float mw = g.barW * partyRow::mpShare;
        const float f  = res.mpMax > 0 ? static_cast<float>(res.mp) / static_cast<float>(res.mpMax) : res.mpFrac;
        const float bw = mw - colW - numGap;
        if (bw > 2.0f)
            Bar(gui, ImVec2(g.barX, g.line2Y - barH), ImVec2(bw, barH * 2.0f), f, kAether, id++);
        char buf[16]{};
        if (res.mpMax > 0)
            Fmt(buf, 16, res.mp);
        else
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(res.mpFrac * 100.0f + 0.5f));
        const bool low = f < 0.25f;
        Anchored(gui, NumFont(low), npx, ImVec2(g.barX + mw, g.line2Y), buf, MpTextColor(f), "rm", true);
        tx0 = g.barX + mw + partyRow::tpGap * S;
    }
    const float tpf = std::clamp(static_cast<float>(res.tp) / 3000.0f, 0.0f, 1.0f);
    const float tbw = (g.barX + g.barW - colW - numGap) - tx0;
    if (tbw > 2.0f)
        Bar(gui, ImVec2(tx0, g.line2Y - barH), ImVec2(tbw, barH * 2.0f), tpf, kTp, id++);
    char tbuf[16]{};
    Fmt(tbuf, 16, res.tp);
    Anchored(gui, NumFont(res.tp >= 1000), npx, ImVec2(g.barX + g.barW, g.line2Y), tbuf, TpTextColor(res.tp), "rm", true);

    gui->PopID();
    return g;
}

} // namespace farplaneui::ember::style
