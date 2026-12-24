// See session_pump.hpp.

#include "core/play/session_pump.hpp"

namespace mc::play {

void pumpHost(HostPlay& host, Game& game, render::WorldStreamer& streamer,
              render::ChunkRenderer& chunks, gui::ChatLog& chat, const u8* fontWidths)
{
    // **The pose first.** The pump is what logs a waiting guest in and tells them where
    // this console stands, and everybody from the lobby arrives on the world's first
    // frame: the other way round they saw the host at 0, 0, 0.
    host.reportPose(game.body(), game.camera(1.0f));
    // **This world's own pools, not a bare set of them.** A guest's break drops a stack
    // and throws particles, their punch has to find the animal, and the mob pool is what
    // the guests are told about: an empty `item::Effects` is a host with no mobs.
    host.pump(streamer, chunks, game.effects(), game.editableDrops(),
              game.editableFallingBlocks(), game.editablePrimedTnt(), chat, fontWidths);
}

bool pumpGuest(GuestPlay& guest, settings::WorldSettings* rules)
{
    guest.pump();
    if (!guest.takeRulesChange()) {
        return false;
    }
    rules->gamemode = guest.gamemode();
    rules->difficulty = guest.difficulty();
    return true;
}

bool JoinWait::step(bool placed, bool grounded, i64 nowMs, i64 graceMs)
{
    if (!placed) {
        placedAtMs_ = -1;
        return false;
    }
    if (placedAtMs_ < 0) {
        placedAtMs_ = nowMs;
    }
    return grounded || nowMs - placedAtMs_ > graceMs;
}

bool groundArrived(const Game& game, const render::WorldStreamer& streamer)
{
    const tick::TickWorld* ground = streamer.worldTick();
    return ground != nullptr
           && ground->chunkResident(game.body().chunkX(), game.body().chunkZ());
}

}  // namespace mc::play
