#pragma once

// **A small picture written as rows of characters**, for a port to draw with its
// own rectangles: one character a pixel, `.` for nothing, and whatever the
// caller's palette makes of the rest. Handed out as runs of one colour, so a
// picture costs a fraction of the rectangles it has pixels.

#include "core/util/types.hpp"

namespace mc::gui {

struct PixelArt {
    const char* const* rows = nullptr;
    int width = 0;
    int height = 0;
};

template <int Rows>
constexpr PixelArt pixelArt(const char* const (&rows)[Rows])
{
    int width = 0;
    while (rows[0][width] != '\0') {
        ++width;
    }
    return PixelArt{rows, width, Rows};
}

// Calls `fill(x, y, width, argb)` for every run. `palette(char)` gives a
// character's ARGB, 0 for one that is not drawn.
template <typename Palette, typename Fill>
void paintPixelArt(const PixelArt& art, Palette&& palette, Fill&& fill)
{
    for (int y = 0; y < art.height; ++y) {
        const char* row = art.rows[y];
        int x = 0;
        while (x < art.width) {
            const char c = row[x];
            int end = x + 1;
            while (end < art.width && row[end] == c) {
                ++end;
            }
            const u32 argb = c == '.' ? 0u : palette(c);
            if (argb != 0) {
                fill(x, y, end - x, argb);
            }
            x = end;
        }
    }
}

}  // namespace mc::gui
