#pragma once

// **Which chunks a map should ask somebody else for**: the ones its window shows,
// it has no picture of, and no column is coming for. For a console that draws
// another one's world (core/net/pad_screen.hpp) and is sent only what lies around
// the player; the rest of the map is on the other console's card.
//
// The ones nearest the middle first, a few at a time, and again when no answer
// came. Ground that is not there is remembered for a while, so that the edge of an
// unexplored world is not asked for for ever.

#include "core/map/map_render.hpp"
#include "core/map/map_store.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::map {

class MapFetch {
public:
    // How many may be without an answer at a time.
    static constexpr int kOutstanding = 48;
    // Without one for this long, and it is asked for again.
    static constexpr u32 kAnswerMs = 3000;
    // "Nothing there" is believed for this long, or until the middle of the window
    // is this many chunks from where it was: the player makes ground by walking.
    static constexpr u32 kNothingMs = 30000;
    static constexpr i32 kNothingChunks = 4;

    MapFetch();
    // Another world.
    void reset();

    // What to ask for now, into `out` with room for `kOutstanding`; returns how
    // many. `coming` says that the console has that column, or will be sent it.
    int pick(const MapWindow& window, const MapStore& store,
             bool (*coming)(void* ctx, i32 chunkX, i32 chunkZ), void* ctx, u32 nowMs,
             ChunkAt* out);
    void answered(ChunkAt at, bool found);

private:
    struct Asked {
        ChunkAt at;
        u32 ms = 0;
    };
    bool asked(i32 x, i32 z) const;
    bool nothingAt(i32 x, i32 z) const;

    Asked asked_[kOutstanding];
    int askedCount_ = 0;
    std::vector<i64> nothing_;  // sorted
    u32 nothingMs_ = 0;
    ChunkAt nothingFrom_;
    // The window was looked through and nothing was missing.
    bool settled_ = false;
    u32 settledMs_ = 0;
    // ...the chunks it showed, that is: a window moves a block at a time, and asks for
    // nothing new until it has moved a chunk.
    ChunkAt settledMin_, settledMax_;
};

}  // namespace mc::map
