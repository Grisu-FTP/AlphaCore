#pragma once

// **The steps of a session's frame that every console takes alike**: the host's pump,
// the guest's rules, and the wait before a remote world may be entered. The loop around
// them is each port's own.

#include "core/gui/chat_log.hpp"
#include "core/play/game.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/net_play.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/types.hpp"

namespace mc::play {

// What the guests did is applied to this world, and what changed goes out to them. Before
// anything reads the world.
void pumpHost(HostPlay& host, Game& game, render::WorldStreamer& streamer,
              render::ChunkRenderer& chunks, gui::ChatLog& chat, const u8* fontWidths);

// Moves the bytes between the link and the channel `NetPlay` reads. True when the host
// changed how its world is played, which is in `rules` then and the caller's to apply: a
// guest adopts the rules and does not choose them.
bool pumpGuest(GuestPlay& guest, settings::WorldSettings* rules);

// **When a remote world may be entered**: once the server has placed the player, which is
// what closes a1.1.2's Downloading Terrain, and their ground is there, because a player
// put into a column that has not arrived falls through the world. **Bounded**: a server
// that never sends that one column is no reason to wait for ever.
class JoinWait {
public:
    static constexpr i64 kGroundGraceMs = 5000;

    void reset() { placedAtMs_ = -1; }
    bool step(bool placed, bool grounded, i64 nowMs, i64 graceMs = kGroundGraceMs);

private:
    i64 placedAtMs_ = -1;
};

// Whether the column the player stands in is here.
bool groundArrived(const Game& game, const render::WorldStreamer& streamer);

}  // namespace mc::play
