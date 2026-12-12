#pragma once

// **The dot on a world or a pack from another version of the game**: red for an
// older one, green for a newer one, as pixels for a port to draw with its own
// rectangles.

#include "core/util/game_version.hpp"
#include "core/util/types.hpp"

#include <string_view>

namespace mc::gui {

inline constexpr int kVersionDotSize = 8;

// -1 for something saved by an older version than this build, 1 for a newer
// one, 0 for the same version or no record at all: nothing worth a dot.
inline int versionMark(std::string_view recorded)
{
    const int order = compareToGameVersion(recorded);
    return order == kVersionUnknown ? 0 : order;
}

// The ARGB of one pixel of the dot for `mark` (-1 or 1), or 0 for none: a dark
// outline, a flat body, a light cluster at the top left and a shade along the
// bottom right, as the game shades its dyes.
constexpr u32 versionDotPixel(int mark, int x, int y)
{
    constexpr const char* kShape[kVersionDotSize] = {
        "..OOOO..", ".OHHBBO.", "OHHBBBBO", "OHBBBBDO",
        "OBBBBBDO", "OBBBBDDO", ".ODDDDO.", "..OOOO..",
    };
    const bool old = mark < 0;
    switch (kShape[y][x]) {
    case 'O':
        return 0xFF141414u;
    case 'H':
        return old ? 0xFFFF7A7Au : 0xFF8CF08Cu;
    case 'B':
        return old ? 0xFFC82828u : 0xFF38B038u;
    case 'D':
        return old ? 0xFF7A1212u : 0xFF166016u;
    default:
        return 0u;
    }
}

}  // namespace mc::gui
