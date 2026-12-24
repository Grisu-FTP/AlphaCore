#pragma once

// **What a player's frame looks like, as values**: everything a renderer draws the world
// with that is not in the world itself. What a console draws from, and what a paired one
// is sent (core/net/view_state.hpp), so that the two cannot differ.

#include "core/net/view_state.hpp"
#include "core/play/game.hpp"
#include "core/play/net_play.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/types.hpp"

namespace mc::play {

// `net` is null in a world of our own. `playing` is false behind a menu, where nothing is
// aimed at. The clock (`stampUs`) and the inventory's figure are the caller's to fill in.
void describeView(const Game& game, const render::WorldStreamer& streamer, const NetPlay* net,
                  float partial, bool playing, bool paused, net::ViewState* out);

// **The light on what is in the hand**, sky in the high four bits and block in the low:
// `ItemRenderer` reads it at the player's `posX`, `posY` and `posZ`, and **`posY` is the
// eye**, not the feet (core/entity/player_body.hpp).
u8 heldItemLight(const tick::TickWorld* world, const net::ViewState& view);

}  // namespace mc::play
