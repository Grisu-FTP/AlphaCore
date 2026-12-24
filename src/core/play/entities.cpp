#include "core/play/entities.hpp"

#include "core/diag/section_timer.hpp"

#include "core/entity/player_body.hpp"
#include "core/tick/behaviour.hpp"
#include "core/tick/display.hpp"
#include "core/util/math.hpp"
#include "core/world/tile_entity.hpp"

namespace mc::play {

namespace {

// The per-pool seed constants, taken from 3DAlpha's `runGame` so that a world
// opened on either console draws its first animal from the same stream. Each is
// arbitrary; what matters is only that they differ, so a scatter in one pool
// cannot shift a spawn draw in another.
constexpr i64 kParticleSalt = 0;
constexpr i64 kDropSalt = 0x17e5;
constexpr i64 kPaintingSalt = 0x9a17;
constexpr i64 kArrowSalt = 0xa770;
constexpr i64 kSnowballSalt = 0x5a0b;
constexpr i64 kBoatSalt = 0xb0a7;
constexpr i64 kCartSalt = 0xca27;
constexpr i64 kMobSalt = 0x1108;
constexpr i64 kTntSalt = 0x7117;
constexpr i64 kDisplaySalt = 0x5eed;
constexpr i64 kSpawnSalt = 0x5a2d;

}  // namespace

Entities::Entities(i64 seed)
    : particles_(seed ^ kParticleSalt), drops_(seed ^ kDropSalt),
      tnt_(seed ^ kTntSalt), paintings_(seed ^ kPaintingSalt), arrows_(seed ^ kArrowSalt),
      snowballs_(seed ^ kSnowballSalt),
      boats_(seed ^ kBoatSalt), minecarts_(seed ^ kCartSalt), mobs_(seed ^ kMobSalt),
      displayRand_(seed ^ kDisplaySalt), spawnRand_(seed ^ kSpawnSalt)
{
}

void Entities::begin(render::WorldStreamer& streamer)
{
    entity::EntityPools pools;
    pools.paintings = &paintings_;
    pools.arrows = &arrows_;
    pools.snowballs = &snowballs_;
    pools.boats = &boats_;
    pools.minecarts = &minecarts_;
    pools.items = &drops_;
    pools.fallingBlocks = &falling_;
    pools.primedTnt = &tnt_;
    pools.mobs = &mobs_;
    streamer.bindEntities(pools);

    // **The two stores' three seams.** A column arriving fills them out of its
    // decoded `TileEntities`, a column about to be written takes their state
    // back, and a column leaving is forgotten. Without the middle one a sign
    // typed on and a cage whose mob was changed both save as whatever the file
    // already said; without the last the stores grow for the length of the
    // session and hand stale text to the next sign built in those coordinates.
    streamer.setColumnSinks(&Entities::columnAdopted, &Entities::columnDropped,
                            &Entities::columnSaving, this);
    if (tick::TickWorld* world = streamer.worldTick()) {
        world->setTileEntityAddedSink(&Entities::tileEntityAdded, this);
        world->setTileEntityRemovedSink(&Entities::tileEntityRemoved, this);
        sinkWorld_ = world;
        // **The three pools nothing was feeding.** Without a sink a block
        // behaviour still runs and throws its entity away: sand lands in the
        // tick it is released (`fallingTick`'s instant path), TNT leaves a cell
        // of air and no fuse, and every puff -- a torch's smoke, a blast, a
        // break -- is dropped.
        world->setFallingBlockSink(&Entities::spawnFallingBlock, this);
        world->setPrimedTntSink(&Entities::spawnPrimedTnt, this);
        entity::bindParticles(*world, &particles_);
    }
}

void Entities::end(render::WorldStreamer& streamer)
{
    if (tick::TickWorld* world = streamer.worldTick()) {
        world->setTileEntityAddedSink(nullptr, nullptr);
        world->setTileEntityRemovedSink(nullptr, nullptr);
        world->setFallingBlockSink(nullptr, nullptr);
        world->setPrimedTntSink(nullptr, nullptr);
        world->setParticleSink(nullptr, nullptr);
    }
    sinkWorld_ = nullptr;
    // **The column sinks stay until the world has closed**, which takes them away
    // itself: closing is what writes the columns, and a sign's words reach their
    // column through `columnSaving`. Let go here, whatever was written or placed
    // since the last autosave was saved as the file already had it. A server's
    // world saves nothing, and its caller may drop this before it closes.
    if (streamer.remote()) {
        streamer.setColumnSinks(nullptr, nullptr, nullptr, nullptr);
    }
}

// A refusal is not a lost block: `fallingTick` falls through to the instant
// path when the pool is full.
bool Entities::spawnFallingBlock(void* ctx, i32 x, int y, i32 z, u16 block)
{
    Entities* self = static_cast<Entities*>(ctx);
    return self->sinkWorld_ != nullptr && !self->serverOwnsBlocks_
           && self->falling_.spawn(*self->sinkWorld_, x, y, z, block::BlockId(block));
}

bool Entities::spawnPrimedTnt(void* ctx, i32 x, int y, i32 z, int fuse)
{
    Entities* self = static_cast<Entities*>(ctx);
    return self->sinkWorld_ != nullptr && !self->serverOwnsBlocks_
           && self->tnt_.spawn(*self->sinkWorld_, x, y, z, fuse);
}

void Entities::setSession(net::RemoteEntities* players, bool guest)
{
    players_ = players;
    if (players_ != nullptr) {
        // **The host's dropped items, into the pool this console's own are
        // in** -- 3DAlpha's `net->entities().bind(droppedItems)`, which this
        // port had lost: every Pickup Spawn found no pool and was dropped, so
        // a guest saw no item on the ground at all while the host still
        // handed over whatever they walked across. A guest only; see the
        // header.
        players_->bind(guest ? &drops_ : nullptr);
        // **One pool for both.** The server's animals are spawned into the same
        // `MobSystem` this console's spawner would have filled, so the wire's
        // mobs and the local ones are one list, one mesh and one draw call --
        // and `pickEntity` aims at both without knowing which is which.
        players_->bindMobs(&mobs_);
        // **The paintings the other end hangs**, in the pool this console's own
        // are in, so a wall is one list and one draw whoever hung it.
        players_->bindPaintings(&paintings_);
        // **And its boats, carts, falling blocks and lit TNT**, the same way.
        players_->bindVehicles(&boats_, &minecarts_);
        players_->bindFallers(&falling_, &tnt_);
        players_->bindArrows(&arrows_);
        players_->bindSnowballs(&snowballs_);
    }
}

item::EntityPools Entities::clickTargets()
{
    item::EntityPools pools;
    pools.paintings = &paintings_;
    pools.arrows = &arrows_;
    pools.snowballs = &snowballs_;
    pools.boats = &boats_;
    pools.minecarts = &minecarts_;
    pools.mobs = &mobs_;
    pools.players = players_;
    pools.signs = &signs_;
    return pools;
}

EntityScene Entities::scene(const tick::TickWorld* world) const
{
    EntityScene out;
    out.particles = &particles_;
    out.items = &drops_;
    out.fallingBlocks = &falling_;
    out.primedTnt = &tnt_;
    out.paintings = &paintings_;
    out.arrows = &arrows_;
    out.snowballs = &snowballs_;
    out.boats = &boats_;
    out.minecarts = &minecarts_;
    out.mobs = &mobs_;
    out.spawners = &cages_;
    out.signs = &signs_;
    out.players = players_;
    out.world = world;
    return out;
}

EntityStats Entities::stats()
{
    EntityStats out;
    out.animals = mobs_.animalCount();
    out.monsters = mobs_.monsterCount();
    out.particles = particles_.count();
    out.drops = drops_.count();
    out.vehicles = boats_.count() + minecarts_.count();
    out.searches = int(mobs_.pathFinder().searches());
    out.exhausted = int(mobs_.pathFinder().growths());
    out.peakSearches = mobs_.peakSearchesPerTick();
    out.spawned = monsterSpawns_.spawned;
    out.chunksTried = monsterSpawns_.chunksTried;
    out.floors = monsterSpawns_.positions - monsterSpawns_.noFloor;
    out.cages = cages_.count();
    out.cagesFired = cageCounters_.fired;
    out.cagesSpawned = cageCounters_.spawned;
    return out;
}

void Entities::shootArrow(void* ctx, double x, double y, double z, double dx, double dy,
                          double dz, float velocity, float inaccuracy, u32 shooterMob)
{
    Entities& self = *static_cast<Entities*>(ctx);
    if (self.shootWorld_ == nullptr) {
        return;
    }
    self.arrows_.shootFrom(*self.shootWorld_, x, y, z, dx, dy, dz, velocity, inaccuracy,
                           entity::ArrowShooter::Skeleton, shooterMob);
}

// Only the cage has anything to build here: `BlockContainer`'s field hands the world a fresh `TileEntityMobSpawner`
// the moment the block is placed. A sign's entry is made by the placement
// itself, which has to be able to refuse the click when the heap is full -- see
// core/item/use.cpp.
void Entities::tileEntityAdded(void* ctx, i32 x, int y, i32 z)
{
    static_cast<Entities*>(ctx)->cages_.put(x, y, z);
}

void Entities::tileEntityRemoved(void* ctx, i32 x, int y, i32 z)
{
    Entities& self = *static_cast<Entities*>(ctx);
    self.signs_.erase(x, y, z);
    self.cages_.erase(x, y, z);
}

void Entities::columnAdopted(void* ctx, const world::ChunkColumn& column)
{
    Entities& self = *static_cast<Entities*>(ctx);
    entity::readMobSpawners(column.tileEntities, self.cages_);
    world::readSigns(column, self.signs_);
}

void Entities::columnSaving(void* ctx, world::ChunkColumn& column)
{
    Entities& self = *static_cast<Entities*>(ctx);
    // **The blocks first**, which is a field of another original class's heal and `BlockContainer`'s field's removal in one
    // pass: a chest placed this session gains an empty entry and one a creeper
    // blew up loses its. Then the two stores write over what they own, so a
    // cage the store never took keeps the mob the file gave it rather than
    // being reset to `TileEntityMobSpawner`'s default.
    // Timed apart, because this runs on the main thread for every column the
    // autosave sweep and the drop path save, and the log could not say which
    // of the three is the several milliseconds a column costs.
    {
        MC_SECTION("save.reconcile");
        world::reconcileTileEntities(column);
    }
    {
        MC_SECTION("save.signs");
        world::writeSigns(self.signs_, column);
    }
    {
        MC_SECTION("save.spawners");
        entity::writeMobSpawners(self.cages_, column);
    }
}

void Entities::columnDropped(void* ctx, i32 chunkX, i32 chunkZ)
{
    Entities& self = *static_cast<Entities*>(ctx);
    self.signs_.eraseColumn(chunkX, chunkZ);
    self.cages_.eraseColumn(chunkX, chunkZ);
}

void Entities::displayTick(tick::TickWorld& world, double eyeX, double eyeY, double eyeZ)
{
    tick::displayTick(world, MathHelper::floorDouble(eyeX), int(MathHelper::floorDouble(eyeY)),
                      MathHelper::floorDouble(eyeZ), displayRand_);
}

bool Entities::riding() const
{
    return boats_.riddenIndex() >= 0 || minecarts_.riddenIndex() >= 0
           || mobs_.riddenIndex() >= 0;
}

entity::RiderSeat Entities::tickRidden(const tick::TickWorld& world, double riderMotionX,
                                       double riderMotionZ)
{
    entity::VehicleRider rider;
    rider.present = true;
    rider.motionX = riderMotionX;
    rider.motionZ = riderMotionZ;
    if (boats_.riddenIndex() >= 0) {
        boats_.tick(world, rider);
        return boats_.seat();
    }
    if (minecarts_.riddenIndex() >= 0) {
        minecarts_.tick(world, rider);
        return minecarts_.seat();
    }
    // **A pig is not ticked here.** `mv` reads nothing from its rider, so it
    // walks where its own AI says and is ticked with the other animals; all the
    // body needs is where it ended up, which `pigSeat` answers afterwards.
    return mobs_.seat();
}

// **A mob in a cart is put back in its seat** once its own tick has run --
// `updateRidden` runs the rider's whole `onUpdate` and then the cart's
// `updateRiderPosition` overwrites where it got to, so a cow in a cart still
// wanders, aims and turns and only its position is the cart's. A rider that
// is gone (dead, despawned) empties the seat, as the cart's own tick does
// when `riddenByEntity.isDead`.
void Entities::seatCartRiders()
{
    for (int i = 0; i < minecarts_.count(); ++i) {
        entity::Minecart& c = minecarts_.at(i);
        if (c.mobRider == 0) {
            continue;
        }
        const int index = c.alive ? mobs_.indexOfHandle(c.mobRider) : -1;
        if (index < 0) {
            c.mobRider = 0;
            continue;
        }
        // `posY + getMountedYOffset() + rider.getYOffset()`, and a mob's
        // `yOffset` is zero.
        entity::Mob& rider = mobs_.at(index);
        rider.body.moveFeet(c.x, c.y + entity::kMinecartMountedYOffset, c.z);
        rider.body.motionX = 0.0;
        rider.body.motionY = 0.0;
        rider.body.motionZ = 0.0;
        rider.body.onGround = true;
    }
}

entity::RiderSeat Entities::dismount()
{
    const entity::RiderSeat offBoat = boats_.dismount();
    const entity::RiderSeat offCart = minecarts_.dismount();
    const entity::RiderSeat offPig = mobs_.dismount();
    return offBoat.valid ? offBoat : (offCart.valid ? offCart : offPig);
}

void Entities::tick(tick::TickWorld& world, const Player& player, const Rules& rules)
{
    shootWorld_ = &world;

    particles_.tick(world);
    displayTick(world, player.x, player.y, player.z);
    drops_.tick(world);
    // **The one entity here that writes blocks**, which is why it takes the
    // world by reference where the others do not: it empties the cell it came
    // from and fills the one it lands in.
    falling_.tick(world);
    // **Cheap and not skippable.** A painting's tick is a light sample and, one
    // tick in a hundred, the check that its wall is still there -- which is
    // what makes a picture fall when the block behind it is mined.
    paintings_.tick(world);
    // **Vehicles nobody is in.** The ridden one was ticked in the body loop,
    // because it needs the rider's motion from that same tick; this covers the
    // rest, with `present` false telling them there is nothing steering.
    if (boats_.riddenIndex() < 0) {
        boats_.tick(world, entity::VehicleRider{});
    }
    if (minecarts_.riddenIndex() < 0) {
        minecarts_.tick(world, entity::VehicleRider{});
    }
    // **A walking player shoves a cart** -- `EntityLiving`'s tail asks every pushable
    // entity in its box grown 0.2 either side to `applyEntityCollision`. Every
    // gamemode with a body, Creative flight included; a rider is skipped.
    // A boat as well: `Entity`'s own `applyEntityCollision`, equal and
    // opposite, and never the boat the player sits in.
    if (player.hasBody && player.motionX != nullptr && player.motionZ != nullptr) {
        minecarts_.collideWithPlayer(player.box, player.x, player.z, player.motionX,
                                     player.motionZ);
        boats_.collideWithLiving(player.box.expand(0.2, 0.0, 0.2), player.x, player.z,
                                 player.motionX, player.motionZ, boats_.riddenIndex());
    }

    // **The animals.** They need to know where the player is -- they despawn by
    // distance, watch one that comes close and are shoved by one that walks
    // into them -- and the shove goes both ways, which is why the body's motion
    // is handed over by pointer. See core/entity/mob.hpp.
    entity::MobSurroundings around;
    around.player.present = true;
    around.player.x = player.x;
    around.player.y = player.y;
    around.player.z = player.z;
    around.player.targetable = player.targetable && player.alive;
    around.difficulty = rules.difficulty;
    if (player.hasBody) {
        // Only a body can be shoved, and only a body is something to shove
        // against -- and only a body can be hit or thrown by a blast.
        // **Spectator is not invulnerable by a special case**; it simply has
        // nothing for a fist to reach.
        around.player.box = player.box;
        around.player.motionX = player.motionX;
        around.player.motionY = player.motionY;
        around.player.motionZ = player.motionZ;
        around.hurtPlayer = player.hurt;
    }
    // **And everybody else in the world**: a host's guests, each a player
    // to every mob as the host is -- hunted, watched, despawned by. See
    // `MobSystem::nearestFor`.
    constexpr int kMaxGuests = 8;
    static_assert(kMaxGuests < entity::kMaxSpawnPlayers, "room for every guest and the host");
    entity::MobPlayer guests[kMaxGuests];
    int guestCount = 0;
    for (int g = 0; g < guests_.count && guestCount < kMaxGuests; ++g) {
        const AABB& box = guests_.bodies[g].box;
        entity::MobPlayer& guest = guests[guestCount++];
        guest.present = true;
        guest.entityId = guests_.bodies[g].entityId;
        guest.targetable = guests_.targetable;
        guest.x = (box.minX + box.maxX) * 0.5;
        guest.y = box.minY + double(entity::kEyeHeight);
        guest.z = (box.minZ + box.maxZ) * 0.5;
        guest.box = box;
    }
    around.guests = guests;
    around.guestCount = guestCount;
    around.guestStruck = guests_.mobStruck;
    around.guestStruckCtx = guests_.ctx;
    around.shootArrow = &Entities::shootArrow;
    around.shootArrowCtx = this;
    // A creeper's blast and TNT's both destroy what is lying near them.
    around.items = &drops_;
    around.blastTargets.boats = &boats_;
    around.blastTargets.minecarts = &minecarts_;
    around.blastTargets.paintings = &paintings_;
    around.blastTargets.tnt = &tnt_;
    around.blastTargets.falling = &falling_;
    around.blastTargets.arrows = &arrows_;
    around.blastTargets.snowballs = &snowballs_;
    mobs_.tick(world, around);
    seatCartRiders();

    // **Primed TNT, ticked here and not beside the falling blocks**, because
    // the last tick of a fuse is a blast and a blast needs to know who is
    // standing in it -- which is the `around` just built and nothing before it
    // has. It writes blocks over a five-block radius rather than one cell.
    tnt_.tick(world, &mobs_, &around);

    // `PlayerControllerSP`'s method -- the spawner, every tick and not on a timer. a1.1.2 has no
    // world-generation spawning at all, so this is the only thing that ever
    // makes an animal.
    entity::SpawnContext spawnAt;
    spawnAt.playerPresent = true;
    spawnAt.playerX = player.x;
    spawnAt.playerY = player.y;
    spawnAt.playerZ = player.z;
    spawnAt.spawnX = rules.spawnX;
    spawnAt.spawnY = rules.spawnY;
    spawnAt.spawnZ = rules.spawnZ;
    spawnAt.difficulty = rules.difficulty;
    spawnAt.worldSeed = rules.worldSeed;
    spawnAt.guests = guests;
    spawnAt.guestCount = guestCount;
    // `PlayerControllerSP`'s method runs both spawners every tick, monsters first, out of the same
    // random. The order is observable -- the two share `world.rand` -- so it is
    // the jar's. **A client on a server spawns nothing**: the server does, and
    // the packets bring what it made.
    if (rules.spawnsLocally) {
        entity::spawnMonsters(world, mobs_, spawnRand_, spawnAt, &monsterSpawns_);
        entity::spawnAnimals(world, mobs_, spawnRand_, spawnAt);
    }

    // **The tile-entity tick list, and it has one member.** `World`'s own loop
    // walks every tile entity and calls a method of another original class; only `TileEntityFurnace` (furnace) and `TileEntityMobSpawner`
    // (mob spawner) override it, and the furnace is ticked by the world. The
    // draws come out of the *world's* random, not `spawnRand_`.
    //
    // **A guest's cages spin and smoke and spawn nothing**, for the reason the
    // spawners above do not run there: the host's cage makes the mob, and the
    // packets bring it. A cage the guest's own copy grew made animals nobody
    // else could see.
    entity::tickMobSpawners(cages_, world, mobs_, world.random(), spawnAt, &cageCounters_,
                            rules.spawnsLocally);

    // **A pig moves after its rider does**, unlike a boat or a cart: it ignores
    // the rider entirely, so it was ticked with the other animals above and the
    // rider is put back on it here. See PlayerBody::followSeat, which the caller
    // runs off `pigSeat`.

    // A tile entity does not tick, but its light does: a torch put beside a
    // sign has to brighten it, and the stores are the only things that know
    // where the signs and the cages are.
    signs_.refreshLight(world);
    cages_.refreshLight(world);

    // **Arrows, which move by ray rather than by sweep.** One `rayTraceBlocks`
    // per live arrow per tick, and a stuck one costs a block read and nothing
    // else. They reach the mobs and the player, which is the other half of a
    // skeleton being dangerous.
    entity::ArrowTargets hits;
    hits.paintings = &paintings_;
    hits.boats = &boats_;
    hits.minecarts = &minecarts_;
    hits.mobs = &mobs_;
    hits.tnt = &tnt_;
    hits.sand = &falling_;
    if (player.hasBody && player.alive) {
        hits.playerPresent = true;
        hits.playerBox = player.box;
        hits.hurtPlayer = player.hurt.sink;
        hits.hurtPlayerCtx = player.hurt.ctx;
    }
    // **And a host's guests**: an arrow that reaches one is named to them and
    // they spend their own health on it.
    if (guests_.count > 0 && guests_.arrowStruck != nullptr) {
        hits.remotePlayers = guests_.bodies;
        hits.remotePlayerCount = guests_.count;
        hits.hurtRemote = guests_.arrowStruck;
        hits.hurtRemoteCtx = guests_.ctx;
    }
    arrows_.tick(world, hits);

    // **Thrown snowballs**, against the same targets and the same ray. They hurt
    // for nothing, but the player and the guests are still things they land on
    // (the thrower included once five ticks old), so the boxes go in; the guests'
    // health is theirs and a 0 blow needs no `hurtRemote`.
    entity::ArrowTargets snowHits = hits;
    snowHits.hurtRemote = nullptr;
    snowHits.hurtRemoteCtx = nullptr;
    snowballs_.tick(world, snowHits);

    // Same tail, per item: a wooden plate is pressed by a dropped stack and a
    // stone one is not. Particles are not entities in the original's sense and
    // never run it.
    for (int i = 0; i < drops_.count(); ++i) {
        tick::entityCollidedWithBlocks(world, drops_[i].box);
    }
    // **And every other entity that runs `moveEntity`**: an animal or a
    // monster, a boat, a cart, falling sand and primed TNT all end their move
    // in the same scan, so a zombie walking on a stone plate presses it and a
    // cart rolling over a wooden one does too. Arrows and snowballs move by
    // ray and never run it, which is the jar's. **Only where this world is
    // simulated**: a guest's copies walk to the server's positions, and the
    // server's own scan presses the plate and sends the change.
    if (rules.spawnsLocally) {
        for (int i = 0; i < mobs_.count(); ++i) {
            if (mobs_[i].alive) {
                tick::entityCollidedWithBlocks(world, mobs_[i].body.box);
            }
        }
        for (int i = 0; i < boats_.count(); ++i) {
            if (boats_[i].alive) {
                tick::entityCollidedWithBlocks(world, boats_[i].box);
            }
        }
        for (int i = 0; i < minecarts_.count(); ++i) {
            if (minecarts_[i].alive) {
                tick::entityCollidedWithBlocks(world, minecarts_[i].box);
            }
        }
        for (int i = 0; i < falling_.count(); ++i) {
            if (falling_[i].alive()) {
                tick::entityCollidedWithBlocks(world, falling_[i].box);
            }
        }
        for (int i = 0; i < tnt_.count(); ++i) {
            if (tnt_[i].alive()) {
                tick::entityCollidedWithBlocks(world, tnt_[i].box);
            }
        }
    }

    shootWorld_ = nullptr;
}

}  // namespace mc::play
