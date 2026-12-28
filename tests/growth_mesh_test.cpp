// **A field left to grow, and what the mesh makes of every step.** The real random ticks run
// over it for days of game time. A write the tick calls unseen must leave the mesh exactly as
// it was, every stage of the wheat and every turn between wet and
// dry must change it.

#include "framework.hpp"

#include "core/block/registry.hpp"
#include "core/mesh/mesher.hpp"
#include "core/tick/tick_world.hpp"

#include <cstdio>
#include <memory>
#include <vector>

using namespace mc;
using Block = mcver::Block;

namespace {

constexpr int kGround = 66;
constexpr int kFirstSection = 3, kSections = 3;

struct Field {
    world::ChunkColumn column{0, 0};
    std::unique_ptr<mesh::MeshScratch> scratch = std::make_unique<mesh::MeshScratch>();
    mesh::MeshBuilder builder;
    std::vector<u8> shown[kSections];  // what the renderer would hold
    u8 data[16][16][2] = {};           // of the ground and what stands on it, as shown

    int unseen = 0, unseenButDifferent = 0;
    int unseenOf[256] = {};
    int wheatStages[8] = {}, wheatLooksSame = 0;
    int wetted = 0, dried = 0, soilLooksSame = 0;

    // Whether any of the mesh is other than it was; `shown` is then the new one.
    bool remesh()
    {
        bool different = false;
        for (int i = 0; i < kSections; ++i) {
            scratch->fill(mesh::ColumnNeighbourhood::isolated(column), kFirstSection + i);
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

    static void changed(void* ctx, i32 x, int y, i32 z)
    {
        Field& f = *static_cast<Field*>(ctx);
        const bool different = f.remesh();
        if (y != kGround && y != kGround + 1) return;
        u8& was = f.data[z & 15][x & 15][y - kGround];
        const u8 is = f.column.blockData(int(x & 15), y, int(z & 15));
        const block::BlockId id = f.column.block(int(x & 15), y, int(z & 15));
        if (id == block::BlockId(Block::Wheat) && is != was) {
            ++f.wheatStages[is & 7];
            f.wheatLooksSame += different ? 0 : 1;
        }
        if (id == block::BlockId(Block::Farmland) && (is > 0) != (was > 0)) {
            ++(is > 0 ? f.wetted : f.dried);
            f.soilLooksSame += different ? 0 : 1;
        }
        was = is;
    }

    static void unseenChanged(void* ctx, i32 x, int y, i32 z)
    {
        Field& f = *static_cast<Field*>(ctx);
        ++f.unseen;
        ++f.unseenOf[f.column.block(int(x & 15), y, int(z & 15))];
        f.unseenButDifferent += f.remesh() ? 1 : 0;
        if (y == kGround || y == kGround + 1) {
            f.data[z & 15][x & 15][y - kGround] = f.column.blockData(int(x & 15), y, int(z & 15));
        }
    }
};

}  // namespace

TEST(a_growing_field_is_remeshed_for_every_step_that_shows_and_no_other)
{
    auto field = std::make_unique<Field>();
    Field& f = *field;
    const auto put = [&](int x, int y, int z, Block b) {
        f.column.setBlock(x, y, z, block::BlockId(b));
    };
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            for (int y = 0; y < world::ChunkColumn::kHeight; ++y) f.column.setSkyLight(x, y, z, 15);
            for (int y = 60; y < kGround; ++y) put(x, y, z, Block::Stone);
            put(x, kGround, z, Block::Dirt);
            f.column.heightMap[usize(z * 16 + x)] = u8(kGround + 1);
        }
    }
    // The water reaches the farmland from x = 3 on; the first two rows stay dry.
    for (int z = 1; z <= 6; ++z) {
        for (int x = 1; x <= 6; ++x) {
            put(x, kGround, z, Block::Farmland);
            put(x, kGround + 1, z, Block::Wheat);
        }
        put(7, kGround, z, Block::Water);
    }
    put(8, kGround + 1, 3, Block::SugarCane);
    put(12, kGround, 12, Block::Sand);
    put(12, kGround + 1, 12, Block::Cactus);
    put(12, kGround + 1, 4, Block::Sapling);
    f.remesh();

    tick::TickAccess access;
    access.ctx = &f;
    access.column = [](void* ctx, i32 cx, i32 cz) -> world::ChunkColumn* {
        return cx == 0 && cz == 0 ? &static_cast<Field*>(ctx)->column : nullptr;
    };
    access.changed = &Field::changed;
    access.unseenChanged = &Field::unseenChanged;
    tick::TickWorld world(access, 12345LL);
    const tick::TickWorld::Centre centre{0, 0, 0};

    const auto run = [&](int ticks) {
        for (int i = 0; i < ticks; ++i) {
            if (i % 4000 == 0) world.setBlockWithNotify(3, kGround + 1, 12, block::BlockId(Block::Fire));
            world.tick(&centre, 1, 0);
        }
    };
    run(150000);
    const int wettedFirst = f.wetted;
    for (int z = 1; z <= 6; ++z) world.setBlockWithNotify(7, kGround, z, block::BlockId(Block::Dirt));
    run(60000);

    std::printf("      unseen %d (farmland %d, sapling %d, cane %d, cactus %d, fire %d), different %d\n",
                f.unseen, f.unseenOf[int(Block::Farmland)], f.unseenOf[int(Block::Sapling)],
                f.unseenOf[int(Block::SugarCane)], f.unseenOf[int(Block::Cactus)],
                f.unseenOf[int(Block::Fire)], f.unseenButDifferent);
    std::printf("      wetted %d, dried %d, looking the same %d; wheat stages %d %d %d %d %d %d %d, same %d\n",
                f.wetted, f.dried, f.soilLooksSame, f.wheatStages[1], f.wheatStages[2],
                f.wheatStages[3], f.wheatStages[4], f.wheatStages[5], f.wheatStages[6],
                f.wheatStages[7], f.wheatLooksSame);

    CHECK_EQ(f.unseenButDifferent, 0);
    for (Block b : {Block::Farmland, Block::Sapling, Block::SugarCane, Block::Cactus, Block::Fire}) {
        CHECK(f.unseenOf[int(b)] > 0);
    }
    CHECK_EQ(wettedFirst, 4 * 6);  // the four rows in reach, once each
    CHECK_EQ(f.dried, 4 * 6);
    CHECK_EQ(f.soilLooksSame, 0);
    for (int stage = 1; stage < 8; ++stage) CHECK(f.wheatStages[stage] > 0);
    CHECK_EQ(f.wheatLooksSame, 0);
    // What is on the screen at the end is what is there.
    CHECK(!f.remesh());
}
