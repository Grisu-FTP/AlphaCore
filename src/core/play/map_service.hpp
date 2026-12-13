#pragma once

// **The map of a world, for the gamepads that draw it** (core/net/pad_screen.hpp).
// They are sent the world only around the player, and have no card to find the rest
// on: what they miss they ask for, and this answers it, from the columns that are
// loaded or from the world's own files.
//
// The card is read on the I/O thread and behind everything the world itself wants
// (`WorldStreamer::surveyColumn`), a few chunks at a time.

#include "core/map/map_sample.hpp"
#include "core/net/pad_screen.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/types.hpp"

#include <atomic>

namespace mc::play {

class MapService {
public:
    // How many reads may be under way.
    static constexpr int kSurveys = 8;
    // Loaded columns looked at in one `pump`, on the calling thread.
    static constexpr int kPerPump = 4;

    // Once a frame while somebody watches `world`.
    void pump(render::WorldStreamer& world, net::pad::ScreenHost& screens);

    // **After `WorldStreamer::close` has returned**, and before another world: the
    // reads that were still waiting are not coming. This must outlive the world.
    void worldClosed();

private:
    // The I/O thread has a slot from `Posted` until it makes it `Done`, and the
    // main thread otherwise.
    enum class State : u8 { Free, Posted, Done };
    struct Survey {
        std::atomic<State> state{State::Free};
        map::ChunkAt at;
        u8 pads = 0;  // a bit for each that waits; the main thread's alone
        bool found = false;
        map::MapChunkSample sample;
    };

    static void visit(void* ctx, i32 chunkX, i32 chunkZ, const world::ChunkColumn* column);
    // False when there is no room to read it now.
    bool survey(render::WorldStreamer& world, int pad, map::ChunkAt at);

    Survey surveys_[kSurveys];
    map::MapChunkSample scratch_;
    bool listening_ = false;  // this world has been told of `visit`
    int turn_ = 0;
};

}  // namespace mc::play
