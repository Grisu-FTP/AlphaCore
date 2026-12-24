// Opening a world and closing it again (core/play/open_world, world_view).

#include "framework.hpp"

#include "core/io/posix_file_system.hpp"
#include "core/play/open_world.hpp"
#include "core/world/create_world.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace mc;

namespace {

class HeapMeshes final : public render::VboAllocator {
public:
    int live = 0;
    void* allocate(usize bytes, render::VboTier) override
    {
        ++live;
        return ::operator new(bytes);
    }
    void release(void* pointer, usize, render::VboTier) override
    {
        --live;
        ::operator delete(pointer);
    }
    void flush(void*, usize, render::VboTier) override {}
};

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_open_XXXXXX");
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
};

MemoryPlan smallPlan()
{
    return planMemory(usize(512) << 20, usize(1024) << 20, 4);
}

}  // namespace

TEST(progress_lines_have_a_number_only_when_something_is_counted)
{
    char line[64];
    CHECK_EQ(play::progressLine("Writing", 0, 0, "chunks", line, sizeof(line)), -1);
    CHECK(std::string(line) == "Writing");
    CHECK_EQ(play::progressLine("Writing", 12, 400, "chunks", line, sizeof(line)), 3);
    CHECK(std::string(line) == "Writing: 12 / 400 chunks");
    CHECK_EQ(play::progressLine("x", 4000000000u, 4000000000u, "", line, sizeof(line)), 100);
}

TEST(nobody_ended_a_session_there_was_not)
{
    CHECK(!play::sessionEnd(nullptr).ended);
}

TEST(a_world_that_is_not_there_does_not_open)
{
    HeapMeshes meshes;
    play::WorldView view(meshes);
    const MemoryPlan plan = smallPlan();
    view.prepare(plan, 4, false);
    CHECK(view.streamer != nullptr);
    play::OwnWorld world;
    world.dir = "/tmp/3dalpha_no_such_world/at/all";
    world.distance = 4;
    CHECK(!play::openOwn(view, plan, world));
    view.drop();
    CHECK(view.streamer == nullptr);
    CHECK(view.chunks == nullptr);
    CHECK_EQ(meshes.live, 0);
}

TEST(an_own_world_opens_plays_resizes_and_closes)
{
    TempDir dir;
    io::PosixFileSystem fs;
    const std::string path = std::string(dir.path) + "/w";
    world::NewWorldPlan made;
    made.seedChosen = true;
    made.seed = 77;
    CHECK(world::createWorld(fs, path, made, 1000, 7, nullptr) == world::CreateResult::Ok);

    HeapMeshes meshes;
    play::WorldView view(meshes);
    const MemoryPlan plan = smallPlan();
    view.prepare(plan, 4, false);
    play::OwnWorld world;
    world.dir = path.c_str();
    world.distance = 4;
    world.nowMs = 2000;
    CHECK(play::openOwn(view, plan, world));
    CHECK_EQ(view.streamer->level().randomSeed, i64(77));
    auto game = play::startGame(view, 4, 2000, nullptr);
    CHECK(game != nullptr);
    play::applyPlacementRules(*view.streamer, settings::WorldSettings{});
    usize asked = ~usize(0);
    view.resize(3, [&](usize reclaimed) {
        asked = reclaimed;
        return smallPlan();
    });
    CHECK(asked != ~usize(0));
    CHECK(play::unsavedLine(*view.streamer).empty());
    view.streamer->close(3000);  // with the game still there: it saves its entities
    game.reset();
    view.drop();
    CHECK_EQ(meshes.live, 0);
}

TEST(a_remote_world_opens_without_a_folder)
{
    HeapMeshes meshes;
    play::WorldView view(meshes);
    view.prepare(smallPlan(), 4, false);
    CHECK(play::openRemote(view, 4));
    view.streamer->close(0);
    view.drop();
}
