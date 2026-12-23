#pragma once

// The map on the screen, repaired rather than redrawn.
//
// `renderMapWindow` writes every pixel of the window, which is 42,000 of them
// for a player who has done nothing but turn. This remembers what the window
// was last painted as, and when it is asked for the same window again it puts
// back only the ground under the markers and redraws only the chunks the store
// says have changed. What comes out is the same picture to the pixel; see the
// random walks in tests/map_painter_test.cpp.
//
// **It is right only while nothing else writes to those pixels.** Whoever
// clears the screen, draws a page over the map or lets the stores go has to
// call `forget`, and the next paint is then a whole one.
//
// One painter per store: painting takes the store's list of changed chunks.

#include "core/gui/column_mask.hpp"
#include "core/map/map_render.hpp"

namespace mc::map {

class MapPainter {
public:
    // How many rectangles may be drawn over one paint: eight other players,
    // this one and the pan cross, with two to spare. One more than that is not
    // lost, it makes the next paint a whole one.
    static constexpr int kMaxOver = 12;

    // The surface no longer holds what was painted.
    void forget() { valid_ = false; }

    // Brings the ground in `window` up to date on `surface`, everything drawn
    // over it since the last paint included. True when every pixel was written.
    //
    // `stamp` is what `refreshMapWindow` means by it: the palette and the style.
    bool paintGround(MapStore& store, const MapPalette& palette, const MapWindow& window,
                     const MapStyle& style, u32 stamp, const MapSurface& surface);

    // Something is about to be drawn over the ground inside `rect`, in window
    // pixels. It may reach past the window's edge, and is clipped here.
    void drawnOver(const MapRect& rect);

    // The columns written since `paintGround` was last called, by it and by
    // what was drawn over it: one bit per `gui::kColumnGroup` pixels from the
    // window's left edge.
    gui::ColumnMask columnsWritten() const { return written_; }

private:
    void wrote(const MapRect& rect);

    MapWindow window_;
    u32 stamp_ = 0;
    i32 minChunkX_ = 0;
    i32 minChunkZ_ = 0;
    i32 maxChunkX_ = 0;
    i32 maxChunkZ_ = 0;
    bool valid_ = false;

    MapRect over_[kMaxOver];
    int overCount_ = 0;
    gui::ColumnMask written_ = 0;
};

}  // namespace mc::map
