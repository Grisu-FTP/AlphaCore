// **A fluid that settles or wakes is not drawn again.** Pools of water and lava run, meet
// and dry up under the real scheduled ticks. A write the tick calls unseen must leave the
// mesh and the light exactly as they were, and the writes themselves stay the original's two.

#include "framework.hpp"

#include "core/block/registry.hpp"
#include "core/mesh/mesher.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/java_random.hpp"
#include "core/world/lighting.hpp"

#include <cstdio>
#include <memory>
#include <vector>

using namespace mc;
using Block = mcver::Block;

namespace {

constexpr int kFloor = 66;
constexpr int kFirstSection = 3, kSections = 2;

block::BlockId bid(Block b) { return block::BlockId(b); }

struct Pool {
    std::vector<std::unique_ptr<world::ChunkColumn>> columns;  // 3 x 3 round (0, 0)
    std::unique_ptr<mesh::MeshScratch> scratch = std::make_unique<mesh::MeshScratch>();
    mesh::MeshBuilder builder;
    std::vector<u8> shown[kSections];
    std::unique_ptr<tick::TickWorld> world;
    int changed = 0, unseen = 0, unseenButDifferent = 0;
    bool compare = true;

    Pool()
    {
        for (i32 z = -1; z <= 1; ++z) {
            for (i32 x = -1; x <= 1; ++x) {
                columns.push_back(std::make_unique<world::ChunkColumn>(x, z));
                for (int c = 0; c < 256; ++c) {
                    for (int y = 60; y <= kFloor; ++y) {
                        columns.back()->setBlock(c & 15, y, c >> 4, bid(Block::Stone));
                    }
                    for (int y = 0; y < world::ChunkColumn::kHeight; ++y) {
                        columns.back()->setSkyLight(c & 15, y, c >> 4, 15);
                    }
                }
            }
        }
        builder.setMergeStillWater(true);
        tick::TickAccess access;
        access.ctx = this;
        access.column = &Pool::columnAt;
        access.changed = [](void* ctx, i32, int, i32) {
            Pool& p = *static_cast<Pool*>(ctx);
            ++p.changed;
            if (p.compare) p.remesh();
        };
        access.unseenChanged = [](void* ctx, i32, int, i32) {
            Pool& p = *static_cast<Pool*>(ctx);
            ++p.unseen;
        };
        world = std::make_unique<tick::TickWorld>(access, 99LL);
        remesh();
    }

    static world::ChunkColumn* columnAt(void* ctx, i32 cx, i32 cz)
    {
        if (cx < -1 || cx > 1 || cz < -1 || cz > 1) return nullptr;
        return static_cast<Pool*>(ctx)->columns[usize((cz + 1) * 3 + cx + 1)].get();
    }

    bool remesh()
    {
        bool different = false;
        for (int i = 0; i < kSections; ++i) {
            scratch->fill(mesh::ColumnNeighbourhood::isolated(*columns[4]), kFirstSection + i);
            builder.clear();
            mesh::meshSection(*scratch, builder);
            std::vector<u8> now(builder.byteSize());
            if (!now.empty()) builder.copyTo(now.data());
            if (now != shown[i]) {
                different = true;
                shown[i].swap(now);
            }
        }
        return different;
    }
};

}  // namespace

TEST(a_fluid_that_only_changes_its_form_looks_and_lights_as_it_did)
{
    const Block forms[2][2] = {{Block::FlowingWater, Block::Water}, {Block::FlowingLava, Block::Lava}};
    for (const auto& form : forms) {
        CHECK_EQ(int(world::emittedLight(u8(form[0]))), int(world::emittedLight(u8(form[1]))));
        CHECK_EQ(int(world::clampedOpacity(u8(form[0]))), int(world::clampedOpacity(u8(form[1]))));
        for (int level = 0; level < 16; ++level) {
            Pool pool;
            pool.compare = false;
            world::ChunkColumn& column = *pool.columns[4];
            const auto put = [&](int x, int z, Block b, int data) {
                column.setBlock(x, kFloor + 1, z, bid(b));
                column.setBlockData(x, kFloor + 1, z, u8(data));
            };
            for (int z = 4; z < 9; ++z) {
                for (int x = 4; x < 9; ++x) put(x, z, form[1], (x + z) & 7);
            }
            put(6, 6, form[1], level);
            pool.remesh();
            for (Block other : {form[0], form[1]}) {
                const int changed = pool.changed, unseen = pool.unseen;
                pool.world->setFluidForm(6, kFloor + 1, 6, bid(other));
                CHECK_EQ(pool.changed, changed);
                // Unless it was that form already, one write or, with a level, two.
                if (other == form[0]) CHECK_EQ(pool.unseen, unseen + (level > 0 ? 2 : 1));
                CHECK_EQ(int(column.blockData(6, kFloor + 1, 6)), level);
                CHECK_EQ(int(column.block(6, kFloor + 1, 6)), int(bid(other)));
                CHECK(!pool.remesh());
            }
        }
    }
}

TEST(running_fluids_are_drawn_again_for_every_step_that_shows)
{
    int unseen = 0;
    int stones = 0;
    for (int seed = 0; seed < 6; ++seed) {
        Pool pool;
        JavaRandom rand(seed);
        tick::TickWorld& world = *pool.world;
        for (int i = 0; i < 30; ++i) {
            world.setBlockWithNotify(rand.nextInt(16), kFloor + 1, rand.nextInt(16), bid(Block::Stone));
        }
        for (int round = 0; round < 8; ++round) {
            const Block fluid = rand.nextInt(3) == 0 ? Block::FlowingLava : Block::FlowingWater;
            const i32 x = 2 + rand.nextInt(12), z = 2 + rand.nextInt(12);
            world.setBlockWithNotify(x, kFloor + 1 + rand.nextInt(3), z, bid(fluid));
            for (int t = 0; t < 120; ++t) {
                // No centre: the scheduled ticks and nothing at random.
                world.tick(nullptr, 0, 0);
                // What the renderer holds is what a mesh made now would be: no write
                // that shows was called unseen.
                if (pool.remesh()) ++pool.unseenButDifferent;
            }
            if (round % 3 == 2) world.setBlockWithNotify(x, kFloor + 1, z, block::kAir);
        }
        CHECK_EQ(pool.unseenButDifferent, 0);
        unseen += pool.unseen;
        for (int c = 0; c < 256; ++c) {
            for (int y = kFloor + 1; y < kFloor + 5; ++y) {
                const block::BlockId id = pool.columns[4]->block(c & 15, y, c >> 4);
                stones += id == bid(Block::Obsidian) || id == bid(Block::Cobblestone) ? 1 : 0;
            }
        }
    }
    std::printf("      %d unseen writes, %d cells hardened\n", unseen, stones);
    CHECK(unseen > 100);
    CHECK(stones > 0);
}
