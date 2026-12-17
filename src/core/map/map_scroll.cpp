// The part of a map picture that is on the screen. See map_scroll.hpp.

#include "core/map/map_scroll.hpp"

#include "core/util/math.hpp"

#include <cmath>

namespace mc::map {

MapView mapViewAround(double blockX, double blockZ, int width, int height, int zoom)
{
    MapView view;
    view.left = i32(std::floor(mapPixelOf(blockX, zoom))) - width / 2;
    view.top = i32(std::floor(mapPixelOf(blockZ, zoom))) - height / 2;
    view.width = width;
    view.height = height;
    view.zoom = zoom;
    return view;
}

MapWindow mapPictureFor(const MapView& view, int margin)
{
    const int pixelsPerBlock = mapPixelsPerBlock(view.zoom);
    const int blocksPerPixel = mapBlocksPerPixel(view.zoom);
    MapWindow picture;
    picture.originBlockX = floorDiv(view.left - margin, pixelsPerBlock) * blocksPerPixel;
    picture.originBlockZ = floorDiv(view.top - margin, pixelsPerBlock) * blocksPerPixel;
    picture.width = view.width + 2 * margin;
    picture.height = view.height + 2 * margin;
    picture.zoom = view.zoom;
    return picture;
}

bool mapViewIn(const MapWindow& picture, const MapView& view, int* x, int* y)
{
    if (picture.zoom != view.zoom) {
        return false;
    }
    const int pixelsPerBlock = mapPixelsPerBlock(view.zoom);
    const int blocksPerPixel = mapBlocksPerPixel(view.zoom);
    // Exact: shrunk, a picture starts on a multiple of the step.
    const i32 atX = view.left - picture.originBlockX / blocksPerPixel * pixelsPerBlock;
    const i32 atY = view.top - picture.originBlockZ / blocksPerPixel * pixelsPerBlock;
    if (atX < 0 || atY < 0 || atX + view.width > picture.width
        || atY + view.height > picture.height) {
        return false;
    }
    *x = int(atX);
    *y = int(atY);
    return true;
}

}  // namespace mc::map
