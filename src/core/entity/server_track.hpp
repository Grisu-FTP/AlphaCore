#pragma once

// Where a body the server owns should be drawn this tick: the last place the
// server said, plus a guess at how far it has gone since, taken back when the
// guess turns out wrong.
//
// **This replaces a1.1.2's three-tick walk, on purpose.** `setPositionAndRotation2`
// is handed a target and closes a third of the gap a tick, so a body is always
// two or three ticks behind the last packet, and when a packet is late it
// stops dead and then lurches. That is the jar's lag, not its design (a1.1.2
// ran on a LAN or a wired connection; this runs over a shared radio and the
// internet), so what happens between packets here is ours.
//
// **Three parts, one tick at a time:**
//
// - **Velocity**, measured once a tick from how far the server's position moved
//   since the last tick that brought one. Several packets in one tick are one
//   sample, so a burst after a stall reads as the walk it was rather than as a
//   sprint -- and that sample is over at least as many ticks as it holds
//   packets, because the server sends at most one a tick: a burst that a
//   shrinking delay delivered early is not a body that doubled its pace.
// - **Prediction**: the body is aimed at the server's position carried forward
//   by that velocity, for as long as a gap is no longer than this entity's
//   packets usually are apart (`horizon`). A late packet is bridged, not
//   stalled on. Each tick carried forward keeps `carry` of the one before:
//   all of it for a vehicle, a1.1.2's ground friction for a body on foot.
// - **Revert**: a gap longer than that is the prediction proven false -- a
//   server sends nothing for an entity that stopped, so silence *is* the
//   answer -- and the aim goes back to the last confirmed place. A packet
//   that disagrees with the guess is corrected the same way.
//
// The body never jumps to the aim: it closes half the gap a tick, which is the
// interpolation, unless the gap is a teleport's.
//
// **A walker coasts to a stop; it does not keep going.** Guessing a player or
// an animal walks on at full pace is wrong exactly when it stops, and every
// stop then overshoots by the guess and is walked back: someone who stands
// still after walking rocks forward and back once or twice, more over a
// link with jitter. In a1.1.2 a body on the ground that lets go of the stick
// keeps 0.546 of its motion a tick, so a guess that decays at that rate is
// what a stop really does -- it lands on the place the body comes to rest
// -- and a body that walks on is simply short of its next place until the
// packet arrives and brings it forward, the way it was going. The cost is
// under half a tick of lag on a steady walk: a walker's lead puts the body
// just short of the newest packet rather than on it.
//
// **Boats, carts, falling blocks and lit TNT ride the same track**, through
// `reset`, `aim` and the four-argument `step`, which add the heading a vehicle
// carries. A rider's body is predicted, so a vehicle walking a1.1.2's three
// ticks behind would leave its rider a block ahead of the seat at cart speed.

#include "core/util/types.hpp"

namespace mc::entity {

struct ServerTrack {
    // Half the gap a tick. Faster than a1.1.2's third, because the aim is now
    // ahead of the server rather than on it: with one tick of lead, a body fed
    // a packet a tick sits on the newest one (a vehicle) or just short of it (a
    // walker) instead of two ticks behind it.
    static constexpr double kBlend = 0.5;
    // Farther than this in one update is a teleport, and the body is put there.
    static constexpr double kSnapDistance = 4.0;
    // Nothing on foot or in the air in a1.1.2 covers more than this in a tick;
    // a faster "velocity" is two updates that were not one movement.
    static constexpr double kMaxSpeed = 2.0;
    // The longest gap a prediction is carried across, however slow the link.
    static constexpr int kMaxHorizon = 8;
    // What a body on foot keeps of its motion a tick once nothing pushes it:
    // `(double)` of `EntityLiving`'s ground friction, `kGroundFrictionBase`.
    static constexpr double kOnFoot = 0.546000063419342;

    // The server's position, as confirmed. Relative moves are added to this and
    // never to the body -- `NetClientHandler` accumulates into `Entity.serverPosX/Y/Z` the same way.
    double x = 0.0, y = 0.0, z = 0.0;
    // Blocks a tick, as last measured.
    double vx = 0.0, vy = 0.0, vz = 0.0;

    // Where the last tick's sample was taken, and how long ago.
    double sampleX = 0.0, sampleY = 0.0, sampleZ = 0.0;
    int sinceSample = 0;
    // A moving average of ticks between updates: what "late" means for this one.
    float interval = 1.0f;
    // How much of a tick's step the guess carries into the next: 1 for a
    // vehicle, a falling block or TNT, `kOnFoot` for a player or a mob.
    double carry = 1.0;
    // Positions received since the last sample, and so the fewest ticks it
    // can cover.
    u8 packets = 0;
    bool updated = false;
    bool teleported = false;
    // Predictions taken back since this entity was seen. For the debug page and
    // the tests; nothing reads it to decide anything.
    u16 reverts = 0;
    // The heading last sent, for an entity that has one.
    float yaw = 0.0f;
    // Whether any move has arrived since the spawn. A Vehicle Spawn carries no
    // angles, so the first heading is taken outright rather than turned to --
    // otherwise every boat a guest meets would swing round from north as it
    // appeared.
    bool aimed = false;

    // A spawn: here, at rest, nothing owed, guessing with `pcarry` from now on.
    void place(double px, double py, double pz, double pcarry = 1.0);

    // A position from the server, absolute. Relative moves add to `x/y/z` first.
    void receive(double px, double py, double pz);

    // How many ticks a gap may run before the guess is abandoned.
    int horizon() const;

    // True while the aim is ahead of the confirmed position.
    bool predicting() const;

    // One tick: measures, aims, and moves the body (`bx/by/bz`, the feet) half
    // way to the aim. Returns true when the body was put straight there.
    bool step(double* bx, double* by, double* bz);

    // `place` for something with a heading: a fresh spawn, or a hand-over in
    // either direction. Nothing is owed and the next heading is taken outright.
    void reset(double px, double py, double pz, float pyaw);

    // `receive` with a heading. True for the first since `reset`, whose heading
    // the caller takes as it is.
    bool aim(double px, double py, double pz, float pyaw);

    // `step` for something with a heading, turning the short way round at the
    // same half a tick. `byaw` may be null. Always true: there is always a
    // position to write back, even if it is the one the entity already has.
    bool step(double* bx, double* by, double* bz, float* byaw);
};

}  // namespace mc::entity
