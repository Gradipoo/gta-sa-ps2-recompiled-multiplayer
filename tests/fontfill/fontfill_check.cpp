// [sa] src/game/sa_fontfill.h: blank glyph cells of a mod's font sheet take the game's own.
#include "game/sa_fontfill.h"

#include <cstdio>

namespace ff = sa::fontfill;

int main()
{
    constexpr uint32_t W = 512, H = 512, kWhite = 0xFFFFFFFFu, kRed = 0xFF0000FFu;
    std::vector<uint32_t> disc(W * H, 0), mod(W * H, 0);
    const auto box = [](std::vector<uint32_t> &s, uint32_t col, uint32_t row, uint32_t w, uint32_t h, uint32_t colour) {
        const ff::Cell c(W, H, col, row);
        for (uint32_t y = c.y0; y < std::min(c.y0 + h, c.y1); ++y)
            for (uint32_t x = c.x0; x < c.x0 + w; ++x)
                s[size_t(y) * W + x] = colour;
    };
    const auto at = [](const std::vector<uint32_t> &s, uint32_t col, uint32_t row) { return s[size_t(ff::Cell(W, H, col, row).y0) * W + ff::Cell(W, H, col, row).x0]; };
    box(disc, 1, 0, 20, 20, kWhite), box(disc, 2, 0, 20, 20, kWhite), box(disc, 3, 0, 20, 20, kWhite);
    box(disc, ff::kStarCol, ff::kStarRow, 28, 30, kWhite);
    box(disc, 4, 12, 20, 20, kWhite); // the last, cut row
    box(mod, 2, 0, 10, 10, kRed);     // the mod's own glyph: kept
    box(mod, 3, 0, 2, 3, kRed);       // a few texels of a neighbour: blank
    box(mod, 5, 0, 10, 10, kRed);     // only in the mod: kept
    box(mod, ff::kStarCol, ff::kStarRow, 10, 30, kRed); // a bracket
    int bad = 0;
    const auto check = [&](bool ok, const char *what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what), bad += !ok; };
    std::vector<uint32_t> other = mod;
    const uint32_t n = ff::fillBlankCells(mod, disc, W, H, true);
    check(n == 4, "four cells taken (two blank, one bracket, one in the last row)");
    check(at(mod, 1, 0) == kWhite && at(mod, 3, 0) == kWhite && at(mod, 4, 12) == kWhite, "blank cells take the disc's glyph");
    check(at(mod, 2, 0) == kRed && at(mod, 5, 0) == kRed, "the mod's glyphs stay");
    check(at(mod, ff::kStarCol, ff::kStarRow) == kWhite, "a narrow ']' takes the disc's star");
    check(ff::fillBlankCells(other, disc, W, H, false) == 3 && at(other, ff::kStarCol, ff::kStarRow) == kRed, "the second sheet keeps its ']'");
    check(ff::fillBlankCells(mod, disc, W, H / 2, true) == 0, "sizes that do not match: nothing");
    return bad ? 1 : 0;
}
