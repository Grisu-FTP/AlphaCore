// See painting_mesh.hpp. a method of another original class transcribed.

#include "core/render/painting_mesh.hpp"

#include "core/render/draw_budget.hpp"
#include "core/render/entity_units.hpp"
#include "core/util/math_helper.hpp"

namespace mc::render {
namespace {

// `glScalef(0.0625F, ...)` -- model units to blocks.
constexpr double kModelToBlock = 1.0 / 16.0;

// **Full brightness on all three channels.** `RenderPainting` sets no vertex
// colour; the light byte is what darkens a picture in a cellar.
constexpr u8 kPaintingShade = 255;

// The entity encoding (entity_units.hpp): 1/1024 of a block near the origin and
// coarser out to `kEntityReach`.
i16 toUnits(double blocks)
{
    return entityUnits(blocks);
}

// A fraction of the art sheet into the vertex's 1/16384 units. The art sheet is
// the whole texture for this pass, so a fraction is exactly a UV.
i16 artUv(float fraction)
{
    const float units = fraction * float(mesh::kUvUnitsPerAtlas);
    return i16(units >= 0.0f ? units + 0.5f : units - 0.5f);
}

// Where a painting stands and which way it faces.
struct Frame {
    double x, y, z;   // the canvas centre, relative to the mesh origin
    double ax, az;    // model +x in world, as (x, z)
    double zx, zz;    // model +z in world, as (x, z)
};

// **One cell's six faces, as indices.** A corner is one bit an axis -- 1 is x1,
// 2 is y1, 4 is the back -- and `u` and `v` index the cell's two UV lists, whose
// order these are.
enum : u8 { kArtLow, kArtHigh, kBackLow, kBackHigh, kBackMid, kUvCount };
struct CellVertex {
    u8 corner, u, v;
};
constexpr CellVertex kCell[24] = {
    // Front -- the picture.
    {1, kArtLow, kArtHigh}, {0, kArtHigh, kArtHigh}, {2, kArtHigh, kArtLow}, {3, kArtLow, kArtLow},
    // Back.
    {7, kBackLow, kBackLow}, {6, kBackHigh, kBackLow}, {4, kBackHigh, kBackHigh},
    {5, kBackLow, kBackHigh},
    // Top edge.
    {3, kBackLow, kBackMid}, {2, kBackHigh, kBackMid}, {6, kBackHigh, kBackMid},
    {7, kBackLow, kBackMid},
    // Bottom edge.
    {5, kBackLow, kBackMid}, {4, kBackHigh, kBackMid}, {0, kBackHigh, kBackMid},
    {1, kBackLow, kBackMid},
    // The two side edges, which sample a vertical line instead.
    {7, kBackMid, kBackLow}, {5, kBackMid, kBackHigh}, {1, kBackMid, kBackHigh},
    {3, kBackMid, kBackLow},
    {2, kBackMid, kBackLow}, {0, kBackMid, kBackHigh}, {4, kBackMid, kBackHigh},
    {6, kBackMid, kBackLow},
};

}  // namespace

int buildPaintings(const entity::PaintingSystem& system, double originX, double originY,
                   double originZ, mesh::DetailVertex* out, int max,
                   const EntityView* view)
{
    if (out == nullptr || max < 4) {
        return 0;
    }

    // Where a painting is relative to the origin, and whether it is drawn at
    // all. Shared by the nearest-first count and the build, which must agree.
    const auto place = [&](int index, double* rx, double* ry, double* rz) {
        const entity::Painting& p = system[index];
        if (!p.alive) {
            return false;
        }
        *rx = p.x - originX;
        *ry = p.y - originY;
        *rz = p.z - originZ;
        // `getAverageEdgeLength` of the box the art and the wall gave it.
        const double edge = ((p.box.maxX - p.box.minX) + (p.box.maxY - p.box.minY)
                             + (p.box.maxZ - p.box.minZ)) / 3.0;
        return withinEntityReach(*rx, *ry, *rz)
               && inRange(view, *rx, *ry, *rz, edge * 64.0)
               && canSee(view, *rx, *ry, *rz, 4.0);
    };
    const auto cost = [&](int index) {
        const entity::PaintingArt& art = system[index].artwork();
        return art.blocksWide() * art.blocksTall() * 6 * 4;
    };
    // **Nearest first** when the buffer cannot take them all -- the far end of
    // a long gallery goes, not whichever pictures sit late in the pool. See
    // draw_budget.hpp. The fast test is the worst case, sixteen cells each.
    DrawCutoff cutoff;
    if (system.count() * kPaintingMaxVertices > max) {
        cutoff.compute(system.count(), max, place, cost);
    }

    int written = 0;
    for (int index = 0; index < system.count(); ++index) {
        const entity::Painting& p = system[index];
        double rx = 0.0;
        double ry = 0.0;
        double rz = 0.0;
        if (!place(index, &rx, &ry, &rz) || !cutoff.admit(rx, ry, rz, cost(index))) {
            continue;
        }

        const entity::PaintingArt& art = p.artwork();
        const int cellsX = art.blocksWide();
        const int cellsY = art.blocksTall();
        if (written + cost(index) > max) {
            break;
        }

        // **The facing, as two axes rather than an angle.** `doRender` turns by
        // `rotationYaw`, which for a painting is `direction * 90`; writing the
        // four cases out is the same rotation with no trigonometry and no
        // question about which way positive goes. Model -Z is the front, so
        // these are chosen to put model -Z on the wall's outward face:
        //
        //   dir 0 faces -Z, 1 faces -X, 2 faces +Z, 3 faces +X.
        Frame frame{rx, ry, rz, 1.0, 0.0, 0.0, 1.0};
        switch (p.direction) {
            case 1:
                frame.ax = 0.0; frame.az = -1.0; frame.zx = 1.0; frame.zz = 0.0;
                break;
            case 2:
                frame.ax = -1.0; frame.az = 0.0; frame.zx = 0.0; frame.zz = -1.0;
                break;
            case 3:
                frame.ax = 0.0; frame.az = 1.0; frame.zx = -1.0; frame.zz = 0.0;
                break;
            default:
                break;
        }

        // the negative half of the model's x size and the negative half of
        // the model's y size, in model units.
        const float baseX = -float(art.width) / 2.0f;
        const float baseY = -float(art.height) / 2.0f;
        const float zFront = -0.5f;
        const float zBack = 0.5f;

        // The back-of-canvas tile, as fractions of the sheet.
        const float bu0 = float(kCanvasBackU) / float(kArtSheetEdge);
        const float bu1 = float(kCanvasBackU + kCanvasBackSize) / float(kArtSheetEdge);
        const float bv0 = float(kCanvasBackV) / float(kArtSheetEdge);
        const float bv1 = float(kCanvasBackV + kCanvasBackSize) / float(kArtSheetEdge);
        // The two degenerate lines the edges sample. `0.001953125F` is half a
        // texel of 256 and `0.7519531F` is `0.75` plus the same -- the original
        // takes the *middle* of the tile's first texel rather than its corner,
        // which is what stops an edge strip picking up the neighbouring tile.
        const float bvMid = bv0 + 0.5f / float(kArtSheetEdge);
        const float buMid = bu0 + 0.5f / float(kArtSheetEdge);

        // By `kBackLow` and the rest; the art's two are each cell's own.
        i16 us[kUvCount] = {0, 0, artUv(bu0), artUv(bu1), artUv(buMid)};
        i16 vs[kUvCount] = {0, 0, artUv(bv0), artUv(bv1), artUv(bvMid)};

        for (int i = 0; i < cellsX; ++i) {
            for (int j = 0; j < cellsY; ++j) {
                const float x1 = baseX + float((i + 1) * 16);
                const float x0 = baseX + float(i * 16);
                const float y1 = baseY + float((j + 1) * 16);
                const float y0 = baseY + float(j * 16);

                const u8 light = p.cellLight[(j < 4 ? j : 3) * 4 + (i < 4 ? i : 3)];

                // The art's rectangle for this cell. **u runs backwards against
                // x**, which is what makes the picture read the right way round
                // to somebody standing in front of it -- looking along +Z, the
                // viewer's right is -X.
                const float u1 = float(int(art.u) + int(art.width) - i * 16)
                                 / float(kArtSheetEdge);
                const float u0 = float(int(art.u) + int(art.width) - (i + 1) * 16)
                                 / float(kArtSheetEdge);
                const float v1 = float(int(art.v) + int(art.height) - j * 16)
                                 / float(kArtSheetEdge);
                const float v0 = float(int(art.v) + int(art.height) - (j + 1) * 16)
                                 / float(kArtSheetEdge);

                us[kArtLow] = artUv(u0);
                us[kArtHigh] = artUv(u1);
                vs[kArtLow] = artUv(v0);
                vs[kArtHigh] = artUv(v1);

                // The eight corners, in the painting's own model space and then
                // in the world's.
                i16 cornerX[8], cornerY[8], cornerZ[8];
                for (int c = 0; c < 8; ++c) {
                    const double bx = double((c & 1) != 0 ? x1 : x0) * kModelToBlock;
                    const double by = double((c & 2) != 0 ? y1 : y0) * kModelToBlock;
                    const double bz = double((c & 4) != 0 ? zBack : zFront) * kModelToBlock;
                    cornerX[c] = toUnits(frame.x + bx * frame.ax + bz * frame.zx);
                    cornerY[c] = toUnits(frame.y + by);
                    cornerZ[c] = toUnits(frame.z + bx * frame.az + bz * frame.zz);
                }

                for (const CellVertex& from : kCell) {
                    mesh::DetailVertex& v = out[written++];
                    v.x = cornerX[from.corner];
                    v.y = cornerY[from.corner];
                    v.z = cornerZ[from.corner];
                    v.face = 0;
                    v.u = us[from.u];
                    v.v = vs[from.v];
                    v.r = kPaintingShade;
                    v.g = kPaintingShade;
                    v.b = kPaintingShade;
                    v.light = light;
                }
            }
        }
    }
    return written;
}

}  // namespace mc::render
