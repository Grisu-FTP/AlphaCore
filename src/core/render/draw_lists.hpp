#pragma once

// The frame's visible sections, looked up in the vertex pool once.
//
// Three terrain passes and two eyes used to walk the whole draw list each, and
// ask the pool about every section six times over to learn, mostly, that a pass
// has nothing in it. Here each pass gets a list of the sections it draws, with
// what it needs to draw them.
//
// **Good for one frame.** The addresses are the pool's, so the lists are built
// after the frame's last upload and thrown away before the next one.

#include "core/mesh/vertex.hpp"
#include "core/render/vbo_pool.hpp"
#include "core/render/visible_set.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::render {

struct DrawItem {
    const u8* vertices = nullptr;  // where this pass's range starts
    u32 quads = 0;                 // never 0
    u32 solidQuads = 0;            // of those, how many come before the cutout ones
    i16 chunkX = 0;                // from the origin chunk, not the world's
    i16 chunkZ = 0;
    i16 sectionY = 0;
    // Where in the draw list this section was, and how many before it were
    // stale: what a pass that stops half way needs for its counters.
    u16 index = 0;
    u16 staleBefore = 0;
    mesh::CubeFormat format = mesh::CubeFormat::Vertices;  // of a cube range only
};

struct DrawLists {
    // In draw-list order, which is near to far.
    std::vector<DrawItem> cube;
    std::vector<DrawItem> detail;
    std::vector<DrawItem> translucent;

    int sections = 0;  // in the draw list
    int stale = 0;     // of those, how many no longer own their slot
};

// Keeps the lists' capacity, so a settled view allocates nothing.
void resolveDrawLists(const std::vector<VisibleSection>& visible, const VboPool& pool,
                      i32 originChunkX, i32 originChunkZ, DrawLists* out);

}  // namespace mc::render
