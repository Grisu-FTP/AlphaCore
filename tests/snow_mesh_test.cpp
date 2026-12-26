#include "framework.hpp"

#include "core/render/snow_mesh.hpp"
#include "core/texture/snow_image.hpp"
#include "core/util/frustum.hpp"
#include "scene_world.hpp"

#include <cmath>
#include <cstring>
#include <set>
#include <tuple>
#include <vector>

using namespace mc;
using mc::test::SceneWorld;

namespace {

render::SnowView viewAt(double x, double y, double z)
{
    render::SnowView v;
    v.posX = v.camX = x;
    v.posY = v.camY = y;
    v.posZ = v.camZ = z;
    v.originX = double(i32(std::floor(x)));
    v.originY = double(i32(std::floor(y)));
    v.originZ = double(i32(std::floor(z)));
    v.ticks = 7;
    v.partial = 0.5f;
    return v;
}

void floorAt(SceneWorld& scene, int y)
{
    for (i32 x = -6; x <= 6; ++x) {
        for (i32 z = -6; z <= 6; ++z) scene.place(x, y, z, block::BlockId(1), 0);
    }
    scene.lightColumnsFrom(-6, 6, -6, 6, y + 1);
}

}  // namespace

TEST(snow_falls_only_in_a_snow_covered_world)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    std::vector<mesh::DetailVertex> out(render::kSnowMaxVertices);

    CHECK_EQ(render::buildSnow(scene.w(), viewAt(0.5, 65.0, 0.5), out.data(), int(out.size())), 0);

    scene.w().setSnowCovered(true);
    const int n = render::buildSnow(scene.w(), viewAt(0.5, 65.0, 0.5), out.data(), int(out.size()));
    // Fancy graphics: 21 x 21 columns, two quads each.
    CHECK_EQ(n, 21 * 21 * 8);
}

TEST(a_roof_stops_the_snow_over_the_cells_it_covers)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    for (i32 x = -6; x <= 6; ++x) {
        for (i32 z = -6; z <= 6; ++z) scene.place(x, 80, z, block::BlockId(1), 0);
    }
    scene.lightColumnsFrom(-6, 6, -6, 6, 81);
    scene.w().setSnowCovered(true);
    std::vector<mesh::DetailVertex> out(render::kSnowMaxVertices);
    const int n = render::buildSnow(scene.w(), viewAt(0.5, 65.0, 0.5), out.data(), int(out.size()));
    // The 13 x 13 roofed cells are above the camera's reach: nothing to draw there.
    CHECK_EQ(n, (21 * 21 - 13 * 13) * 8);
}

TEST(a_column_is_two_crossed_quads_that_fade_with_distance)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    scene.w().setSnowCovered(true);
    std::vector<mesh::DetailVertex> out(render::kSnowMaxVertices);
    const render::SnowView view = viewAt(0.5, 65.0, 0.5);
    const int n = render::buildSnow(scene.w(), view, out.data(), int(out.size()));
    CHECK(n > 0);

    // Cell (0, 0) is directly under the camera: index (10 * 21 + 10) columns in.
    const mesh::DetailVertex* c = &out[(10 * 21 + 10) * 8];
    // Stands from the ground (y 64) to the camera plus ten, relative to the origin (0, 65, 0).
    CHECK_EQ(int(c[0].y), (64 - 65) * 1024);
    CHECK_EQ(int(c[2].y), (75 - 65) * 1024);
    // First quad runs corner to corner on one diagonal, the second on the other.
    CHECK_EQ(int(c[0].x), 0);
    CHECK_EQ(int(c[1].x), 1024);
    CHECK_EQ(int(c[0].z), 0);
    CHECK_EQ(int(c[1].z), 1024);
    CHECK_EQ(int(c[4].z), 1024);
    CHECK_EQ(int(c[5].z), 0);
    // The texture wraps twice across the quad.
    CHECK_EQ(int(c[1].u) - int(c[0].u), 2 * 4096);
    // Alpha is (1 - (d / 10)^2) * 0.7 and d is 0 here.
    CHECK_EQ(int(c[0].light), 179);

    // A column at the edge of the radius has faded to almost nothing.
    const mesh::DetailVertex* edge = &out[(20 * 21 + 10) * 8];
    CHECK(int(edge[0].light) < 10);
}

TEST(columns_the_alpha_test_would_discard_are_the_only_ones_left_out)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    scene.w().setSnowCovered(true);
    std::vector<mesh::DetailVertex> all(render::kSnowMaxVertices);
    std::vector<mesh::DetailVertex> kept(render::kSnowMaxVertices);
    render::SnowView view = viewAt(0.3, 65.0, 0.8);
    const int n = render::buildSnow(scene.w(), view, all.data(), int(all.size()));
    view.alphaRef = 25;
    const int m = render::buildSnow(scene.w(), view, kept.data(), int(kept.size()));

    int at = 0;
    for (int i = 0; i < n; i += 8) {
        if (int(all[i].light) <= 25) continue;
        CHECK(at + 8 <= m);
        CHECK(std::memcmp(&all[i], &kept[at], 8 * sizeof(mesh::DetailVertex)) == 0);
        at += 8;
    }
    CHECK_EQ(at, m);
    CHECK(m < n);
}

TEST(fast_snow_falls_five_blocks_out)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    scene.w().setSnowCovered(true);
    std::vector<mesh::DetailVertex> out(render::kSnowMaxVertices);
    render::SnowView view = viewAt(0.5, 65.0, 0.5);
    view.radius = render::kSnowRadiusFast;
    CHECK_EQ(render::buildSnow(scene.w(), view, out.data(), int(out.size())), 11 * 11 * 8);
}

TEST(a_smaller_snow_sheet_keeps_the_share_of_flakes_and_blends_none)
{
    constexpr int w = texture::kSnowSheetWidth;
    constexpr int h = texture::kSnowSheetHeight;
    std::vector<u8> sheet(texture::kSnowSheetBytes, 0);
    // 160 single white texels, scattered.
    u32 seed = 1;
    int flakes = 0;
    while (flakes < 160) {
        seed = seed * 1103515245u + 12345u;
        const usize i = usize((seed >> 8) % u32(w * h)) * 4;
        if (sheet[i + 3] != 0) continue;
        for (usize k = 0; k < 4; ++k) sheet[i + k] = 255;
        ++flakes;
    }
    CHECK(texture::snowSheetFitsFourBits(sheet.data(), w, h));

    std::vector<u8> small;
    texture::buildSnowLevel(sheet.data(), w, h, 0, &small);
    CHECK(small == sheet);
    texture::buildSnowLevel(sheet.data(), w, h, 2, &small);
    CHECK_EQ(int(small.size()), w / 4 * (h / 4) * 4);
    int kept = 0;
    for (usize i = 3; i < small.size(); i += 4) {
        CHECK(small[i] == 0 || small[i] == 255);
        kept += small[i] != 0;
    }
    CHECK_EQ(kept, 160 / 16);

    sheet[0] = 10;
    sheet[3] = 255;
    CHECK(!texture::snowSheetFitsFourBits(sheet.data(), w, h));
}

TEST(near_snow_drawn_flake_by_flake_lies_where_the_sheet_shows_it)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    scene.w().setSnowCovered(true);

    std::vector<u8> sheet(texture::kSnowSheetBytes, 0);
    std::vector<std::vector<bool>> lit(256, std::vector<bool>(64, false));
    u32 seed = 7;
    // Few enough that every near column fits without a frustum.
    for (int i = 0; i < 6; ++i) {
        seed = seed * 1103515245u + 12345u;
        const usize at = (seed >> 8) % (64u * 256u);
        sheet[at * 4 + 3] = 255;
        lit[at / 64][at % 64] = true;
    }
    std::vector<texture::SnowFlake> flakes;
    texture::listSnowFlakes(sheet.data(), &flakes);
    CHECK(flakes.size() == 6);

    const int room = render::kSnowMaxVertices + render::kSnowFlakeVertices;
    std::vector<mesh::DetailVertex> sheets(room);
    std::vector<mesh::DetailVertex> mixed(room);
    render::SnowView view = viewAt(0.5, 65.0, 0.5);
    const int n = render::buildSnow(scene.w(), view, sheets.data(), room);
    view.flakes = &flakes;
    const int m = render::buildSnow(scene.w(), view, mixed.data(), room);

    // A sheet quad is a block across; a flake is an eighth of a tenth of one.
    int far = 0;
    int checked = 0;
    double area = 0.0;
    for (int q = 0; q < m; q += 4) {
        const mesh::DetailVertex* f = &mixed[usize(q)];
        if (f[1].x - f[0].x > 100) {
            ++far;
            continue;
        }
        CHECK(f[0].u == f[2].u && f[0].v == f[2].v);
        area += double(f[1].x - f[0].x) * double(f[2].y - f[0].y);
        // The sheet over the same cell and diagonal, sampled at the flake's middle.
        const double midX = (f[0].x + f[1].x) / 2.0;
        const double midY = (f[0].y + f[2].y) / 2.0;
        const double midZ = (f[0].z + f[1].z) / 2.0;
        bool found = false;
        for (int s = 0; s < n && !found; s += 4) {
            const mesh::DetailVertex* p = &sheets[usize(s)];
            const double along = (midX - p[0].x) / double(p[1].x - p[0].x);
            if (along < 0.0 || along > 1.0
                || std::fabs(p[0].z + along * (p[1].z - p[0].z) - midZ) > 1.5) {
                continue;
            }
            const double up = (midY - p[0].y) / double(p[2].y - p[0].y);
            if (up < 0.0 || up > 1.0) continue;
            const double u = (p[0].u + along * (p[1].u - p[0].u)) / 4096.0 * 64.0;
            const double v = (p[0].v + up * (p[2].v - p[0].v)) / 4096.0 * 256.0;
            // Vertices are rounded, so a neighbour's edge is allowed for.
            for (const double du : {0.0, -0.2, 0.2}) {
                for (const double dv : {0.0, -0.2, 0.2}) {
                    found = found
                            || lit[usize(i64(std::floor(v + dv)) & 255)]
                                  [usize(i64(std::floor(u + du)) & 63)];
                }
            }
            if (found) CHECK_EQ(int(f[0].light), int(p[0].light));
        }
        CHECK(found);
        ++checked;
    }
    CHECK(checked > 500);
    // 25 columns have their middle within three blocks, and all the rest are sheets.
    const int near = (n / 4 - far) / 2;
    CHECK_EQ(near, 25);
    // None missing: as much area as the sheets have flakes, to the rounding.
    double want = 0.0;
    for (int s = 0; s < n; s += 8) {
        const mesh::DetailVertex* p = &sheets[usize(s)];
        const double dx = p[0].x / 1024.0;
        const double dz = p[0].z / 1024.0;
        if (dx * dx + dz * dz < 9.0) {
            want += 2.0 * 1024.0 * double(p[2].y - p[0].y) * double(flakes.size()) / 16384.0;
        }
    }
    CHECK(std::fabs(area / want - 1.0) < 0.05);
}

TEST(the_frustum_leaves_out_only_flakes_that_are_off_the_screen)
{
    SceneWorld scene{0, 0};
    floorAt(scene, 63);
    scene.w().setSnowCovered(true);
    std::vector<texture::SnowFlake> flakes;
    for (int i = 0; i < 16; ++i) flakes.push_back({u8(i * 37 % 64), u8(i * 16)});

    const int room = render::kSnowMaxVertices + render::kSnowFlakeVertices;
    std::vector<mesh::DetailVertex> all(room);
    std::vector<mesh::DetailVertex> seen(room);
    // Looking down -z, tilted by `slope`, 45 degrees to each side.
    for (const float slope : {0.0f, 0.4f, -0.4f}) {
        render::SnowView view = viewAt(0.5, 65.0, 0.5);
        view.flakes = &flakes;
        const int n = render::buildSnow(scene.w(), view, all.data(), room);

        Frustum frustum;
        const auto plane = [&](int index, float x, float y, float z) {
            frustum.setPlane(index, Plane{x, y, z, -(x * 0.5f + y * 65.0f + z * 0.5f)});
        };
        plane(Frustum::kLeft, 1.0f, slope, -1.0f);
        plane(Frustum::kRight, -1.0f, slope, -1.0f);
        plane(Frustum::kBottom, 0.0f, 1.0f + slope, -0.7f + slope);
        plane(Frustum::kTop, 0.0f, -1.0f + slope, -0.7f - slope);
        plane(Frustum::kNear, 0.0f, slope, -1.0f);
        frustum.setPlane(Frustum::kFar, Plane{0.0f, 0.0f, 0.0f, 1.0f});
        view.frustum = &frustum;
        const int m = render::buildSnow(scene.w(), view, seen.data(), room);
        CHECK(m > 0 && m < n);

        std::set<std::tuple<int, int, int, int>> kept;
        for (int q = 0; q < m; q += 4) {
            const mesh::DetailVertex& v = seen[usize(q)];
            kept.insert({v.x, v.y, v.z, seen[usize(q) + 1].z});
        }
        for (int q = 0; q < n; q += 4) {
            const mesh::DetailVertex& v = all[usize(q)];
            if (all[usize(q) + 1].x - v.x > 100) continue;
            const float x = v.x / 1024.0f;
            const float y = v.y / 1024.0f + 65.0f;
            const float z = v.z / 1024.0f;
            if (frustum.testBox({x, y, z}, {x, y, z})) {
                CHECK(kept.count({v.x, v.y, v.z, all[usize(q) + 1].z}) == 1);
            }
        }
    }
}
