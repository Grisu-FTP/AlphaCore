// The part of a map picture that is on the screen (core/map/map_scroll), and the store
// behind it when it is full.

#include "framework.hpp"

#include "core/map/map_fetch.hpp"
#include "core/map/map_scroll.hpp"
#include "core/map/map_store.hpp"
#include "core/util/math.hpp"

#include <cmath>
#include <map>
#include <utility>
#include <vector>

using namespace mc;
using namespace mc::map;

namespace {

constexpr int kWidth = 60, kHeight = 44, kMargin = 32;

// Ground where no two chunks near each other look alike.
void fillStore(MapStore& store, i32 reach)
{
    store.setCapacity(int((2 * reach + 1) * (2 * reach + 1)));
    for (i32 z = -reach; z <= reach; ++z) {
        for (i32 x = -reach; x <= reach; ++x) {
            MapChunkSample sample;
            for (int i = 0; i < kChunkSamples; ++i) {
                const int mix = i * 7 + int(x + reach) * 3 + int(z + reach);
                sample.surface[i] = block::BlockId(1 + mix % 4);
                sample.height[i] = u8(60 + (i * 5 + int(x + reach)) % 9);
            }
            store.store(x, z, sample, 1);
        }
    }
}

MapPalette stripes()
{
    MapPalette palette;
    for (int id = 1; id < 5; ++id) {
        palette.known[id] = true;
        for (int shade = 0; shade < 3; ++shade) {
            palette.shaded[shade][id] = MapPixel(id * 1000 + shade);
        }
    }
    return palette;
}

std::vector<MapPixel> drawn(MapStore& store, const MapPalette& palette, const MapWindow& window)
{
    std::vector<MapPixel> pixels(usize(window.width) * usize(window.height));
    MapStyle style;
    style.unexplored = 7;
    refreshMapWindow(store, palette, window, style, 1);
    renderMapWindow(store, window, style, MapSurface{pixels.data(), 1, window.width});
    return pixels;
}

struct Asking {
    int times = 0;
};

}  // namespace

TEST(a_picture_holds_its_view_until_the_margin_is_walked)
{
    for (int zoom = kZoomMin; zoom <= kZoomMax; ++zoom) {
        for (const double start : {0.0, 1000.3, -1000.7, -0.2}) {
            const MapView from = mapViewAround(start, -start, kWidth, kHeight, zoom);
            const MapWindow picture = mapPictureFor(from, kMargin);
            int x = 0, y = 0;
            CHECK(mapViewIn(picture, from, &x, &y));
            CHECK(x >= kMargin && x < kMargin + mapPixelsPerBlock(zoom));
            CHECK(y >= kMargin && y < kMargin + mapPixelsPerBlock(zoom));

            // Walking east: a step of the view is a step in the picture, until it ends.
            const double perPixel = double(mapBlocksPerPixel(zoom)) / mapPixelsPerBlock(zoom);
            int held = 0, lastX = x;
            for (int i = 1; i < 2 * kMargin; ++i) {
                const MapView view =
                    mapViewAround(start + i * perPixel, -start, kWidth, kHeight, zoom);
                if (!mapViewIn(picture, view, &x, &y)) {
                    break;
                }
                CHECK(x - lastX >= 0 && x - lastX <= 2);
                lastX = x;
                held = i;
            }
            CHECK(held >= kMargin - mapPixelsPerBlock(zoom) - 1 && held <= kMargin + 1);
            CHECK(!mapViewIn(picture, mapViewAround(start - 500.0, -start, kWidth, kHeight, zoom),
                             &x, &y));
        }
    }
    int x = 0, y = 0;
    const MapView view = mapViewAround(8.0, 8.0, kWidth, kHeight, 0);
    MapView closer = view;
    closer.zoom = 1;
    CHECK(!mapViewIn(mapPictureFor(view, kMargin), closer, &x, &y));
}

TEST(the_part_of_a_picture_is_what_drawing_the_window_would_have_been)
{
    MapStore store;
    fillStore(store, 14);
    const MapPalette palette = stripes();
    for (int zoom = kZoomMin; zoom <= kZoomMax; ++zoom) {
        const MapWindow picture =
            mapPictureFor(mapViewAround(-3.5, 5.25, kWidth, kHeight, zoom), kMargin);
        const std::vector<MapPixel> whole = drawn(store, palette, picture);
        const int step = mapPixelsPerBlock(zoom);
        for (const double moved : {0.0, 4.0, -6.0}) {
            MapView view = mapViewAround(-3.5 + moved, 5.25 - moved, kWidth, kHeight, zoom);
            // A window starts on a block.
            view.left = floorDiv(view.left, step) * step;
            view.top = floorDiv(view.top, step) * step;
            int x = 0, y = 0;
            CHECK(mapViewIn(picture, view, &x, &y));
            MapWindow window;
            window.originBlockX = view.left / step * mapBlocksPerPixel(zoom);
            window.originBlockZ = view.top / step * mapBlocksPerPixel(zoom);
            window.width = kWidth;
            window.height = kHeight;
            window.zoom = zoom;
            const std::vector<MapPixel> alone = drawn(store, palette, window);
            int wrong = 0;
            for (int row = 0; row < kHeight; ++row) {
                for (int column = 0; column < kWidth; ++column) {
                    wrong += whole[usize((y + row) * picture.width + x + column)]
                                     != alone[usize(row * kWidth + column)]
                                 ? 1
                                 : 0;
                }
            }
            CHECK_EQ(wrong, 0);
        }
    }
}

// Against the plainest store there is: every chunk with the turn it was last used in.
TEST(a_full_store_lets_go_of_the_longest_unused_and_finds_all_the_others)
{
    constexpr int kRoom = 64;
    MapStore store;
    store.setCapacity(kRoom);
    std::map<std::pair<i32, i32>, std::pair<int, u32>> model;  // the turn, the serial
    u32 random = 12345;
    const auto next = [&random](u32 below) {
        random = random * 1103515245u + 12345u;
        return (random >> 16) % below;
    };
    int evicted = 0;
    for (int turn = 1; turn <= 4000; ++turn) {
        const std::pair<i32, i32> at{i32(next(14)) - 7, i32(next(14)) - 7};
        const auto known = model.find(at);
        if (next(3) == 0) {
            store.touch(at.first, at.second);
            if (known != model.end()) {
                known->second.first = turn;
            }
            continue;
        }
        if (known == model.end() && int(model.size()) == kRoom) {
            auto oldest = model.begin();
            for (auto it = model.begin(); it != model.end(); ++it) {
                oldest = it->second.first < oldest->second.first ? it : oldest;
            }
            model.erase(oldest);
            ++evicted;
        }
        MapChunkSample sample;
        sample.height[0] = u8(next(200));
        store.store(at.first, at.second, sample, u32(turn));
        model[at] = {turn, u32(turn)};
        if (turn % 50 == 0) {
            int wrong = 0;
            for (i32 z = -7; z < 7; ++z) {
                for (i32 x = -7; x < 7; ++x) {
                    const auto it = model.find({x, z});
                    wrong += (store.find(x, z) != nullptr) != (it != model.end()) ? 1 : 0;
                    wrong += store.sampleSerial(x, z) != (it != model.end() ? it->second.second : 0)
                                 ? 1
                                 : 0;
                }
            }
            CHECK_EQ(wrong, 0);
        }
    }
    CHECK(evicted > 100);
    CHECK_EQ(int(store.stats().evicted), evicted);
}

TEST(a_settled_map_is_looked_through_again_for_a_new_chunk_and_not_for_a_new_block)
{
    MapStore store;
    store.setCapacity(64);
    MapFetch fetch;
    Asking asking;
    ChunkAt out[MapFetch::kOutstanding];
    const auto coming = [](void* ctx, i32, i32) {
        ++static_cast<Asking*>(ctx)->times;
        return true;
    };
    MapWindow window;
    window.originBlockX = -16;
    window.width = 24;
    window.height = 24;
    CHECK_EQ(fetch.pick(window, store, coming, &asking, 100, out), 0);
    CHECK_EQ(asking.times, 4);
    window.originBlockX = -12;
    CHECK_EQ(fetch.pick(window, store, coming, &asking, 116, out), 0);
    CHECK_EQ(asking.times, 4);
    window.originBlockX = -6;  // a third column of chunks
    CHECK_EQ(fetch.pick(window, store, coming, &asking, 132, out), 0);
    CHECK_EQ(asking.times, 10);
}
