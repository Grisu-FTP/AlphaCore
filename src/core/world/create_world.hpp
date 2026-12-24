#pragma once

// **Making a world**, as `World`'s constructor does when there is no level.dat: a seed, a
// one-in-four roll for snow, a walk to a beach for the spawn point, and then this port's
// settings file beside the level.

#include "core/io/file_system.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/types.hpp"
#include "core/world/world_format.hpp"

#include <string>

namespace mc::world {

// a1.1.2 rolls one world in four snow-covered. The other two are this port's.
enum class SnowChoice : u8 { Roll, Yes, No };

struct NewWorldPlan {
    bool seedChosen = false;  // false: a random one. 0 is a seed like any other.
    i64 seed = 0;
    SnowChoice snow = SnowChoice::Roll;
    WorldFormat format = WorldFormat::Packed;
    settings::WorldSettings settings;
};

enum class CreateResult : u8 {
    Ok,
    CreateFailed,  // nothing could be made there: the card is full or locked, or it exists
    WriteFailed,   // level.dat would not be written
};

// Makes the world in the folder `path` and closes it again. `entropy` seeds the generator
// that a1.1.2 leaves unseeded, so the caller passes its clock. **Generates terrain on the
// calling thread**, a column at a time until the spawn walk accepts one: about twenty, now
// and then hundreds. `seed` is told the seed it got; it may be null.
CreateResult createWorld(io::FileSystem& fs, const std::string& path, const NewWorldPlan& plan,
                         i64 nowMillis, i64 entropy, i64* seed);

}  // namespace mc::world
