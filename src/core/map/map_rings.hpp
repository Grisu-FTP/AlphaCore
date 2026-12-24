#pragma once

// **Every chunk of a window, nearest its middle first, in square rings.** The order is
// the difference between a map that fills in and one that looks broken: a walk by rows,
// with a budget smaller than the window, reaches the ground under the player about
// halfway through, and all before that is picture arriving in a corner.

#include "core/map/map_render.hpp"
#include "core/util/math.hpp"
#include "core/util/types.hpp"

#include <algorithm>

namespace mc::map {

struct MapChunkRange {
    i32 minX = 0, minZ = 0, maxX = 0, maxZ = 0;
    i32 centreX = 0, centreZ = 0;

    bool contains(i32 x, i32 z) const
    {
        return x >= minX && x <= maxX && z >= minZ && z <= maxZ;
    }
    bool operator==(const MapChunkRange& o) const
    {
        return minX == o.minX && minZ == o.minZ && maxX == o.maxX && maxZ == o.maxZ
               && centreX == o.centreX && centreZ == o.centreZ;
    }
    bool operator!=(const MapChunkRange& o) const { return !(*this == o); }
};

inline MapChunkRange mapChunkRange(const MapWindow& window)
{
    MapChunkRange range;
    windowChunkRange(window, &range.minX, &range.minZ, &range.maxX, &range.maxZ);
    range.centreX = floorDiv(
        window.originBlockX + mapWindowBlocks(window.width, window.zoom) / 2, kChunkPixels);
    range.centreZ = floorDiv(
        window.originBlockZ + mapWindowBlocks(window.height, window.zoom) / 2, kChunkPixels);
    return range;
}

// `visit(chunkX, chunkZ)`, once each.
template <class Visit>
void forEachMapChunk(const MapChunkRange& r, Visit&& visit)
{
    const i32 reach = std::max(std::max(r.centreX - r.minX, r.maxX - r.centreX),
                               std::max(r.centreZ - r.minZ, r.maxZ - r.centreZ));
    for (i32 ring = 0; ring <= reach; ++ring) {
        for (i32 z = r.centreZ - ring; z <= r.centreZ + ring; ++z) {
            if (z < r.minZ || z > r.maxZ) {
                continue;
            }
            // Only the ring itself: what is inside it was a smaller ring's.
            const bool edgeRow = z == r.centreZ - ring || z == r.centreZ + ring;
            const i32 step = edgeRow || ring == 0 ? 1 : 2 * ring;
            for (i32 x = r.centreX - ring; x <= r.centreX + ring; x += step) {
                if (x >= r.minX && x <= r.maxX) {
                    visit(x, z);
                }
            }
        }
    }
}

}  // namespace mc::map
