#include "core/mesh/visibility.hpp"

#include "core/block/registry.hpp"

namespace mc::mesh {

using world::Section;

namespace {

// The three coordinates of a flat index, left where they are in it: y is the
// lowest digit, then z, then x -- see Section::index. Masking one out says
// whether a cell is against a face, and a step along an axis is the axis's own
// stride, so nothing is divided and nothing is put back together.
constexpr u32 kStrideY = Section::index(0, 1, 0);
constexpr u32 kStrideZ = Section::index(0, 0, 1);
constexpr u32 kStrideX = Section::index(1, 0, 0);
constexpr u32 kLast = Section::kSize - 1;

static_assert((Section::kSize & (Section::kSize - 1)) == 0 && kStrideY == 1
                  && kStrideZ == u32(Section::kSize) && kStrideX == kStrideZ * kStrideZ,
              "the masks below read a coordinate straight out of a flat index");

}  // namespace

SectionVisibility computeVisibility(const Section& section, VisibilityScratch& scratch)
{
    // A uniform section answers without touching the scratch at all, and that
    // is the overwhelmingly common case: most of a loaded world is uniform air
    // above the terrain and uniform stone below it.
    if (section.isUniform()) {
        return SectionVisibility(block::isOpaque(section.uniformBlock()) ? 0 : kVisibilityAll);
    }

    // **An opaque cell starts out visited.** The flood then has one question per
    // neighbour and not two, and no block is looked up once it has begun.
    section.readOpaque(scratch.visited);

    u8* const visited = scratch.visited;
    u16* const stack = scratch.stack;
    u16 mask = 0;

    for (u32 start = 0; start < u32(Section::kVolume); ++start) {
        if (visited[start] != 0) {
            continue;
        }

        // Flood this connected volume, accumulating which faces it reaches.
        // Depth-first with an explicit stack: the recursion depth here can be
        // 4096 and these threads have small stacks. A cell is marked when it is
        // pushed, so it is pushed once and the stack cannot overflow.
        u32 reached = 0;
        u32 top = 0;
        const auto push = [&](u32 cell) {
            if (visited[cell] == 0) {
                visited[cell] = 1;
                stack[top++] = static_cast<u16>(cell);
            }
        };
        push(start);

        while (top > 0) {
            const u32 cell = stack[--top];
            const u32 y = cell & (kLast * kStrideY);
            const u32 z = cell & (kLast * kStrideZ);
            const u32 x = cell & (kLast * kStrideX);

            // On each axis a cell either touches the face or has a neighbour
            // that way, never both.
            if (y == 0) reached |= 1u << kFaceNegY; else push(cell - kStrideY);
            if (y == kLast * kStrideY) reached |= 1u << kFacePosY; else push(cell + kStrideY);
            if (z == 0) reached |= 1u << kFaceNegZ; else push(cell - kStrideZ);
            if (z == kLast * kStrideZ) reached |= 1u << kFacePosZ; else push(cell + kStrideZ);
            if (x == 0) reached |= 1u << kFaceNegX; else push(cell - kStrideX);
            if (x == kLast * kStrideX) reached |= 1u << kFacePosX; else push(cell + kStrideX);
        }

        // Every pair of faces this one volume reaches is now connected.
        for (int a = 0; a < kFaceCount; ++a) {
            if ((reached & (1u << a)) == 0) {
                continue;
            }
            for (int b = a + 1; b < kFaceCount; ++b) {
                if ((reached & (1u << b)) != 0) {
                    mask |= static_cast<u16>(1u << visibilityBit(a, b));
                }
            }
        }
    }

    return SectionVisibility(mask);
}

}  // namespace mc::mesh
