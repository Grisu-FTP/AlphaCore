// Merged still water covers exactly the cells the unmerged tops do.

#include "framework.hpp"

#include "core/block/registry.hpp"
#include "core/mesh/mesher.hpp"

#include <map>
#include <tuple>

using namespace mc;

namespace {
using Cell = std::tuple<int, int, int, int, int>;  // x, z, height, light, shade

// Unit cells of the flat tops in quads [from, to), with how often each is drawn.
std::map<Cell, int> flatTops(const mesh::MeshBuilder& m)
{
    std::map<Cell, int> cells;
    for (usize q = 0; q < m.translucentQuadCount(); ++q) {
        const mesh::DetailVertex* v = m.translucentVertices() + q * 4;
        if (v->face != mesh::kFacePosY || v[0].y != v[1].y || v[0].y != v[2].y
            || v[0].y != v[3].y) {
            continue;
        }
        for (int x = v[0].x / 1024; x < v[2].x / 1024; ++x) {
            for (int z = v[0].z / 1024; z < v[2].z / 1024; ++z) {
                ++cells[Cell(x, z, v->y, v->light, v->r)];
            }
        }
    }
    return cells;
}
}  // namespace

TEST(merged_still_water_covers_the_same_cells)
{
    static world::ChunkColumn column;
    static mesh::MeshScratch scratch;
    column = world::ChunkColumn();
    const u16 water = u16(mcver::Block::Water);
    const u16 stone = u16(mcver::Block::Stone);
    // A lake with an island, a pool one step up, and a flowing cell.
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            column.setBlock(x, 4, z, stone);
            column.setBlock(x, 5, z, (x == 6 && z > 3 && z < 9) ? stone : water);
        }
    }
    column.setBlockData(12, 5, 12, 3);
    column.setBlock(2, 9, 2, water);
    scratch.fill(mesh::ColumnNeighbourhood::isolated(column), 0);

    mesh::MeshBuilder plain, merged;
    plain.setMergeStillWater(false);
    merged.setMergeStillWater(true);
    for (int pass = 0; pass < 2; ++pass) {  // twice: nothing may be left over
        plain.clear();
        merged.clear();
        mesh::meshSection(scratch, plain);
        mesh::meshSection(scratch, merged);
        CHECK(flatTops(plain) == flatTops(merged));
        CHECK(merged.stillWaterQuadCount() > 0);
        CHECK(merged.translucentQuadCount() < plain.translucentQuadCount());
        CHECK_EQ(merged.ranges().stillWaterBytes, merged.stillWaterQuadCount() * 64);
        CHECK_EQ(plain.ranges().stillWaterBytes, usize(0));
        // Every quad of the tail starts at the repeating texture's origin, and
        // a run's texture is as long as the run.
        const usize first = merged.translucentQuadCount() - merged.stillWaterQuadCount();
        for (usize q = first; q < merged.translucentQuadCount(); ++q) {
            const mesh::DetailVertex* v = merged.translucentVertices() + q * 4;
            CHECK_EQ(int(v[0].u), mesh::kStillWaterUvStart);
            CHECK_EQ(int(v[2].u) - int(v[0].u), (v[2].x - v[0].x) * 8);
            CHECK_EQ(int(v[2].v) - int(v[0].v), (v[2].z - v[0].z) * 8);
        }
    }
}
