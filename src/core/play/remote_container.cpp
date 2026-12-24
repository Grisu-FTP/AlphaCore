// See remote_container.hpp.

#include "core/play/remote_container.hpp"

#include "core/net/tile_sync.hpp"

namespace mc::play {

RemoteContainer::Step RemoteContainer::step(Game& game, NetPlay* net, i64 nowMs)
{
    const ContainerRequest request = game.takeContainerRequest();
    const u32 cart = game.takeMinecartChestRequest();
    if (request.open) {
        return ask(request, net, nowMs);
    }
    if (cart != 0) {
        const int index = game.minecarts().indexOfId(cart);
        return askCart(cart, index >= 0 ? game.minecarts()[index].entityId : 0, net, nowMs);
    }
    return wait(net, nowMs);
}

RemoteContainer::Step RemoteContainer::ask(const ContainerRequest& request, NetPlay* net,
                                           i64 nowMs)
{
    giveUp(net);
    Step step;
    // A workbench holds nothing, so there is nobody to ask.
    if (net == nullptr || request.kind == tick::TickWorld::ContainerKind::Workbench) {
        step.action = Action::OpenBlock;
        step.block = request;
        return step;
    }
    if (!net->extensionsAllowed()) {
        step.action = Action::Say;
        step.message = "Chests and furnaces need a newer protocol than this server speaks.";
        return step;
    }
    isCart_ = false;
    block_ = request;
    return begin(net, nowMs);
}

RemoteContainer::Step RemoteContainer::askCart(u32 cart, i32 entity, NetPlay* net, i64 nowMs)
{
    giveUp(net);
    Step step;
    if (net == nullptr) {
        step.action = Action::OpenCart;
        step.cart = cart;
        return step;
    }
    if (!net->vehiclesShared() || entity == 0) {
        step.action = Action::Say;
        step.message = "Chest minecarts need a newer protocol than this server speaks.";
        return step;
    }
    isCart_ = true;
    cart_ = cart;
    entity_ = entity;
    return begin(net, nowMs);
}

RemoteContainer::Step RemoteContainer::begin(NetPlay* net, i64 nowMs)
{
    waiting_ = true;
    askedAtMs_ = nowMs;
    if (isCart_) {
        net->openTile(entity_, net::kCartTileY, 0);
    } else {
        net->openTile(block_.x, block_.y, block_.z);
    }
    return Step{};
}

RemoteContainer::Step RemoteContainer::wait(NetPlay* net, i64 nowMs)
{
    Step step;
    if (!waiting_ || net == nullptr) {
        waiting_ = false;
        return step;
    }
    if (isCart_ ? net->tileArrived(entity_, net::kCartTileY, 0)
                : net->tileArrived(block_.x, block_.y, block_.z)) {
        waiting_ = false;
        step.action = isCart_ ? Action::OpenCart : Action::OpenBlock;
        step.block = isCart_ ? ContainerRequest{} : block_;
        step.cart = isCart_ ? cart_ : 0;
        return step;
    }
    if (nowMs - askedAtMs_ > kAnswerMs || net->takeTileClosed()) {
        giveUp(net);
        step.action = Action::Say;
        step.message = "The host did not open that.";
    }
    return step;
}

// Another click has come before the answer to the last, or none will: the host need not
// go on watching that one.
void RemoteContainer::giveUp(NetPlay* net)
{
    if (waiting_ && net != nullptr) {
        net->closeTile();
    }
    waiting_ = false;
}

bool hostKeeps(item::ScreenKind kind)
{
    return kind == item::ScreenKind::Chest || kind == item::ScreenKind::Furnace
           || kind == item::ScreenKind::MinecartChest;
}

void sendContainerEdits(Game& game, NetPlay* net, const item::ContainerSession& session)
{
    if (net == nullptr || !hostKeeps(session.kind())) {
        return;
    }
    if (session.kind() == item::ScreenKind::MinecartChest) {
        net->sendCartEdits(game.minecarts(), session.minecartChest());
    } else if (const tick::TickWorld* world = game.screenWorld()) {
        net->sendTileEdits(*world, session.x(), session.y(), session.z());
    }
}

}  // namespace mc::play
