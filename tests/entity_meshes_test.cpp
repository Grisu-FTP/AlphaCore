// Everything alive as geometry (core/play/entity_meshes): what is built, what is not, and
// that nothing writes past a buffer.

#include "framework.hpp"
#include "scene_world.hpp"

#include "core/entity/primed_tnt.hpp"
#include "core/mesh/vertex.hpp"
#include "core/play/entity_meshes.hpp"

#include <vector>

using namespace mc;
using play::EntityMeshes;

namespace {

struct Buffers {
    EntityMeshes meshes;
    std::vector<std::vector<u8>> store{usize(EntityMeshes::Count)};

    explicit Buffers(int max)
    {
        for (int i = 0; i < EntityMeshes::Count; ++i) {
            store[usize(i)].assign(usize(max) * 64 + 64, 0xA5);
            meshes.target[i].verts = store[usize(i)].data();
            meshes.target[i].max = max;
        }
    }
};

play::EntityMeshView viewOf()
{
    play::EntityMeshView v;
    v.eyeY = 70.0;
    v.eyeX = v.eyeZ = 8.5;
    v.frustum.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
    v.itemSheet = v.particleSheet = v.paintingSheet = v.entitySheet = v.armourSheet = true;
    v.mobVertices = 4096;
    return v;
}

}  // namespace

TEST(entity_meshes_build_nothing_without_a_world)
{
    Buffers b(4096);
    b.meshes.target[EntityMeshes::Items].count = 7;
    b.meshes.itemTerrain = 7;
    texture::FontImage font;
    play::buildEntityMeshes(play::EntityScene{}, viewOf(), font, &b.meshes);
    CHECK_EQ(b.meshes.vertices(), 0);
    CHECK_EQ(b.meshes.itemTerrain, 0);
}

TEST(entity_meshes_are_empty_in_an_empty_world)
{
    Buffers b(4096);
    test::SceneWorld world(0, 0);
    play::EntityScene scene;
    scene.world = &world.w();
    texture::FontImage font;
    play::buildEntityMeshes(scene, viewOf(), font, &b.meshes);
    for (int i = 0; i < EntityMeshes::Count; ++i) {
        CHECK_EQ(b.meshes.target[i].count, 0);
    }
}

TEST(entity_meshes_count_leaves_out_what_is_no_entity)
{
    EntityMeshes m;
    m.target[EntityMeshes::Mobs].wrote(24);
    m.target[EntityMeshes::Shadows].wrote(4);
    m.target[EntityMeshes::Snow].wrote(8);
    m.target[EntityMeshes::TntFlash].wrote(36);
    m.target[EntityMeshes::Boats].wrote(-1);
    CHECK_EQ(m.vertices(), 24);
    CHECK(!m.target[EntityMeshes::Mobs].valid());
    m.clear();
    CHECK_EQ(m.vertices(), 0);
}

TEST(entity_meshes_stop_at_the_end_of_a_buffer)
{
    test::SceneWorld world(0, 0);
    entity::PrimedTntSystem tnt(1);
    tick::TickWorld ticks(world.w());
    for (int i = 0; i < 6; ++i) {
        CHECK(tnt.spawn(ticks, 6 + i, 70, 8));
    }
    play::EntityScene scene;
    scene.world = &world.w();
    scene.primedTnt = &tnt;
    texture::FontImage font;

    Buffers roomy(4096);
    play::buildEntityMeshes(scene, viewOf(), font, &roomy.meshes);
    const int whole = roomy.meshes.target[EntityMeshes::Tnt].count;
    CHECK(whole > 0);
    CHECK_EQ(whole % 6, 0);
    CHECK_EQ(roomy.meshes.vertices(), whole);  // the flashes are no more entities

    // Room for two and a half.
    const int max = whole / 6 * 5 / 2;
    Buffers tight(max);
    play::buildEntityMeshes(scene, viewOf(), font, &tight.meshes);
    const EntityMeshes::Target& cut = tight.meshes.target[EntityMeshes::Tnt];
    CHECK(cut.count > 0);
    CHECK(cut.count <= max);
    const std::vector<u8>& bytes = tight.store[usize(EntityMeshes::Tnt)];
    for (usize i = usize(max) * sizeof(mesh::DetailVertex); i < bytes.size(); ++i) {
        CHECK_EQ(int(bytes[i]), 0xA5);
    }
}
