/**
 * Farplane UI - GearSwap host: Windower on-screen text objects and their colour codes.
 *
 * Windower's `texts` library (used by GearSwap files for mode displays, e.g. Selindrile's
 * Sel-Display) drives windower.text.create / set_text / set_location / set_color ...; the runtime keeps
 * one TextObject per name (runtime.cpp) and the plugin draws them (mod_gearswap.cpp).
 *
 * Inside the text, "\cs(r,g,b)" switches the colour (alpha stays the object's) and "\cr" goes back to
 * the object's own colour. Lines are separated by '\n'.
 */

#ifndef FARPLANEUI_GEARSWAP_TEXTFMT_HPP_INCLUDED
#define FARPLANEUI_GEARSWAP_TEXTFMT_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace farplaneui::gearswap
{
    struct Argb
    {
        uint8_t a{255}, r{255}, g{255}, b{255};
    };

    struct TextObject
    {
        std::string name;
        std::string text;
        std::string font{"Arial"};
        float x{0}, y{0};
        float size{12};       // Windower font size in points
        float padding{0};     // background border (set_bg_border_size)
        float strokeWidth{0};
        bool visible{false};  // texts objects start hidden; texts.show() makes them visible
        bool bold{false}, italic{false};
        bool bgVisible{true};
        bool right{false}, bottom{false}; // x / y measured to the right / bottom edge
        Argb color{};
        Argb bg{255, 0, 0, 0};
        Argb stroke{255, 0, 0, 0};
        float extentW{0}, extentH{0}; // drawn size, reported back by the plugin (get_extents)
    };

    struct TextSegment
    {
        std::string text;
        Argb color;
    };
    using TextLine = std::vector<TextSegment>;

    // Splits a text object's string into lines of coloured segments.
    inline auto ParseColoredText(const std::string& s, const Argb& base) -> std::vector<TextLine>
    {
        std::vector<TextLine> lines(1);
        Argb cur = base;
        std::string run;
        auto flush = [&]() {
            if (!run.empty())
                lines.back().push_back(TextSegment{run, cur});
            run.clear();
        };
        for (size_t i = 0; i < s.size(); ++i)
        {
            const char c = s[i];
            if (c == '\n')
            {
                flush();
                lines.emplace_back();
                continue;
            }
            if (c == '\r')
                continue;
            if (c == '\\' && s.compare(i, 4, "\\cs(") == 0)
            {
                // Only "\cs(" + digits and commas + ")" within a few characters counts as a code; anything
                // else (spaces, newlines, a ')' far away) is ordinary text.
                size_t close = std::string::npos;
                for (size_t j = i + 4; j < s.size() && j < i + 4 + 16; ++j)
                {
                    if (s[j] == ')')
                    {
                        close = j;
                        break;
                    }
                    if ((s[j] < '0' || s[j] > '9') && s[j] != ',')
                        break;
                }
                if (close != std::string::npos)
                {
                    int v[3]{0, 0, 0};
                    const char* p = s.c_str() + i + 4;
                    for (int k = 0; k < 3; ++k)
                    {
                        char* end = nullptr;
                        v[k]      = static_cast<int>(std::strtol(p, &end, 10));
                        p         = (end != nullptr && *end == ',') ? end + 1 : end;
                    }
                    flush();
                    auto clamp = [](int x) { return static_cast<uint8_t>(x < 0 ? 0 : (x > 255 ? 255 : x)); };
                    cur        = Argb{base.a, clamp(v[0]), clamp(v[1]), clamp(v[2])};
                    i          = close;
                    continue;
                }
            }
            if (c == '\\' && s.compare(i, 3, "\\cr") == 0)
            {
                flush();
                cur = base;
                i += 2;
                continue;
            }
            run.push_back(c);
        }
        flush();
        return lines;
    }
} // namespace farplaneui::gearswap

#endif
