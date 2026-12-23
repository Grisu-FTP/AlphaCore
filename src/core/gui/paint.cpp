#include "core/gui/paint.hpp"

#include <cmath>
#include <cstdlib>
#include <utility>

namespace mc::gui {

namespace {

// Clips a run to 0..limit and reports whether anything is left. Both edges move,
// which is why it takes the start by pointer: a rectangle that begins off the
// left of the screen keeps its right-hand part.
bool clipRun(int* start, int* length, int limit)
{
    if (*length <= 0) {
        return false;
    }
    if (*start < 0) {
        *length += *start;
        *start = 0;
    }
    if (*start >= limit) {
        return false;
    }
    if (*start + *length > limit) {
        *length = limit - *start;
    }
    return *length > 0;
}

// One axis of a rectangle: how many pixels along it, and how far apart they are.
struct Axis {
    int count;
    int stride;
    // For a pattern: where in the tile the axis starts, and the step between
    // two of the tile's texels along it.
    int phase = 0;
    int texel = 0;
};

// Puts the axis whose pixels are neighbours in memory on the inside. The
// console's framebuffer runs up its columns, so going along a row there touches
// a new cache line with every pixel.
void nearestInside(Axis* outer, Axis* inner)
{
    if (std::abs(outer->stride) < std::abs(inner->stride)) {
        std::swap(*outer, *inner);
    }
}

}  // namespace

void fillRect(const Surface& surface, int x, int y, int w, int h, Pixel colour)
{
    if (!surface.valid()) {
        return;
    }
    if (!clipRun(&x, &w, surface.width) || !clipRun(&y, &h, surface.height)) {
        return;
    }
    Axis outer{h, surface.strideY};
    Axis inner{w, surface.strideX};
    nearestInside(&outer, &inner);

    Pixel* line = surface.pixels + x * surface.strideX + y * surface.strideY;
    for (int i = 0; i < outer.count; ++i) {
        Pixel* out = line;
        for (int j = 0; j < inner.count; ++j) {
            *out = colour;
            out += inner.stride;
        }
        line += outer.stride;
    }
}

void hLine(const Surface& surface, int x, int y, int w, Pixel colour)
{
    fillRect(surface, x, y, w, 1, colour);
}

void vLine(const Surface& surface, int x, int y, int h, Pixel colour)
{
    fillRect(surface, x, y, 1, h, colour);
}

void frameRect(const Surface& surface, int x, int y, int w, int h, Pixel colour)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    hLine(surface, x, y, w, colour);
    hLine(surface, x, y + h - 1, w, colour);
    vLine(surface, x, y + 1, h - 2, colour);
    vLine(surface, x + w - 1, y + 1, h - 2, colour);
}

void bevelBox(const Surface& surface, int x, int y, int w, int h, Pixel face, Pixel light,
              Pixel dark, bool raised)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    fillRect(surface, x, y, w, h, face);

    const Pixel topLeft = raised ? light : dark;
    const Pixel bottomRight = raised ? dark : light;
    hLine(surface, x, y, w, topLeft);
    vLine(surface, x, y, h, topLeft);
    // One short at the near end of each, so the two bevels meet on the diagonal
    // instead of one painting over the other's corner.
    hLine(surface, x + 1, y + h - 1, w - 1, bottomRight);
    vLine(surface, x + w - 1, y + 1, h - 1, bottomRight);
}

void tilePattern(const Surface& surface, int x, int y, int w, int h, const Pixel* tile,
                 int tileEdge)
{
    if (!surface.valid() || tile == nullptr || tileEdge <= 0) {
        return;
    }
    if (!clipRun(&x, &w, surface.width) || !clipRun(&y, &h, surface.height)) {
        return;
    }
    // The phase follows the surface rather than the rectangle, so a rectangle
    // drawn in two halves is still one continuous pattern. It is divided out once
    // per axis -- clipping has left neither start negative -- and counted round
    // the tile from there.
    Axis outer{h, surface.strideY, y % tileEdge, tileEdge};
    Axis inner{w, surface.strideX, x % tileEdge, 1};
    nearestInside(&outer, &inner);

    Pixel* line = surface.pixels + x * surface.strideX + y * surface.strideY;
    int row = outer.phase;
    for (int i = 0; i < outer.count; ++i) {
        const Pixel* first = tile + row * outer.texel;
        const Pixel* source = first + inner.phase * inner.texel;
        int left = tileEdge - inner.phase;
        Pixel* out = line;
        for (int j = 0; j < inner.count; ++j) {
            *out = *source;
            out += inner.stride;
            source += inner.texel;
            if (--left == 0) {
                source = first;
                left = tileEdge;
            }
        }
        line += outer.stride;
        if (++row == tileEdge) {
            row = 0;
        }
    }
}

namespace {

float clampArrowLength(float length)
{
    if (length < 1.0f) {
        length = 1.0f;
    }
    if (length > kMaxArrowLength) {
        length = kMaxArrowLength;
    }
    return length;
}

// Pixels from the one the centre falls in to the furthest the body can reach:
// the tip at any angle. The outline is one more.
int arrowReach(float clampedLength) { return int(std::ceil(clampedLength)) + 1; }

}  // namespace

ArrowBounds arrowBounds(float centreX, float centreY, float length)
{
    const int edge = arrowReach(clampArrowLength(length)) + 1;
    return ArrowBounds{int(std::floor(centreX)) - edge, int(std::floor(centreY)) - edge,
                       edge * 2 + 1};
}

void drawArrow(const Surface& surface, float centreX, float centreY, float angle,
               const ArrowShape& shape, Pixel fill, Pixel outline)
{
    if (!surface.valid()) {
        return;
    }

    const float length = clampArrowLength(shape.length);

    // Everything below works in whole pixels around the pixel the centre falls
    // in: `reach` of them for the body and `edge` with the outline.
    const int reach = arrowReach(length);
    const int edge = reach + 1;
    const int span = edge * 2 + 1;
    const int baseX = int(std::floor(centreX));
    const int baseY = int(std::floor(centreY));
    if (baseX + edge < 0 || baseY + edge < 0 || baseX - edge >= surface.width
        || baseY - edge >= surface.height) {
        return;  // another player, somewhere off the map
    }

    const float scale = length / shape.length;
    const float halfWidth = shape.halfWidth * scale;
    const float tail = shape.tail * scale;
    const float notch = shape.notch * scale;

    // The four corners, before rotation, with -y forward. The notch is what
    // makes it read as an arrowhead rather than as a triangle at eight pixels
    // across, and it is what the outline then traces into the back.
    const float localX[4] = {0.0f, halfWidth, 0.0f, -halfWidth};
    const float localY[4] = {-length, tail, tail - notch, tail};

    // Clockwise from up: (0, -1) has to come out as (sin a, -cos a).
    const float cosA = std::cos(angle);
    const float sinA = std::sin(angle);
    float pointX[4];
    float pointY[4];
    for (int i = 0; i < 4; ++i) {
        pointX[i] = localX[i] * cosA - localY[i] * sinA;
        pointY[i] = localX[i] * sinA + localY[i] * cosA;
    }

    // What each pixel is: 0 for nothing, and the outline is written round every
    // filled pixel as it is found, never over one.
    constexpr u8 kRing = 1;
    constexpr u8 kBody = 2;
    constexpr int kMaxReach = int(kMaxArrowLength) + 1;
    constexpr int kMaxSpan = (kMaxReach + 1) * 2 + 1;
    u8 mask[kMaxSpan * kMaxSpan] = {};

    // The sub-pixel part of where the arrow actually is, so a marker at x.5
    // does not jump a whole pixel as the player walks.
    const float offsetX = centreX - float(baseX);
    const float offsetY = centreY - float(baseY);

    // **Sampled four by four inside each pixel, not once at its centre.**
    // A ten-pixel arrow tested at pixel centres is a different shape at every
    // angle -- a corner that falls a tenth of a pixel the wrong side of a
    // centre takes a whole pixel with it, and the marker comes out lopsided in
    // a way that changes as the player turns. Sixteen samples and a half-cover
    // rule is the standard answer and it keeps the edges hard, which is what a
    // map drawn one pixel to the block wants.
    constexpr int kSubSamples = 4;
    constexpr float kSubStep = 1.0f / float(kSubSamples);
    constexpr int kHalfCover = kSubSamples * kSubSamples / 2;

    // Every sample's x, left to right. They are the same for every row.
    const int samples = (reach * 2 + 1) * kSubSamples;
    float sampleX[(kMaxReach * 2 + 1) * kSubSamples];
    for (int i = 0; i < samples; ++i) {
        sampleX[i] = float(i / kSubSamples - reach)
                     + (float(i % kSubSamples) + 0.5f) * kSubStep - offsetX;
    }

    for (int dy = -reach; dy <= reach; ++dy) {
        u8 covered[kMaxReach * 2 + 1] = {};
        for (int sy = 0; sy < kSubSamples; ++sy) {
            const float py = float(dy) + (float(sy) + 0.5f) * kSubStep - offsetY;

            // **Even-odd crossings, worked out once for the row.** It is the
            // test the notch needs -- the polygon is concave, so a convex
            // half-plane test would fill the bite back in -- and a sample is
            // inside when an odd number of crossings lie to its right. For each
            // one, how many of the row's samples are left of it, in order.
            int before[4];
            int crossings = 0;
            for (int i = 0, j = 3; i < 4; j = i++) {
                if ((pointY[i] > py) == (pointY[j] > py)) {
                    continue;
                }
                const float t = (py - pointY[i]) / (pointY[j] - pointY[i]);
                const float at = pointX[i] + t * (pointX[j] - pointX[i]);
                int left = 0;
                while (left < samples && sampleX[left] < at) {
                    ++left;
                }
                int slot = crossings++;
                for (; slot > 0 && before[slot - 1] > left; --slot) {
                    before[slot] = before[slot - 1];
                }
                before[slot] = left;
            }
            // A closed outline is crossed an even number of times.
            for (int i = 0; i + 1 < crossings; i += 2) {
                for (int s = before[i]; s < before[i + 1]; ++s) {
                    ++covered[s / kSubSamples];
                }
            }
        }

        for (int column = 0; column < reach * 2 + 1; ++column) {
            if (covered[column] < kHalfCover) {
                continue;
            }
            u8* around = mask + (dy + reach) * span + column;
            for (int ey = 0; ey < 3; ++ey, around += span) {
                around[0] |= kRing;
                around[1] |= kRing;
                around[2] |= kRing;
            }
            mask[(dy + edge) * span + column + 1] |= kBody;
        }
    }

    const u8* cell = mask;
    for (int dy = -edge; dy <= edge; ++dy) {
        for (int dx = -edge; dx <= edge; ++dx, ++cell) {
            if (*cell == 0) {
                continue;
            }
            Pixel* out = surface.at(baseX + dx, baseY + dy);
            if (out != nullptr) {
                *out = (*cell & kBody) != 0 ? fill : outline;
            }
        }
    }
}

}  // namespace mc::gui
