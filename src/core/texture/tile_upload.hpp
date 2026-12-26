#pragma once

// Whole pictures into the PICA's order, for the uploads that happen when a world
// is opened.
//
// The same map as `tiledOffsetFlipped` and `mesh::cubeAtlasSource`, which stay the
// definition of it: `tests/tile_upload_test.cpp` holds these to them texel by
// texel. Those two work a texel out from nothing, and opening a world uploads
// close to a million of them, on the thread the player is waiting for. Here a row
// is looked up once and its texels follow in runs of eight.

#include "core/util/types.hpp"

namespace mc::texture {

// `rgba` is R,G,B,A in memory, top row first. `out` gets width * height words of
// GPU_RGBA8, flipped as `tiledOffsetFlipped` flips. Both edges are multiples of 8.
void tileSheetFlipped(const u8* rgba, u32 width, u32 height, u32* out);

// Image rows [top, top + rows) of the cube atlas, cut from the 256 x 256 `atlas`.
// They are one run of the texture's memory, and `out` is that run. `top` and
// `rows` are multiples of 8.
void tileCubeAtlasRows(const u8* atlas, u32 top, u32 rows, u32* out);

}  // namespace mc::texture
