// `play::Game` over a small world on disk: what a saved player gets back, the
// sounds and sprays a player makes going into water, the sprint a platform can ask
// for, and what throwing does when nothing will hold another item.

#include "framework.hpp"

#include "core/entity/fire_entry.hpp"
#include "core/entity/water_entry.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/play/game.hpp"
#include "core/play/view_matrix.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/frustum.hpp"
#include "core/world/chunk.hpp"
#include "sound_catcher.hpp"
#include "version_slots.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>

using namespace mc;

namespace {

constexpr i64 kNow = 1284768000000LL;
// The first air cell over the stone.
constexpr int kGround = 64;

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_game_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        if (path[0] != '\0') {
            char command[128];
            std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
            if (std::system(command) != 0) {
                std::fprintf(stderr, "warning: could not clean up %s\n", path);
            }
        }
    }
};

class TestAllocator : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

// A stone plain around the origin, opened the way a console opens a world.
struct Session {
    TempDir temp;
    std::string dir;
    TestAllocator allocator;
    render::ChunkRenderer chunks;
    render::WorldStreamer streamer;
    std::unique_ptr<play::Game> game;
    play::GameInput input;
    i64 tickNow = 0;
    u32 frames = 0;

    explicit Session(const std::function<void(world::LevelData&)>& prepare = {})
        : dir(std::string(temp.path) + "/World")
    {
        {
            io::PosixFileSystem fs;
            mcver::Storage storage(fs);
            CHECK(storage.create(dir.c_str(), 42LL, kNow) == world::OpenResult::Ok);
            storage.level().spawnX = 0;
            storage.level().spawnY = kGround;
            storage.level().spawnZ = 0;
            if (prepare) {
                prepare(storage.level());
            }
            for (i32 cz = -3; cz <= 3; ++cz) {
                for (i32 cx = -3; cx <= 3; ++cx) {
                    world::ChunkColumn column(cx, cz);
                    column.terrainPopulated = true;
                    for (int x = 0; x < 16; ++x) {
                        for (int z = 0; z < 16; ++z) {
                            for (int y = 0; y < kGround; ++y) {
                                column.setBlock(x, y, z, block::BlockId(mcver::Block::Stone));
                            }
                            for (int y = kGround; y < world::ChunkColumn::kHeight; ++y) {
                                column.setSkyLight(x, y, z, 15);
                            }
                            column.heightMap[(z << 4) | x] = u8(kGround);
                        }
                    }
                    CHECK(storage.saveChunk(column));
                }
            }
            CHECK(storage.close(kNow));
        }

        render::ChunkRendererConfig config;
        config.meshDistance = 2;
        config.budget = {0, 4 * 1024 * 1024};
        config.meshBudgetPerFrame = 8;
        chunks.reset(&allocator, config);
        CHECK(streamer.open(dir.c_str(), 2, kNow));
        game = std::make_unique<play::Game>(streamer, chunks, 7);
        game->setRules(settings::Gamemode::Survival, settings::Difficulty::Peaceful);
        game->begin();
    }

    ~Session()
    {
        if (game) {
            game->end();
            // The pools are the game's, and closing the world writes them out.
            streamer.close(kNow);
            game.reset();
        }
        chunks.shutdown();
    }

    void pump()
    {
        Frustum open;
        open.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
        chunks.beginFrame(frames++, open, 0, 4, 0);
        render::WorldStreamer::Budget budget;
        budget.columnsPerFrame = 4;
        streamer.update(chunks, 0, 0, budget);
    }

    // Until the column the player stands in is here.
    void load()
    {
        for (int i = 0; i < 5000; ++i) {
            pump();
            if (streamer.residentColumn(0, 0) != nullptr && streamer.stats().pendingColumns == 0) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(false);
    }

    void run(int ticks)
    {
        for (int i = 0; i < ticks; ++i) {
            game->frame(input, 0.05f, tickNow++, 1.0f);
            // A press is one frame's.
            input.sneakPressed = false;
            game->tick(input, 1);
        }
    }
};

}  // namespace

TEST(a_saved_player_stands_exactly_where_they_were_saved)
{
    // Half a block into the stone, looking down, and falling: a1.1.2 lifts the
    // player it builds and then reads the saved one over the top.
    Session s([](world::LevelData& level) {
        level.player.present = true;
        level.player.pos[0] = 4.5;
        level.player.pos[1] = 90.0;
        level.player.pos[2] = 4.5;
        level.player.rotation[0] = 120.0f;
        level.player.rotation[1] = 33.0f;
        level.player.motion[1] = -0.5;
        level.player.fallDistance = 2.0f;
    });
    s.load();
    CHECK(std::fabs(s.game->body().motionY + 0.5) < 1e-9);
    CHECK(std::fabs(double(s.game->body().fallDistance) - 2.0) < 1e-6);
    const double y = s.game->body().y;
    s.run(1);
    CHECK(s.game->ready());
    // One tick of the fall they were saved in, not a climb and not a standstill.
    CHECK(s.game->body().y < y - 0.4);
    CHECK(s.game->body().y > y - 0.7);
    CHECK(std::fabs(s.game->yaw() - 120.0f) < 1e-4f);
    CHECK(std::fabs(s.game->pitch() - 33.0f) < 1e-4f);
}

TEST(a_new_player_is_lifted_out_of_the_ground)
{
    Session s([](world::LevelData& level) { level.spawnY = kGround - 4; });
    s.load();
    s.run(2);
    CHECK(s.game->ready());
    CHECK(s.game->body().box.minY >= double(kGround) - 1e-6);
}

TEST(a_player_dropping_into_water_splashes)
{
    Session s;
    s.load();
    tick::TickWorld& w = *s.streamer.worldTick();
    for (i32 x = -2; x <= 2; ++x) {
        for (i32 z = -2; z <= 2; ++z) {
            for (int y = kGround - 3; y < kGround; ++y) {
                w.setBlockAndDataRaw(x, y, z, block::BlockId(mcver::Block::Water), 0);
            }
        }
    }
    mc::test::SoundCatcher heard;
    heard.watch(w);
    s.run(2);
    s.game->placeAt(0.5, double(kGround) + 6.0, 0.5, 0.0f, 0.0f);
    s.run(30);
    CHECK_EQ(heard.countOf(entity::kSplashSound), 1);
}

TEST(a_double_tap_sprints_only_where_it_was_asked_for)
{
    // The distance a second of holding forward covers after a double tap.
    const auto covered = [](bool asked, settings::Gamemode mode, bool sneak) {
        Session s;
        s.load();
        s.game->setRules(mode, settings::Difficulty::Peaceful);
        s.run(5);
        s.input.sprintGesture = asked;
        s.input.sneakPressed = sneak;
        s.input.moveY = 1.0f;
        s.run(1);
        s.input.moveY = 0.0f;
        s.run(1);
        s.input.moveY = 1.0f;
        const double z = s.game->body().z;
        s.run(20);
        return s.game->body().z - z;
    };
    const double walk = covered(false, settings::Gamemode::Creative, false);
    const double run = covered(true, settings::Gamemode::Creative, false);
    CHECK(walk > 3.0);
    CHECK(run > walk * 1.15);
    // a1.1.2 has no sprint, so Survival never does.
    CHECK(std::fabs(covered(true, settings::Gamemode::Survival, false) - walk) < 1e-6);
    // ...and a crouch never runs.
    CHECK(covered(true, settings::Gamemode::Creative, true) < walk);
}

TEST(a_thrown_stack_lands_whole_and_the_caller_keeps_a_refused_one)
{
    Session s;
    s.load();
    s.run(2);
    item::ItemStack stack;
    stack.id = i16(mcver::Block::Stone);
    stack.count = 12;
    CHECK(s.game->throwStack(stack));
    CHECK_EQ(s.game->drops().count(), 1);
    CHECK_EQ(int(s.game->drops()[0].count), 12);
    CHECK(!s.game->throwStack(item::ItemStack{}));
    CHECK(s.game->takeRefusal() == item::LimitedEntity::None);
}

TEST(spectator_flies_at_the_platforms_speed_and_stays_in_reach)
{
    Session s;
    s.load();
    s.game->setRules(settings::Gamemode::Spectator, settings::Difficulty::Peaceful);
    s.game->setFlySpeed(12.0f, 40.0f);
    double x, y0, y1, z;
    s.game->feet(&x, &y0, &z);
    s.input.ascend = true;
    s.run(20);
    s.game->feet(&x, &y1, &z);
    CHECK(std::fabs((y1 - y0) - 12.0) < 1e-3);
    s.input.fast = true;
    s.run(20);
    s.game->feet(&x, &y0, &z);
    CHECK(std::fabs((y0 - y1) - 40.0) < 1e-3);
}

TEST(a_save_takes_the_inventory_and_the_fall)
{
    Session s([](world::LevelData& level) {
        // A fall from another machine, which the first save must not leave behind.
        level.player.present = true;
        level.player.pos[0] = 4.5;
        level.player.pos[1] = double(kGround) + 1.62;
        level.player.pos[2] = 4.5;
        level.player.motion[1] = -0.5;
        level.player.fallDistance = 2.0f;
    });
    s.load();
    s.run(10);
    s.game->editableInventory().addStack(item::ItemId(mcver::Block::Stone), 5, 0);
    item::ItemStack& left = s.game->editableInventory().crafting[1];
    left.id = i16(mcver::Block::Planks);
    left.count = 2;
    s.game->noteInventoryEdited();
    s.run(1);
    s.game->end();
    s.streamer.close(kNow);
    s.game.reset();

    io::PosixFileSystem fs;
    mcver::Storage storage(fs);
    CHECK(storage.open(s.dir.c_str(), kNow) == world::OpenResult::Ok);
    const world::PlayerData& player = storage.level().player;
    // The stone, and what was left in the crafting grid at the slot a1.1.2 gives it.
    CHECK_EQ(player.inventory.size(), usize(2));
    CHECK_EQ(int(player.inventory.back().slot), 81);
    CHECK(player.onGround);
    CHECK_EQ(player.fallDistance, 0.0f);
    CHECK(std::fabs(player.motion[1]) < 0.1);
    CHECK(storage.close(kNow));
}

TEST(a_respawn_empties_the_crafting_grid_and_spectator_does_not)
{
    Session s;
    s.load();
    item::ItemStack& left = s.game->editableInventory().crafting[0];
    left.id = i16(mcver::Block::Planks);
    left.count = 2;
    s.game->setRules(settings::Gamemode::Spectator, settings::Difficulty::Normal);
    s.run(5);
    s.game->setRules(settings::Gamemode::Survival, settings::Difficulty::Normal);
    CHECK_EQ(int(s.game->inventory().crafting[0].count), 2);
    s.game->respawn();
    CHECK(s.game->inventory().crafting[0].empty());
}

TEST(leaving_spectator_stands_the_player_up_at_rest)
{
    Session s;
    s.load();
    s.run(3);
    s.input.sneakPressed = true;
    s.run(1);
    CHECK(s.game->sneaking());
    s.game->setRules(settings::Gamemode::Spectator, settings::Difficulty::Peaceful);
    s.run(2);
    s.game->setRules(settings::Gamemode::Survival, settings::Difficulty::Peaceful);
    CHECK(!s.game->sneaking());
    CHECK_EQ(s.game->body().motionY, 0.0);
}

TEST(a_sign_written_just_before_leaving_is_in_the_save)
{
    Session s;
    s.load();
    s.run(1);
    tick::TickWorld& w = *s.streamer.worldTick();
    CHECK(w.setBlockAndDataWithNotify(3, kGround, 3, block::BlockId(mcver::Block::SignPost), 4));
    const int sign = s.game->signs().put(3, kGround, 3, false, 4);
    CHECK(sign >= 0);
    s.game->signs().setLine(sign, 0, "left for home");
    s.streamer.markColumnModified(3, 3);
    s.run(1);
    s.game->end();
    s.streamer.close(kNow);
    s.game.reset();

    io::PosixFileSystem fs;
    mcver::Storage storage(fs);
    CHECK(storage.open(s.dir.c_str(), kNow) == world::OpenResult::Ok);
    world::ChunkColumn column;
    CHECK(storage.loadChunk(0, 0, &column));
    world::SignStore store;
    CHECK_EQ(world::readSigns(column, store), 1);
    CHECK(std::string(store[store.find(3, kGround, 3)].lines[0]) == "left for home");
    CHECK(storage.close(kNow));
}

// The visibility walk is kept while the camera stands still (`ChunkRenderer::beginFrame`),
// and compared exactly -- so a player who has stopped has to come to an exact stop: no drift
// in the eye, no tail of the view bobbing, whatever the moment between two ticks.
TEST(a_player_who_has_stopped_walking_leaves_the_visibility_walk_alone)
{
    for (const float pitch : {0.0f, 12.5f, -30.0f}) {
        Session s;
        s.load();
        s.run(5);
        s.game->placeAt(0.5, double(kGround) + 2.0, 0.5, 33.0f, pitch);
        s.run(30);  // onto the ground
        CHECK(s.game->body().onGround);
        const double startX = s.game->body().x;
        const auto draw = [&s](float partial) {
            const play::Camera camera = s.game->camera(partial);
            const i32 cx = i32(std::floor(camera.x / 16.0)), cz = i32(std::floor(camera.z / 16.0));
            const Vec3 eye{float(camera.x - double(cx) * 16.0), float(camera.y),
                           float(camera.z - double(cz) * 16.0)};
            const Mat4 view = play::multiply(play::cameraEffects(camera),
                                       play::lookView(eye, camera.yaw, camera.pitch));
            Frustum frustum;
            frustum.setFromViewProjection(
                play::multiply(play::perspective(camera.fovDegrees, 16.0f / 9.0f, 0.05f,
                                           play::farPlaneFor(2)), view),
                ClipRange::NegativeOneToOne);
            frustum.setOrigin(cx, cz);
            s.chunks.beginFrame(s.frames++, frustum, cx, int(std::floor(camera.y / 16.0)), cz, &eye);
            const bool kept = s.chunks.frameStats().reused;
            render::WorldStreamer::Budget budget;
            budget.columnsPerFrame = 4;
            s.streamer.update(s.chunks, cx, cz, budget);
            return kept;
        };
        int moving = 0;
        s.input.moveY = 1.0f;
        for (int tick = 0; tick < 20; ++tick) {
            s.run(1);
            moving += draw(0.5f) ? 0 : 1;
        }
        CHECK(moving >= 19);
        CHECK(std::fabs(s.game->body().x - startX) > 1.0);
        s.input.moveY = 0.0f;
        int last = 0;  // the last tick after stopping with a walk in it
        for (int tick = 1; tick <= 200; ++tick) {
            s.run(1);
            for (const float partial : {0.1f, 0.37f, 0.9f}) {
                if (!draw(partial)) {
                    last = tick;
                }
            }
        }
        std::printf("      pitch %.1f: the last walk is %d ticks after stopping\n", double(pitch),
                    last);
        CHECK(last <= 60);
    }
}
