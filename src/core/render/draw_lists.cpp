// See draw_lists.hpp.

#include "core/render/draw_lists.hpp"

namespace mc::render {

void resolveDrawLists(const std::vector<VisibleSection>& visible, const VboPool& pool,
                      i32 originChunkX, i32 originChunkZ, DrawLists* out)
{
    out->cube.clear();
    out->detail.clear();
    out->translucent.clear();
    out->sections = int(visible.size());
    out->stale = 0;

    for (usize i = 0; i < visible.size(); ++i) {
        const VisibleSection& section = visible[i];

        // **The list is a snapshot; the pool is not.** This frame's meshing ran
        // after buildVisibleSet, and an upload or an eviction can have handed
        // this slot to a different section since. Drawing it anyway renders
        // that section's vertices through this section's model matrix -- a
        // chunk of world standing somewhere it does not belong. The generation
        // was recorded when the list was built; a mismatch means the slot
        // changed hands and there is nothing here to draw.
        if (!pool.resident(section.slot)
            || pool.generation(section.slot) != section.slotGeneration) {
            ++out->stale;
            continue;
        }

        const mesh::MeshRanges& ranges = pool.ranges(section.slot);
        const u8* const base = static_cast<const u8*>(pool.data(section.slot));

        DrawItem item;
        item.chunkX = i16(section.chunkX - originChunkX);
        item.chunkZ = i16(section.chunkZ - originChunkZ);
        item.sectionY = section.sectionY;
        item.index = u16(i);
        item.staleBefore = u16(out->stale);

        if (ranges.cubeBytes != 0) {
            item.vertices = base;
            item.format = ranges.cubeFormat;
            item.quads = u32(ranges.cubeQuads());
            item.solidQuads =
                u32(ranges.solidCubeBytes() / mesh::cubeBytesPerQuad(ranges.cubeFormat));
            if (item.quads != 0) {
                out->cube.push_back(item);
            }
        }

        constexpr usize kDetailQuad = 4 * sizeof(mesh::DetailVertex);
        item.format = mesh::CubeFormat::Vertices;
        if (ranges.detailBytes >= kDetailQuad) {
            item.vertices = base + ranges.detailOffset();
            item.quads = item.solidQuads = u32(ranges.detailBytes / kDetailQuad);
            out->detail.push_back(item);
        }
        if (ranges.translucentBytes >= kDetailQuad) {
            item.vertices = base + ranges.translucentOffset();
            item.quads = u32(ranges.translucentBytes / kDetailQuad);
            // What follows the "solid" ones here is the merged still water.
            item.solidQuads = item.quads - u32(ranges.stillWaterBytes / kDetailQuad);
            out->translucent.push_back(item);
        }
    }
}

}  // namespace mc::render
