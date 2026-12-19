#pragma once
#include <cmath>
#include <string>

namespace farplaneui::mapgrid
{
    /**
     * The printed grid square ("H-8") at a point on a 512x512 game map page, or "" off the grid.
     * Squares are 32 wide, but the first column and row start 16 in, so H-8 is centred on 256,256.
     */
    inline std::string Square(float u, float v)
    {
        const float col = std::floor((u - 16.0f) / 32.0f), row = std::floor((v - 16.0f) / 32.0f);
        if (!(col >= 0.0f && col < 15.0f && row >= 0.0f && row < 15.0f))
            return {};
        return std::string(1, static_cast<char>('A' + static_cast<int>(col))) + "-" + std::to_string(static_cast<int>(row) + 1);
    }
} // namespace farplaneui::mapgrid
