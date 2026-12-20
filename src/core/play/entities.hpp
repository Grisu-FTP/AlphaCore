#pragma once

// **Everything in a world that is neither the player nor a block** -- step 7 of
// docs/wiiu-port.md, and the Wii U half of what 3DAlpha's `runGame` keeps as a
// dozen locals around its frame loop.
//
// All of it is core already: `core/entity/*` decides how an animal wanders, how
// far a boat drifts, when a fuse goes off and where a creeper's blast reaches,
// and `core/render/*_mesh` turns each of them into `mesh::DetailVertex`. What
// was missing on this console was the *session* -- something to own the pools,
// tick them in the order the jar ticks them, hand them to the save, and hand
// them to the renderer. That is this class and nothing more; it decides no
// behaviour.
//
// **The order is the jar's and it is not a detail.** `Minecraft.runTick` ->
// `World.tick` -> `World.updateEntities` walks one list, so two pools that
// touch the same cell or the same random resolve the same way every time. The
// order here is `Entities::tick`'s and is the one 3DAlpha's ctr/main.cpp runs,
// with a comment at each step saying what reads what:
//
//   particles, displayTick, drops, falling blocks, paintings, loose vehicles,
//   mobs, primed TNT, the two spawners, the cage tick, sign/cage light, arrows
//
// **Two pools are ticked from outside it**, both because they need the player's
// motion from the *same* tick: a ridden boat or cart (`tickRidden`) and, for
// the pig, nothing at all -- `mv` ignores its rider, so it rides along with the
// other animals and only its seat is read afterwards. See core/entity/rider.hpp.
//
// **A world on a wire spawns nothing.** `spawnsLocally` false is a session on a
// server: the animals, the monsters and the drops all arrive as packets through
// `net::RemoteEntities`, which spawns into this same `MobSystem` -- so the pool
// is shared and only the *spawner* is silent. See core/net/entities.hpp.
//
// **On the heap, and that is not a style choice.** The pools together are a few
// hundred kilobytes and a frame here has 8 KB of stack
// (`-Werror=stack-usage=8192`), so they are members of a heap-allocated session
// object rather than locals. One allocation when a world opens is what the
// streamer already does; what the rule forbids is allocating on a frame, and
// nothing here ever does.

#include "core/entity/arrow.hpp"
#include "core/entity/snowball.hpp"
#include "core/entity/boat.hpp"
#include "core/entity/entity_boxes.hpp"
#include "core/entity/falling_block.hpp"
#include "core/entity/item_entity.hpp"
#include "core/entity/minecart.hpp"
#include "core/entity/mob.hpp"
#include "core/entity/mob_spawn.hpp"
#include "core/entity/mob_spawner.hpp"
#include "core/entity/painting.hpp"
#include "core/entity/particle.hpp"
#include "core/entity/persistence.hpp"
#include "core/entity/primed_tnt.hpp"
#include "core/entity/rider.hpp"
#include "core/item/use.hpp"
#include "core/net/entities.hpp"
#include "core/render/shadow_mesh.hpp"
#include "core/render/world_streamer.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/aabb.hpp"
#include "core/util/java_random.hpp"
#include "core/util/math_helper.hpp"
#include "core/world/chunk.hpp"
#include "core/world/sign_store.hpp"

namespace mc::play {

// **What one frame draws**, borrowed for that frame and owned by `Entities`.
//
// A struct rather than a dozen setters because the renderer wants all of it or
// none: a world that has closed hands over a default-constructed one and every
// pass then draws nothing, which is exactly what the menu needs. See
// `Renderer::setScene`.
struct EntityScene {
    const entity::ParticleSystem* particles = nullptr;
    const entity::ItemEntitySystem* items = nullptr;
    const entity::FallingBlockSystem* fallingBlocks = nullptr;
    const entity::PrimedTntSystem* primedTnt = nullptr;
    const entity::PaintingSystem* paintings = nullptr;
    const entity::ArrowSystem* arrows = nullptr;
    const entity::SnowballSystem* snowballs = nullptr;
    const entity::BoatSystem* boats = nullptr;
    const entity::MinecartSystem* minecarts = nullptr;
    const entity::MobSystem* mobs = nullptr;
    const entity::MobSpawnerStore* spawners = nullptr;
    const world::SignStore* signs = nullptr;

    // **The other people on a server**, whose bipeds ride the mob pass. Null in
    // single player. See core/render/remote_player_mesh.hpp.
    const net::RemoteEntities* players = nullptr;

    // **This console's own body**, set only in the third-person views -- in the
    // first person the player has no body to see but the hand. Drawn with the
    // player's own skin; see `render::buildSelfPlayer`.
    const net::RemotePlayer* self = nullptr;

    // **A minecart's tilt is a property of the rail under it**, so its mesh is
    // the one that needs the world -- see core/render/minecart_mesh.hpp. Null
    // is a scene with no world open, and then nothing is drawn at all.
    const tick::TickWorld* world = nullptr;
};

// The shadow casters of a scene, in the shape core/render/shadow_mesh.hpp takes.
inline render::ShadowScene shadowCasters(const EntityScene& scene)
{
    render::ShadowScene casters;
    casters.mobs = scene.mobs;
    casters.items = scene.items;
    casters.fallingBlocks = scene.fallingBlocks;
    casters.primedTnt = scene.primedTnt;
    casters.boats = scene.boats;
    casters.minecarts = scene.minecarts;
    casters.players = scene.players;
    casters.self = scene.self;
    return casters;
}

// **What the counters say**, for the Info page: the same numbers 3DAlpha's
// `Overlay::MobStats` carries, plus the two spawners'. All totals over the
// session, because a single tick's worth of them says nothing -- three spawn
// passes a tick usually find nothing and that is the jar's shape, not a fault.
struct EntityStats {
    int animals = 0;
    int monsters = 0;
    int particles = 0;
    int drops = 0;
    int vehicles = 0;    // boats and carts together
    int searches = 0;    // path-finder searches this session
    int exhausted = 0;   // ...and the times a buffer grew
    int peakSearches = 0;
    i32 spawned = 0;     // monsters the natural spawner placed
    i32 chunksTried = 0;
    i32 floors = 0;      // ...and the candidate cells with a floor to stand on
    int cages = 0;
    i32 cagesFired = 0;
    i32 cagesSpawned = 0;
    int hitsTaken = 0;   // what the player has taken this session; `Game`'s count
    int damageTaken = 0;
};

class Entities {
public:
    // `seed` is the session's; each pool takes it xor'd with a constant of its
    // own, so a draw in one cannot shift the stream in another. The constants
    // are 3DAlpha's, which keeps a world opened on either console drawing the
    // same first animal from the same clock.
    explicit Entities(i64 seed);

    // ---- the session -----------------------------------------------------

    // Binds the pools to the streamer's save and installs the tile-entity and
    // column sinks, which is what makes a sign keep its text and a cage keep
    // its mob across an eviction. Called once, as a world opens.
    void begin(render::WorldStreamer& streamer);
    // Takes the sinks back down. The pools themselves outlive it -- `Entities`
    // is destroyed with the session.
    void end(render::WorldStreamer& streamer);

    // ---- the tick --------------------------------------------------------

    // **What the tick needs to know about the player** and nothing else: the
    // pools must not learn what a `Game` is. `hasBody` false is Spectator,
    // which is a position the animals despawn around and nothing a fist can
    // reach.
    struct Player {
        bool hasBody = false;
        bool alive = true;
        // **Whether a monster may hunt them.** False in Creative -- see
        // `entity::MobPlayer::targetable`, which is where the argument is.
        bool targetable = true;
        // The eye, which is the camera's position and the original's `posY`.
        double x = 0.0, y = 0.0, z = 0.0;
        AABB box{};
        // Where a shove and a blast put their push. Null for a player who
        // cannot be moved, which is what Spectator is.
        double* motionX = nullptr;
        double* motionY = nullptr;
        double* motionZ = nullptr;
        // Where damage lands. Unset is a player nothing can hurt.
        entity::PlayerHurt hurt{};
    };

    // The world's own rules, refreshed every tick because the pause menu can
    // change the first of them from inside a world.
    struct Rules {
        int difficulty = 2;
        // False on a server: the spawners are the host's and the packets bring
        // what they made. See the header.
        bool spawnsLocally = true;
        i32 spawnX = 0;
        int spawnY = 64;
        i32 spawnZ = 0;
        i64 worldSeed = 0;
    };

    // One 20 Hz tick of everything in this file, in the jar's order. The caller
    // holds a `WorldStreamer::RenderBracket` around it: a mob's footstep
    // tramples a field, a falling block lands and a blast clears five blocks,
    // and none of it is drawn without one.
    void tick(tick::TickWorld& world, const Player& player, const Rules& rules);

    // **`World`'s method -- a thousand darts at the blocks round the player**, and
    // where almost every particle in quiet play comes from: the torch that
    // smokes, the lava that spits. Part of `tick`; separate only so that the
    // caller who has no camera can leave it out.
    void displayTick(tick::TickWorld& world, double eyeX, double eyeY, double eyeZ);

    // **The vehicle the player is in**, ticked from inside the body loop
    // because it takes that same tick's motion -- `EntityBoat`'s method is
    // the rider's x speed times 0.2 added to the vehicle's. Answers where to
    // put the rider
    // back, invalid when the vehicle has gone (broken, or streamed out from
    // under them), which the caller reads as being thrown clear.
    entity::RiderSeat tickRidden(const tick::TickWorld& world, double riderMotionX,
                                double riderMotionZ);
    // Whether anything is being ridden at all, and what: the pig is the one
    // that is *not* ticked by `tickRidden` -- see the header.
    bool riding() const;
    bool ridingPig() const { return mobs_.riddenIndex() >= 0; }
    // Where a ridden pig ended up, after `tick` has moved it.
    entity::RiderSeat pigSeat() const { return mobs_.seat(); }
    // Gets off all three, and answers where the rider lands -- the vehicle's
    // roof, which is `mountEntity`'s own tail. Invalid when nothing was ridden.
    entity::RiderSeat dismount();
    // Puts each mob that rides a cart back in its seat. See the implementation.
    void seatCartRiders();

    // ---- the seams -------------------------------------------------------

    // The pools a click may add to, aim at or hit. Filled with everything here,
    // plus `players` when a session is bound.
    item::EntityPools clickTargets();
    // This frame's geometry. `world` is filled by the caller, which is the only
    // one that has it.
    EntityScene scene(const tick::TickWorld* world) const;
    EntityStats stats();

    // **The other people, when there are any.** Bound once a session is up:
    // the remote pool spawns the server's mobs into `mobs_`, so the wire's
    // animals and this console's are one list and one draw call.
    // `guest` is whether this console is the session's guest: only then are
    // the items on the ground the other end's, spawned into this console's
    // pool by the stream. A host's own items are its own and must never be
    // replaced by a copy of themselves.
    void setSession(net::RemoteEntities* players, bool guest);
    // The session's other players, or null in single player.
    const net::RemoteEntities* sessionPlayers() const { return players_; }
    // **A guest's own painting is a guess** until the host's answer replaces it;
    // see `entity::Painting::predicted`.
    void setPredictPaintings(bool predict) { paintings_.setPredictPlacements(predict); }

    // **A guest's world primes no TNT and drops no sand of its own.** Its
    // blocks are the host's, so a block it breaks or burns is the host's to
    // light or let fall -- and the host's entity arrives over the link. Left
    // on, a guest mining a TNT block saw two fuses, and the one that was only
    // its own went off on this screen alone. The same for the host's boats and
    // carts: see `BoatSystem::setGuest`.
    void setGuest(bool guest)
    {
        serverOwnsBlocks_ = guest;
        boats_.setGuest(guest);
        minecarts_.setGuest(guest);
    }

    // **The boats and carts this console's player just put down, handed to the
    // host.** On a guest whose host is of this family a vehicle is the host's,
    // like every other entity: the local placement still decides whether the
    // click took and what it cost, and then the boat or cart is taken back off
    // this console's water or rail and the host's own -- placed from the same
    // click -- arrives in its place a moment later. A cart's click already
    // reached the host as an ordinary Place; a boat's did not, so each boat is
    // answered with the cell its ray put it on, through `sendBoat`.
    template <typename SendBoat>
    void handOverPlacedVehicles(SendBoat&& sendBoat)
    {
        for (int i = boats_.count() - 1; i >= 0; --i) {
            const entity::Boat& b = boats_[i];
            if (b.entityId != 0 || b.remote) {
                continue;
            }
            // a method of another original class put it at `(cell + 0.5, cell + 1.5, cell + 0.5)` and
            // the constructor lifted it by its own `yOffset`.
            // Less 1.0 rather than 1.5, which lands mid-cell: a sum an ulp
            // short of the cell's floor cannot floor to the cell beneath.
            sendBoat(MathHelper::floorDouble(b.x),
                     int(MathHelper::floorDouble(b.y - entity::kBoatYOffset - 1.0)),
                     MathHelper::floorDouble(b.z));
            boats_.removeLocal(i);
        }
        for (int i = minecarts_.count() - 1; i >= 0; --i) {
            const entity::Minecart& c = minecarts_[i];
            if (c.entityId == 0 && !c.remote) {
                minecarts_.removeLocal(i);
            }
        }
    }

    entity::ParticleSystem& particles() { return particles_; }
    entity::ItemEntitySystem& drops() { return drops_; }
    const entity::ItemEntitySystem& drops() const { return drops_; }
    entity::MobSystem& mobs() { return mobs_; }
    const entity::PaintingSystem& paintings() const { return paintings_; }
    const entity::BoatSystem& boats() const { return boats_; }
    const entity::MinecartSystem& minecarts() const { return minecarts_; }
    const entity::FallingBlockSystem& falling() const { return falling_; }
    const entity::PrimedTntSystem& tnt() const { return tnt_; }
    const entity::ArrowSystem& arrows() const { return arrows_; }
    const entity::SnowballSystem& snowballs() const { return snowballs_; }
    entity::MinecartSystem& minecarts() { return minecarts_; }
    entity::BoatSystem& boats() { return boats_; }
    entity::ArrowSystem& arrows() { return arrows_; }

    // **A host's guests, as players in its world**, refreshed every frame
    // before `tick`: where each stands, which the arrows, the mobs, the carts
    // and both spawners all ask -- a1.1.2's world has one player list and
    // every one of those walks it -- and where a strike on one is handed, so
    // the host can name the arrow or the mob to them and their own console
    // spends the health. Count 0 is nobody, which is every world but a hosted
    // one. See `net::WorldServer::arrowTargets`.
    struct Guests {
        const entity::RemoteTarget* bodies = nullptr;
        int count = 0;
        void (*arrowStruck)(void* ctx, i32 victim, entity::Arrow& arrow) = nullptr;
        void (*mobStruck)(void* ctx, i32 victim, i32 mobEntityId) = nullptr;
        void* ctx = nullptr;
        // **Whether a monster may hunt them**, which is the world's gamemode
        // and so the same for every guest: a Creative world's guests are as
        // invisible to the AI's target search as its host. See
        // `entity::MobPlayer::targetable`.
        bool targetable = true;
    };
    void setGuests(const Guests& guests)
    {
        guests_ = guests;
        boxes_.guests = guests.bodies;
        boxes_.guestCount = guests.bodies != nullptr ? guests.count : 0;
    }

    // **The entity half of `getCollidingBoundingBoxes`**, bound to `world`:
    // a player stops at a parked cart and stands on a boat, a cart stops at
    // the cow on the track and at whoever waits at the station. `player` is
    // the body this console runs. See core/entity/entity_boxes.hpp.
    void bindBoxes(tick::TickWorld& world, const entity::PlayerBody* player)
    {
        boxes_.boats = &boats_;
        boxes_.minecarts = &minecarts_;
        boxes_.mobs = &mobs_;
        boxes_.items = &drops_;
        boxes_.arrows = &arrows_;
        boxes_.paintings = &paintings_;
        boxes_.primedTnt = &tnt_;
        boxes_.fallingBlocks = &falling_;
        boxes_.player = player;
        entity::bindEntityBoxes(world, &boxes_);
    }
    entity::FallingBlockSystem& fallingBlocks() { return falling_; }
    entity::PrimedTntSystem& primedTnt() { return tnt_; }
    world::SignStore& signs() { return signs_; }

private:
    // a method of another original class reaching the arrow pool: a skeleton drew its bow. The one
    // sink `Entities` fills for itself, both ends being in here.
    static void shootArrow(void* ctx, double x, double y, double z, double dx, double dy,
                           double dz, float velocity, float inaccuracy, u32 shooterMob);

    // `World`'s method and `World`'s method -- a tile entity arriving and leaving,
    // which is how a cage gets into the store and how both stores forget a
    // block that was mined. A sign's own entry is made by the placement, which
    // has to be able to refuse the click when the heap is full.
    static void tileEntityAdded(void* ctx, i32 x, int y, i32 z);
    static bool spawnFallingBlock(void* ctx, i32 x, int y, i32 z, u16 block);
    static bool spawnPrimedTnt(void* ctx, i32 x, int y, i32 z, int fuse);
    static void tileEntityRemoved(void* ctx, i32 x, int y, i32 z);
    // The column's three: filling the stores as it arrives, writing them back
    // before it is saved, and forgetting it as it goes.
    static void columnAdopted(void* ctx, const world::ChunkColumn& column);
    static void columnSaving(void* ctx, world::ChunkColumn& column);
    static void columnDropped(void* ctx, i32 chunkX, i32 chunkZ);

    entity::ParticleSystem particles_;
    entity::ItemEntitySystem drops_;
    entity::FallingBlockSystem falling_;
    entity::PrimedTntSystem tnt_;
    tick::TickWorld* sinkWorld_ = nullptr;
    bool serverOwnsBlocks_ = false;
    Guests guests_;
    entity::EntityBoxes boxes_;
    entity::PaintingSystem paintings_;
    entity::ArrowSystem arrows_;
    entity::SnowballSystem snowballs_;
    entity::BoatSystem boats_;
    entity::MinecartSystem minecarts_;
    entity::MobSystem mobs_;

    // The two tile-entity stores. Neither is an entity; both are here because
    // both are session state a column carries and neither belongs to the block
    // array. See core/world/sign_store.hpp.
    entity::MobSpawnerStore cages_;
    world::SignStore signs_;

    net::RemoteEntities* players_ = nullptr;

    // **The an unseeded random generator `World`'s field hands each block**, made once
    // rather than per
    // call: the jar builds a fresh time-seeded one every time and reproduces
    // nothing with it, so what matters is only that it is not the world's.
    JavaRandom displayRand_;
    // The natural spawner's own stream, separate for the reason every pool's
    // is -- a draw made here must not shift what the tick does.
    JavaRandom spawnRand_;

    // The world the arrow sink writes into, set at the top of each `tick`. A
    // skeleton's bow is drawn from inside `mobs_.tick`, which has the world;
    // the sink signature does not carry it.
    tick::TickWorld* shootWorld_ = nullptr;

    entity::SpawnCounters monsterSpawns_;
    entity::MobSpawnerCounters cageCounters_;
};

}  // namespace mc::play
