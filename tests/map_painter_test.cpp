// The repaired map against the redrawn one, and the parts the repair leans on:
// the rectangles, the store's list of changes, its eviction and the scan table.

#include "framework.hpp"

#include "core/gui/column_mask.hpp"
#include "core/map/map_painter.hpp"
#include "core/map/map_sample.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

using namespace mc;
using namespace mc::map;

namespace {

struct Random {
    u32 state;
    u32 next()
    {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    }
    int below(int n) { return int(next() % u32(n)); }
    float unit() { return float(next() & 0xFFFF) / 65536.0f; }
};

// The console's own shape: columns, bottom up.
struct Screen {
    int width;
    int height;
    std::vector<MapPixel> pixels;

    Screen(int w, int h) : width(w), height(h), pixels(usize(w * h), 0xABCD) {}
    MapSurface surface() { return MapSurface{pixels.data() + height - 1, height, -1}; }
    MapPixel at(int x, int y) const { return pixels[usize(x * height + height - 1 - y)]; }
};

// Colours made up rather than averaged from a pack: every id its own.
MapPalette testPalette()
{
    MapPalette palette;
    for (int id = 1; id < kPaletteSize; ++id) {
        palette.known[id] = true;
        palette.water[id] = isMapWater(block::BlockId(id));
        for (int shade = 0; shade < 3; ++shade) {
            palette.shaded[shade][id] = MapPixel(id * 3 + shade + 1000);
        }
    }
    return palette;
}

MapChunkSample randomSample(Random& random)
{
    static const block::BlockId kIds[] = {block::BlockId(mcver::Block::Stone),
                                          block::BlockId(mcver::Block::Grass),
                                          block::BlockId(mcver::Block::Water), block::kAir};
    MapChunkSample sample;
    for (int i = 0; i < kChunkSamples; ++i) {
        sample.surface[i] = kIds[random.below(4)];
        sample.height[i] = u8(60 + random.below(4));
        sample.depth[i] = u8(random.below(12));
    }
    return sample;
}

struct Marker {
    double x;
    double z;
    float yaw;
};

constexpr float kLength = 6.5f;

void drawOver(const MapSurface& surface, const MapWindow& window,
              const std::vector<Marker>& markers, MapPainter* painter)
{
    for (usize i = 0; i < markers.size(); ++i) {
        if (painter != nullptr) {
            painter->drawnOver(markerRect(window, markers[i].x, markers[i].z, kLength));
        }
        drawMarker(surface, window, markers[i].x, markers[i].z, markers[i].yaw, kLength,
                   MapPixel(1 + i), MapPixel(0));
    }
}

}  // namespace

TEST(a_repaired_map_is_the_picture_a_whole_redraw_would_leave)
{
    const MapPalette palette = testPalette();
    MapStyle style;
    style.unexplored = 77;
    style.tileGridColour = 88;

    int repaired = 0;
    int whole = 0;
    int partial = 0;
    for (int zoom = kZoomMin; zoom <= kZoomMax; ++zoom) {
        // The console's window, and one whose edges fall inside a block.
        for (const int width : {212, 87}) {
            const int height = width == 212 ? 162 : 61;
            Random random{u32(zoom * 100 + width)};
            // Small enough that the walk evicts, chunks on the screen included.
            MapStore store;
            store.setCapacity(zoom < 0 ? 300 : 60);
            MapPainter painter;
            Screen screen(width, height);
            const int step = mapBlocksPerPixel(zoom);
            double x = -200.5;
            double z = 90.25;
            u32 stamp = 1;

            for (int frame = 0; frame < 500; ++frame) {
                if (random.below(4) == 0) {
                    x += random.below(7) - 3;
                    z += random.below(7) - 3;
                }
                MapWindow window;
                window.width = width;
                window.height = height;
                window.zoom = zoom;
                window.originBlockX =
                    i32(std::floor((x - mapWindowBlocks(width, zoom) / 2) / step)) * step;
                window.originBlockZ =
                    i32(std::floor((z - mapWindowBlocks(height, zoom) / 2) / step)) * step;

                i32 minX = 0;
                i32 minZ = 0;
                i32 maxX = 0;
                i32 maxZ = 0;
                windowChunkRange(window, &minX, &minZ, &maxX, &maxZ);
                // Mostly a chunk or two; now and then more than the list holds.
                const int stores = random.below(40) == 0 ? 30 : random.below(3);
                for (int i = 0; i < stores; ++i) {
                    store.store(minX - 1 + random.below(maxX - minX + 3),
                                minZ - 1 + random.below(maxZ - minZ + 3), randomSample(random));
                }
                if (random.below(60) == 0) {
                    ++stamp;
                    style.chunkGrid = !style.chunkGrid;
                    style.tileGrid = random.below(2) == 0;
                }
                if (random.below(100) == 0) {
                    store.clear();
                }
                if (random.below(50) == 0) {
                    std::fill(screen.pixels.begin(), screen.pixels.end(), MapPixel(0xABCD));
                    painter.forget();
                }

                const std::vector<MapPixel> before = screen.pixels;
                const bool wrote =
                    painter.paintGround(store, palette, window, style, stamp, screen.surface());
                std::vector<Marker> markers = {{x, z, random.unit() * 360.0f}};
                const int others = random.below(20) == 0 ? 14 : random.below(4);
                for (int i = 0; i < others; ++i) {
                    markers.push_back({x + (random.unit() - 0.5f) * 1.5f * float(width),
                                       z + (random.unit() - 0.5f) * 1.5f * float(height),
                                       random.unit() * 360.0f});
                }
                drawOver(screen.surface(), window, markers, &painter);

                Screen expected(width, height);
                renderMapWindow(store, window, style, expected.surface());
                drawOver(expected.surface(), window, markers, nullptr);
                CHECK(screen.pixels == expected.pixels);

                // Not one pixel changed in a column that was not reported.
                const gui::ColumnMask columns = painter.columnsWritten();
                bool reported = true;
                for (int px = 0; px < width; ++px) {
                    if ((columns >> (px / gui::kColumnGroup) & 1) != 0) {
                        continue;
                    }
                    const usize first = usize(px * height);
                    reported = reported
                               && std::equal(screen.pixels.begin() + long(first),
                                             screen.pixels.begin() + long(first) + height,
                                             before.begin() + long(first));
                }
                CHECK(reported);
                whole += wrote ? 1 : 0;
                repaired += wrote ? 0 : 1;
                partial += columns != gui::columnsTouched(0, width, width) ? 1 : 0;

                // ...and what the patches hold is what a store that was never
                // repaired from would have drawn.
                CHECK_EQ(refreshMapWindow(store, palette, window, style, stamp), 0);
            }
        }
    }
    CHECK(repaired > 1000);
    CHECK(whole > 500);
    CHECK(partial > 500);
}

TEST(a_marker_never_leaves_its_rectangle)
{
    Random random{5};
    int touched = 0;
    for (int i = 0; i < 3000; ++i) {
        const int zoom = kZoomMin + random.below(kZoomMax - kZoomMin + 1);
        const MapWindow window{-64, 32, 90, 70, zoom};
        const double x = -64.0 + (random.unit() * 1.4 - 0.2) * mapWindowBlocks(90, zoom);
        const double z = 32.0 + (random.unit() * 1.4 - 0.2) * mapWindowBlocks(70, zoom);
        const float length = 0.5f + random.unit() * 17.0f;
        Screen screen(window.width, window.height);
        drawMarker(screen.surface(), window, x, z, random.unit() * 360.0f, length, 1, 2);
        const MapRect rect = markerRect(window, x, z, length);
        bool inside = true;
        for (int py = 0; py < window.height; ++py) {
            for (int px = 0; px < window.width; ++px) {
                if (screen.at(px, py) == 0xABCD) {
                    continue;
                }
                ++touched;
                inside = inside && px >= rect.x && px < rect.x + rect.width && py >= rect.y
                         && py < rect.y + rect.height;
            }
        }
        CHECK(inside);
    }
    CHECK(touched > 100000);
}

TEST(a_chunk_rectangle_is_the_pixels_that_show_the_chunk)
{
    for (int zoom = kZoomMin; zoom <= kZoomMax; ++zoom) {
        for (int phase = 0; phase < 16; phase += mapBlocksPerPixel(zoom)) {
            const MapWindow window{-40 + phase, 24 - phase, 71, 53, zoom};
            i32 minX = 0;
            i32 minZ = 0;
            i32 maxX = 0;
            i32 maxZ = 0;
            windowChunkRange(window, &minX, &minZ, &maxX, &maxZ);
            int covered = 0;
            for (i32 cz = minZ - 1; cz <= maxZ + 1; ++cz) {
                for (i32 cx = minX - 1; cx <= maxX + 1; ++cx) {
                    const MapRect rect = chunkRect(window, cx, cz);
                    for (int py = rect.y; py < rect.y + rect.height; ++py) {
                        for (int px = rect.x; px < rect.x + rect.width; ++px) {
                            const i32 blockX = window.originBlockX
                                               + px * mapBlocksPerPixel(zoom)
                                                     / mapPixelsPerBlock(zoom);
                            const i32 blockZ = window.originBlockZ
                                               + py * mapBlocksPerPixel(zoom)
                                                     / mapPixelsPerBlock(zoom);
                            CHECK_EQ(blockX >> 4, cx);
                            CHECK_EQ(blockZ >> 4, cz);
                            ++covered;
                        }
                    }
                }
            }
            CHECK_EQ(covered, window.width * window.height);
        }
    }
}

TEST(the_store_evicts_exactly_what_was_used_longest_ago)
{
    struct Held {
        i32 x;
        i32 z;
    };
    for (const int capacity : {1, 5, 16, 90}) {
        Random random{u32(capacity)};
        MapStore store;
        store.setCapacity(capacity);
        std::vector<Held> model;  // oldest use first
        const auto position = [&model](i32 x, i32 z) {
            return std::find_if(model.begin(), model.end(),
                                [&](const Held& held) { return held.x == x && held.z == z; });
        };
        u32 evicted = 0;
        for (int i = 0; i < 12000; ++i) {
            const i32 x = random.below(16) - 8;
            const i32 z = random.below(16) - 8;
            const auto at = position(x, z);
            const bool held = at != model.end();
            if (random.below(3) != 0) {
                CHECK_EQ(store.touch(x, z), held);
                if (held) {
                    model.erase(at);
                    model.push_back({x, z});
                }
            } else {
                MapChunkSample sample;
                sample.height[0] = u8(random.below(3));
                store.store(x, z, sample);
                if (held) {
                    model.erase(at);
                } else if (int(model.size()) == capacity) {
                    model.erase(model.begin());
                    ++evicted;
                }
                model.push_back({x, z});
            }
            if (random.below(3000) == 0) {
                store.clear();
                model.clear();
            }
            if (i % 7 == 0) {
                bool same = true;
                for (i32 cz = -8; cz < 8; ++cz) {
                    for (i32 cx = -8; cx < 8; ++cx) {
                        same = same
                               && (store.find(cx, cz) != nullptr)
                                      == (position(cx, cz) != model.end());
                    }
                }
                CHECK(same);
            }
        }
        CHECK_EQ(store.stats().evicted, evicted);
        CHECK(evicted > 1000);
    }
}

TEST(the_store_lists_what_a_picture_has_to_repair)
{
    MapStore store;
    store.setCapacity(3);
    CHECK(store.changesLost());  // nothing painted yet, so nothing to repair
    store.clearChanges();

    MapChunkSample sample;
    store.store(0, 1, sample);
    CHECK_EQ(store.changedCount(), 1);
    store.clearChanges();

    // The one to the north changes the first row of the one that was there.
    store.store(0, 0, sample);
    CHECK_EQ(store.changedCount(), 2);
    CHECK_EQ(store.changedChunk(0).z, 0);
    CHECK_EQ(store.changedChunk(1).z, 1);
    store.clearChanges();

    // The same sample again is not a change.
    CHECK(!store.store(0, 0, sample));
    CHECK_EQ(store.changedCount(), 0);

    store.store(9, 9, sample);
    store.clearChanges();
    // Full now: the oldest makes room, and its ground is unexplored again.
    store.store(20, 20, sample);
    CHECK_EQ(store.changedCount(), 2);
    CHECK_EQ(store.changedChunk(1).x, 0);
    CHECK_EQ(store.changedChunk(1).z, 1);

    store.setCapacity(100);
    store.clearChanges();
    for (int i = 0; i < MapStore::kMaxChanges; ++i) {
        store.store(i * 2, 0, sample);
    }
    CHECK(!store.changesLost());
    CHECK_EQ(store.changedCount(), int(MapStore::kMaxChanges));
    store.store(-2, 0, sample);
    CHECK(store.changesLost());
    CHECK_EQ(store.changedCount(), 0);
}

TEST(the_scan_table_is_the_block_table)
{
    for (int id = 0; id < mcver::kBlockTableSize + 40; ++id) {
        const block::BlockId block = block::BlockId(id);
        bool shows = !block::isAir(block);
        switch (block::renderOf(block)) {
        case block::RenderType::None:
        case block::RenderType::Torch:
        case block::RenderType::Fire:
        case block::RenderType::RedstoneWire:
        case block::RenderType::Rail:
        case block::RenderType::Lever:
            shows = false;
            break;
        default:
            break;
        }
        CHECK_EQ(showsOnMap(block), shows);

        if (id == 0 || id >= mcver::kBlockTableSize) {
            continue;
        }
        // The fluid half is only visible through the depth a scan reports.
        world::ChunkColumn column(0, 0);
        column.setBlock(3, 4, 5, block);
        column.setBlock(3, 5, 5, block);
        column.heightMap[5 * 16 + 3] = 6;
        MapChunkSample sample;
        sampleChunk(column, &sample);
        const bool fluid = block::renderOf(block) == block::RenderType::Fluid;
        CHECK_EQ(int(sample.depth[3 * 16 + 5]), shows && fluid ? 2 : 0);
    }
}

TEST(column_runs_cover_every_mark_and_merge_narrow_gaps)
{
    CHECK_EQ(gui::columnsTouched(0, 320, 320), gui::ColumnMask(0xFFFFFFFFFFull));
    CHECK_EQ(gui::columnsTouched(104, 8, 320), gui::ColumnMask(1) << 13);
    CHECK_EQ(gui::columnsTouched(103, 2, 320), gui::ColumnMask(3) << 12);
    CHECK_EQ(gui::columnsTouched(-10, 11, 320), gui::ColumnMask(1));
    CHECK_EQ(gui::columnsTouched(-10, 10, 320), gui::ColumnMask(0));
    CHECK_EQ(gui::columnsTouched(319, 40, 320), gui::ColumnMask(1) << 39);
    CHECK_EQ(gui::columnsTouched(320, 40, 320), gui::ColumnMask(0));

    gui::ColumnMask mask = 0x421;  // gaps of four on both sides of bit 5
    gui::ColumnRun run = gui::takeColumnRun(&mask, 4);
    CHECK_EQ(run.first, 0);
    CHECK_EQ(run.count, 11);
    CHECK_EQ(mask, gui::ColumnMask(0));

    Random random{9};
    for (int i = 0; i < 5000; ++i) {
        const gui::ColumnMask marked =
            (gui::ColumnMask(random.next()) << 40 ^ gui::ColumnMask(random.next()) << 20
             ^ random.next())
            & (random.below(2) == 0 ? ~gui::ColumnMask(0) : gui::ColumnMask(random.next()));
        gui::ColumnMask left = marked;
        gui::ColumnMask covered = 0;
        int end = -100;
        for (run = gui::takeColumnRun(&left, 4); run.count != 0;
             run = gui::takeColumnRun(&left, 4)) {
            CHECK(run.first - end > 4);
            CHECK((marked >> run.first & 1) != 0);
            end = run.first + run.count;
            CHECK((marked >> (end - 1) & 1) != 0);
            covered |= gui::columnGroups(run.first, run.count);
        }
        CHECK_EQ(marked & ~covered, gui::ColumnMask(0));
    }
}
