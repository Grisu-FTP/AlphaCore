// Ground far from the camera, and what must not be lost or left idle there:
// columns a smaller render distance lets go of, ground a guest is standing on,
// and ground made for a guest. The world is a few hand-made chunks on the card
// wherever the generator is not what is being tested.

#include "framework.hpp"

#include "core/entity/chunk_entities.hpp"
#include "core/entity/mob.hpp"
#include "core/entity/mob_spawner.hpp"
#include "core/entity/persistence.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/frustum.hpp"
#include "core/world/chunk.hpp"
#include "core/world/tile_entity.hpp"
#include "version_slots.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace mc;
using render::WorldStreamer;

namespace {

constexpr i64 kNow = 1284768000000LL;
constexpr int kFloorY = 10;
constexpr int kCageAt = 3;
constexpr int kCageY = 40;

block::BlockId bid(mcver::Block b) { return block::BlockId(b); }

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_farground_XXXXXX");
        if (::mkdtemp(path) == nullptr) path[0] = '\0';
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

// A sand floor with a cactus on every other cell: one counts its own random
// ticks in its metadata, so it says whether its chunk has been ticked at all.
world::ChunkColumn cactusChunk(i32 cx, i32 cz)
{
    world::ChunkColumn column(cx, cz);
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            column.setBlock(x, kFloorY, z, bid(mcver::Block::Sand));
            if ((x + z) % 2 == 0) column.setBlock(x, kFloorY + 1, z, bid(mcver::Block::Cactus));
        }
    }
    return column;
}

int grownCacti(const world::ChunkColumn& column)
{
    int grown = 0;
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            grown += int(column.blockData(x, kFloorY + 1, z) != 0);
        }
    }
    return grown;
}

// A world of such chunks: the square of `radius` round (cx, cz), nothing else,
// with a mob spawner in the middle one.
bool makeWorld(const char* dir, i32 cx, i32 cz, int radius)
{
    io::PosixFileSystem fs;
    mcver::Storage storage(fs);
    if (storage.create(dir, 24680LL, kNow) != world::OpenResult::Ok) return false;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            world::ChunkColumn column = cactusChunk(cx + dx, cz + dz);
            if (dx == 0 && dz == 0) {
                column.setBlock(kCageAt, kCageY, kCageAt, bid(mcver::Block::MobSpawner));
                world::putTileEntity(column.tileEntities, cx * 16 + kCageAt, kCageY,
                                     cz * 16 + kCageAt, world::TileEntityKind::MobSpawner);
            }
            if (!storage.saveChunk(column)) return false;
        }
    }
    return storage.close(kNow);
}

class TestAllocator : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

struct Session {
    TestAllocator allocator;
    render::ChunkRendererConfig config;
    render::ChunkRenderer renderer;
    WorldStreamer streamer;
    entity::MobSystem mobs{6};
    entity::MobSpawnerStore cages;
    int dropped = 0;
    u32 counter = 1;
    i32 cameraX = 0;
    bool open = false;

    Session(const char* dir, int distance, bool generate)
    {
        config.meshDistance = distance;
        config.budget = {0, 8 * 1024 * 1024};
        config.meshBudgetPerFrame = 8;
        renderer.reset(&allocator, config);
        streamer.setGenerateMissing(generate);
        streamer.setAutosaveSeconds(0);
        open = streamer.open(dir, distance, kNow);
        entity::EntityPools pools;
        pools.mobs = &mobs;
        streamer.bindEntities(pools);
        streamer.setColumnSinks(adopted, columnDropped, saving, this);
    }

    ~Session()
    {
        streamer.close(kNow);
        renderer.shutdown();
    }

    static void adopted(void* ctx, const world::ChunkColumn& column)
    {
        entity::readMobSpawners(column.tileEntities, static_cast<Session*>(ctx)->cages);
    }
    static void columnDropped(void* ctx, i32 cx, i32 cz)
    {
        static_cast<Session*>(ctx)->cages.eraseColumn(cx, cz);
        ++static_cast<Session*>(ctx)->dropped;
    }
    static void saving(void* ctx, world::ChunkColumn& column)
    {
        entity::writeMobSpawners(static_cast<Session*>(ctx)->cages, column);
    }

    // The console's order: the renderer's field first, then the grid.
    void setDistance(int distance)
    {
        renderer.shutdown();
        config.meshDistance = distance;
        renderer.reset(&allocator, config);
        streamer.setMeshDistance(distance, renderer);
    }

    template <typename Done>
    bool runUntil(Done&& done)
    {
        WorldStreamer::Budget budget;
        budget.columnsPerFrame = 16;
        budget.generatedPerFrame = 4;
        budget.meshesPerFrame = 8;
        const int maxFrames = 40000 * test::slowScale();
        for (int n = 0; n < maxFrames; ++n) {
            Frustum f;
            f.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
            renderer.beginFrame(counter++, f, cameraX, 4, 0);
            streamer.update(renderer, cameraX, 0, budget);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }

    bool waitFor(i32 cx, i32 cz)
    {
        return runUntil([&] { return streamer.worldTick()->chunkResident(cx, cz); });
    }

    int pigs() const
    {
        int n = 0;
        for (int i = 0; i < mobs.count(); ++i) {
            n += int(mobs[i].alive && mobs[i].type == entity::MobType::Pig);
        }
        return n;
    }
};

}  // namespace

// A smaller render distance lets go of a column exactly as walking away does:
// saved, its entities out of the world with it, its session state forgotten.
TEST(lowering_the_render_distance_keeps_the_builds_and_the_animals_it_lets_go_of)
{
    constexpr i32 kChunkX = -11;  // the last ring distance 10 holds
    constexpr i32 kX = kChunkX * 16 + 5;
    constexpr i32 kZ = 7;
    constexpr int kY = kFloorY + 20;

    TempDir temp;
    CHECK(temp.path[0] != '\0');
    CHECK(makeWorld(temp.path, kChunkX, 0, 0));
    // Without a save before the change, then with one: the first lost the
    // block, the second made two pigs of one.
    for (int saved = 0; saved < 2; ++saved) {
        const auto placed = bid(saved != 0 ? mcver::Block::Glass : mcver::Block::Stone);
        {
            Session s(temp.path, 10, false);
            CHECK(s.open);
            CHECK(s.waitFor(kChunkX, 0));
            if (saved == 0) {
                CHECK(s.mobs.spawn(*s.streamer.worldTick(), entity::MobType::Pig, kX + 0.5,
                                   double(kY + 1), kZ + 0.5, 0.0f));
            }
            CHECK_EQ(s.pigs(), 1);
            CHECK(s.streamer.setBlock(s.renderer, kX, kY, kZ, placed, 0));
            if (saved != 0) {
                s.streamer.saveNow(kNow);
                CHECK(s.runUntil([&] {
                    return !s.streamer.saveSweeping() && s.streamer.storageIdle()
                           && s.streamer.tickDirtyColumns() == 0;
                }));
            }

            s.setDistance(2);
            CHECK(!s.streamer.worldTick()->chunkResident(kChunkX, 0));
            CHECK_EQ(s.pigs(), 0);
            CHECK_EQ(s.dropped, 1);
            CHECK_EQ(s.streamer.tickDirtyColumns(), 0);

            s.setDistance(10);
            CHECK(s.waitFor(kChunkX, 0));
            CHECK_EQ(s.streamer.worldTick()->blockAt(kX, kY, kZ), placed);
            CHECK_EQ(s.pigs(), 1);
        }
        Session reopened(temp.path, 10, false);
        CHECK(reopened.open);
        CHECK(reopened.waitFor(kChunkX, 0));
        CHECK_EQ(reopened.streamer.worldTick()->blockAt(kX, kY, kZ), placed);
        CHECK_EQ(reopened.pigs(), 1);
    }
}

TEST(the_ground_round_a_guest_is_ticked_as_the_hosts_is)
{
    constexpr i32 kGuestX = 40;
    constexpr i32 kGuestZ = -40;

    TempDir temp;
    CHECK(temp.path[0] != '\0');
    CHECK(makeWorld(temp.path, kGuestX, kGuestZ, 2));
    Session s(temp.path, 2, false);
    CHECK(s.open);

    // Two guests side by side: their squares overlap, and share one tick.
    const WorldStreamer::ServedArea areas[2] = {{kGuestX, kGuestZ, 2}, {kGuestX, kGuestZ, 2}};
    s.streamer.setServedAreas(areas, 2);
    CHECK(s.runUntil([&] { return s.streamer.servedColumns() == 25; }));

    const i64 before = s.streamer.worldTick()->stats().chunksTicked;
    constexpr int kTicks = 200;
    s.streamer.stepTicks(s.renderer, kTicks);
    CHECK_EQ(s.streamer.worldTick()->stats().chunksTicked - before, i64(9 * kTicks));

    for (int d = -1; d <= 1; ++d) {
        CHECK(grownCacti(*s.streamer.servedColumn(kGuestX + d, kGuestZ - d)) > 0);
    }
    // The outermost ring is only there for the ticks inside it to read.
    CHECK_EQ(grownCacti(*s.streamer.servedColumn(kGuestX + 2, kGuestZ)), 0);

    // And nobody there, nothing ticked.
    s.streamer.setServedAreas(nullptr, 0);
    const i64 alone = s.streamer.worldTick()->stats().chunksTicked;
    s.streamer.stepTicks(s.renderer, 10);
    CHECK_EQ(s.streamer.worldTick()->stats().chunksTicked, alone);
}

TEST(a_dungeon_cage_in_ground_made_for_a_guest_is_in_the_running_world)
{
    // Where this seed puts a dungeon.
    constexpr i32 kCageX = 56;
    constexpr i32 kCageZ = 53;

    TempDir temp;
    CHECK(temp.path[0] != '\0');
    CHECK(makeWorld(temp.path, 0, 0, 0));
    Session s(temp.path, 2, true);
    CHECK(s.open);

    const WorldStreamer::ServedArea area{kCageX, kCageZ, 0};
    s.streamer.setServedAreas(&area, 1);
    CHECK(s.runUntil([&] { return s.streamer.servedColumn(kCageX, kCageZ) != nullptr; }));

    int cages = 0;
    for (const world::TileEntity& tile : s.streamer.servedColumn(kCageX, kCageZ)->tileEntities) {
        if (tile.kind != world::TileEntityKind::MobSpawner) continue;
        ++cages;
        CHECK(s.cages.find(tile.x, tile.y, tile.z) >= 0);
    }
    CHECK(cages > 0);
}

// The grid classifies three rings it never fills, and a guest's ground can be
// in them. Such a cell leaving the grid takes nothing of the guest's with it.
TEST(a_guests_cage_stays_when_the_camera_leaves_the_empty_cell_over_it)
{
    constexpr i32 kChunkX = -12;

    TempDir temp;
    CHECK(temp.path[0] != '\0');
    CHECK(makeWorld(temp.path, kChunkX, 0, 0));
    Session s(temp.path, 2, true);
    CHECK(s.open);
    CHECK(s.streamer.loadRadius() < 12);

    const WorldStreamer::ServedArea area{kChunkX, 0, 0};
    s.streamer.setServedAreas(&area, 1);
    const auto cage = [&] {
        return s.cages.find(kChunkX * 16 + kCageAt, kCageY, kCageAt) >= 0;
    };
    CHECK(s.runUntil([&] { return cage() && s.streamer.generationIdle(); }));

    s.cameraX = 4;
    int frames = 0;
    CHECK(s.runUntil([&] { return ++frames > 60; }));
    CHECK(s.streamer.servedColumn(kChunkX, 0) != nullptr);
    CHECK(cage());
}
