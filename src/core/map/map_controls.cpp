// See map_controls.hpp.

#include "core/map/map_controls.hpp"

namespace mc::map {

namespace {

// A guard on the `i32` floor of the picture's corner rather than a limit on where the map
// may look: a million blocks is further than a stick is pushed in an afternoon.
double withinPan(double blocks)
{
    constexpr double kLimit = 1048576.0;
    return blocks < -kLimit ? -kLimit : (blocks > kLimit ? kLimit : blocks);
}

}  // namespace

void MapControls::cycleGrid(int delta)
{
    constexpr int kCount = int(Grid::Count);
    grid_ = Grid(((int(grid_) + delta) % kCount + kCount) % kCount);
}

void MapControls::cycleZoom(int delta)
{
    // A step past the end does nothing: coming out of the far end of a magnified map is
    // a jump the player has to undo.
    const int next = zoom_ + delta;
    if (next >= kZoomMin && next <= kZoomMax) {
        zoom_ = next;
    }
}

void MapControls::nextZoom()
{
    zoom_ = zoom_ < kZoomMax ? zoom_ + 1 : kZoomMin;
}

const char* MapControls::gridName() const
{
    switch (grid_) {
    case Grid::Tiles:
        return "128";
    case Grid::ChunksAndTiles:
        return "16+128";
    default:
        return "off";
    }
}

const char* MapControls::zoomName() const
{
    switch (zoom_) {
    case -1:
        return "1/2";
    case 1:
        return "x2";
    case 2:
        return "x4";
    default:
        return "1:1";
    }
}

void MapControls::pan(double blocksEast, double blocksSouth)
{
    panX_ = withinPan(panX_ + blocksEast);
    panZ_ = withinPan(panZ_ + blocksSouth);
}

void MapControls::scroll(float x, float y, float dt, int width, int height)
{
    constexpr double kWindowsPerSecond = 0.5;
    // Up is north, which is -z.
    pan(double(x) * double(mapWindowBlocks(width, zoom_)) * kWindowsPerSecond * double(dt),
        double(-y) * double(mapWindowBlocks(height, zoom_)) * kWindowsPerSecond * double(dt));
}

void MapControls::applyTo(MapStyle* style, MapPixel tileGridColour) const
{
    style->chunkGrid = grid_ == Grid::ChunksAndTiles;
    style->tileGrid = grid_ != Grid::None;
    style->tileGridColour = tileGridColour;
}

}  // namespace mc::map
