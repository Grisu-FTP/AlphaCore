// See view_state.hpp.

#include "core/play/view_state.hpp"

#include "core/block/registry.hpp"
#include "core/entity/player_body.hpp"
#include "core/play/watch_play.hpp"
#include "core/util/math_helper.hpp"

namespace mc::play {

void describeView(const Game& game, const render::WorldStreamer& streamer, const NetPlay* net,
                  float partial, bool playing, bool paused, net::ViewState* out)
{
    net::ViewState& v = *out;
    const tick::TickWorld* tick = streamer.worldTick();
    const bool body = !game.spectating();
    v.camera = game.viewCamera(partial);
    v.self = net != nullptr ? net->selfEntityId() : 1;
    v.thirdPerson = game.thirdPerson();
    v.paused = paused;
    v.worldTime = tick != nullptr ? tick->time() : streamer.level().time;
    v.partial = partial;
    v.fogMedium = u8(game.fogMedium());
    v.fogBrightness = game.fogBrightness(partial);
    game.feet(&v.feetX, &v.feetY, &v.feetZ);
    if (body) {
        // Between the ticks, where the body is drawn.
        const entity::PlayerBody& b = game.body();
        const double prevY = b.prevEyeY - (b.posY - b.y);
        v.feetX = b.prevX + (b.x - b.prevX) * double(partial);
        v.feetY = prevY + (b.y - prevY) * double(partial);
        v.feetZ = b.prevZ + (b.z - b.prevZ) * double(partial);
    }
    if (v.thirdPerson && game.scene().self != nullptr) {
        describeBody(*game.scene().self, partial, out);
    }
    // **What is in the hand.** Not an empty hand for a camera with no body, but no
    // hand: an empty one draws the player's own arm.
    v.handShown = body && !v.thirdPerson;
    const render::HeldItemState& hand = game.hand();
    v.handItem = i32(hand.item());
    v.handEquipped = hand.equippedProgress(partial);
    v.handSwing = hand.swingProgress(partial);
    // What the hands are on: the box around the aimed block and the cracks of
    // the one being dug, both from the tick world.
    const entity::RayHit& aim = game.outlineAim();
    // **An entity under the crosshair takes the block's place**, so there is no
    // box: `objectMouseOver` is the entity, and `RenderGlobal.drawSelectionBox`
    // only ever runs for a `TILE`. See `Game::entityAimed`.
    v.selected = tick != nullptr && aim.hit && !game.entityAimed() && playing;
    if (v.selected) {
        v.selection = block::selectionBox(tick->blockAt(aim.x, aim.y, aim.z),
                                          tick->dataAt(aim.x, aim.y, aim.z))
                          .offset(double(aim.x), double(aim.y), double(aim.z));
    }
    // **The crack follows the break, not the crosshair.**
    const item::BlockBreaker& breaker = game.breaker();
    v.crack = tick != nullptr && body ? breaker.crackStage(partial) : -1;
    v.crackX = breaker.x();
    v.crackY = breaker.y();
    v.crackZ = breaker.z();
    // **The flames over the view** while the fire counter runs -- `ItemRenderer`'s method
    // asks nothing else. Spectator has no body to be alight, and no head to put
    // inside a block or under water.
    v.burning = body && game.vitals().fire > 0;
    v.insideTile = body ? game.insideBlockTile() : -1;
    v.underwater = body && game.eyeInWater();
    v.waterLight = v.underwater ? game.waterOverlayLight() : u8(0xFF);
}

u8 heldItemLight(const tick::TickWorld* world, const net::ViewState& view)
{
    if (world == nullptr) {
        return 0;
    }
    const i32 x = MathHelper::floorDouble(view.feetX);
    const int y = int(MathHelper::floorDouble(view.feetY + double(entity::kEyeHeight)));
    const i32 z = MathHelper::floorDouble(view.feetZ);
    return u8((world->skyLightAt(x, y, z) << 4) | world->blockLightAt(x, y, z));
}

}  // namespace mc::play
