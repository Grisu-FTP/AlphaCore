#pragma once

// **Scrolling a map without drawing it again.** What is on the screen is a part of a
// picture that is a margin larger on every side, so a player who walks moves the part
// and not the picture; that is drawn again when the part would leave it.
//
// For a port whose GPU shows any part of a texture for nothing. One that copies its map
// into a framebuffer draws the window itself (core/map/map_render.hpp) and needs none
// of this.
//
// **Counted in map pixels**: at a zoom, the pixel a block starts on is the block times
// the pixels it has, or over the blocks there are to one. The grid is the world's, so
// two views of the same zoom are a subtraction apart.

#include "core/map/map_render.hpp"
#include "core/util/types.hpp"

namespace mc::map {

// What is on the screen: its corner and its size, in map pixels.
struct MapView {
    i32 left = 0;
    i32 top = 0;
    int width = 0;
    int height = 0;
    int zoom = 0;
};

// Where a place in the world is, in map pixels.
inline double mapPixelOf(double block, int zoom)
{
    return block * double(mapPixelsPerBlock(zoom)) / double(mapBlocksPerPixel(zoom));
}

// The view with that place in the middle, on whole pixels. Magnified it moves by less
// than a block at a time.
MapView mapViewAround(double blockX, double blockZ, int width, int height, int zoom);

// The picture to draw for `view`: `margin` pixels more on every side, from a whole
// block on, so up to a block less of it to the east and the south.
MapWindow mapPictureFor(const MapView& view, int margin);

// Where `view` is in `picture`. False when it is not, or not all of it.
bool mapViewIn(const MapWindow& picture, const MapView& view, int* x, int* y);

}  // namespace mc::map
