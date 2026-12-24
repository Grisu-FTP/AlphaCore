#pragma once

// **Opening what a click asked for**: a workbench, a furnace, a chest or a chest
// cart, in this console's own world or on somebody else's.
//
// The click lands inside `Game::frame`, which has no screen to open, so `Game` parks
// the request. In a world of our own the screen opens at once. **On a guest a chest's
// contents are the host's**: protocol 2 has no window packets, so a host of this family
// is asked (`NetPlay::openTile`) and the screen opens when its answer has arrived. A
// server that cannot be asked, and a host that does not answer, are said in a sentence:
// a click that silently does nothing is the worst failure to report.
//
// The port opens the screens and posts the messages; this decides which and when.

#include "core/item/container_session.hpp"
#include "core/play/game.hpp"
#include "core/play/net_play.hpp"
#include "core/util/types.hpp"

namespace mc::play {

class RemoteContainer {
public:
    enum class Action : u8 {
        None,
        OpenBlock,  // `block`
        OpenCart,   // `cart`, the cart's local id
        Say,        // `message`: it will not open
    };
    struct Step {
        Action action = Action::None;
        ContainerRequest block;
        u32 cart = 0;
        const char* message = nullptr;
    };

    // How long a host has to answer.
    static constexpr i64 kAnswerMs = 5000;

    // The world is closed: nobody is waited for.
    void reset() { waiting_ = false; }
    bool waiting() const { return waiting_; }

    // Once a frame after `Game::frame`, so that the press which opened a window is not
    // also the first press in it. `net` is null in a world of our own.
    Step step(Game& game, NetPlay* net, i64 nowMs);

    // The parts of `step`. `entity` is the cart's id on the host, 0 when it has none.
    Step ask(const ContainerRequest& request, NetPlay* net, i64 nowMs);
    Step askCart(u32 cart, i32 entity, NetPlay* net, i64 nowMs);
    Step wait(NetPlay* net, i64 nowMs);

private:
    Step begin(NetPlay* net, i64 nowMs);
    void giveUp(NetPlay* net);

    bool waiting_ = false;
    bool isCart_ = false;
    ContainerRequest block_;
    u32 cart_ = 0;
    i32 entity_ = 0;
    i64 askedAtMs_ = 0;
};

// Whether the contents of this kind of screen are the host's to keep.
bool hostKeeps(item::ScreenKind kind);

// **After a click on an open screen**: tells the host what the container now holds. Only
// a difference is sent. Nothing without a `net`, or for a screen that is ours alone.
void sendContainerEdits(Game& game, NetPlay* net, const item::ContainerSession& session);

}  // namespace mc::play
