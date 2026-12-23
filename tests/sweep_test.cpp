// The gathered collision list against a walk of the blocks, and the block read
// that fills it.
//
// `core/entity/sweep` gathers the boxes a move could touch once and folds over
// them three times. What can go wrong is quiet: a box dropped that should have
// stopped somebody, or a volume with more boxes than the list holds. So every
// clip here is compared with the same fold over every block in the range.

#include "framework.hpp"
#include "scene_world.hpp"

#include "core/block/collision.hpp"
#include "core/block/registry.hpp"
#include "core/entity/sweep.hpp"

#include <memory>

using namespace mc;
using entity::SolidBlocks;
using test::SceneWorld;

namespace {

struct Lcg {
    u32 state;
    u32 next()
    {
        state = state * 1103515245u + 12345u;
        return state >> 8;
    }
    double unit() { return double(next() & 0xFFFF) / 65536.0; }
};

double clipByWalking(const tick::TickWorld& world, const AABB& swept, const AABB& mover, int axis,
                     double delta)
{
    const entity::BlockRange range = entity::sweepRange(swept);
    AABB boxes[block::kMaxCollisionBoxes];
    for (i32 x = range.x0; x < range.x1; ++x) {
        for (i32 z = range.z0; z < range.z1; ++z) {
            if (!world.chunkResident(x >> 4, z >> 4)) continue;
            for (int y = range.y0; y < range.y1; ++y) {
                const int count = block::collisionBoxes(world.blockAt(x, y, z),
                                                        world.dataAt(x, y, z), boxes,
                                                        block::kMaxCollisionBoxes);
                for (int i = 0; i < count; ++i) {
                    delta = entity::calculateOffset(
                        boxes[i].offset(double(x), double(y), double(z)), mover, axis, delta);
                }
            }
        }
    }
    return delta;
}

}  // namespace

TEST(a_gathered_move_is_clipped_as_one_that_walks_the_blocks)
{
    // Centred on a negative chunk, and moving bodies stray past the loaded edge.
    SceneWorld scene(-40, -3);
    Lcg random{11};
    const block::BlockId blocks[] = {
        block::BlockId(mcver::Block::Stone), block::BlockId(mcver::Block::Slab),
        block::BlockId(mcver::Block::Fence), block::BlockId(mcver::Block::Cactus),
        block::BlockId(mcver::Block::WoodenStairs)};
    const i32 baseX = -40 * 16 - 48;
    const i32 baseZ = -3 * 16 - 48;
    for (int i = 0; i < 50000; ++i) {
        scene.place(baseX + i32(random.next() % 112), 60 + int(random.next() % 8),
                    baseZ + i32(random.next() % 112), blocks[random.next() % 5],
                    u8(random.next() % 4));
    }

    int clipped = 0;
    int overflowed = 0;
    for (int trial = 0; trial < 20000; ++trial) {
        const double half = 0.1 + random.unit() * 0.5;
        const double height = 0.2 + random.unit() * 1.8;
        double x = baseX - 4.0 + random.unit() * 120.0;
        double y = 59.0 + random.unit() * 10.0;
        const double z = baseZ - 4.0 + random.unit() * 120.0;
        if (trial % 3 == 0) {
            // Resting exactly on a block and against one, where a strict compare
            // and a loose one differ.
            x = double(i32(x)) + half;
            y = double(int(y));
        }
        const double reach = trial % 10 == 0 ? 8.0 : 0.8;
        double move[3] = {(random.unit() - 0.5) * reach, (random.unit() - 0.5) * reach,
                          (random.unit() - 0.5) * reach};
        if (trial % 4 == 0) move[0] = move[2] = 0.0;

        AABB box{x - half, y, z - half, x + half, y + height, z + half};
        const AABB swept = box.extend(move[0], move[1], move[2]);
        const SolidBlocks solid = entity::gatherSolidBlocks(scene.w(), swept);
        if (solid.count == SolidBlocks::kTooMany) ++overflowed;

        for (const int axis : {entity::kAxisY, entity::kAxisX, entity::kAxisZ}) {
            const double got = entity::clipAxis(scene.w(), solid, box, axis, move[axis]);
            CHECK_EQ(got, clipByWalking(scene.w(), swept, box, axis, move[axis]));
            if (got != move[axis]) ++clipped;
            box = box.offset(axis == entity::kAxisX ? got : 0.0, axis == entity::kAxisY ? got : 0.0,
                             axis == entity::kAxisZ ? got : 0.0);
        }
    }
    // Both ways through `clipAxis` were taken, and something was in the way.
    CHECK(clipped > 1000);
    CHECK(overflowed > 50);
}

// **A cached column skips the test against the world's edge**, so the edge has
// to hold with the cache warm. x stops a block short of z: that is the
// original's, see `inWorld`.
TEST(a_block_past_the_edge_of_the_world_is_air_with_its_column_cached)
{
    struct Everywhere {
        world::ChunkColumn column;
        static world::ChunkColumn* at(void* ctx, i32, i32)
        {
            return &static_cast<Everywhere*>(ctx)->column;
        }
    };
    const auto ground = std::make_unique<Everywhere>();
    const block::BlockId stone = block::BlockId(mcver::Block::Stone);
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) ground->column.setBlock(x, 5, z, stone);
    }
    tick::TickAccess access;
    access.ctx = ground.get();
    access.column = &Everywhere::at;
    const auto world = std::make_unique<tick::TickWorld>(access, 1LL);

    for (int pass = 0; pass < 2; ++pass) {
        CHECK(world->chunkResident(2000000, 0));
        CHECK_EQ(world->blockAt(32000000, 5, 0), block::kAir);
        CHECK_EQ(world->blockAt(31999999, 5, 0), stone);
        CHECK(world->chunkResident(0, 2000000));
        CHECK_EQ(world->blockAt(0, 5, 32000000), stone);
        CHECK_EQ(world->blockAt(0, 5, 32000001), block::kAir);
        CHECK_EQ(world->blockAt(-32000000, 5, -32000000), stone);
        CHECK_EQ(world->blockAt(-32000001, 5, 0), block::kAir);
        // And above and below, in a column that is cached.
        CHECK_EQ(world->blockAt(3, 5, 3), stone);
        CHECK_EQ(world->blockAt(3, -1, 3), block::kAir);
        CHECK_EQ(world->blockAt(3, 128, 3), block::kAir);
        world->invalidateColumnCache();
        CHECK_EQ(world->blockAt(3, 5, 3), stone);
    }
}

namespace {

// The clip as it was: both boxes copied into arrays and indexed by axis.
double offsetByArrays(const AABB& blockBox, const AABB& mover, int axis, double delta)
{
    const double moverMin[3] = {mover.minX, mover.minY, mover.minZ};
    const double moverMax[3] = {mover.maxX, mover.maxY, mover.maxZ};
    const double blockMin[3] = {blockBox.minX, blockBox.minY, blockBox.minZ};
    const double blockMax[3] = {blockBox.maxX, blockBox.maxY, blockBox.maxZ};
    for (const int other : {(axis + 1) % 3, (axis + 2) % 3}) {
        if (moverMax[other] <= blockMin[other] || moverMin[other] >= blockMax[other]) {
            return delta;
        }
    }
    if (delta > 0.0 && moverMax[axis] <= blockMin[axis]) {
        const double gap = blockMin[axis] - moverMax[axis];
        if (gap < delta) delta = gap;
    }
    if (delta < 0.0 && moverMin[axis] >= blockMax[axis]) {
        const double gap = blockMax[axis] - moverMin[axis];
        if (gap > delta) delta = gap;
    }
    return delta;
}

}  // namespace

TEST(one_axis_of_a_clip_is_what_the_arrays_said)
{
    Lcg rng{23};
    // Quarters often enough that faces touch exactly, which is the case the
    // comparisons are about.
    const auto coordinate = [&rng] {
        return rng.next() % 3 != 0 ? double(rng.next() % 9) * 0.25 : rng.unit() * 2.0;
    };
    const auto box = [&] {
        AABB b;
        b.minX = coordinate();
        b.minY = coordinate();
        b.minZ = coordinate();
        b.maxX = b.minX + coordinate() * 0.5;
        b.maxY = b.minY + coordinate() * 0.5;
        b.maxZ = b.minZ + coordinate() * 0.5;
        return b;
    };
    int clipped[3] = {};
    int wrong = 0;
    for (int i = 0; i < 200000; ++i) {
        const AABB solid = box();
        const AABB mover = box();
        const int axis = i % 3;
        const double delta = i % 50 == 0 ? 0.0 : (rng.unit() - 0.5) * 3.0;
        const double got = entity::calculateOffset(solid, mover, axis, delta);
        wrong += got != offsetByArrays(solid, mover, axis, delta) ? 1 : 0;
        clipped[axis] += got != delta ? 1 : 0;
    }
    CHECK_EQ(wrong, 0);
    CHECK(clipped[0] > 100 && clipped[1] > 100 && clipped[2] > 100);
}
