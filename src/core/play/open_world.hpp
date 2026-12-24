#pragma once

// **The steps of opening a world**, in the order they have to happen: one of this
// console's own, one it serves to others, and one on another machine. What a port does
// around them is its own -- which screen it came from, which it goes to, what it says.
//
// A world that would not open leaves its `WorldView` prepared: the caller reads why
// (`errno` is still the card's) and then drops it.

#include "core/play/game.hpp"
#include "core/play/host_play.hpp"
#include "core/play/net_play.hpp"
#include "core/play/world_view.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/memory_plan.hpp"
#include "core/util/types.hpp"
#include "core/world/chunk_cache.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::play {

// The plan's share for the chunk cache, on a thread of its own. The dirty side may grow
// with the heap.
world::ChunkCache::Config chunkCacheConfig(const MemoryPlan& plan);

// **One of this console's own.** `host` when others are to join it: their terrain is
// offered to the generator, which is built inside `open` and reads that once.
struct OwnWorld {
    const char* dir = "";
    int distance = 0;
    i64 nowMs = 0;
    int autosaveSeconds = 0;
    int servedColumns = 0;  // held for guests; 0 leaves the streamer's own number
    HostPlay* host = nullptr;
};
bool openOwn(WorldView& view, const MemoryPlan& plan, const OwnWorld& world);

// **One that arrives over a link.** Nothing is generated and nothing is saved.
// `serverRadius` is how far the other end sends unasked when that is not a Java server's
// ten: it decides whether a cell with no column is one to wait for or one to mesh against.
bool openRemote(WorldView& view, int distance, int serverRadius = 0);

// **What turns a world that is open into one that is served.** The session opens after
// the world does, because what a guest needs in order to make terrain for it -- the seed
// and the world's own generation switches -- is not known until level.dat has been read.
// False with why in `error` when only the session failed; the world is playable all the
// same.
struct Serving {
    std::string worldName;
    std::string hostName;
    const std::vector<u8>* skin = nullptr;
    int maxGuestDistance = 0;  // 0 leaves the server's own
};
bool serveWorld(HostPlay& host, render::WorldStreamer& streamer,
                const settings::WorldSettings& rules, const Serving& as, std::string* error);

// The session of a guest on another console of this kind, which understands the packets
// protocol 2 does not have.
std::unique_ptr<NetPlay> joinConsole(net::PacketChannel& channel, int distance,
                                     const std::vector<u8>& skin);

// The game over a view whose world is open. `net` and `host` are bound before it begins,
// which reads them. **It outlives the streamer's `close`**, which saves its entities.
std::unique_ptr<Game> startGame(WorldView& view, int distance, i64 nowMs,
                                audio::SoundEngine* sound, NetPlay* net = nullptr,
                                HostPlay* host = nullptr,
                                Game::SoundScope scope = Game::SoundScope::World);

// The extra settings a tick asks about. Nothing without a world.
void applyPlacementRules(render::WorldStreamer& streamer, const settings::WorldSettings& rules);

// **Why a session ended, taken before it goes.** `ended` is false for a player who left.
struct SessionEnd {
    bool ended = false;
    std::string title;
    std::string detail;
};
SessionEnd sessionEnd(const NetPlay* net);

// "Writing: 12 / 400 chunks", or the stage alone when it counts nothing. Returns the
// percentage for the bar, -1 for one with no number behind it.
int progressLine(const char* stage, u32 done, u32 total, const char* unit, char* out,
                 usize size);
// What to say about columns the card would not take, for which nothing will try again.
// Empty when it took them all.
std::string unsavedLine(const render::WorldStreamer& streamer);

}  // namespace mc::play
