// The resolved per-pass lists against the walk over the whole draw list they
// replaced: the same draws in the same order, and the same counters, whether a
// pass runs to its end or stops part way.

#include "framework.hpp"

#include "core/render/draw_lists.hpp"

#include <cstdlib>
#include <vector>

using namespace mc;
using namespace mc::render;

namespace {

class HeapAllocator : public VboAllocator {
public:
    void* allocate(usize bytes, VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, VboTier) override { std::free(pointer); }
};

enum Pass { Cube, Detail, Translucent };

struct Draw {
    const u8* vertices;
    int quads;
    int solid;
    i32 x;
    int y;
    i32 z;

    bool operator==(const Draw& o) const
    {
        return vertices == o.vertices && quads == o.quads && solid == o.solid && x == o.x
               && y == o.y && z == o.z;
    }
};

struct Walked {
    std::vector<Draw> draws;
    int stale = 0;
    int dropped = 0;
};

// The pass as it was, with room for `room` draws before the budget runs out.
Walked walkList(const std::vector<VisibleSection>& list, const VboPool& pool, Pass pass,
                i32 originX, i32 originZ, int room)
{
    Walked out;
    const int count = int(list.size());
    for (int i = 0; i < count; ++i) {
        const VisibleSection& section = list[usize(pass == Translucent ? count - 1 - i : i)];
        if (!pool.resident(section.slot)
            || pool.generation(section.slot) != section.slotGeneration) {
            ++out.stale;
            continue;
        }
        const mesh::MeshRanges& ranges = pool.ranges(section.slot);
        const usize bytes = pass == Detail ? ranges.detailBytes : ranges.translucentBytes;
        const int quads = pass == Cube ? int(ranges.cubeQuads())
                                       : int(bytes / (4 * sizeof(mesh::DetailVertex)));
        if (quads == 0) {
            continue;
        }
        if (int(out.draws.size()) == room) {
            out.dropped = count - i;
            break;
        }
        int solid = quads;
        if (pass == Cube && ranges.cutoutCubeBytes > 0) {
            solid = int(ranges.solidCubeBytes() / mesh::cubeBytesPerQuad(ranges.cubeFormat));
        }
        const u8* base = static_cast<const u8*>(pool.data(section.slot));
        base += pass == Cube ? 0 : pass == Detail ? ranges.detailOffset()
                                                  : ranges.translucentOffset();
        out.draws.push_back({base, quads, solid, section.chunkX - originX, section.sectionY,
                             section.chunkZ - originZ});
    }
    return out;
}

// ...and the way `Renderer::drawPass` walks the resolved one.
Walked walkResolved(const DrawLists& lists, Pass pass, int room)
{
    Walked out;
    const std::vector<DrawItem>& list = pass == Cube     ? lists.cube
                                        : pass == Detail ? lists.detail
                                                         : lists.translucent;
    const bool reversed = pass == Translucent;
    const int count = int(list.size());
    out.stale = lists.stale;
    for (int i = 0; i < count; ++i) {
        const DrawItem& item = list[usize(reversed ? count - 1 - i : i)];
        if (int(out.draws.size()) == room) {
            out.dropped = reversed ? item.index + 1 : lists.sections - item.index;
            out.stale = reversed ? lists.stale - item.staleBefore : item.staleBefore;
            break;
        }
        out.draws.push_back({item.vertices, int(item.quads), int(item.solidQuads), item.chunkX,
                             item.sectionY, item.chunkZ});
    }
    return out;
}

}  // namespace

TEST(the_resolved_lists_draw_what_the_whole_walk_drew)
{
    u32 state = 7;
    const auto below = [&state](int n) {
        state = state * 1664525u + 1013904223u;
        return int((state >> 8) % u32(n));
    };

    int drawn = 0;
    int stale = 0;
    int dropped = 0;
    DrawLists lists;
    for (int round = 0; round < 150; ++round) {
        HeapAllocator allocator;
        VboPool pool;
        SizeClasses classes;
        classes.build(kSmallestSizeClass, 64 * 1024, kSizeClassRatio);
        pool.reset(&allocator, {usize(256) * 1024, usize(8) * 1024 * 1024}, classes);
        pool.beginFrame(1);

        const i32 originX = below(2) == 0 ? 784400 : -3;  // the Far Lands too
        const i32 originZ = -784400;
        std::vector<VisibleSection> visible;
        const std::vector<u8> bytes(64 * 1024, 0x5A);
        const int sections = below(60);
        for (int i = 0; i < sections; ++i) {
            mesh::MeshRanges ranges;
            ranges.cubeFormat =
                below(2) == 0 ? mesh::CubeFormat::Quads : mesh::CubeFormat::Vertices;
            const usize perQuad = mesh::cubeBytesPerQuad(ranges.cubeFormat);
            ranges.cubeBytes = usize(below(3) == 0 ? 0 : below(80)) * perQuad;
            const int cubeQuads = int(ranges.cubeBytes / perQuad);
            ranges.cutoutCubeBytes = usize(below(cubeQuads + 1)) * perQuad * usize(below(2));
            ranges.detailBytes = usize(below(3) == 0 ? below(20) : 0) * 64;
            ranges.translucentBytes = usize(below(3) == 0 ? below(20) : 0) * 64;
            if (ranges.total() == 0) {
                continue;
            }
            VisibleSection section{};
            section.chunkX = originX + below(17) - 8;
            section.chunkZ = originZ + below(17) - 8;
            section.sectionY = i16(below(8));
            section.slot = pool.upload(bytes.data(), u32(i), ranges);
            CHECK(section.slot != VboPool::kNoSlot);
            section.slotGeneration = pool.generation(section.slot);
            visible.push_back(section);
        }
        // Slots that empty or change hands after the list was built.
        for (const VisibleSection& section : visible) {
            if (below(6) == 0) {
                pool.release(section.slot);
                if (below(2) == 0) {
                    mesh::MeshRanges ranges;
                    ranges.detailBytes = 128;
                    pool.upload(bytes.data(), 999, ranges);
                }
            }
        }

        resolveDrawLists(visible, pool, originX, originZ, &lists);
        for (const Pass pass : {Cube, Detail, Translucent}) {
            for (const int room : {1000, 0, 1, below(12)}) {
                const Walked was = walkList(visible, pool, pass, originX, originZ, room);
                const Walked now = walkResolved(lists, pass, room);
                CHECK(was.draws == now.draws);
                CHECK_EQ(was.stale, now.stale);
                CHECK_EQ(was.dropped, now.dropped);
                drawn += int(now.draws.size());
                stale += now.stale;
                dropped += now.dropped;
            }
        }
        pool.shutdown();
    }
    CHECK(drawn > 5000);
    CHECK(stale > 1000);
    CHECK(dropped > 1000);
}
