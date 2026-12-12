#pragma once

// **The debug menu's commands that need arithmetic**, kept apart from `Game` so
// the host tests can reach them: the time a "Set Time" row moves the clock to,
// and the three coordinates the Teleport row reads out of a typed line. `Game`
// applies them (`debugSetTimeOfDay`, `debugTeleport`); the port's menu draws
// the rows. Nothing here is a1.1.2's -- the jar has no commands at all.

#include "core/entity/mob.hpp"
#include "core/util/types.hpp"

#include <string_view>

namespace mc::play {
class Game;
}

namespace mc::play::debug {

// a1.1.2's day, in ticks (`World.getCelestialAngle` divides by it).
inline constexpr i64 kDayLength = 24000;
// The times of day the two rows set, the familiar `/time set` values: an hour
// after sunrise, and the end of dusk.
inline constexpr i64 kDayTime = 1000;
inline constexpr i64 kNightTime = 13000;

// **The first tick at or after `now` whose time of day is `timeOfDay`**, so the
// clock only ever moves forward. The world's scheduled block updates are keyed
// on its time, and winding it back would leave every pending one -- flowing
// water, a repeater-less redstone clock, a falling sand column -- waiting for
// the clock to catch up again.
i64 nextTimeOfDay(i64 now, i64 timeOfDay);

// Where the Teleport row sends the player: feet, in block coordinates.
struct TeleportTarget {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// **Three numbers separated by spaces (or commas)**, "10 50 1000" -- x, the
// feet's y, z. A whole number means the middle of that block on x and z, as a
// player standing in it would be, and its floor on y; a number with a decimal
// point is taken as typed. False for anything else: fewer or more than three,
// a word, or a value beyond `kTeleportLimit`.
bool parseTeleport(std::string_view text, TeleportTarget* out);

// a1.1.2's far lands start a little past 12.5 million; this is well short of
// where doubles stop resolving a block, and keeps a typo of an extra digit or
// six from putting the player somewhere nothing can be generated.
inline constexpr double kTeleportLimit = 30000000.0;

// **What a debug row wants done to the world.** The menu that draws the rows has
// no `Game`, so it fills one of these in and its port hands it to `apply`.
struct Command {
    enum class Kind { None, SpawnMob, Teleport, SetTime };
    Kind kind = Kind::None;
    entity::MobType mob = entity::MobType::Pig;  // SpawnMob
    TeleportTarget target;                       // Teleport
    i64 timeOfDay = 0;                           // SetTime
};

// False when the world would not have it: no room for another mob, or a world
// played through a server, where none of these are this console's to decide.
bool apply(Game& game, const Command& command);

}  // namespace mc::play::debug
