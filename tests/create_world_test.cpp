// Making a world: the same clock makes the same one, and what was chosen is what it has.

#include "core/io/posix_file_system.hpp"
#include "core/world/any_storage.hpp"
#include "core/world/create_world.hpp"
#include "framework.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace mc;

namespace {

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_create_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        char command[128];
        std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
        if (path[0] != '\0' && std::system(command) != 0) {
            std::fprintf(stderr, "warning: could not clean up %s\n", path);
        }
    }
    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

world::LevelData levelOf(io::FileSystem& fs, const std::string& path)
{
    world::AnyStorage storage(fs);
    if (storage.open(path, 5000) != world::OpenResult::Ok) {
        mc::test::reportFailure(__FILE__, __LINE__, "the world does not open");
        return world::LevelData{};
    }
    const world::LevelData level = storage.level();
    storage.close(5000);
    return level;
}

}  // namespace

TEST(the_same_clock_makes_the_same_world)
{
    TempDir dir;
    io::PosixFileSystem fs;
    world::NewWorldPlan plan;
    i64 first = 0;
    i64 second = 0;
    CHECK(world::createWorld(fs, dir.at("a"), plan, 1000, 42, &first) == world::CreateResult::Ok);
    CHECK(world::createWorld(fs, dir.at("b"), plan, 1000, 42, &second)
          == world::CreateResult::Ok);
    CHECK_EQ(first, second);
    const world::LevelData a = levelOf(fs, dir.at("a"));
    const world::LevelData b = levelOf(fs, dir.at("b"));
    CHECK_EQ(a.randomSeed, first);
    CHECK_EQ(a.spawnX, b.spawnX);
    CHECK_EQ(a.spawnZ, b.spawnZ);
    CHECK_EQ(a.snowCovered, b.snowCovered);
}

TEST(a_new_world_has_what_was_chosen_for_it)
{
    TempDir dir;
    io::PosixFileSystem fs;
    world::NewWorldPlan plan;
    plan.seedChosen = true;
    plan.seed = 0;  // a seed like any other
    plan.snow = world::SnowChoice::Yes;
    plan.format = world::WorldFormat::Folder;
    plan.settings.gamemode = settings::Gamemode::Creative;
    plan.settings.fixBedrockHole = true;
    CHECK(world::createWorld(fs, dir.at("yes"), plan, 1000, 7, nullptr)
          == world::CreateResult::Ok);
    CHECK_EQ(levelOf(fs, dir.at("yes")).randomSeed, i64(0));
    CHECK(levelOf(fs, dir.at("yes")).snowCovered);
    settings::WorldSettings read;
    CHECK(settings::loadWorldSettings(fs, dir.at("yes"), &read));
    CHECK(read.gamemode == settings::Gamemode::Creative);
    CHECK(read.fixBedrockHole);

    plan.snow = world::SnowChoice::No;
    CHECK(world::createWorld(fs, dir.at("no"), plan, 1000, 7, nullptr)
          == world::CreateResult::Ok);
    CHECK(!levelOf(fs, dir.at("no")).snowCovered);
}

TEST(a_world_that_cannot_be_made_says_so)
{
    io::PosixFileSystem fs;
    CHECK(world::createWorld(fs, "/proc/3dalpha/none", world::NewWorldPlan{}, 1000, 7, nullptr)
          == world::CreateResult::CreateFailed);
}
