#pragma once

// Which columns of a screen changed, one bit per eight pixels.
//
// A screen stored in columns -- the 3DS's bottom one is -- can be copied and
// flushed a few columns at a time, so what a paint has to say about itself is
// only how far across it reached. Eight pixels is a character cell, which makes
// a piece of text a whole number of bits, and at 240 pixels of RGB565 it is
// 3,840 bytes: a whole number of cache lines, so two runs never share one.
//
// No platform code and no pixels: the mask, and the runs a copy walks it in.

#include "core/util/types.hpp"

namespace mc::gui {

inline constexpr int kColumnGroup = 8;

using ColumnMask = u64;

// The bits for `count` groups from `first`, which must lie in 0..64 together.
constexpr ColumnMask columnGroups(int first, int count)
{
    if (count <= 0) {
        return 0;
    }
    return (count >= 64 ? ~ColumnMask(0) : (ColumnMask(1) << count) - 1) << first;
}

// Every group a run of pixels touches, clipped to a screen `screenWidth` across
// (512 at most). A run that covers part of a group marks all of it.
constexpr ColumnMask columnsTouched(int x, int width, int screenWidth)
{
    const int left = x < 0 ? 0 : x;
    const int right = x + width > screenWidth ? screenWidth : x + width;
    if (width <= 0 || right <= left) {
        return 0;
    }
    const int first = left / kColumnGroup;
    return columnGroups(first, (right - 1) / kColumnGroup - first + 1);
}

struct ColumnRun {
    int first = 0;  // in groups
    int count = 0;  // 0 when there was nothing left
};

// Takes the leftmost run out of `mask`, swallowing gaps of up to `mergeGap`
// clear groups. Copying a few unchanged columns costs less than ending one
// flush and starting another, which on the 3DS is a call into another process.
inline ColumnRun takeColumnRun(ColumnMask* mask, int mergeGap)
{
    ColumnRun run;
    if (*mask == 0) {
        return run;
    }
    while ((*mask >> run.first & 1) == 0) {
        ++run.first;
    }
    int gap = 0;
    for (int at = run.first; at < 64 && gap <= mergeGap; ++at) {
        if ((*mask >> at & 1) != 0) {
            run.count = at - run.first + 1;
            gap = 0;
        } else {
            ++gap;
        }
    }
    *mask &= ~columnGroups(run.first, run.count);
    return run;
}

}  // namespace mc::gui
