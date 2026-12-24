// The map that is a texture (core/map/map_model), its settings and the order its ground is
// looked for in.

#include "framework.hpp"

#include "core/map/map_controls.hpp"
#include "core/map/map_model.hpp"
#include "core/map/map_rings.hpp"
#include "core/net/pad_screen.hpp"

#include <cstring>
#include <set>
#include <utility>
#include <vector>

using namespace mc;
using namespace mc::map;

namespace {

u64 now = 0;
u64 clockNow() { return now; }

constexpr int kWidth = 120, kHeight = 90;

MapModel::At at(double x, double z, float yaw = 0.0f)
{
    return MapModel::At{x, z, yaw};
}

}  // namespace

TEST(map_controls_wrap_the_grid_and_stop_the_zoom)
{
    MapControls c;
    CHECK(!std::strcmp(c.gridName(), "off"));
    c.cycleGrid(-1);
    CHECK(!std::strcmp(c.gridName(), "16+128"));
    c.cycleGrid(1);
    CHECK(c.grid() == MapControls::Grid::None);
    for (int i = 0; i < 9; ++i) {
        c.cycleZoom(1);
    }
    CHECK_EQ(c.zoom(), kZoomMax);
    c.nextZoom();
    CHECK_EQ(c.zoom(), kZoomMin);
    c.cycleZoom(-1);
    CHECK_EQ(c.zoom(), kZoomMin);
}

TEST(map_controls_scroll_half_a_window_a_second_and_stay_in_range)
{
    MapControls c;
    c.scroll(1.0f, 1.0f, 1.0f, 100, 60);
    CHECK_EQ(c.panX(), 50.0);
    CHECK_EQ(c.panZ(), -30.0);
    c.pan(1e12, -1e12);
    CHECK_EQ(c.panX(), 1048576.0);
    CHECK_EQ(c.panZ(), -1048576.0);
    c.clearPan();
    CHECK(!c.panned());
}

TEST(map_rings_visit_every_chunk_once_nearest_first)
{
    const MapChunkRange r{-7, -3, 4, 9, -1, 2};
    std::set<std::pair<i32, i32>> seen;
    i32 last = 0;
    bool ordered = true, inside = true;
    int visits = 0;
    forEachMapChunk(r, [&](i32 x, i32 z) {
        const i32 ring = std::max(std::abs(x - r.centreX), std::abs(z - r.centreZ));
        ordered = ordered && ring >= last;
        inside = inside && r.contains(x, z);
        last = ring;
        seen.insert({x, z});
        ++visits;
    });
    CHECK(ordered);
    CHECK(inside);
    CHECK_EQ(visits, 12 * 13);
    CHECK_EQ(int(seen.size()), 12 * 13);
}

TEST(map_model_draws_again_only_for_a_reason)
{
    now = 1000000;
    MapModel m(&clockNow);
    MapModel::Quad q;
    CHECK(!m.refresh(at(0, 0)).picture);  // no size yet
    CHECK(m.configure(kWidth, kHeight));
    CHECK(!m.configure(kWidth, kHeight));
    CHECK(!m.pictureQuad(&q));

    MapModel::Changed c = m.refresh(at(0.5, 0.5));
    CHECK(c.picture);
    CHECK(c.marker);
    c = m.refresh(at(0.5, 0.5));
    CHECK(!c.picture);
    CHECK(!c.marker);
    // Ten blocks on is still inside the margin: the quads move and nothing is drawn.
    CHECK(m.pictureQuad(&q));
    const int before = q.u;
    CHECK(!m.refresh(at(10.5, 0.5)).picture);
    CHECK(m.pictureQuad(&q));
    CHECK_EQ(q.u, before + 10);
    CHECK(q.u + q.width <= m.pictureWidth());
    // Further than the margin is another picture, and so are the grid, the zoom and a pack.
    CHECK(m.refresh(at(200.5, 0.5)).picture);
    m.controls().cycleGrid(1);
    CHECK(m.refresh(at(200.5, 0.5)).picture);
    m.controls().cycleZoom(1);
    CHECK(m.refresh(at(200.5, 0.5)).picture);
    CHECK(!m.refresh(at(200.5, 0.5)).picture);
    // Turning is the arrow's alone.
    c = m.refresh(at(200.5, 0.5, 90.0f));
    CHECK(c.marker);
    CHECK(!c.picture);
}

TEST(map_model_cuts_the_arrow_off_at_the_edge)
{
    MapModel m(&clockNow);
    CHECK(m.configure(kWidth, kHeight));
    m.refresh(at(0.5, 0.5));
    MapModel::Quad q;
    CHECK(m.markerQuad(&q));
    CHECK_EQ(q.width, MapModel::kMarkerEdge);
    m.controls().pan(double(kWidth / 2), 0.0);  // the player is on the left edge
    m.refresh(at(0.5, 0.5));
    CHECK(m.markerQuad(&q));
    CHECK_EQ(q.x, 0);
    CHECK_EQ(q.u + q.width, MapModel::kMarkerEdge);
    CHECK(q.width < MapModel::kMarkerEdge);
    m.controls().pan(200.0, 0.0);
    m.refresh(at(0.5, 0.5));
    CHECK(!m.markerQuad(&q));
}

TEST(map_model_rows_are_opaque_ground_and_a_cut_out_arrow)
{
    MapModel m(&clockNow);
    CHECK(m.configure(kWidth, kHeight));
    m.refresh(at(0.5, 0.5));
    std::vector<u8> row(usize(m.pictureWidth()) * 4);
    m.pictureRow(m.pictureHeight() - 1, row.data());
    CHECK_EQ(int(row[3]), 255);
    CHECK_EQ(int(row[row.size() - 1]), 255);
    int opaque = 0, white = 0;
    for (int y = 0; y < MapModel::kMarkerEdge; ++y) {
        u8 marker[MapModel::kMarkerEdge * 4];
        m.markerRow(y, marker);
        for (int x = 0; x < MapModel::kMarkerEdge; ++x) {
            opaque += marker[x * 4 + 3] != 0;
            white += marker[x * 4] == 255;
        }
    }
    CHECK(white > 0);
    CHECK(opaque > white);  // its outline
    CHECK(opaque < MapModel::kMarkerEdge * MapModel::kMarkerEdge);
}
