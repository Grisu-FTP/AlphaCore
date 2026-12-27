#pragma once

// **Everything alive in the world, as geometry**: one builder call per pool, in the order
// and with the budgets that let several sheets share a buffer. The renderer hands over
// where each mesh goes and draws what came out; a console that draws twice (a television
// and a gamepad) builds once.
//
// **Every span of every buffer is built before any of them is drawn.** A draw is a
// recorded command against an address the GPU reads when the frame is submitted, so
// building over a span that was already drawn shows the new geometry with the old
// texture. That is why the two- and three-sheet meshes fill disjoint parts of one buffer.
//
// The origin of all of it is the block the eye is in.

#include "core/play/entities.hpp"
#include "core/render/primed_tnt_mesh.hpp"
#include "core/render/snow_mesh.hpp"
#include "core/texture/font.hpp"
#include "core/util/frustum.hpp"
#include "core/util/math.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::play {

struct EntityMeshView {
    double eyeX = 0.0, eyeY = 0.0, eyeZ = 0.0;
    float yaw = 0.0f, pitch = 0.0f;  // degrees
    float partial = 0.0f;
    Frustum frustum;  // about `originChunkX`/`Z`
    i32 originChunkX = 0, originChunkZ = 0;
    Mat4 viewProjection;  // its second row is the camera's up
    int ticks = 0;        // the clock the falling snow runs on
    // Which sheets there are to sample. What needs a missing one is not built.
    bool itemSheet = false, particleSheet = false, paintingSheet = false, entitySheet = false,
         armourSheet = false, snowSheet = false;
    bool shadows = false;
    // What spares falling snow its fill, as `render::SnowView` has it; the defaults draw
    // every column as sheets. With flakes the snow's buffer has to hold
    // `render::kSnowMaxVertices + render::kSnowFlakeVertices`.
    const std::vector<texture::SnowFlake>* snowFlakes = nullptr;
    int snowAlphaRef = -1;
    int snowRadius = render::kSnowRadius;
    bool snowInView = false;  // only the columns in `frustum`
    // How much of the mob buffer the animals may have. The rest is for the cages'
    // miniatures and the other people, whom a field of sheep must not hide.
    int mobVertices = 0;
};

struct EntityMeshes {
    enum Mesh {
        Items,          // terrain's span, then the item sheet's
        Particles,      // particles.png, terrain, items: `particleSpan`
        FallingBlocks,
        Tnt,
        TntFlash,       // `render::OutlineVertex`, one draw each: `flashes`
        Paintings,
        Arrows,
        Boats,
        Carts,
        CartBlocks,
        Mobs,           // and the cages' miniatures and the other people
        MobShells,
        MobEyes,
        Fire,
        Signs,          // `signBoards`, then `signText` off the font
        BodyArmour,
        BodyHeld,       // off the terrain sheet...
        BodyHeldItems,  // ...and off the item sheet
        Shadows,
        Snow,
        Count,
    };
    struct Target {
        void* verts = nullptr;  // null: there is no buffer, and nothing is built
        int max = 0;            // vertices
        int count = 0;          // ...of which these were built
        bool valid() const { return verts != nullptr; }
        void wrote(int vertices) { count = vertices > 0 ? vertices : 0; }
    };
    Target target[Count];

    int itemTerrain = 0, itemSheet = 0;
    int particleSpan[3] = {0, 0, 0};
    int signBoards = 0, signText = 0;
    int flashes = 0;
    float flashAlpha[render::kPrimedTntFlashBudget] = {};
    int flashFirst[render::kPrimedTntFlashBudget] = {};
    int flashCount[render::kPrimedTntFlashBudget] = {};

    // Nothing built; the targets stay.
    void clear()
    {
        for (Target& t : target) {
            t.count = 0;
        }
        itemTerrain = itemSheet = signBoards = signText = flashes = 0;
        particleSpan[0] = particleSpan[1] = particleSpan[2] = 0;
    }
    // For a counter on a debug page.
    int vertices() const;
};

// `out->target` is the caller's to fill in first. Once a frame.
void buildEntityMeshes(const EntityScene& scene, const EntityMeshView& view,
                       const texture::FontImage& font, EntityMeshes* out);

}  // namespace mc::play
