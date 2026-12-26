#pragma once

// **Falling snow, as `EntityRenderer.renderSnow` draws it** (a1.1.2_01: `iq.h(F)V`,
// called from `renderWorld` when `world.snowCovered` -- `cn.d` -- is set; the
// same flag the snow-and-ice tick reads). There is no rain in a1.1.2 and no
// weather clock: a world that rolled `SnowCovered` snows all the time.
//
// Around the camera -- 5 columns either way, **10 with fancy graphics, which is
// the default and the only mode this port has** -- every (x, z) cell gets two
// crossed unit quads standing from `max(eyeY - r, precipitationHeight)` to
// `max(eyeY + r, precipitationHeight)`, so snow falls from above the eye down to
// the first roof and stops there. Cells where that span is empty are skipped.
//
// Each column is textured from `snow.png` with a scroll the jar derives from
// two counters and a per-column `Random` seeded by the cell's coordinates:
//
//     u = corner * 2 + nextFloat() + ticks * 0.01 * nextGaussian()
//     v = y * 2 / 8 + (ticks & 511) / 512 * 2 + nextFloat... (see the .cpp)
//
// so neighbouring columns drift independently and the whole pattern slides
// down. The colour is the sky's brightness at the world's top (so it dims at
// night) with alpha `(1 - (distance / radius)^2) * 0.7`, fading to nothing at
// the edge. Fog is off, the alpha test is on, blending is the ordinary one.
//
// **Texture coordinates leave the 16-bit range** (v grows with y, u with the
// tick counter), so each column is shifted by whole texels of repetition -- the
// sheet repeats, so the picture is identical -- and `shaders/snow.vert` reads
// them as 1/4096 units. The alpha rides in the vertex's last byte.

#include "core/mesh/vertex.hpp"
#include "core/texture/snow_image.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/frustum.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::render {

inline constexpr int kSnowRadius = 10;                   // fancy graphics
inline constexpr int kSnowRadiusFast = 5;                // the original's other mode
inline constexpr int kSnowMaxColumns = (kSnowRadius * 2 + 1) * (kSnowRadius * 2 + 1);
inline constexpr int kSnowMaxVertices = kSnowMaxColumns * 8;
// How near a column has to be, in blocks from the eye to its middle, to be drawn
// flake by flake. Within three blocks a column is a third of all the snow's fill
// and shows few flakes, because so little of it is on the screen; at five there
// are four times as many flakes for half as much fill again.
inline constexpr float kSnowFlakeDistance = 3.0f;
// Room for them, past `kSnowMaxVertices`. A column that does not fit is drawn as
// its sheets.
inline constexpr int kSnowFlakeVertices = 6144 * 4;
inline constexpr float kSnowUvUnitsPerTexture = 4096.0f;

struct SnowView {
    // The camera entity's current position (`posX/Y/Z`): picks the columns and
    // the fade distance, which the jar does not interpolate.
    double posX = 0.0, posY = 0.0, posZ = 0.0;
    // Its interpolated position: where the quads are placed relative to.
    double camX = 0.0, camY = 0.0, camZ = 0.0;
    // What the vertices are relative to; the shader adds it back.
    double originX = 0.0, originY = 0.0, originZ = 0.0;
    int ticks = 0;       // `EntityRenderer.j`, one per game tick
    float partial = 0.0f;

    // `kSnowRadius` or `kSnowRadiusFast`; never more than the first, which the
    // vertex buffers are sized for.
    int radius = kSnowRadius;

    // **What cannot reach the screen, left out.** Neither changes a pixel.
    //
    // The renderer's alpha test reference, for a test that keeps what is
    // *greater*: the texture can only lower a column's alpha, so a column at or
    // under it is fragments that are all shaded and all thrown away. At 25 that
    // is every column past 0.93 of the radius, a fifth of all the snow's fill.
    // -1 keeps them all.
    int alphaRef = -1;
    // The frame's cull frustum, and the chunk its planes are measured from.
    const Frustum* frustum = nullptr;
    i32 frustumChunkX = 0;
    i32 frustumChunkZ = 0;

    // The sheet's flakes, to draw the near columns with; see kSnowFlakeDistance.
    // Null or empty draws every column as sheets. The buffer then has to hold
    // `kSnowMaxVertices + kSnowFlakeVertices`.
    const std::vector<texture::SnowFlake>* flakes = nullptr;
};

// Appends quads (four vertices each) to `out`; returns the vertex count. Writes
// nothing unless the world is snow covered.
int buildSnow(const tick::TickWorld& world, const SnowView& view, mesh::DetailVertex* out,
              int max);

}  // namespace mc::render
