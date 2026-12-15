/**
 * The modern party row's job line: the party module's "NIN75/WAR37" spaced as the mockup shows it,
 * "NIN 75 / WAR 37". Pure, so tools/test_jobline.cpp checks it headless.
 */
#ifndef FARPLANEUI_JOBLINE_HPP_INCLUDED
#define FARPLANEUI_JOBLINE_HPP_INCLUDED
#pragma once

#include <string>

namespace farplaneui::jobline
{
    inline auto IsDigit(char c) -> bool { return c >= '0' && c <= '9'; }

    // A space between each job and its level, " / " between main and support job.
    inline auto Spaced(const std::string& job) -> std::string
    {
        std::string out;
        for (size_t i = 0; i < job.size(); ++i)
        {
            const char c = job[i];
            if (c == '/')
            {
                out += " / ";
                continue;
            }
            if (IsDigit(c) && i > 0 && !IsDigit(job[i - 1]) && job[i - 1] != '/')
                out += ' ';
            out += c;
        }
        return out;
    }
} // namespace farplaneui::jobline

#endif // FARPLANEUI_JOBLINE_HPP_INCLUDED
