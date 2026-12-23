// See map_painter.hpp.

#include "core/map/map_painter.hpp"

namespace mc::map {

void MapPainter::wrote(const MapRect& rect)
{
    written_ |= gui::columnsTouched(rect.x, rect.width, window_.width);
}

bool MapPainter::paintGround(MapStore& store, const MapPalette& palette, const MapWindow& window,
                             const MapStyle& style, u32 stamp, const MapSurface& surface)
{
    i32 minChunkX = 0;
    i32 minChunkZ = 0;
    i32 maxChunkX = 0;
    i32 maxChunkZ = 0;
    windowChunkRange(window, &minChunkX, &minChunkZ, &maxChunkX, &maxChunkZ);

    const bool sameWindow = valid_ && window.originBlockX == window_.originBlockX
                            && window.originBlockZ == window_.originBlockZ
                            && window.width == window_.width && window.height == window_.height
                            && window.zoom == window_.zoom && stamp == stamp_;
    // **A step inside the same chunks shows no patch that was not current
    // already**, so it needs the copy but not the search for stale ones.
    const bool sameChunks = valid_ && stamp == stamp_ && minChunkX == minChunkX_
                            && minChunkZ == minChunkZ_ && maxChunkX == maxChunkX_
                            && maxChunkZ == maxChunkZ_;
    const bool listed = !store.changesLost();
    const bool repair = sameWindow && listed;

    window_ = window;
    stamp_ = stamp;
    minChunkX_ = minChunkX;
    minChunkZ_ = minChunkZ;
    maxChunkX_ = maxChunkX;
    maxChunkZ_ = maxChunkZ;
    valid_ = true;
    written_ = 0;

    if (sameChunks && listed) {
        for (int i = 0; i < store.changedCount(); ++i) {
            const MapChunkPos at = store.changedChunk(i);
            if (at.x >= minChunkX && at.x <= maxChunkX && at.z >= minChunkZ
                && at.z <= maxChunkZ) {
                refreshMapChunk(store, palette, at.x, at.z, style, stamp);
            }
        }
    } else {
        refreshMapWindow(store, palette, window, style, stamp);
    }

    if (repair) {
        for (int i = 0; i < overCount_; ++i) {
            wrote(renderMapRect(store, window, over_[i], style, surface));
        }
        // An evicted chunk is on the list too, and has no patch any more: its
        // rectangle comes out unexplored, as a whole render would leave it.
        for (int i = 0; i < store.changedCount(); ++i) {
            const MapChunkPos at = store.changedChunk(i);
            wrote(renderMapRect(store, window, chunkRect(window, at.x, at.z), style, surface));
        }
    } else {
        renderMapWindow(store, window, style, surface);
        wrote(MapRect{0, 0, window.width, window.height});
    }

    overCount_ = 0;
    store.clearChanges();
    return !repair;
}

void MapPainter::drawnOver(const MapRect& rect)
{
    const MapRect inside = clipToWindow(window_, rect);
    if (inside.empty()) {
        return;
    }
    wrote(inside);
    if (overCount_ == kMaxOver) {
        valid_ = false;
        return;
    }
    over_[overCount_++] = inside;
}

}  // namespace mc::map
