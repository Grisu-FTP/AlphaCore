// What the crosshair is on, against a real a1.1.2 World.
//
// The fixture built a floor with one of everything awkward standing on it and
// swept several thousand rays across it from six eye positions; this rebuilds
// the same world block for block and casts the same rays. Positions are
// compared as **raw bit patterns**, because a hit point half a millimetre out
// is a face reported wrong at a grazing angle.
//
// The comparison covers the three things the caller uses: which block, which
// face, and where. Getting the block right and the face wrong would place
// against the wrong side, which is the bug this is here to prevent.

#include "core/block/collision.hpp"
#include "core/block/registry.hpp"
#include "core/entity/ray_trace.hpp"
#include "framework.hpp"
#include "ray_trace_vectors.hpp"
#include "scene_world.hpp"

#include <cstdio>
#include <cstring>

using namespace mc;
using mc::block::BlockId;
using mc::entity::RayHit;
using mc::entity::rayTrace;
using mc::test::SceneWorld;

namespace {

double asDouble(u64 bits)
{
    double out = 0.0;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}

u64 bitsOf(double v)
{
    u64 out = 0;
    std::memcpy(&out, &v, sizeof out);
    return out;
}

void buildScene(SceneWorld& scene)
{
    for (int i = 0; i < test::kRayScenePlacementCount; ++i) {
        const test::RayScenePlacement& p = test::kRayScene[i];
        scene.place(test::kRayOriginX + p.dx, test::kRayOriginY + p.dy,
                    test::kRayOriginZ + p.dz, BlockId(p.id), p.metadata);
    }
}

}  // namespace

TEST(the_ray_trace_agrees_with_a_real_world_on_every_cast)
{
    SceneWorld scene(test::kRayOriginX >> 4, test::kRayOriginZ >> 4);
    buildScene(scene);

    for (int i = 0; i < test::kRayCaseCount; ++i) {
        const test::RayCase& c = test::kRayCases[i];
        const RayHit got = rayTrace(scene.w(), asDouble(c.eyeX), asDouble(c.eyeY),
                                    asDouble(c.eyeZ), asDouble(c.dirX), asDouble(c.dirY),
                                    asDouble(c.dirZ));

        char message[400];
        if (got.hit != c.hit) {
            std::snprintf(message, sizeof message,
                          "ray %d from (%.4f %.4f %.4f) dir (%.4f %.4f %.4f): %s, expected %s",
                          i, asDouble(c.eyeX), asDouble(c.eyeY), asDouble(c.eyeZ),
                          asDouble(c.dirX), asDouble(c.dirY), asDouble(c.dirZ),
                          got.hit ? "hit" : "missed", c.hit ? "a hit" : "a miss");
            test::reportFailure(__FILE__, __LINE__, message);
            return;
        }
        if (!c.hit) {
            continue;
        }
        if (got.x != c.blockX || got.y != c.blockY || got.z != c.blockZ) {
            std::snprintf(message, sizeof message,
                          "ray %d: hit block (%d %d %d), expected (%d %d %d)",
                          i, got.x, got.y, got.z, c.blockX, c.blockY, c.blockZ);
            test::reportFailure(__FILE__, __LINE__, message);
            return;
        }
        if (int(got.face) != c.side) {
            std::snprintf(message, sizeof message,
                          "ray %d: hit block (%d %d %d) on face %d, expected face %d",
                          i, got.x, got.y, got.z, int(got.face), c.side);
            test::reportFailure(__FILE__, __LINE__, message);
            return;
        }
        if (bitsOf(got.hitX) != c.hitX || bitsOf(got.hitY) != c.hitY
            || bitsOf(got.hitZ) != c.hitZ) {
            std::snprintf(message, sizeof message,
                          "ray %d: hit point (%.17g %.17g %.17g), expected (%.17g %.17g %.17g)",
                          i, got.hitX, got.hitY, got.hitZ, asDouble(c.hitX), asDouble(c.hitY),
                          asDouble(c.hitZ));
            test::reportFailure(__FILE__, __LINE__, message);
            return;
        }
    }
}

TEST(the_ray_fixture_hits_enough_different_things_to_mean_something)
{
    // A sweep that only ever hit the floor would agree with a ray trace that
    // could not see anything else. These counts are what stop that.
    CHECK(test::kRayHitCount > 200);
    CHECK(test::kRayCaseCount - test::kRayHitCount > 200);  // and misses too
    CHECK(test::kRayDistinctFaces >= 5);
    CHECK(test::kRayDistinctBlocks >= 8);
}

TEST(water_is_not_targetable_and_a_torch_is)
{
    // The two halves of why the selection table exists, stated directly rather
    // than left implicit in the sweep.
    CHECK(!block::isTargetable(BlockId(mcver::Block::Water)));
    CHECK(!block::isTargetable(BlockId(mcver::Block::Lava)));
    CHECK(block::isTargetable(BlockId(mcver::Block::Torch)));

    // And a torch has no collision box at all, so it is targetable *and*
    // walk-through-able, which no single table could express.
    AABB boxes[block::kMaxCollisionBoxes];
    CHECK_EQ(block::collisionBoxes(BlockId(mcver::Block::Torch), 5, boxes,
                                   block::kMaxCollisionBoxes),
             0);
}

TEST(the_face_a_ray_strikes_names_the_block_a_placement_goes_into)
{
    // placeX/Y/Z is the neighbour on the struck face, which is where a placed
    // block belongs. Aiming down at a floor must offer the block above it.
    SceneWorld scene(0, 0);
    for (i32 x = -3; x <= 3; ++x) {
        for (i32 z = -3; z <= 3; ++z) {
            scene.place(x, 64, z, BlockId(mcver::Block::Stone), 0);
        }
    }

    const RayHit down = rayTrace(scene.w(), 0.5, 67.0, 0.5, 0.0, -1.0, 0.0);
    CHECK(down.hit);
    CHECK_EQ(down.y, 64);
    CHECK_EQ(int(down.face), int(mesh::kFacePosY));
    CHECK_EQ(down.placeY(), 65);
    CHECK_EQ(down.placeX(), down.x);

    // And a ray that reaches nothing within its reach is a miss, not a hit at
    // the far end.
    const RayHit up = rayTrace(scene.w(), 0.5, 67.0, 0.5, 0.0, 1.0, 0.0);
    CHECK(!up.hit);
}

TEST(creative_reaches_two_blocks_further_than_survival)
{
    // A wall five blocks in front of the eye: past Survival's four, inside
    // Creative's six.
    SceneWorld scene(0, 0);
    for (int y = 60; y <= 70; ++y) {
        for (i32 x = -3; x <= 3; ++x) {
            scene.place(x, y, 5, BlockId(mcver::Block::Stone), 0);
        }
    }
    CHECK_EQ(entity::kCreativeBlockReach, entity::kBlockReach + 2.0);

    const RayHit survival = rayTrace(scene.w(), 0.5, 65.5, 0.5, 0.0, 0.0, 1.0);
    CHECK(!survival.hit);
    const RayHit creative =
        rayTrace(scene.w(), 0.5, 65.5, 0.5, 0.0, 0.0, 1.0, entity::kCreativeBlockReach);
    CHECK(creative.hit);
    CHECK_EQ(creative.z, 5);
    CHECK_EQ(int(creative.face), int(mesh::kFaceNegZ));
}

namespace {

// The player's box with its feet at (x, y, z): 0.6 across, 1.8 tall.
AABB bodyAt(double x, double y, double z)
{
    return AABB{x - 0.3, y, z - 0.3, x + 0.3, y + 1.8, z + 0.3};
}

// A hit on the top face of the block at (x, y, z).
RayHit topOf(i32 x, int y, i32 z)
{
    RayHit hit;
    hit.hit = true;
    hit.x = x;
    hit.y = y;
    hit.z = z;
    hit.face = mesh::kFacePosY;
    return hit;
}

}  // namespace

TEST(a_tower_placement_is_the_cell_below_a_body_that_has_risen_clear_of_it)
{
    // Standing on the block: the placement would go in the feet's own cell.
    CHECK(!entity::isTowerPlacement(topOf(0, 64, 0), bodyAt(0.5, 65.0, 0.5)));
    // Half-way up a flight: not clear yet.
    CHECK(!entity::isTowerPlacement(topOf(0, 64, 0), bodyAt(0.5, 65.6, 0.5)));
    // Exactly clear, and well clear: the cell below is free.
    CHECK(entity::isTowerPlacement(topOf(0, 64, 0), bodyAt(0.5, 66.0, 0.5)));
    CHECK(entity::isTowerPlacement(topOf(0, 64, 0), bodyAt(0.5, 67.8, 0.5)));
    // Straddling a corner still counts as the body's own column.
    CHECK(entity::isTowerPlacement(topOf(0, 64, 0), bodyAt(1.1, 66.0, -0.1)));
    // A neighbouring column does not.
    CHECK(!entity::isTowerPlacement(topOf(1, 64, 0), bodyAt(0.5, 66.0, 0.5)));
    // Only the top face: a side hit places beside the stack, not under it.
    RayHit side = topOf(0, 65, 1);
    side.face = mesh::kFaceNegZ;
    CHECK(!entity::isTowerPlacement(side, bodyAt(0.5, 66.0, 0.5)));
    // A miss never is.
    CHECK(!entity::isTowerPlacement(RayHit{}, bodyAt(0.5, 66.0, 0.5)));
}

TEST(a_tower_placement_works_across_the_negative_axis)
{
    CHECK(entity::isTowerPlacement(topOf(-640, 64, -1), bodyAt(-639.5, 66.0, -0.5)));
    CHECK(!entity::isTowerPlacement(topOf(-640, 64, -1), bodyAt(-638.5, 66.0, -0.5)));
}
