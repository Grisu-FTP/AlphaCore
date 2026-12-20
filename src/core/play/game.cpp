#include "core/play/game.hpp"

#include "core/audio/block_sound.hpp"
#include "core/diag/section_timer.hpp"
#include "core/entity/block_contact.hpp"
#include "core/entity/fire_entry.hpp"
#include "core/entity/persistence.hpp"
#include "core/entity/water_entry.hpp"
#include "core/item/registry.hpp"
#include "core/item/tool_rules.hpp"
#include "core/item/use.hpp"
#include "core/render/player_model.hpp"
#include "core/settings/sensitivity.hpp"
#include "core/tick/behaviour.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/coord_text.hpp"
#include "core/util/math_helper.hpp"
#include "core/world/daylight.hpp"
#include "core/world/level_data.hpp"
#include "core/play/debug_commands.hpp"
#include "core/play/host_play.hpp"
#include "core/play/net_play.hpp"

#include "core/diag/log.hpp"

#include <cmath>
#include <vector>

namespace mc::play {

namespace {

// How long a respawn waits for the spawn column before standing the player up
// anyway: ten seconds. An Old 3DS generating the ground there needs most of them,
// and a console whose column is in does not wait at all.
constexpr int kSpawnWaitTicks = 200;

// Holding a hand button repeats its action every this many ticks, as the 3DS
// build's `editBlocks` does (a1.1.2 repeats a held right mouse button at 4).
constexpr i64 kRepeatTicks = 5;

// Stick look speed at full deflection, degrees a second. The a1.1.2 curve and
// the sensitivity setting arrive with the options screen.
constexpr float kLookDegreesPerSecond = 150.0f;

constexpr float kDeg = 3.14159265358979f / 180.0f;

float clampPitch(float pitch)
{
    return pitch > 90.0f ? 90.0f : (pitch < -90.0f ? -90.0f : pitch);
}

}  // namespace

Game::Game(render::WorldStreamer& streamer, render::ChunkRenderer& chunks, i64 seed)
    : streamer_(streamer), chunks_(chunks), vitals_(seed ^ 0x7ea1), entities_(seed),
      pickupRand_(seed ^ 0x9095), seed_(seed)
{
}

Game::~Game() = default;

// **`World`'s method -- what the world itself asks the mixer
// for, and what this port was missing entirely.**
//
// Core plays a great deal through `TickWorld::playSoundAt` rather than through
// the caller: a pressure plate's click, a door, a lever, a fuse -- and
// `random.hurt`, which `PlayerVitals::attack` plays on **every** point of
// damage the player takes. With no sink installed every one of those was
// silent, and a cactus in particular then does nothing a player can perceive:
// no noise, no flash, and half a heart off a bar at the bottom of a television.
// That is what "a cactus never hurts me" was. The damage was landing all along
// -- see tests/block_contact_test.cpp, and the Cemu run in docs/current-work.md.
//
// **A second player on this console hears only themselves** (`SoundScope::Own`):
// what they click, and what comes from exactly where they stand, which is where
// everything a body does is played and nothing else is.
void Game::playTickSound(void* ctx, const char* key, double x, double y, double z, float volume,
                         float pitch)
{
    Game* self = static_cast<Game*>(ctx);
    if (self->soundScope_ == SoundScope::Own && !self->handsBusy_
        && (x != self->body_.x || z != self->body_.z)) {
        return;
    }
    if (self->sound_ != nullptr) {
        self->sound_->playSoundAt(key, x, y, z, volume, pitch);
    }
}

// `World`'s method -- World.playRecord, the jukebox's one seam.
// A null track is the stop, which is `BlockJukeBox.ejectRecord`'s own call; the
// engine takes both. The cell's centre is where the source stands.
void Game::playRecordSound(void* ctx, const char* track, i32 x, int y, i32 z)
{
    Game* self = static_cast<Game*>(ctx);
    // `RenderGlobal.playRecord(name, ...)`: a non-null name shows
    // "Now playing: C418 - <name>" over the hotbar for 60 ticks.
    if (track != nullptr) {
        self->recordMessage_.start(track);
    }
    // One jukebox, one voice, and the first player's world has it.
    if (self->sound_ != nullptr && self->soundScope_ == SoundScope::World) {
        self->sound_->playRecord(track, double(x), double(y), double(z));
    }
}

// **The screens a chest, a workbench and a furnace open.** Without this sink
// `blockActivated` still takes the click and still answers true -- the block is
// used, nothing is placed against it -- and then opens nothing, which is what a
// headless caller gets and what this port had: a workbench that could be walked
// up to and clicked all day. It is held rather than acted on; see
// `ContainerRequest`.
void Game::requestContainer(void* ctx, tick::TickWorld::ContainerKind kind, i32 x, int y, i32 z)
{
    Game* game = static_cast<Game*>(ctx);
    game->containerRequest_.open = true;
    game->containerRequest_.kind = kind;
    game->containerRequest_.x = x;
    game->containerRequest_.y = y;
    game->containerRequest_.z = z;
}

// a method of another original class reaching the streamer: a furnace's or a chest's contents changed,
// so the column is written at the next save. **Not a block write** -- nothing
// drawn moved, so there is no remesh -- and nothing else in the column is dirty
// either, which is why a missing sink means a chest that saves empty.
void Game::markTileEntityColumn(void* ctx, i32 x, i32 z)
{
    static_cast<render::WorldStreamer*>(ctx)->markColumnModified(x, z);
}

// `World`'s method -- the only non-block question a block
// behaviour asks in this version, and the seam `pressurePlateSense` reads
// through `TickWorld::anyEntityIn`. 3DAlpha's `ctr::anyEntityIn` in the same
// shape.
//
// **The player answers to all three filters.** `EntityPlayer` extends
// `EntityLiving`, which is what a field of another original class ("mobs") selects on, and a field of another original class
// ("players") is the narrowest of the three and still includes them -- so a
// wooden or a stone plate both feel a player standing on them.
bool Game::anyEntityIn(void* ctx, const AABB& box, tick::EntityFilter filter)
{
    Game* game = static_cast<Game*>(ctx);
    if (game->body_.box.intersects(box)) {
        return true;
    }
    // **A host's guests answer all three, as the host does**: they are
    // players in this world, and a plate one of them stands on is pressed
    // here and the wire carries the change to everybody. See `refreshGuests`.
    for (int g = 0; g < game->guestCount_; ++g) {
        if (game->guests_[g].box.intersects(box)) {
            return true;
        }
    }
    // **An animal answers two of the three.** a field of another original class selects `EntityLiving`,
    // which a cow is, and a field of another original class selects `EntityPlayer`, which it is not -- so
    // a cow presses a stone plate and not a wooden one's player-only cousin.
    if (filter != tick::EntityFilter::Players) {
        const entity::MobSystem& mobs = game->entities_.mobs();
        for (int i = 0; i < mobs.count(); ++i) {
            if (mobs[i].alive && mobs[i].body.box.intersects(box)) {
                return true;
            }
        }
    }
    // **A dropped item is neither a mob nor a player**, which is the whole
    // observable difference between the two plates: a stack of dirt thrown on
    // to a wooden plate presses it and the same stack on a stone plate does
    // nothing.
    //
    // **`Solid` goes on to the vehicles, sand and TNT and stops there**: those
    // are the other classes that set `preventEntitySpawning`, which is what a
    // block placement asks about.
    if (filter != tick::EntityFilter::Everything && filter != tick::EntityFilter::Solid) {
        return false;
    }
    const bool everything = filter == tick::EntityFilter::Everything;
    const Entities& all = game->entities_;
    const entity::ItemEntitySystem& drops = all.drops();
    for (int i = 0; everything && i < drops.count(); ++i) {
        if (drops[i].box.intersects(box)) {
            return true;
        }
    }
    // **Nor is anything else**, and a wooden plate's
    // `getEntitiesWithinAABBExcludingEntity(null, box)` takes every entity
    // there is: a boat, a cart, falling sand, lit TNT, an arrow stuck in the
    // plate, a painting hanging low enough to reach into it.
    const entity::BoatSystem& boats = all.boats();
    for (int i = 0; i < boats.count(); ++i) {
        if (boats[i].alive && boats[i].box.intersects(box)) return true;
    }
    const entity::MinecartSystem& carts = all.minecarts();
    for (int i = 0; i < carts.count(); ++i) {
        if (carts[i].alive && carts[i].box.intersects(box)) return true;
    }
    const entity::FallingBlockSystem& falling = all.falling();
    for (int i = 0; i < falling.count(); ++i) {
        if (falling[i].alive() && falling[i].box.intersects(box)) return true;
    }
    const entity::PrimedTntSystem& tnt = all.tnt();
    for (int i = 0; i < tnt.count(); ++i) {
        if (tnt[i].alive() && tnt[i].box.intersects(box)) return true;
    }
    if (!everything) {
        // **The other players, as the session last placed them.** A guest's
        // world has no guests of its own, so without these a guest could put a
        // block inside the host or another guest -- which the host, asking
        // the same question of its own copy, would then refuse.
        const net::RemoteEntities* others = all.sessionPlayers();
        const int count = others != nullptr ? others->playerCount() : 0;
        const double half = double(entity::kPlayerWidth / 2.0f);
        for (int i = 0; i < count; ++i) {
            const net::RemotePlayer& other = others->player(i);
            if (!other.used) {
                continue;
            }
            const AABB body{other.x - half, other.y, other.z - half, other.x + half,
                            other.y + double(entity::kPlayerHeight), other.z + half};
            if (body.intersects(box)) {
                return true;
            }
        }
        return false;
    }
    const entity::ArrowSystem& arrows = all.arrows();
    for (int i = 0; i < arrows.count(); ++i) {
        if (arrows[i].alive && arrows[i].box.intersects(box)) return true;
    }
    const entity::SnowballSystem& snowballs = all.snowballs();
    for (int i = 0; i < snowballs.count(); ++i) {
        if (snowballs[i].alive && snowballs[i].box.intersects(box)) return true;
    }
    const entity::PaintingSystem& paintings = all.paintings();
    for (int i = 0; i < paintings.count(); ++i) {
        if (paintings[i].alive && paintings[i].box.intersects(box)) return true;
    }
    return false;
}

ContainerRequest Game::takeContainerRequest()
{
    const ContainerRequest request = containerRequest_;
    containerRequest_ = ContainerRequest{};
    return request;
}

void Game::spawnDrop(void* ctx, double x, double y, double z, u16 item, int count)
{
    Game* game = static_cast<Game*>(ctx);
    if (game->world() != nullptr) {
        game->entities_.drops().spawn(*game->world(), x, y, z, item::ItemId(item), count, 0,
                                      entity::kBlockDropPickupDelay);
    }
}

// `TickWorld::spawnItemStack`: a broken chest's contents, each clump thrown on
// its own motion. Unset on a remote world, like the drop sink -- the host owns
// the chest and sends what comes out of it.
void Game::spawnStack(void* ctx, double x, double y, double z, u16 item, int count, i16 damage,
                      double motionX, double motionY, double motionZ)
{
    Game* game = static_cast<Game*>(ctx);
    if (game->world() != nullptr) {
        game->entities_.drops().spawnMoving(*game->world(), x, y, z, item::ItemId(item), count,
                                            damage, motionX, motionY, motionZ);
    }
}

void Game::begin()
{
    const world::LevelData& level = streamer_.level();
    const world::PlayerData& player = level.player;

    // spawnPosition answers the saved player's *eye* when there is one, and the
    // spawn block otherwise -- 3DAlpha's `runGame` reads it the same way.
    double x = 0.0, y = 64.0, z = 0.0;
    streamer_.spawnPosition(&x, &y, &z);
    body_ = entity::PlayerBody{};
    body_.setFeet(x, player.present ? y - double(entity::kEyeHeight) : y, z);
    body_.snapRenderPosition();
    yaw_ = player.present ? player.rotation[0] : 0.0f;
    pitch_ = player.present ? clampPitch(player.rotation[1]) : 0.0f;

    vitals_ = entity::PlayerVitals(seed_ ^ 0x7ea1);
    if (player.present) {
        vitals_.load(player);
        inventory_.load(player.inventory);
        body_.motionX = player.motion[0];
        body_.motionY = player.motion[1];
        body_.motionZ = player.motion[2];
        body_.onGround = player.onGround;
        body_.fallDistance = player.fallDistance;
    }
    // **A remote player has no health this console is allowed to take away.**
    // Protocol 2 carries no health packet in either direction -- see
    // `kHasServerSideDamage` -- so a client that ran its own fall, drowning and
    // fire damage would kill a player the server believes is fine, and put a
    // game-over screen over a world that never stopped. The one blow that does
    // cross is another console's, through `packet::UseEntity`, and `takeHit`
    // applies that explicitly. 3DAlpha's `runGame` sets the same flag for the
    // same reason.
    // **And Creative is invulnerable too**, which is ours: a1.1.2 has no
    // gamemode, so nothing in it hurts a Creative player and the flag is how
    // that is said. See core/entity/player_vitals.hpp, which short-circuits
    // `attack` at the top. `setRules` sets the same flag; this is the entry
    // that runs when the mode was settled before the world opened.
    vitals_.invulnerable = remote() || creative_;
    // **Flight is off at world entry, every time.** See `flying_`.
    flying_ = false;
    lastJumpTap_ = -1.0f;
    // **A player who has never stood here is lifted out of the ground once the
    // column arrives; a saved one only waits for it.** a1.1.2 builds the player,
    // lifts it, and then reads `Pos`, `Rotation` and `Motion` over the top, so a
    // saved player stands and looks exactly where they were saved. **A remote one
    // waits for the server instead**: a method of another original class is what places them, and
    // lifting them out of terrain that has not arrived yet would put them
    // somewhere the server then has to drag them back from.
    respawnPending_ = !remote();
    spawnLiftOwed_ = !player.present;
    spawnWaitTicks_ = 0;
    inventoryEdited();

    if (tick::TickWorld* tick = world()) {
        // **The server owns what a broken block drops.** It sends a Pickup
        // Spawn for it, `RemoteEntities` puts that in the same pool, and a
        // local sink beside it would be a second copy of every drop.
        tick->setDropSink(remote() ? nullptr : &Game::spawnDrop, this);
        // **And what a broken chest spills**, which has its own sink: without it
        // the chest vanished with everything in it.
        tick->setStackSink(remote() ? nullptr : &Game::spawnStack, this);
        // The world's own voice. `setSound` runs before a world is open, so
        // this is where the sinks actually land.
        tick->setSoundSink(sound_ != nullptr ? &Game::playTickSound : nullptr, this);
        tick->setRecordSink(&Game::playRecordSound, this);
        tick->setContainerSink(&Game::requestContainer, this);
        tick->setColumnModifiedSink(&Game::markTileEntityColumn, &streamer_);
        // **Without this a pressure plate never arms.** `anyEntityIn` is
        // unset by default (the honest answer for a headless world with
        // nobody in it), and `pressurePlateSense` has nothing else to ask.
        tick->setEntityQuery(&Game::anyEntityIn, this);
        // **And the entity half of `getCollidingBoundingBoxes`**, which this
        // port had left unbound: a player walked through a parked cart and a
        // cart rolled through the cow on the track. 3DAlpha's `runGame` binds
        // the same. See core/entity/entity_boxes.hpp.
        entities_.bindBoxes(*tick, &body_);
    }
    containerRequest_ = ContainerRequest{};
    minecartChestRequest_ = 0;
    // **Every pool at once**: bound to the save, and the tile-entity and column
    // sinks installed, which is what makes a sign keep its text and a cage keep
    // its mob across an eviction. See core/play/entities.hpp.
    entities_.begin(streamer_);
    // **The server's animals land in this console's pool**, so the wire's mobs
    // and a single-player world's are one list and one draw call. Null in single
    // player, which is also what takes the remote pool back out of the scene.
    //
    // **Whichever end of a session this console is**: a guest reads the stream
    // it is sent, a host reads what it is sending everybody else, and both are
    // `net::RemoteEntities`. The host's half was missing, which is the whole of
    // why a host saw no guests -- the bodies were there, kept up to date by
    // `WorldServer`'s local sink, and nothing had ever asked for them.
    bindSession();
    entities_.setPredictPaintings(net_ != nullptr);
    entities_.setGuest(false);
    int carried = 0;
    for (const item::ItemStack& stack : inventory_.main) {
        carried += stack.empty() ? 0 : int(stack.count);
    }
    diag::logPrintf("game: player at %.1f %.1f %.1f, health %d, %d items, %s", body_.x, body_.y,
                 body_.z, int(vitals_.health), carried, player.present ? "saved" : "new");
}

void Game::bindSession()
{
    entities_.setSession(net_ != nullptr    ? &net_->entities()
                         : host_ != nullptr ? &host_->entities()
                                            : nullptr,
                         net_ != nullptr);
}

void Game::setHost(HostPlay* host)
{
    host_ = host;
    bindSession();
}

void Game::placeAt(double x, double eyeY, double z, float yaw, float pitch)
{
    body_.setFeet(x, eyeY - double(entity::kEyeHeight), z);
    body_.snapRenderPosition();
    yaw_ = yaw;
    pitch_ = clampPitch(pitch);
    respawnPending_ = false;
}

// a method of another original class: where the server says, at a dead stop. The render position is
// snapped with it so the frames between this and the next tick do not draw the
// player sliding there from wherever they thought they were.
void Game::teleportTo(double x, double feetY, double z)
{
    body_.setFeet(x, feetY, z);
    body_.motionX = 0.0;
    body_.motionY = 0.0;
    body_.motionZ = 0.0;
    body_.fallDistance = 0.0f;
    body_.snapRenderPosition();
    respawnPending_ = false;
    teleportPending_ = false;
    spawnWaitTicks_ = 0;
}

void Game::faceTowards(float yawDegrees, float pitchDegrees)
{
    yaw_ = std::fmod(yawDegrees, 360.0f);
    pitch_ = clampPitch(pitchDegrees);
}

bool Game::debugSpawnMob(entity::MobType type)
{
    tick::TickWorld* tick = world();
    if (remote() || tick == nullptr) {
        return false;
    }
    double x, y, z;
    feet(&x, &y, &z);
    const bool spawned = entities_.mobs().spawn(*tick, type, x, y, z, yaw_);
    diag::logPrintf("game: debug spawn %s at %.1f %.1f %.1f: %s",
                    entity::mobDef(type).saveId, x, y, z, spawned ? "ok" : "refused");
    return spawned;
}

bool Game::debugTeleport(double x, double feetY, double z)
{
    if (remote() || world() == nullptr) {
        return false;
    }
    diag::logPrintf("game: debug teleport to %.2f %.2f %.2f", x, feetY, z);
    if (spectator_) {
        flyX_ = x;
        flyY_ = feetY + double(entity::kEyeHeight);
        flyZ_ = z;
        return true;
    }
    // Off the vehicle first: a rider's next tick puts them back in its seat,
    // which would undo the teleport before it was drawn.
    if (entities_.riding()) {
        (void) entities_.dismount();
    }
    teleportTo(x, feetY, z);
    flying_ = flying_ && creative_;
    teleportPending_ = true;
    return true;
}

bool Game::debugSetTimeOfDay(i64 timeOfDay)
{
    tick::TickWorld* tick = world();
    if (remote() || tick == nullptr) {
        return false;
    }
    const i64 next = debug::nextTimeOfDay(tick->time(), timeOfDay);
    diag::logPrintf("game: debug time %lld -> %lld", (long long) tick->time(), (long long) next);
    tick->setTime(next);
    return true;
}

void Game::setRules(settings::Gamemode gamemode, settings::Difficulty difficulty)
{
    creative_ = gamemode == settings::Gamemode::Creative;
    // A break half done in the old mode is not carried into the new one.
    breaker_.reset();
    // **Leaving Creative has to put the player back on the ground**, because
    // the pause menu can change the mode without leaving the world and the
    // toggle that would switch flight off is Creative's own. A player left
    // hanging would have no way down but to switch the mode back.
    flying_ = flying_ && creative_;
    // **Nothing in a Creative world hurts.** The flag is the vitals' own and
    // short-circuits `attack` at the top; see core/entity/player_vitals.hpp.
    // A remote world keeps it for its own reason -- protocol 2 carries no
    // health -- so the two are an or and not an assignment.
    vitals_.invulnerable = remote() || creative_;
    if (creative_) {
        // **A Creative player who was already dying stops.** Survival can be
        // switched out of from the game-over screen, and a corpse that is now
        // invulnerable would lie there forever: `vitals_.tick` never revives
        // it, because nothing in a1.1.2 ever does.
        if (!vitals_.alive()) {
            vitals_.respawn();
            inventoryEdited();
        }
        // The starting hand, and **only when there is nothing to lose**: a
        // world switched to Creative with a full backpack keeps it. Derived
        // rather than curated -- the first nine of the catalogue, whatever the
        // item table says those are. 3DAlpha fills the same nine for the same
        // reason; see core/item/inventory.hpp on `fillHandFromPalette`.
        if (inventory_.empty()) {
            inventory_.fillHandFromPalette();
            inventoryEdited();
        }
    }
    const bool spectator = gamemode == settings::Gamemode::Spectator;
    if (spectator && !spectator_) {
        flyX_ = body_.x;
        flyY_ = body_.eyeY();
        flyZ_ = body_.z;
    } else if (!spectator && spectator_) {
        // **The body goes where the camera is, which is 3DAlpha's
        // `placeBodyUnderCamera`.** The body has not moved since the flight
        // began -- it is not ticked in Spectator -- so switching back without
        // this drops the player wherever they were before they took off, which
        // reads as the mode switch doing nothing at all. `flyY_` is the eye, so
        // it converts to feet the same way `placeAt` does.
        body_.setFeet(flyX_, flyY_ - double(entity::kEyeHeight), flyZ_);
        body_.snapRenderPosition();
        // Falling out of flight is not a fall: a1.1.2 counts fall damage from
        // `fallDistance`, and a camera that has been 60 blocks up all along has
        // not been falling. Nor does it crouch, or fly on with the speed the body
        // had when it took off.
        body_.fallDistance = 0.0f;
        body_.motionX = 0.0;
        body_.motionY = 0.0;
        body_.motionZ = 0.0;
        body_.onGround = false;
        sneaking_ = false;
        sprint_.cancel();
        // Health, air and fire are left exactly as they were: Spectator does
        // not tick vitals, so they are still the ones the body had when it
        // took off.
        respawnPending_ = false;
    }
    spectator_ = spectator;
    difficulty_ = int(difficulty);
}

// The engine, and the two sinks that carry the world's own sounds into it. It
// is installed here rather than in `begin` because the engine arrives before
// the world does and may be null, which is a card with no `resources/`.
void Game::setSound(audio::SoundEngine* sound, SoundScope scope)
{
    sound_ = sound;
    soundScope_ = scope;
    if (tick::TickWorld* tick = world()) {
        tick->setSoundSink(sound != nullptr ? &Game::playTickSound : nullptr, this);
        tick->setRecordSink(&Game::playRecordSound, this);
    }
}

void Game::setLook(float gain, bool invert)
{
    lookGain_ = gain;
    invertLook_ = invert;
}

int Game::score() const
{
    return int(streamer_.level().player.score);
}

void Game::end()
{
    saveToLevel();
    entities_.end(streamer_);
    if (tick::TickWorld* tick = world()) {
        tick->setDropSink(nullptr, nullptr);
        tick->setStackSink(nullptr, nullptr);
        tick->setSoundSink(nullptr, nullptr);
        tick->setRecordSink(nullptr, nullptr);
    }
}

void Game::saveToLevel()
{
    // **A server's world is not this console's to save.** The columns came off
    // the wire, the level is a stub `openRemote` made, and writing a player
    // into it would leave a save on the card for a world that is not here.
    if (remote()) {
        return;
    }
    const tick::TickWorld* tick = world();
    const i64 time = tick != nullptr ? tick->time() : streamer_.level().time;
    // The eye, not the feet: level.dat's Pos is Entity.posY, which is the eye.
    if (spectator_) {
        streamer_.setPlayerState(flyX_, flyY_, flyZ_, yaw_, pitch_, time);
        // At rest, because the position above is a camera's: a fall belonging to
        // wherever the body was left would be taken from there instead.
        streamer_.setPlayerMotion(0.0, 0.0, 0.0, false, 0.0f);
        return;
    }
    streamer_.setPlayerState(body_.x, body_.eyeY(), body_.z, yaw_, pitch_, time);
    streamer_.setPlayerMotion(body_.motionX, body_.motionY, body_.motionZ, body_.onGround,
                              body_.fallDistance);
    streamer_.setPlayerVitals(vitals_.health, vitals_.hurtTime, vitals_.deathTime,
                              vitals_.attackTime, vitals_.air, vitals_.fire);
    // **The inventory only when it changed.** The streamer copies up to forty
    // stacks and the NBT each one preserved, and this runs every tick.
    if (savedInventorySerial_ != inventorySerial_) {
        savedInventorySerial_ = inventorySerial_;
        std::vector<item::ItemStack> stacks;
        inventory_.save(&stacks);
        streamer_.setPlayerInventory(stacks);
    }
}

entity::PlayerContext Game::context()
{
    healthBefore_ = int(vitals_.health);
    entity::PlayerContext ctx{*world(), body_, inventory_};
    ctx.drops = &entities_.drops();
    ctx.difficulty = difficulty_;
    ctx.yawDegrees = yaw_;
    return ctx;
}

void Game::recordHarm(const entity::Harm& harm)
{
    if (harm.landed) {
        inventoryEdited();  // armour wears
        ++hitsTaken_;
        damageTaken_ += healthBefore_ - int(vitals_.health);
    }
    if (harm.died) {
        diag::logPrintf("game: died");
    }
}

void Game::respawn()
{
    vitals_.respawn();
    // **What was in the 2 x 2 grid is gone**: a death drops the pack and the armour
    // and not these, and a1.1.2's respawn is a new player with an empty one.
    for (item::ItemStack& stack : inventory_.crafting) {
        stack = item::ItemStack{};
    }
    breaker_.reset();
    // Out of the seat they died in, which would otherwise pull them back to it.
    (void) entities_.dismount();
    const world::LevelData& level = streamer_.level();
    body_ = entity::PlayerBody{};
    body_.setFeet(double(level.spawnX) + 0.5, double(level.spawnY) + 1.0,
                  double(level.spawnZ) + 0.5);
    body_.snapRenderPosition();
    respawnPending_ = true;
    spawnLiftOwed_ = true;
    teleportPending_ = false;
    spawnWaitTicks_ = 0;
    sneaking_ = false;
    yaw_ = -180.0f;
    pitch_ = 0.0f;
    inventoryEdited();
    diag::logPrintf("game: respawned");
}

void Game::liftIntoTheWorld()
{
    // The whole height of the world, not liftOutOfGround's default eight: a
    // spawn point that predates the spawn search sits at y 64 whatever the
    // ground does there. See 3DAlpha's `liftIntoTheWorld`.
    body_.liftOutOfGround(*world(), 128);
    body_.motionX = 0.0;
    body_.motionY = 0.0;
    body_.motionZ = 0.0;
    body_.fallDistance = 0.0f;
    body_.snapRenderPosition();
    pitch_ = 0.0f;
}

// **A throws one of what is in the hand.** a1.1.2 has no drop key at all --
// `dropOneItem` does not exist in it and the only callers of `dropPlayerItem`
// in the jar are the inventory screens spilling the stack on the cursor -- so
// the button is ours and the throw underneath it is the game's,
// `dropPlayerItemWithRandomChoice` with `flag` false. 3DAlpha puts it on A for
// the same reason this does: it is the one face button not spoken for out here.
//
// **The entity first, the stack second.** The pool refuses a throw when the
// heap will not hold another item -- the one spawn that refuses rather than
// evicting, because the item is still in the hand and nothing is lost by
// saying no -- so taking it off the hand first would destroy it.
void Game::dropHeldItem()
{
    item::ItemStack one = inventory_.main[inventory_.selected];
    if (one.empty()) {
        return;
    }
    one.count = 1;
    if (throwStack(one)) {
        spendHeld(1);
    }
}

bool Game::throwStack(const item::ItemStack& stack)
{
    tick::TickWorld* tick = world();
    if (tick == nullptr || stack.empty()) {
        return false;
    }
    entity::ItemEntitySystem& drops = entities_.drops();
    const u32 refusedBefore = drops.refused();
    // The eye, which is what `Entity` stores as its position and what
    // `dropPlayerItem` measures the throw from.
    if (drops.dropFromPlayer(*tick, body_.x, body_.eyeY(), body_.z, yaw_, pitch_,
                             item::ItemId(stack.id), int(stack.count), stack.damage)) {
        return true;
    }
    if (drops.refused() != refusedBefore) {
        refused_ = item::LimitedEntity::DroppedItem;
    }
    return false;
}

void Game::spill(const item::ItemStack* stacks, int count)
{
    for (int i = 0; i < count; ++i) {
        // The whole stack, not one of it: closing a screen is not a throw.
        (void) throwStack(stacks[i]);
    }
    inventoryEdited();
}

void Game::spendHeld(int count)
{
    item::ItemStack& stack = inventory_.main[inventory_.selected];
    if (count <= 0 || stack.empty()) {
        return;
    }
    const int left = int(stack.count) - count;
    if (left <= 0) {
        stack = item::ItemStack{};
    } else {
        stack.count = i8(left);
    }
    inventoryEdited();
}

void Game::wearHeld(int amount)
{
    item::ItemStack& stack = inventory_.main[inventory_.selected];
    if (amount <= 0 || stack.empty()) {
        return;
    }
    if (entity::wearStack(stack, amount)) {
        stack = item::ItemStack{};
    }
    inventoryEdited();
}

void Game::eye(double* x, double* y, double* z, float partial) const
{
    if (spectator_) {
        *x = flyX_;
        *y = flyY_;
        *z = flyZ_;
        return;
    }
    *x = body_.renderX(partial);
    *y = body_.cameraEyeY(partial);
    *z = body_.renderZ(partial);
}

void Game::look(double* dx, double* dy, double* dz) const
{
    const float sy = std::sin(yaw_ * kDeg), cy = std::cos(yaw_ * kDeg);
    const float sp = std::sin(pitch_ * kDeg), cp = std::cos(pitch_ * kDeg);
    *dx = double(-sy * cp);
    *dy = double(-sp);
    *dz = double(cy * cp);
}

void Game::feet(double* x, double* y, double* z) const
{
    if (spectator_) {
        *x = flyX_;
        *y = flyY_ - double(entity::kEyeHeight);
        *z = flyZ_;
        return;
    }
    *x = body_.x;
    *y = body_.y;
    *z = body_.z;
}

Camera Game::camera(float partial) const
{
    Camera camera;
    eye(&camera.x, &camera.y, &camera.z, partial);
    camera.yaw = yaw_;
    camera.pitch = pitch_;

    // **`EntityRenderer.hurtCameraEffect`, which this port did not have.**
    // A1.1.2's whole visual answer to being hurt is here -- there is no red
    // flash in this version, only the lean -- so without it damage that is not
    // fatal shows up as nothing but a bar at the bottom of the screen moving.
    // Read together with the missing sound sink (see `playTickSound`), that is
    // why a cactus was reported as doing nothing at all.
    //
    //     float f = hurtTime - partialTick;
    //     if (health <= 0) { f = deathTime + partialTick;
    //                        glRotatef(40 - 8000 / (f + 200), 0, 0, 1); }
    //     f /= maxHurtTime;
    //     f = sin(f * f * f * f * PI);
    //     ... glRotatef(-f * 14, 0, 0, 1) between two turns of attackedAtYaw
    if (!spectator_) {
        if (!vitals_.alive()) {
            // The slow roll onto the ground, which is its own turn and not
            // steered by `attackedAtYaw`. Negated here because view_matrix.hpp's
            // helper rolls the other way; it starts at exactly zero, since
            // 8000 / 200 is 40.
            const float f = float(vitals_.deathTime) + partial;
            camera.deathRoll = -(40.0f - 8000.0f / (f + 200.0f));
        }
        if (vitals_.hurtTime > 0 && vitals_.maxHurtTime > 0) {
            float f = (float(vitals_.hurtTime) - partial) / float(vitals_.maxHurtTime);
            f = std::sin(f * f * f * f * 3.14159265358979f);
            camera.hurtRoll = f * 14.0f;
            camera.hurtYaw = vitals_.attackedAtYaw;
        }
    }
    // `EntityRenderer.d(F)`: 70 degrees, 60 with the head in water, and while
    // dead the angle is divided by `(1 - 500 / (deathTime + partial + 500)) * 2 + 1`,
    // which zooms in as the death animation runs.
    camera.fovDegrees = 70.0f;
    if (!spectator_) {
        if (eyeInWater()) {
            camera.fovDegrees = 60.0f;
        }
        if (!vitals_.alive()) {
            const float t = float(vitals_.deathTime) + partial;
            camera.fovDegrees /= (1.0f - 500.0f / (t + 500.0f)) * 2.0f + 1.0f;
        }
    }
    // `EntityRenderer.setupViewBobbing` (`iq.f`) returns at once while `options.thirdPersonView` (`fr.x`) is set.
    if (viewBobbing_ && !spectator_ && !thirdPerson()) {
        const float walked = body_.distanceWalked - bobPrevWalked_;
        camera.bobWalk = body_.distanceWalked + walked * partial;
        camera.bobAmplitude = bobPrevAmp_ + (bobAmp_ - bobPrevAmp_) * partial;
        camera.bobTilt = bobPrevTilt_ + (bobTilt_ - bobPrevTilt_) * partial;
    }
    return camera;
}

// Called once a frame **after** the ticks, because the camera is read after
// them: a stand-in filled before the ticks interpolates last tick's positions
// with this frame's `partial`, and the body then jumps against the camera.
void Game::syncSelfBody(float partial)
{
    const tick::TickWorld* tick = world();
    if (!selfBodyReady_) {
        selfBody_.renderYaw = selfBody_.prevRenderYaw = yaw_;
        selfBodyReady_ = true;
    }
    if (thirdPerson() && tick != nullptr) {
        net::RemotePlayer& me = selfBody_;
        me.x = body_.x;
        me.y = body_.y;
        me.z = body_.z;
        me.prevX = body_.prevX;
        me.prevZ = body_.prevZ;
        me.prevY = body_.prevEyeY - (body_.posY - body_.y);
        // The look is read every frame, so the head is smooth between ticks;
        // the body's own heading is `turnBody`'s, run on the tick.
        me.yaw = me.prevYaw = yaw_;
        me.pitch = me.prevPitch = pitch_;
        me.heldItem = i16(inventory_.selectedItem());
        for (int slot = 0; slot < 4; ++slot) {
            const item::ItemStack& piece = inventory_.armour[3 - slot];
            me.armour[slot] = piece.empty() ? -1 : render::armourMaterialOf(piece.id);
        }
        me.swing = me.prevSwing = hand_.swingProgress(partial);
        me.sneaking = sneaking_;
        me.riding = entities_.riding();
        me.hurtTime = vitals_.hurtTime;
        me.deathTime = vitals_.deathTime;
        me.dead = !vitals_.alive();
        me.burning = vitals_.fire > 0;
        const i32 bx = MathHelper::floorDouble(body_.x);
        const int by = int(MathHelper::floorDouble(body_.posY));
        const i32 bz = MathHelper::floorDouble(body_.z);
        me.light = u8((tick->skyLightAt(bx, by, bz) << 4) | tick->blockLightAt(bx, by, bz));
    }
}

Camera Game::viewCamera(float partial) const
{
    Camera cam = camera(partial);
    if (!thirdPerson()) {
        return cam;
    }
    // `EntityRenderer.orientCamera`'s 4-block boom, shortened to stop short of
    // whatever it meets so the lens is not buried in a wall.
    constexpr double kBoom = 4.0;
    constexpr double kClearance = 0.25;
    double lx = 0.0, ly = 0.0, lz = 0.0;
    look(&lx, &ly, &lz);
    const double sign = view_ == ViewMode::ThirdBack ? -1.0 : 1.0;
    const double dx = lx * sign, dy = ly * sign, dz = lz * sign;
    double reach = kBoom;
    const tick::TickWorld* tick = world();
    if (tick != nullptr) {
        const entity::RayHit hit = entity::rayTrace(*tick, cam.x, cam.y, cam.z, dx, dy, dz, kBoom);
        if (hit.hit) {
            const double hx = hit.hitX - cam.x, hy = hit.hitY - cam.y, hz = hit.hitZ - cam.z;
            reach = std::sqrt(hx * hx + hy * hy + hz * hz) - kClearance;
            reach = reach < 0.0 ? 0.0 : reach;
        }
    }
    cam.x += dx * reach;
    cam.y += dy * reach;
    cam.z += dz * reach;
    if (view_ == ViewMode::ThirdFront) {
        cam.yaw += 180.0f;
        cam.pitch = -cam.pitch;
    }
    return cam;
}

bool Game::eyeInWater() const
{
    const tick::TickWorld* tick = world();
    return tick != nullptr && entity::playerEyeInWater(*tick, body_);
}

bool Game::eyeInLava() const
{
    const tick::TickWorld* tick = world();
    return tick != nullptr && entity::playerEyeInLava(*tick, body_);
}

world::FogMedium Game::fogMedium() const
{
    // Spectator has no head to put under, as it has no body to set alight.
    if (spectator_) {
        return world::FogMedium::Air;
    }
    if (eyeInWater()) {
        return world::FogMedium::Water;
    }
    if (eyeInLava()) {
        return world::FogMedium::Lava;
    }
    return world::FogMedium::Air;
}

u8 Game::waterOverlayLight() const
{
    const tick::TickWorld* tick = world();
    if (tick == nullptr) {
        return 0xFF;
    }
    // Two thirds of the way up the body, not the hand's -- `getEntityBrightness`'s
    // own probe.
    const double probeY = body_.box.minY + (body_.box.maxY - body_.box.minY) * 0.66;
    const i32 wx = MathHelper::floorDouble(body_.x);
    const int wy = int(MathHelper::floorDouble(probeY));
    const i32 wz = MathHelper::floorDouble(body_.z);
    return u8((tick->skyLightAt(wx, wy, wz) << 4) | tick->blockLightAt(wx, wy, wz));
}

float Game::eyeBrightness() const
{
    const tick::TickWorld* tick = world();
    if (tick == nullptr) {
        return 1.0f;
    }
    // Spectator has no body, so it is the camera's own cell.
    const double probeX = spectator_ ? flyX_ : body_.x;
    const double probeY =
        spectator_ ? flyY_ : body_.box.minY + (body_.box.maxY - body_.box.minY) * 0.66;
    const double probeZ = spectator_ ? flyZ_ : body_.z;
    return world::lightBrightness(tick->lightValue(MathHelper::floorDouble(probeX),
                                                   int(MathHelper::floorDouble(probeY)),
                                                   MathHelper::floorDouble(probeZ)));
}

int Game::insideBlockTile() const
{
    const tick::TickWorld* tick = world();
    if (tick == nullptr || !entity::playerInsideOpaqueBlock(*tick, body_)) {
        return -1;
    }
    // The jar looks the block up at (posX, posY, posZ) -- not at the eye probe
    // `isEntityInsideOpaqueBlock` used -- and draws nothing if that cell is air.
    const block::BlockId id = tick->blockAt(MathHelper::floorDouble(body_.x),
                                            int(MathHelper::floorDouble(body_.posY)),
                                            MathHelper::floorDouble(body_.z));
    return id == block::kAir ? -1 : int(block::def(id).faces[2]);
}

void Game::frame(const GameInput& input, float dt, i64 nowTick, float partial)
{
    MC_SECTION("game.frame");
    tick::TickWorld* tick = world();
    if (tick == nullptr) {
        return;
    }

    if (input.viewPressed) {
        view_ = view_ == ViewMode::FirstPerson ? ViewMode::ThirdBack
                : view_ == ViewMode::ThirdBack ? ViewMode::ThirdFront
                                               : ViewMode::FirstPerson;
    }
    // **Creative's flight toggle: double-tap jump.** It is the gesture the game
    // this is modelled on uses, and on this pad it is the only one going spare
    // -- every face button and both shoulders are spoken for. Timed in seconds
    // for the reason `lastJumpTap_` gives. 3DAlpha does this in its frame loop;
    // it is here because this class is where a Wii U world's frame is.
    constexpr float kDoubleTapSeconds = 0.25f;
    sinceStart_ += dt;
    if (creative_ && input.jumpPressed) {
        if (lastJumpTap_ >= 0.0f && sinceStart_ - lastJumpTap_ < kDoubleTapSeconds) {
            flying_ = !flying_;
            // Consumed, so a third tap starts a new gesture rather than
            // toggling again off the second one.
            lastJumpTap_ = -1.0f;
        } else {
            lastJumpTap_ = sinceStart_;
        }
    }

    // Crouching cancels it rather than holding it back, so standing up again does not
    // resume a run asked for a minute ago.
    if (input.sprintGesture && creative_ && !flying_ && !sneaking_ && !dead()) {
        sprinting_ = sprint_.update(input.moveY, sinceStart_);
    } else {
        sprint_.cancel();
        sprinting_ = false;
    }

    if (dead() && !spectator_) {
        aim_ = entity::RayHit{};
        return;
    }

    const float turn = kLookDegreesPerSecond * lookGain_ * dt;
    yaw_ = std::fmod(yaw_ + input.lookX * turn, 360.0f);
    pitch_ = clampPitch(pitch_ - (invertLook_ ? -input.lookY : input.lookY) * turn);
    if (input.mouseTurnX != 0.0f || input.mouseTurnY != 0.0f) {
        yaw_ = std::fmod(yaw_ + settings::mouseTurnDegrees(input.mouseTurnX, mouseGain_), 360.0f);
        const float up = invertLook_ ? -input.mouseTurnY : input.mouseTurnY;
        pitch_ = clampPitch(pitch_ - settings::mouseTurnDegrees(up, mouseGain_));
    }
    if (spectator_) {
        flySpectator(input, dt);
        aim_ = entity::RayHit{};
        return;
    }
    if (input.hotbarStep != 0) {
        inventory_.cycle(input.hotbarStep);
        breaker_.reset();
        inventoryEdited();
    }
    if (input.hotbarSelect >= 0 && input.hotbarSelect < item::kHotbarSlots
        && input.hotbarSelect != inventory_.selected) {
        inventory_.selected = input.hotbarSelect;
        breaker_.reset();
        inventoryEdited();
    }
    if (input.sneakPressed) {
        // **The sneak button is the way off a boat, a cart or a pig.** a1.1.2
        // has no dismount at all -- nothing in the jar calls `mountEntity(null)`,
        // so the only way out of a boat is to break it -- which is a limit of
        // the version rather than one of its decisions, and a console needs a
        // button. The sneak is the one it costs nothing: crouching while riding
        // does nothing in this version either. 3DAlpha puts it on its own spare
        // face button for the same reason.
        //
        // **Getting off puts the player on the vehicle's roof**, not back in the
        // seat: that is `mountEntity`'s own tail, and with a boat and a cart
        // solid it is a place to stand rather than a place to sink through. See
        // core/entity/rider.hpp.
        if (entities_.riding()) {
            const entity::RiderSeat off = entities_.dismount();
            if (off.valid) {
                body_.setFeet(off.x, off.y, off.z);
                body_.snapRenderPosition();
            }
        } else {
            sneaking_ = !sneaking_;
        }
    }
    if (input.dropPressed) {
        dropHeldItem();
    }

    double ex, ey, ez, lx, ly, lz;
    eye(&ex, &ey, &ez, partial);
    look(&lx, &ly, &lz);
    aim_ = entity::rayTrace(*tick, ex, ey, ez, lx, ly, lz, blockReach());
    // `getMouseOver`'s second half: an entity within `kEntityReach` and nearer
    // than that block *is* `objectMouseOver`, and the block behind it is then
    // neither outlined, broken nor clicked. Computed here, with the frame's own
    // partial, because the outline is drawn off it as well as clicked.
    aimEntity_ = item::pickEntity(entities_.clickTargets(), ex, ey, ez, lx, ly, lz, aim_);

    // The Extra Setting `bedrockBridging`: with nothing under the crosshair, a
    // placement may still go in the air at the player's feet. Kept apart from
    // `aim_` because that is also what digging and the outline read, and a
    // bridge target names a real neighbour block that must never be broken.
    bridgeAim_ = entity::RayHit{};
    if (!aim_.hit && tick->bedrockBridging()) {
        double fx, fy, fz;
        feet(&fx, &fy, &fz);
        bridgeAim_ =
            entity::bridgeTarget(*tick, ex, ey, ez, lx, ly, lz, fx, fy, fz, blockReach());
    }

    handsBusy_ = true;
    editBlocks(input, nowTick);
    handsBusy_ = false;
}

double Game::blockReach() const
{
    return creative_ ? entity::kCreativeBlockReach : entity::kBlockReach;
}

// A block in hand and no entity in the way; the geometry is
// `entity::isTowerPlacement`'s.
bool Game::towerTarget() const
{
    const item::ItemId held = inventory_.selectedItem();
    return held > 0 && held < 256 && !aimEntity_.found()
           && entity::isTowerPlacement(aim_, body_.box);
}

// The button half of 3DAlpha's `editBlocks`: a fresh press acts at once, a
// held one repeats every kRepeatTicks. Entity targets are step 6.
//
// **In Creative the dig repeats as well**, which Survival's does not: there a
// held button accumulates progress in the tick loop below and the press only
// starts it, so a repeat here would be a second mechanism racing the first. A
// Creative break is instant and has no progress to accumulate, so without the
// repeat a held trigger would break exactly one block -- and clearing ground is
// most of what the mode is for. The interval is the placement's, because a dig
// and a place at different speeds off the same pair of triggers reads as one of
// them being broken.
void Game::editBlocks(const GameInput& input, i64 nowTick)
{
    MC_SECTION("game.editBlocks");
    // **A hit on a mob is the whole of that press.** a1.1.2 re-fires its click
    // every quarter second while the button is down and goes on to dig
    // whatever the crosshair finds once the target is gone; here the press
    // that landed on an entity is spent on it, and the button has to come up
    // before it hits or digs again -- so holding the button through a fight
    // never tunnels into the block behind the mob.
    if (input.attackPressed || !input.attackHeld) {
        attackLatched_ = false;
    }
    const bool digRepeats = creative_ && input.attackHeld && !attackLatched_;
    const bool pressed = input.attackPressed || input.usePressed;
    // **Creative's tower**, the console editions' way of building straight up:
    // flying up with the place button held while looking down, the block goes
    // under the player as soon as there is room for it -- every tick rather
    // than every `kRepeatTicks`, so the column keeps up with the flight's 0.6
    // blocks a tick. `towerTarget` only answers yes for a cell already clear
    // of the player's box, so the faster repeat never sends a place the
    // placement itself would refuse; it is still held to one a tick so a
    // refusal for any other reason (the top of the world, a chunk not in) is
    // not retried every frame.
    const bool towering = creative_ && input.useHeld && !input.attackHeld && towerTarget()
                          && nowTick != lastEditTick_;
    const bool repeating =
        towering
        || ((input.useHeld || digRepeats) && nowTick - lastEditTick_ >= kRepeatTicks);
    if (!pressed && !repeating) {
        // **A held Survival dig swings on the click timer, not on the arm's
        // own.** `Minecraft.runTick` re-fires `clickMouse(0)` every quarter
        // second (5 ticks) while the button is down, sharing one timer with
        // the right button, and `clickMouse(0)` calls `swingItem` first --
        // restarting the arm mid-swing, whether or not anything is under the
        // crosshair. So a held dig is a swing cut off at 5 ticks of its 8,
        // quicker than the air swing of a single click; letting each swing
        // run to its end made it slower than the game's. The dig itself
        // accumulates in the tick loop and is none of this.
        if (!creative_ && input.attackHeld && !attackLatched_ && vitals_.alive()
            && nowTick - lastEditTick_ >= kRepeatTicks) {
            lastEditTick_ = nowTick;
            hand_.swing();
            if (net_ != nullptr) {
                net_->swing();
            } else if (host_ != nullptr) {
                host_->swing();
            }
        }
        return;
    }
    lastEditTick_ = nowTick;
    tick::TickWorld& tick = *world();
    const item::ItemId held = inventory_.selectedItem();
    // A block placed, a lever flicked, a block broken, a bow loosed and a boat
    // put on the water all make their own noise and their own entity through
    // here -- core/item/use plays the cue and fills the pool; this only says
    // where the speakers are and which pools exist. **Marked before either
    // entry point runs**, so a click the heap turned down can be told apart
    // from one that simply had nowhere to go.
    item::Effects fx = effects();
    const item::RefusalMark refusals = item::markRefusals(fx.entities);
    // The ray both branches use, rebuilt here at a whole tick: `frame` cast it
    // at `partial` for the outline, and a click is not a frame.
    double ex, ey, ez, lx, ly, lz;
    eye(&ex, &ey, &ez, 1.0f);
    look(&lx, &ly, &lz);

    if (input.attackPressed || (digRepeats && !input.usePressed)) {
        // **The arm swings whether or not it hit anything**, which is `nj`'s
        // own order: a method of another original class animates on the click and the block comes after.
        //
        // A held dig's repeat is the game's own `clickMouse(0)` every
        // `kRepeatTicks`, and it restarts the arm each time -- see above.
        hand_.swing();
        if (net_ != nullptr) {
            net_->swing();
        } else if (host_ != nullptr) {
            host_->swing();
        }
        // **An entity in the way is hit instead of the block behind it**, the
        // same precedence a right click already gives one. This is the only way
        // to break a boat, a cart or a painting, which is why none of the three
        // left anything on the ground before it existed.
        if (aimEntity_.found()) {
            attackLatched_ = true;
            breaker_.reset();
            attackAimedEntity(held, ex, ez);
            return;
        }
        if (!aim_.hit) {
            return;
        }
        if (creative_) {
            // **Instant, and it drops nothing.** Block hardness governs the
            // *progress* of a break, accumulated per tick through
            // the block's player-relative hardness; that mechanism is
            // Survival's and this is the path with none of it --
            // `PlayerController.onPlayerDestroyBlock` straight away, which is
            // `item::destroyBlock` under a render bracket. It is deliberately
            // not `harvestBlock`: a Creative player who was handed the block
            // back would be picking up what they already have infinitely many
            // of. See core/render/world_streamer.hpp on the two.
            render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
            streamer_.breakBlock(chunks_, aim_.x, aim_.y, aim_.z, fx);
            // **And the server is told, which 3DAlpha's Creative path does
            // not.** The server counts digs itself and puts back an edit it was
            // never told about, so a silent Creative break comes straight back
            // on the next Block Change. A break here always finishes, hence the
            // literal true. Worth taking back to 3DAlpha's ctr/main.cpp, where
            // the same branch sends nothing.
            if (net_ != nullptr) {
                net_->digStart(aim_.x, aim_.y, aim_.z, int(aim_.face), true, int(held));
            }
            return;
        }
        render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
        item::extinguishFireOnFace(tick, aim_.x, aim_.y, aim_.z, int(aim_.face));
        item::BreakContext ctx{tick, inventory_, fx};
        ctx.eyeInWater = entity::playerEyeInWater(tick, body_);
        ctx.onGround = body_.onGround;
        const bool broke = breaker_.click(ctx, aim_.x, aim_.y, aim_.z, int(aim_.face));
        if (broke) {
            inventoryEdited();
        }
        // **a method of another original class -- the start of a dig, and a 3 behind it when the
        // click itself finished the block.** The server does its own count and
        // ignores an edit it was not told about, so a block broken here and not
        // reported comes straight back on the next Block Change.
        if (net_ != nullptr) {
            net_->digStart(aim_.x, aim_.y, aim_.z, int(aim_.face), broke, int(held));
        }
        return;
    }

    if (!input.usePressed && !input.useHeld) {
        return;
    }

    // **An entity in the way is asked instead of the block**, which is
    // `Minecraft.clickMouse`'s own order: `objectMouseOver` is the entity, so
    // `interact` runs and the block behind it is never clicked -- even when
    // `interact` refuses. A boat or a plain cart takes the player aboard, a
    // chest cart opens its slots and a furnace cart takes coal, and any of those
    // ends the click.
    if (aimEntity_.found() && interactWithAimedEntity(held)) {
        return;
    }

    // a method of another original class: **the place goes out before the client tries
    // it**, because the server's answer is what makes it stick -- a block the
    // client put down and the server refused is taken away again by the Block
    // Change that follows.
    //
    // **A bridge target stands in for the click only for a block in the hand**:
    // anything else (a bucket, a door, a sign) wants a real surface.
    const bool bridging = !aim_.hit && bridgeUsable();
    const entity::RayHit& placeAim = bridging ? bridgeAim_ : aim_;
    if (net_ != nullptr && placeAim.hit && !aimEntity_.found()) {
        net_->place(int(held), placeAim.x, placeAim.y, placeAim.z, int(placeAim.face));
    }
    bool itemTook = false;
    bool blockTook = false;
    if (placeAim.hit && !aimEntity_.found()) {
        blockTook = streamer_.rightClick(chunks_, held, placeAim, body_.box, yaw_, fx, &itemTook);
    }
    if (blockTook) {
        // **Only when the click was taken**, which is `clickMouse`'s own split:
        // the hand swing after the right-click handler reports success.
        // Waving at a wall that
        // refuses the block does not swing.
        hand_.swing();
        if (net_ != nullptr) {
            net_->swing();
        } else if (host_ != nullptr) {
            host_->swing();
        }
        diag::logPrintf("game: used item %d on %d %d %d", int(held), int(placeAim.x), placeAim.y,
                        int(placeAim.z));
        // **Creative spends nothing; Survival spends what the item's own class
        // does.** `itemTook` is what tells a placement from a door opening --
        // only the first costs the stack -- and the cost itself is the item
        // table's answer. See item::spendOnUse, and 3DAlpha's `editBlocks` for
        // the same pair of rules.
        if (itemTook && !creative_) {
            wearHeld(item::wearOnUse(held));
            spendHeld(item::spendOnUse(held));
        }
    } else {
        // **The second entry point, and it runs only when the block refused.**
        // `Minecraft.clickMouse` tries `onPlayerRightClick` first and hands the
        // same press to `Item.onItemRightClick` when that returns false -- and
        // the second gets **no hit at all**: it casts its own ray, with its own
        // reach and its own rules about what the ray may stop on. That is why a
        // bucket cannot be expressed as a placement (it needs to see water, and
        // the crosshair's ray is not allowed to) and why **the bow and the boat
        // did nothing on this console at all** until it was called. See
        // core/item/use.hpp.
        useHeldItem(held, ex, ey, ez, lx, ly, lz, fx);
    }
    // **A guest's boat or cart is the host's**, like every other entity: the
    // click above decided whether it took and what it cost, and the one it put
    // down here goes back off the water or the rail as the host's arrives. See
    // `Entities::handOverPlacedVehicles`.
    if (net_ != nullptr && net_->vehiclesShared()) {
        entities_.handOverPlacedVehicles(
            [&](i32 x, int y, i32 z) { net_->placeOnCell(int(held), x, y, z); });
    }
    // Either entry point may have been the one refused -- a cart or a sign goes
    // through the first, a boat or an arrow through the second -- and both have
    // run by here whenever neither was taken. Held for the App to say out loud.
    const item::LimitedEntity refused = item::refusedSince(fx.entities, refusals);
    if (refused != item::LimitedEntity::None) {
        refused_ = refused;
    }
}

// **a method of another original class and the two blows that are not this console's to land.** A mob
// or a player a session owns belongs to whichever console is running them:
// resolving the damage here as well would be a second world arguing with the
// first, and the next position update would overwrite everything except the
// health already taken off. See `packet::UseEntity`.
void Game::attackAimedEntity(item::ItemId held, double fromX, double fromZ)
{
    tick::TickWorld& tick = *world();
    item::Effects fx = effects();
    const bool extensions = net_ != nullptr && net_->extensionsAllowed();

    if (extensions && aimEntity_.kind == item::EntityTarget::Kind::Mob) {
        const i32 id = entities_.mobs().at(aimEntity_.index).entityId;
        if (id != 0) {
            net_->attackEntity(id, int(held));
            // The tool still wears here: this console owns its own pack in
            // a1.1.2's multiplayer and pushes it back every second.
            if (!creative_) {
                wearHeld(item::wearOnHit(held));
            }
            return;
        }
    }
    // **A painting the host hung is the host's to take down**, so the blow goes
    // to it with the painting's id and the item drops there. A guest's own
    // unconfirmed one has no id and falls through to the local path below.
    if (extensions && aimEntity_.kind == item::EntityTarget::Kind::Painting) {
        const i32 id = entities_.paintings()[aimEntity_.index].entityId;
        if (id != 0) {
            net_->attackEntity(id, int(held));
            return;
        }
    }
    // **A boat or a cart the server announced is the server's to break**, as an
    // animal is: the blow goes to it and the planks drop there. Against a server
    // that is not this port no blow can be sent, and a copy broken here alone
    // would leave its drops on this screen only -- so nothing is hit. A boat
    // this player is steering is still the host's to break.
    if (net_ != nullptr && (aimEntity_.kind == item::EntityTarget::Kind::Boat
                            || aimEntity_.kind == item::EntityTarget::Kind::Minecart)) {
        const i32 id = aimEntity_.kind == item::EntityTarget::Kind::Boat
                           ? entities_.boats()[aimEntity_.index].entityId
                           : entities_.minecarts()[aimEntity_.index].entityId;
        if (id != 0) {
            if (extensions) {
                net_->attackEntity(id, int(held));
            }
            return;
        }
    }
    // **Another player, which no console resolves for itself.** The blow is sent
    // to whoever is running them and their own vitals decide what it costs --
    // there is no health on this wire.
    if (aimEntity_.kind == item::EntityTarget::Kind::Player) {
        if (fx.entities.players == nullptr) {
            return;
        }
        const i32 targetId = fx.entities.players->player(aimEntity_.index).id;
        bool sent = false;
        if (extensions) {
            net_->attackEntity(targetId, int(held));
            sent = true;
        } else if (host_ != nullptr) {
            // **A host swings through its own server**, not up a stream it is
            // not on: `WorldServer::hostAttack` writes the blow to whichever
            // guest that entity id belongs to. False is an id that is nobody
            // here any more, and then nothing was swung at and nothing wears.
            sent = host_->attackPlayer(targetId, int(held));
        }
        if (sent && !creative_) {
            wearHeld(item::wearOnHit(held));
        }
        return;
    }

    // The attacker's position, which only a living target reads: a struck animal
    // is knocked away from whoever hit it.
    item::Attacker attacker;
    attacker.present = true;
    attacker.x = fromX;
    attacker.z = fromZ;
    // **A Creative punch does not start a fight.** The same player the target
    // search refuses must not be handed a target through the back door of having
    // hit something. See `entity::MobPlayer::targetable`.
    attacker.provokes = !creative_;
    {
        // A dead animal drops what it drops and a struck one is shoved into a
        // field it may trample, so this is a world write like any other.
        render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
        item::attackEntity(tick, aimEntity_, held, fx, attacker);
    }
    // a method of another original class: **the stack wears on anything living it hits**, whether or
    // not the hit got past the target's window -- the call follows
    // `attackEntityFrom` without looking at its answer. A boat, a cart and a
    // painting are not `EntityLiving` and cost it nothing.
    if (!creative_ && aimEntity_.kind == item::EntityTarget::Kind::Mob) {
        wearHeld(item::wearOnHit(held));
    }
}

// a method of another original class -- useCurrentItemOnEntity. True when the entity took the click,
// which ends it: the block behind it is never reached.
bool Game::interactWithAimedEntity(item::ItemId held)
{
    // **The server's boat or cart is climbed into by asking.** Whoever sits in a
    // vehicle steers it, so the host has to agree first -- somebody may already
    // be in it -- and its answer puts this player aboard. A chest or furnace
    // cart opens nothing here: its contents and its fuel are the host's, and
    // nothing on the wire carries them. Against a server that is not this port
    // the click is simply taken: riding a copy the server keeps moving would be
    // a seat that jumps every packet.
    if (net_ != nullptr && (aimEntity_.kind == item::EntityTarget::Kind::Boat
                            || aimEntity_.kind == item::EntityTarget::Kind::Minecart)) {
        const bool boat = aimEntity_.kind == item::EntityTarget::Kind::Boat;
        const i32 id = boat ? entities_.boats()[aimEntity_.index].entityId
                            : entities_.minecarts()[aimEntity_.index].entityId;
        if (id != 0) {
            const entity::MinecartType type =
                boat ? entity::MinecartType::Rideable
                     : entities_.minecarts()[aimEntity_.index].type;
            if (type == entity::MinecartType::Furnace) {
                // **The host's furnace cart takes this player's coal** and is
                // pointed away from them there; the coal is this console's to
                // spend, as `EntityMinecart`'s method spends it from the clicker's hand.
                net_->ride(id, int(held));
                if (net_->vehiclesShared() && !creative_
                    && held == item::ItemId(mcver::Item::Coal)) {
                    spendHeld(1);
                }
            } else if (type == entity::MinecartType::Chest) {
                // **Its 27 slots are the host's**, asked for and mirrored as a
                // chest's are -- see `App::openMinecartChest`.
                minecartChestRequest_ = entities_.minecarts()[aimEntity_.index].id;
            } else if (!entities_.riding()) {
                net_->ride(id, int(held));
            }
            return true;
        }
    }
    item::Effects fx = effects();
    render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
    const item::EntityInteraction answer =
        item::interactWithEntity(*world(), aimEntity_, fx.entities, held, body_.x, body_.z);
    if (!answer.taken) {
        return false;
    }
    // **A chest cart's screen cannot come through the container sink**, which
    // names a cell; the cart hands back its own id instead. Held rather than
    // opened here, for the reason `ContainerRequest` gives: this runs inside the
    // edit path, halfway through a frame, and the screen is the App's.
    if (answer.opensMinecartChest != 0) {
        minecartChestRequest_ = answer.opensMinecartChest;
    }
    // **A furnace cart swallowed the coal**, and Survival pays for it the same
    // way a placement does.
    if (answer.spentFuel && !creative_) {
        spendHeld(1);
    }
    // **A guest's saddle goes on the host's pig**, which is the one that is
    // real: on this copy alone it was a saddle spent for a pig nobody else saw
    // saddled. Asked the way a boat is climbed into (`NetPlay::ride`), with the
    // saddle still the held item; the host checks it is a bare pig in reach.
    if (net_ != nullptr && aimEntity_.kind == item::EntityTarget::Kind::Mob
        && held == item::ItemId(mcver::Item::Saddle) && answer.becomes == 0) {
        net_->ride(entities_.mobs()[aimEntity_.index].entityId, int(held));
    }
    // **A bucket becomes a milk bucket and a saddle becomes nothing.**
    // **Creative's bucket stays what it is**, the same rule the pour and the
    // fill take below.
    if (answer.becomes != held
        && (!creative_ || item::def(held).bucket == item::ItemDef::kNotABucket)) {
        if (answer.becomes == 0 && !creative_) {
            // **A saddle put on a pig is spent in Survival** -- a field of another original class
            // decrements the stack -- which is the one "becomes nothing" the
            // replacement below deliberately does not handle.
            spendHeld(1);
        } else {
            replaceHeld(answer.becomes);
        }
    }
    return true;
}

// `Item.onItemRightClick` -- the bow's shot, the boat on the water, the bucket's
// fill and empty, and a mushroom eaten.
void Game::useHeldItem(item::ItemId held, double eyeX, double eyeY, double eyeZ, double dirX,
                       double dirY, double dirZ, const item::Effects& fx)
{
    // **Armour in the hand goes on**, the way every later version has it: the
    // piece swaps with whatever is already worn, so the old one lands in the
    // slot the new one came from. a1.1.2 has no such click -- armour is only
    // ever worn from the inventory screen -- so this one is ours. Creative's
    // hand is a catalogue, not a stock, and has nothing to swap with.
    if (!creative_) {
        const int slot = item::Inventory::armourSlotFor(held);
        if (slot >= 0) {
            inventory_.swap(inventory_.selected, slot);
            hand_.reequip();
            inventoryEdited();
            return;
        }
    }
    if (!creative_) {
        // a method of another original class -- **ItemFood**: one off the stack and the
        // health back, on every right click and whatever the health already is.
        // Stew leaves its bowl in the hand (`item::foodLeaves`).
        const int heals = item::foodHeals(held);
        if (heals > 0) {
            spendHeld(1);
            vitals_.heal(heals);
            const item::ItemId leaves = item::foodLeaves(held);
            if (leaves != 0) {
                replaceHeld(leaves);
            }
            return;
        }
        // a method of another original class -- **the bow takes an arrow from anywhere in the inventory
        // first, and does nothing at all without one.** The arrow is gone
        // whether or not the shot found room, because the jar ignores
        // `spawnEntityInWorld`'s answer. Creative's hand is a catalogue rather
        // than a stock, so it pays nothing.
        if (item::def(held).spawns == item::SpawnsEntity::Arrow) {
            if (!inventory_.consumeOne(item::ItemId(mcver::Item::Arrow))) {
                return;
            }
            inventoryEdited();
        }
    }
    // **A guest's bow is the host's to fire**, when the host shares its
    // entities: a1.1.2 keeps the shot on the shooter's own screen, and between
    // two consoles that meant nobody else ever saw an arrow. The host fires it
    // as this player's and says where it is every tick; this end only hears the
    // twang. Otherwise the arrow is fired here, as the jar does.
    if (net_ != nullptr && item::def(held).spawns == item::SpawnsEntity::Arrow
        && net_->useItem(int(held), body_, camera(1.0f))) {
        item::playBowSound(fx, eyeX, eyeY, eyeZ);
        return;
    }
    // **A guest's snowball is the host's to throw**, for the same reason: the
    // host simulates it, so it can hurt a mob there and everyone sees it. This
    // end spends its own stack (the host trusts the guest's count, as it does
    // for a placed block) and plays the throw.
    if (net_ != nullptr && item::def(held).spawns == item::SpawnsEntity::Snowball
        && net_->useItem(int(held), body_, camera(1.0f))) {
        item::playSnowballSound(fx, eyeX, eyeY, eyeZ);
        if (!creative_) {
            spendHeld(item::spendOnUse(held));
        }
        return;
    }
    const item::ItemUse used =
        streamer_.useItem(chunks_, held, eyeX, eyeY, eyeZ, dirX, dirY, dirZ, fx);
    // **A guest's bucket changes the host's world**, or it changes nothing for
    // long: this world is a copy, and the host's next word about the cell put
    // the water back while the bucket stayed full. The host fills or pours the
    // same cell (`HostPlay::placeBucket`), and its Block Change is what makes
    // this one stick.
    if (net_ != nullptr && used.changed && used.atCell) {
        net_->placeOnCell(int(held), used.cellX, used.cellY, used.cellZ);
    }
    // The boat's own `stackSize--`, on the same success path. A bucket turns
    // into something else below instead, and the bow spent its arrow above.
    if (!creative_ && used.changed && used.becomes == held) {
        spendHeld(item::spendOnUse(held));
    }
    // **`onItemRightClick` raises the item again and never swings the arm** --
    // there is no `swingItem` on this path in `clickMouse` at all.
    //
    // **Creative's bucket stays what it is.** The water still goes down and
    // still comes up; it is the hand that does not change, so an empty bucket
    // keeps scooping and a full one keeps pouring, the way every later Creative
    // mode has it. a1.1.2 has no Creative, so this is ours.
    item::ItemId becomes = used.becomes;
    if (creative_ && item::def(held).bucket != item::ItemDef::kNotABucket) {
        becomes = held;
    }
    if (becomes != held) {
        replaceHeld(becomes);
    }
}

// What the hand turns into, keeping the slot: a bucket becoming a water bucket
// is one stack of one, and item 0 is an empty hand.
void Game::replaceHeld(item::ItemId becomes)
{
    // `ItemRenderer`'s method -- the item goes back to the floor of its own animation, so the
    // swap is *shown* being raised rather than happening between two frames.
    hand_.reequip();
    item::ItemStack& stack = inventory_.main[inventory_.selected];
    if (becomes == 0) {
        stack = item::ItemStack{};
    } else {
        stack.id = i16(becomes);
        stack.damage = 0;
        if (stack.count <= 0) {
            stack.count = 1;
        }
    }
    inventoryEdited();
}

item::Effects Game::effects()
{
    item::Effects fx;
    fx.sound = sound_;
    fx.particles = &entities_.particles();
    fx.entities = entities_.clickTargets();
    return fx;
}

u32 Game::takeMinecartChestRequest()
{
    const u32 cart = minecartChestRequest_;
    minecartChestRequest_ = 0;
    return cart;
}

item::LimitedEntity Game::takeRefusal()
{
    const item::LimitedEntity refused = refused_;
    refused_ = item::LimitedEntity::None;
    return refused;
}

// **Where every hit on the player lands**, and the other end of the seam the
// mob and arrow pools reach through: they deal the damage and must not know what
// a player is, so they call this with what a hit needs that they do not have.
void Game::hurtPlayer(void* ctx, int amount, entity::DamageSource source, double fromX,
                      double fromZ)
{
    Game* game = static_cast<Game*>(ctx);
    if (game->world() == nullptr) {
        return;
    }
    entity::PlayerContext pctx = game->context();
    entity::Attacker from;
    from.source = source;
    from.x = fromX;
    from.z = fromZ;
    game->recordHarm(game->vitals_.attack(pctx, amount, from));
}

// Spectator: step 2's flying camera, no body and nothing to collide with.
// Left stick flies along the view's heading, B climbs, the right stick click dives, Y held flies faster.
void Game::flySpectator(const GameInput& input, float dt)
{
    const float kSpeed = input.fast ? flyFastSpeed_ : flySpeed_;
    const float sy = std::sin(yaw_ * kDeg), cy = std::cos(yaw_ * kDeg);
    // Forward is (-sin yaw, cos yaw); right is (-cos yaw, -sin yaw).
    flyX_ += double((-sy * input.moveY - cy * input.moveX) * kSpeed * dt);
    flyZ_ += double((cy * input.moveY - sy * input.moveX) * kSpeed * dt);
    flyY_ += double(((input.ascend ? 1.0f : 0.0f) - (input.descend ? 1.0f : 0.0f)) * kSpeed * dt);
    // Not the world's height: a free camera may go above or below it. Only as far as
    // a coordinate can be typed.
    flyY_ = flyY_ < -kCameraYLimit ? -kCameraYLimit
                                   : (flyY_ > kCameraYLimit ? kCameraYLimit : flyY_);
}

void Game::tick(const GameInput& input, int ticks)
{
    MC_SECTION("game.tick");
    tick::TickWorld* tick = world();
    if (tick == nullptr || ticks <= 0) {
        return;
    }
    refreshGuests();
    // **A guest of a console host owns its own health**, as every console in
    // the session does -- the cactus, the fall, the water, the lava -- and the
    // host passes its death and respawn on. Only a Java server, or a host too
    // old to say it shares the world (`vehiclesShared`), leaves it with the
    // invulnerable body that `begin` explains.
    vitals_.invulnerable = creative_ || (remote() && !net_->vehiclesShared());
    if (spectator_) {
        tick->setListener(flyX_, flyY_, flyZ_);
        streamer_.stepTicks(chunks_, ticks);
        // **The world's entities still run.** Spectator has no body, so nothing
        // can shove it, hunt it or hit it -- `hasBody` false is the whole of
        // that -- but the animals still wander and despawn around where it is
        // looking from, and a fuse lit before the mode changed still goes off.
        tickEntities(*tick, ticks);
        saveToLevel();
        return;
    }

    {
        render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
        entity::PlayerInput bodyInput;
        // Strafe is negated: moveFlying sends +strafe to +X at yaw 0, which is
        // the player's left; the stick's +x is their right.
        bodyInput.strafe = -input.moveX;
        bodyInput.forward = input.moveY;
        bodyInput.yawDegrees = yaw_;
        bodyInput.jump = input.jump;
        // **A crouch is something done on your own feet**: there is none in a seat
        // and none in the air, and the button that would end it is spoken for there.
        sneaking_ = sneaking_ && !flying_ && !entities_.riding();
        bodyInput.sneak = sneaking_;
        bodyInput.sprint = sprinting_;
        // **And then slowed, which is what this port was missing.** a1.1.2
        // scales the stick itself -- `MovementInputFromOptions` multiplies
        // `moveStrafe` and `moveForward` by 0.3 straight off the sneak key,
        // without asking the entity whether it is sneaking (`Entity.isSneaking`
        // is a hardcoded false in this jar). Without this call the crouch here
        // was the walk-back at a ledge, the eye drop and nothing else: the
        // player still moved at walking pace. It scales the *stick*, so
        // friction and whatever momentum they had dilute it -- see
        // `applySneakSlowdown` and docs/physics-a1.1.2.md
        // § *Sneaking scales the stick*.
        entity::applySneakSlowdown(bodyInput);
        if (dead()) {
            bodyInput = entity::PlayerInput{};
            bodyInput.yawDegrees = yaw_;
        }

        for (int i = 0; i < ticks; ++i) {
            body_.snapRenderPosition();
            // `ItemRenderer`'s method -- updateEquippedItem, plus the arm swing it reads, all
            // three counters on this same 20 Hz clock.
            hand_.tick(inventory_.selectedItem());
            // `EntityRenderer`'s method, beside it: the light at the floor of the player's
            // position, eased into the fog's own brightness. See
            // core/world/view_fog.hpp's FogBrightness.
            {
                const i32 lx = MathHelper::floorDouble(body_.x);
                const int ly = int(MathHelper::floorDouble(body_.posY));
                const i32 lz = MathHelper::floorDouble(body_.z);
                fogBrightness_.tick(world::lightBrightness(tick->lightValue(lx, ly, lz)),
                                    meshDistance_);
            }

            bool spawnHolding = false;
            if (respawnPending_ || teleportPending_) {
                if (++spawnWaitTicks_ < kSpawnWaitTicks
                    && !tick->chunkResident(body_.chunkX(), body_.chunkZ())) {
                    spawnHolding = true;
                } else {
                    if (respawnPending_) {
                        if (spawnLiftOwed_) {
                            liftIntoTheWorld();
                        }
                    } else if (body_.liftOutOfGround(*tick) > 0) {
                        // Buried at the height that was typed: drawn where the
                        // lift left them, not walked up to it.
                        body_.snapRenderPosition();
                    }
                    respawnPending_ = false;
                    spawnLiftOwed_ = false;
                    teleportPending_ = false;
                    spawnWaitTicks_ = 0;
                }
            }

            inventory_.tickAnimations();
            recordMessage_.tick();
            bool inWater = false;
            if (!spawnHolding) {
                // **`Entity.onEntityUpdate`'s splash**, at the feet and as loud as the
                // motion the last tick left: a dive is loud and wading in is not. The
                // spray comes off the surface of the cell the feet are in. In a boat
                // as well, which makes its own besides.
                const entity::WaterEntryResult wet = body_.updateWaterEntry(*tick);
                inWater = wet.inWater;
                if (wet.splash) {
                    tick->playSoundAt(entity::kSplashSound, body_.x, body_.y, body_.z,
                                      wet.volume, entity::splashPitch(pickupRand_));
                    entity::waterEntryParticles(*tick, pickupRand_, body_.x, body_.box.minY,
                                                body_.z, body_.width, body_.motionX,
                                                body_.motionY, body_.motionZ);
                }
                entity::PlayerContext ctx = context();
                recordHarm(vitals_.tick(ctx, inWater));
            }

            // Digging: `nj`'s loop, one damage step per tick the button is
            // held. **Survival's alone**: a Creative break is instant and has
            // no progress to accumulate, and it is `editBlocks` that makes it
            // -- see the note on the repeat there.
            breaker_.update();
            bool digging = false;
            if (!input.attackHeld) {
                attackLatched_ = false;
            }
            if (vitals_.alive() && input.attackHeld && !creative_ && !attackLatched_) {
                double ex, ey, ez, lx, ly, lz;
                eye(&ex, &ey, &ez, 1.0f);
                look(&lx, &ly, &lz);
                const entity::RayHit aim = entity::rayTrace(*tick, ex, ey, ez, lx, ly, lz);
                // **An entity in front of the block is `objectMouseOver`**, and
                // `sendClickBlockToController` then resets the dig rather than
                // adding to it: a mob between the crosshair and a block keeps
                // that block whole.
                const bool entityInWay =
                    aim.hit
                    && item::pickEntity(entities_.clickTargets(), ex, ey, ez, lx, ly, lz, aim)
                           .found();
                if (aim.hit && !entityInWay) {
                    // **The full set, particles included.** A block that gives
                    // under a held trigger sprays its own flecks and drops its
                    // own stack; a `BreakContext` with only a sound engine in it
                    // was the whole of why digging here made no dust.
                    const item::Effects fx = effects();
                    item::BreakContext dig{*tick, inventory_, fx};
                    dig.eyeInWater = entity::playerEyeInWater(*tick, body_);
                    dig.onGround = body_.onGround;
                    // What the hand held *before* the blow: a tool used up on
                    // the block that gives still harvests it, here and on the
                    // server, which is handed this id to ask the same question.
                    const int heldBefore = int(inventory_.selectedItem());
                    const bool broke = breaker_.damage(dig, aim.x, aim.y, aim.z, int(aim.face));
                    if (broke) {
                        inventoryEdited();
                    }
                    // a method of another original class: the server adds the block's strength once
                    // per one of these, so it has to arrive every tick the
                    // button is down -- with a 3 behind it on the tick the
                    // block gives.
                    if (net_ != nullptr) {
                        net_->digProgress(aim.x, aim.y, aim.z, int(aim.face), broke, heldBefore);
                    }
                    digging = true;
                }
            }
            if (!digging) {
                breaker_.reset();
                // a method of another original class: the button came up, or the aim left every block.
                if (net_ != nullptr) {
                    net_->digStop();
                }
            }

            if (spawnHolding) {
                // Held still, and the rest of the session is not: a host's guests
                // go on walking on its screen.
                finishPlayerTick(tick);
                continue;
            }
            // **A guest standing where no column has arrived holds still**,
            // which is a1.1.2's `updateEntityWithOptionalForce`: an entity
            // whose surroundings are not loaded is not updated at all. A
            // guest can walk past what the host can serve (`starved`), and
            // fell through empty air there -- harmless while a guest's health
            // was untouchable, a death now that it is theirs. The link still
            // runs, so the host keeps hearing where they are.
            if (remote() && !tick->chunkResident(body_.chunkX(), body_.chunkZ())) {
                body_.motionX = 0.0;
                body_.motionY = 0.0;
                body_.motionZ = 0.0;
                finishPlayerTick(tick);
                continue;
            }
            // **The vehicle first**, because a rider does not walk: `EntityBoat`'s method
            // takes a fifth of this same tick's motion, so the boat has to be
            // stepped inside this loop and not beside the other pools. A rider
            // placed by one neither walks nor flies.
            if (tickVehicle(bodyInput)) {
                // `EntityPlayer.updateRidden`: nobody walks in a seat, so the sway
                // ends there instead of freezing where boarding caught it.
                bobPrevWalked_ = body_.distanceWalked;
                bobPrevAmp_ = bobAmp_;
                bobAmp_ = 0.0f;
                bobPrevTilt_ = bobTilt_;
                bobTilt_ -= bobTilt_ * 0.8f;
                tickSelfBody();
                finishPlayerTick(tick);
                continue;
            }
            bobPrevWalked_ = body_.distanceWalked;
            if (flying_) {
                // **A camera that collides**, which is the whole of what this
                // flight is: the stick heading goes through the original's own
                // `moveFlying` so a direction means the same thing flying as
                // walking, and the result is swept by `moveEntity`. B rises and
                // the sneak button dives, the same pair Spectator's `flyCamera`
                // uses -- the two movers must not disagree about which button
                // goes up. One speed, and `kFlightSpeed` carries the argument
                // for why there is no boost on the other half of it.
                body_.tickFlying(*tick, bodyInput, input.ascend, input.descend,
                                 entity::kFlightSpeed);
            } else {
                body_.tick(*tick, bodyInput);
            }
            tickSelfBody();
            {
                // `EntityPlayer.onLivingUpdate`'s camera sway, smoothed per tick.
                float amp = float(std::sqrt(body_.motionX * body_.motionX
                                            + body_.motionZ * body_.motionZ));
                float tilt = float(std::atan(-body_.motionY * 0.2) * 15.0);
                const bool alive = vitals_.alive();
                amp = amp > 0.1f ? 0.1f : amp;
                amp = (!body_.onGround || !alive) ? 0.0f : amp;
                tilt = (body_.onGround || !alive) ? 0.0f : tilt;
                bobPrevAmp_ = bobAmp_;
                bobPrevTilt_ = bobTilt_;
                bobAmp_ += (amp - bobAmp_) * 0.4f;
                bobTilt_ += (tilt - bobTilt_) * 0.8f;
            }
            // **The footstep, once per tick and not once per frame.** `move`
            // decides whether this tick earned one and which block it belongs
            // to; the position is the feet, as `playSoundAtEntity` passes.
            if (sound_ != nullptr) {
                const audio::SoundCue step = audio::stepCue(body_.stepSoundDue);
                if (step.playable()) {
                    sound_->playSoundAt(step.key, body_.x, body_.y, body_.z, step.volume,
                                        step.pitch);
                }
            }

            if (body_.steppedOn) {
                tick::entityWalkedOnBlock(*tick, body_.stepBlockX, body_.stepBlockY,
                                          body_.stepBlockZ);
            }
            if (body_.landedFall > 0.0f) {
                entity::PlayerContext ctx = context();
                recordHarm(vitals_.fall(ctx, body_.landedFall));
                body_.landedFall = 0.0f;
            }
            tick::entityCollidedWithBlocks(*tick, body_.box);
            const int pricks = entity::blockContactHits(*tick, body_.box);
            if (pricks > 0 && vitals_.alive()) {
                // Rare enough to log every time it happens, and the one thing
                // a report of "a cactus does nothing" needs to distinguish:
                // whether the cell was counted at all, or counted and then
                // refused by the hurt window or the armour divide.
                diag::logPrintf("game: %d contact hit(s) at %.2f %.2f %.2f, health %d", pricks,
                             body_.x, body_.y, body_.z, int(vitals_.health));
            }
            for (int n = 0; n < pricks; ++n) {
                entity::PlayerContext ctx = context();
                entity::Attacker from;
                from.source = entity::DamageSource::World;
                recordHarm(vitals_.attack(ctx, entity::kContactDamage, from));
            }
            const entity::FireEntryResult burn = entity::updateFireEntry(
                &vitals_.fire, entity::boundingBoxBurning(*tick, body_.box),
                entity::fireWetProbe(*tick, body_.box), entity::kPlayerFireResistance);
            if (burn.damage) {
                entity::PlayerContext ctx = context();
                entity::Attacker from;
                from.source = entity::DamageSource::World;
                recordHarm(vitals_.attack(ctx, 1, from));
            }
            if (burn.fizz) {
                tick->playSoundAt(entity::kFizzSound, body_.x, body_.y, body_.z, 0.7f,
                                  entity::fizzPitch(pickupRand_));
            }

            finishPlayerTick(tick);
        }
    }

    tick->setListener(body_.x, body_.eyeY(), body_.z);
    streamer_.stepTicks(chunks_, ticks);

    // **Only once the host has said it shares them** does this console leave
    // TNT, sand and the host's vehicles to the host -- an older host or a 3DS
    // one never sends them, and then this console's own stay as they were.
    entities_.setGuest(net_ != nullptr && net_->vehiclesShared());
    tickEntities(*tick, ticks);

    if (net_ != nullptr) {
        // **A pickup the pack had no room for after all** goes back on the
        // ground, the way the player faces, so it reaches the host below as any
        // throw does. Creative lets it go, which is what a full Creative pack
        // does with a pickup.
        item::ItemStack spilled;
        while (net_->takeOverflow(&spilled)) {
            if (!creative_) {
                (void) throwStack(spilled);
            }
        }
        // **What this console threw goes to the server and is let go**, which
        // is a method of another original class: a multiplayer client never keeps a thrown item, the
        // server's own Pickup Spawn brings it back. Here rather than in
        // `dropHeldItem` so that a block broken into a drop goes the same way.
        net_->forwardDrops(entities_.drops());
    }

    saveToLevel();
}

// See game.hpp. Everything here ran at the bottom of the walking branch and was
// skipped by the riding one, which returned early: a rider picked nothing up,
// took no blow until they got out, saw every other entity stand still, and --
// on a guest -- sent neither where they were nor where the boat went.
void Game::finishPlayerTick(tick::TickWorld* tick)
{
    if (vitals_.alive()) {
        const AABB reach = body_.box.expand(1.0, 0.0, 1.0);
        // **The player's own arrows are in the same sweep** -- `EntityArrow`'s method
        // is called from the same loop as `EntityItem`'s method, with the same pop.
        // Only arrows this console's player loosed, stuck and still: see
        // `ArrowSystem::collect`. A guest's are the host's to hand back.
        const int picked = entities_.drops().collect(reach, inventory_)
                           + entities_.arrows().collect(reach, inventory_);
        if (picked > 0) {
            inventoryEdited();
        }
        // **`random.pop` once per stack taken**, which is why `collect`
        // counts rather than returning a bool: `EntityItem`'s method plays it from
        // inside the pickup and the pool has no sound engine to do it
        // with. Volume 0.2 and the original's own pitch expression --
        // two draws subtracted, so most pickups land near 2.0.
        for (int p = 0; p < picked && sound_ != nullptr; ++p) {
            const float pitch =
                ((pickupRand_.nextFloat() - pickupRand_.nextFloat()) * 0.7f + 1.0f)
                * 2.0f;
            sound_->playSoundAt("random.pop", body_.x, body_.y, body_.z, 0.2f, pitch);
        }
    }

    // **A blow from another console, on the tick it arrived.** No
    // health crosses this link -- protocol 2 has no packet for it --
    // so the wire carries only who swung and with what, and the cost
    // is worked out here by the same `damageVsEntity` lookup the
    // attacker's own console would have used. `Other` rather than
    // `Monster`: `EntityPlayer`'s method scales by difficulty only for a `EntityMob`
    // or a `EntityArrow`, and a player is neither.
    //
    // **A host takes one the same way a guest does.** Its own health
    // is its own at protocol 2 exactly as every player's is, so the
    // blow arrives through the server rather than through a stream and
    // is spent here either way. See `net::IncomingHit`.
    net::IncomingHit hit;
    const bool struck = net_ != nullptr    ? net_->takeHit(&hit)
                        : host_ != nullptr ? host_->takeHit(&hit)
                                           : false;
    if (struck) {
        // **An arrow lands as an arrow does** -- `kArrowDamage`, as
        // `DamageSource::Arrow` -- and a blow as the hand that dealt it.
        // And a mob's as that mob's, already priced by `hitFrom`.
        const int amount = hit.mobDamage > 0 ? hit.mobDamage
                           : hit.arrow
                               ? entity::kArrowDamage
                               : int(item::def(item::ItemId(hit.item)).damageVsEntity);
        // **Except a mob's on a Creative player**, who is not hunted at home
        // and is not hurt by a blast either: the host cannot know this
        // console's mode, so this end is where the line is drawn.
        const bool spared = hit.mobDamage > 0 && creative_;
        if (amount > 0 && !spared) {
            // The blow lands whatever `invulnerable` says: that flag is
            // there to stop *this* console inventing damage the server
            // never dealt, and this is damage the wire brought.
            const bool wasInvulnerable = vitals_.invulnerable;
            vitals_.invulnerable = false;
            entity::PlayerContext ctx = context();
            entity::Attacker from;
            from.source = hit.mobDamage > 0
                              ? (hit.monster ? entity::DamageSource::Monster
                                             : entity::DamageSource::Other)
                          : hit.shot  ? (hit.monster      ? entity::DamageSource::Monster
                                         : hit.noAttacker ? entity::DamageSource::World
                                                          : entity::DamageSource::Other)
                          : hit.arrow ? entity::DamageSource::Arrow
                                      : entity::DamageSource::Other;
            from.x = hit.fromX;
            from.z = hit.fromZ;
            recordHarm(vitals_.attack(ctx, amount, from));
            vitals_.invulnerable = wasInvulnerable;
        }
    }

    // **The host's TNT or creeper went off near this player**: `Explosion`'s
    // phase two, worked out on this console over its own blocks, as the
    // host's own player's is -- the cost and the push, which `Explosion` adds
    // straight to the motion. Creative is not hurt by a blast, as it is
    // not by one at home. See `net::IncomingBlast`.
    net::IncomingBlast blast;
    if (net_ != nullptr && net_->takeBlast(&blast) && !creative_) {
        const bool wasInvulnerable = vitals_.invulnerable;
        vitals_.invulnerable = false;
        entity::PlayerContext ctx = context();
        entity::Attacker from;
        from.source = blast.monster ? entity::DamageSource::Monster
                                    : entity::DamageSource::World;
        from.x = blast.fromX;
        from.z = blast.fromZ;
        recordHarm(vitals_.attack(ctx, blast.damage, from));
        vitals_.invulnerable = wasInvulnerable;
        body_.motionX += blast.vx;
        body_.motionY += blast.vy;
        body_.motionZ += blast.vz;
    }

    if (net_ != nullptr) {
        // **The end of the player's tick**, which is where a method of another original class
        // runs `J()`: the inventory check, then the move report, then
        // the stance. After the body has moved, so what goes out is
        // where the player actually is.
        net_->tick(body_, camera(1.0f), inventory_, tick, vitals_.alive(), sneaking_);
    } else if (host_ != nullptr) {
        // **A host has the same bodies to walk and no session to do
        // it.** Its guests are entities exactly as they are on a
        // guest's screen -- the only difference is where the packets
        // describing them came from -- so the walk toward wherever
        // each one last said they were happens here, at the same point
        // in the tick `NetPlay::tick` runs it. Without it the guests
        // stood still between position updates and never lit.
        host_->tickEntities(tick);
        // ...and how this console stands, which the position cannot
        // say: crouched, dead, or back on its feet. See
        // `WorldServer::setHostStance`.
        host_->reportStance(sneaking_, vitals_.alive());
        host_->reportHeld(int(inventory_.selectedItem()));
        host_->reportArmour(inventory_);
    }
    if (host_ != nullptr) {
        touchGuestBlocks(*tick);
    }
}

// See game.hpp. Once a frame, before any tick: where each guest last said they
// stand, handed to every pool that asks about players.
void Game::refreshGuests()
{
    static_assert(kMaxGuests >= net::WorldServer::kMaxPlayers, "room for every guest");
    guestCount_ = host_ != nullptr ? host_->guestBodies(guests_, kMaxGuests) : 0;
    Entities::Guests guests;
    guests.bodies = guests_;
    guests.count = guestCount_;
    if (host_ != nullptr) {
        guests.arrowStruck = &HostPlay::arrowStruck;
        guests.mobStruck = &HostPlay::mobStruck;
        guests.ctx = host_;
    }
    // Creative is the world's, so a guest of a Creative host is not hunted
    // either. Spectator is a console's own and the host is never told of it.
    guests.targetable = !creative_;
    entities_.setGuests(guests);
}

// **`Entity`'s method's tail for each guest**, on the host's own world -- what
// a1.1.2's server runs for every player it moves, and the two places a body
// writes to the world by walking on it:
//
//   - the blocks their box overlaps, which is the pressure plate: a plate a
//     guest steps on goes down here and the change reaches everybody, the
//     guest included, whose own press would otherwise be reverted;
//   - the cell underfoot once per step, which is farmland trampling and
//     redstone ore lighting. See core/entity/remote_walk.hpp.
//
// The cactus is not here: what touching one costs is the guest's console's, as
// all their health is (see `Game::tick`'s `invulnerable`).
void Game::touchGuestBlocks(tick::TickWorld& tick)
{
    entity::RemoteWalk walks[kMaxGuests];
    for (int g = 0; g < guestCount_; ++g) {
        const entity::RemoteTarget& guest = guests_[g];
        // How they stand, from the host's own copy of them.
        bool crouched = false;
        bool riding = false;
        const net::RemoteEntities& bodies = host_->entities();
        for (int i = 0; i < bodies.playerCount(); ++i) {
            if (bodies.player(i).id == guest.entityId) {
                crouched = bodies.player(i).sneaking;
                riding = bodies.player(i).riding;
                break;
            }
        }
        // Their walk so far, kept by id across ticks and across the list
        // reordering as guests come and go.
        entity::RemoteWalk walk;
        walk.entityId = guest.entityId;
        for (const entity::RemoteWalk& kept : guestWalks_) {
            if (kept.entityId == guest.entityId) {
                walk = kept;
                break;
            }
        }
        const double x = (guest.box.minX + guest.box.maxX) * 0.5;
        const double z = (guest.box.minZ + guest.box.maxZ) * 0.5;
        i32 bx = 0;
        int by = 0;
        i32 bz = 0;
        if (walk.step(tick, x, guest.box.minY, z, crouched, riding, &bx, &by, &bz)) {
            tick::entityWalkedOnBlock(tick, bx, by, bz);
        }
        walks[g] = walk;
        tick::entityCollidedWithBlocks(tick, guest.box);
    }
    for (int g = 0; g < kMaxGuests; ++g) {
        guestWalks_[g] = walks[g];
    }
}

// **The third-person stand-in's tick**: the walk, from the distance covered --
// the same arithmetic `RemoteEntities::tick` does for a visitor -- and the
// body's heading. Run on every tick the body is placed, riding included:
// `Entity.updateRidden` still runs the rider's `onUpdate`, and skipping it
// left the body frozen in a boat while the head alone followed the look.
void Game::tickSelfBody()
{
    net::RemotePlayer& me = selfBody_;
    const double mx = body_.x - body_.prevX;
    const double mz = body_.z - body_.prevZ;
    float speed = float(std::sqrt(mx * mx + mz * mz)) * 4.0f;
    speed = speed > 1.0f ? 1.0f : speed;
    me.prevLimbAmount = me.limbAmount;
    me.prevRenderYaw = me.renderYaw;
    me.yaw = yaw_;
    me.limbAmount += (speed - me.limbAmount) * 0.4f;
    me.limbSwing += me.limbAmount;
    me.turnBody(mx, mz);
    ++me.ticksExisted;
}

// **The boat, the cart or the pig under the player.** True when it put the rider
// somewhere, which means the body neither walks nor flies this tick.
//
// The vehicle went -- broken on a wall, or streamed out from under them -- is a
// false, and the caller then walks: which is what being thrown clear looks like.
bool Game::tickVehicle(const entity::PlayerInput& bodyInput)
{
    if (!entities_.riding()) {
        return false;
    }
    const entity::RiderSeat where = entities_.tickRidden(*world(), body_.motionX, body_.motionZ);
    if (!where.valid) {
        // A pig whose seat has gone is dismounted outright; a boat's and a
        // cart's `tickRidden` has already answered for itself.
        if (entities_.ridingPig()) {
            entities_.dismount();
        }
        return false;
    }
    body_.tickRiding(bodyInput, where.x, where.y, where.z);
    return true;
}

// **Everything that is not the player, once per due tick**, under one render
// bracket: a mob's footstep tramples a field, a falling block lands, a blast
// clears five blocks and a dropped stack presses a plate -- all of it a world
// write, and none of it drawn without a bracket held. One scope for every pool
// and every tick in the frame, so the light it queues is drained once.
void Game::tickEntities(tick::TickWorld& tick, int ticks)
{
    MC_SECTION("game.entities");
    Entities::Player player;
    player.hasBody = !spectator_;
    player.alive = vitals_.alive();
    // **Creative is not hunted.** Present all the same: the animals still
    // despawn around this position and a cow still turns its head. See
    // `entity::MobPlayer::targetable`, which is where the argument is.
    // Nor is Spectator: a free camera has no body to hunt, and a mob that
    // chased it would only stand there staring at nothing.
    player.targetable = !creative_ && !spectator_;
    // **The camera, not the body**, because Spectator has no body to speak of:
    // it flies and leaves `body_` wherever it was last placed, and animals would
    // then spawn and despawn around a ghost. In every other mode the camera *is*
    // the body's eye.
    const Camera eye = camera(1.0f);
    player.x = eye.x;
    player.y = eye.y;
    player.z = eye.z;
    if (player.hasBody) {
        player.box = body_.box;
        player.motionX = &body_.motionX;
        player.motionY = &body_.motionY;
        player.motionZ = &body_.motionZ;
        player.hurt.sink = &Game::hurtPlayer;
        player.hurt.ctx = this;
    }

    const world::LevelData& level = streamer_.level();
    Entities::Rules rules;
    rules.difficulty = difficulty_;
    // **A client on a server spawns nothing**: the server does, and its packets
    // bring what it made into this same pool. A second spawner here would
    // populate a world nobody else can see.
    rules.spawnsLocally = !remote();
    rules.spawnX = level.spawnX;
    rules.spawnY = level.spawnY;
    rules.spawnZ = level.spawnZ;
    rules.worldSeed = level.randomSeed;

    render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
    for (int i = 0; i < ticks; ++i) {
        entities_.tick(tick, player, rules);
    }
    // **A pig moves after its rider does**, unlike a boat or a cart: it ignores
    // the rider entirely, so it was ticked with the other animals above and the
    // rider is put back on it here.
    if (entities_.ridingPig()) {
        const entity::RiderSeat seat = entities_.pigSeat();
        if (seat.valid) {
            body_.followSeat(seat.x, seat.y, seat.z);
        } else {
            entities_.dismount();
        }
    }
}

}  // namespace mc::play
