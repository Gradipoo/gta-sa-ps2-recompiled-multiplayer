// [sa] Font sheets of a mod (fonts.txd: font1, font2) that leave glyph cells blank: PC packs often carry only the letters, so
// punctuation, digits or accents went missing from the text. Such a cell takes the game's own glyph. The sheets are a grid of
// 16 columns, rows 5/64 of the height, the same on the disc and on PC. No game code (tests/fontfill).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sa::fontfill
{
    constexpr uint32_t kCols = 16, kRows = 13; // the last row is cut short by the sheet's edge
    constexpr uint32_t kStarCol = 13, kStarRow = 3; // ']', the wanted star

    struct Cell
    {
        uint32_t x0, y0, x1, y1;
        Cell(uint32_t width, uint32_t height, uint32_t col, uint32_t row)
            : x0(width * col / kCols), y0(height * row * 5 / 64), x1(width * (col + 1) / kCols), y1(std::min(height, height * (row + 1) * 5 / 64)) {}
        uint32_t area() const { return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0; }
    };

    // Texels of a cell with alpha >= 64 (of 255), and the width they cover as a share of the cell's.
    inline uint32_t inkTexels(const uint32_t *rgba, uint32_t width, const Cell &c, float *wide = nullptr)
    {
        uint32_t n = 0, lo = c.x1, hi = c.x0;
        for (uint32_t y = c.y0; y < c.y1; ++y)
            for (uint32_t x = c.x0; x < c.x1; ++x)
                if ((rgba[size_t(y) * width + x] >> 24) >= 64u)
                    ++n, lo = std::min(lo, x), hi = std::max(hi, x + 1);
        if (wide)
            *wide = hi > lo ? float(hi - lo) / float(c.x1 - c.x0) : 0.0f;
        return n;
    }

    // `mod` and `disc`: the same sheet at the same size, alpha 0..255. A cell is blank when under 1 % of it has ink (a wide
    // neighbour's glyph may reach a few texels into it); it takes the disc's cell when that one has a glyph. `star` (the first
    // sheet): the console's ']' is the wanted star, the PC's a bracket, so a narrow one takes the disc's wide one too.
    // Returns the number of cells taken.
    inline uint32_t fillBlankCells(std::vector<uint32_t> &mod, const std::vector<uint32_t> &disc, uint32_t width, uint32_t height, bool star)
    {
        if (width < 64 || height < 64 || mod.size() != size_t(width) * height || disc.size() != mod.size())
            return 0;
        uint32_t taken = 0;
        for (uint32_t row = 0; row < kRows; ++row)
            for (uint32_t col = 0; col < kCols; ++col)
            {
                const Cell c(width, height, col, row);
                if (!c.area())
                    continue;
                float modWide = 0, discWide = 0;
                const uint32_t have = inkTexels(mod.data(), width, c, &modWide), theirs = inkTexels(disc.data(), width, c, &discWide);
                const bool blank = have * 100u < c.area() && theirs > have && theirs >= 4u;
                const bool bracket = star && col == kStarCol && row == kStarRow && modWide <= 0.5f && discWide >= 0.6f;
                if (!blank && !bracket)
                    continue;
                for (uint32_t y = c.y0; y < c.y1; ++y)
                    std::copy(disc.begin() + size_t(y) * width + c.x0, disc.begin() + size_t(y) * width + c.x1, mod.begin() + size_t(y) * width + c.x0);
                ++taken;
            }
        return taken;
    }
}
