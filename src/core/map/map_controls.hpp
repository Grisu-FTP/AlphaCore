#pragma once

// What a player has set the map to: the grid drawn over it, how close it is, and how far
// it has been scrolled off them. No pixels and no ground, so every screen a map is on
// can have the same ones.

#include "core/map/map_render.hpp"
#include "core/util/types.hpp"

namespace mc::map {

class MapControls {
public:
    // What is drawn over the terrain: the 128-block grid says which of later versions'
    // maps this ground would be on, the 16-block one where the chunks are.
    enum class Grid { None, Tiles, ChunksAndTiles, Count };

    // One step either way. The grid wraps, being three named states with no order
    // between them; the zoom stops at its ends.
    void cycleGrid(int delta);
    void cycleZoom(int delta);
    // One step closer, and round to the furthest: for a finger, which has only the one
    // direction.
    void nextZoom();
    Grid grid() const { return grid_; }
    int zoom() const { return zoom_; }
    const char* gridName() const;  // "off", "128", "16+128"
    const char* zoomName() const;  // "1/2", "1:1", "x2", "x4"

    // **Scrolling the picture off the player**, in blocks east and south. An offset
    // from the player rather than an anchor in the world: the picture still follows
    // them, so whoever scrolls a screen north and then walks keeps the same ground
    // ahead of them.
    void pan(double blocksEast, double blocksSouth);
    // A stick, up positive, over a picture of this many pixels: half of it a second at
    // every zoom, so crossing it takes as long however much ground it shows.
    void scroll(float x, float y, float dt, int width, int height);
    void clearPan() { panX_ = panZ_ = 0.0; }
    bool panned() const { return panX_ != 0.0 || panZ_ != 0.0; }
    double panX() const { return panX_; }
    double panZ() const { return panZ_; }

    // The grid part of how the ground is drawn.
    void applyTo(MapStyle* style, MapPixel tileGridColour) const;

private:
    Grid grid_ = Grid::None;
    int zoom_ = 0;
    // Doubles, because a stick is analogue: a pan in whole blocks a frame could not be
    // pushed slowly.
    double panX_ = 0.0;
    double panZ_ = 0.0;
};

}  // namespace mc::map
