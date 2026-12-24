// See create_world.hpp.

#include "core/world/create_world.hpp"

#include "core/util/java_random.hpp"
#include "core/world/any_storage.hpp"
#include "core/world/spawn_point.hpp"

namespace mc::world {

CreateResult createWorld(io::FileSystem& fs, const std::string& path, const NewWorldPlan& plan,
                         i64 nowMillis, i64 entropy, i64* seed)
{
    // **One generator for all of it**, as the original has one: two made from one clock
    // would agree with each other. The roll is made whether or not it is used.
    JavaRandom random(entropy);
    const i64 chosen = plan.seedChosen ? plan.seed : random.nextLong();
    const bool roll = random.nextInt(4) == 0;
    const bool snow = plan.snow == SnowChoice::Roll ? roll : plan.snow == SnowChoice::Yes;
    if (seed != nullptr) {
        *seed = chosen;
    }

    AnyStorage storage(fs);
    if (storage.create(path, chosen, nowMillis, plan.format) != OpenResult::Ok) {
        return CreateResult::CreateFailed;
    }
    // Decided once and kept: the generator reads it, and ices every sea.
    storage.level().snowCovered = snow;
    chooseFreshSpawn(chosen, snow, random, &storage.level());
    const bool saved = storage.saveLevel();
    storage.close(nowMillis);
    if (!saved) {
        return CreateResult::WriteFailed;
    }
    // Written rather than left out, so that somebody who opens the folder finds it.
    settings::saveWorldSettings(fs, path, plan.settings);
    return CreateResult::Ok;
}

}  // namespace mc::world
