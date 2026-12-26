#include "framework.hpp"

#include "core/mesh/cube_atlas.hpp"
#include "core/mesh/mesher.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Snow layers in the cube stream, against the box the detail stream draws.
//
// The cube formats cannot hold an eighth of a block, so the height is in tables
// a shader reads: `cubeSeam` for the 12-byte vertex, `cubeKindBasis` for the
// 8-byte quad. Both expansions are written out here the way the shaders do them
// and have to land on the corners and the texels of the box.

using namespace mc;
using mesh::CubeFormat;
using mesh::MeshBuilder;
using world::ChunkColumn;

namespace {

constexpr world::BlockId kStone = 1;
constexpr world::BlockId kSnow = 78;

// x, y, z, then the tile's own u and v from 0 to 1.
using Corner = std::array<double, 5>;
struct Face {
    std::array<Corner, 4> corners;
    int shade;
};

mesh::MeshScratch& scratch()
{
    static mesh::MeshScratch instance;
    return instance;
}

void meshInto(MeshBuilder& out, const ChunkColumn& column)
{
    scratch().fill(mesh::ColumnNeighbourhood::isolated(column), 0);
    mesh::meshSection(scratch(), out);
}

std::vector<Face> boxFaces(const MeshBuilder& m)
{
    std::vector<Face> out;
    for (usize q = 0; q < m.detailQuadCount(); ++q) {
        const mesh::DetailVertex* v = m.detailVertices() + q * 4;
        Face f;
        for (usize c = 0; c < 4; ++c) {
            f.corners[c] = {v[c].x / 1024.0, v[c].y / 1024.0, v[c].z / 1024.0,
                            std::fmod(v[c].u / 1024.0, 1.0), std::fmod(v[c].v / 1024.0, 1.0)};
        }
        f.shade = v[0].r;
        out.push_back(f);
    }
    return out;
}

double inTile(int uv, int slot)
{
    return double(uv - slot * mesh::kCubeUvPerSlot - mesh::kCubeUvGutter) / mesh::kCubeUvPerTile;
}

// world.v.pica, without the growth, which depends on the view.
std::vector<Face> vertexFaces(const MeshBuilder& m, int slot)
{
    std::vector<Face> out;
    for (usize q = 0; q < m.quadCount(); ++q) {
        const mesh::WorldVertex* v = m.vertices() + q * 4;
        if (v[0].seam < mesh::kLayerTopSeam) continue;
        Face f;
        for (usize c = 0; c < 4; ++c) {
            f.corners[c] = {double(v[c].x), v[c].y + double(mesh::cubeSeam(v[c].seam).lift),
                            double(v[c].z), inTile(v[c].u, slot % mesh::kCubeSlotsPerEdge),
                            inTile(v[c].v, slot / mesh::kCubeSlotsPerEdge)};
        }
        f.shade = v[0].r;
        out.push_back(f);
    }
    return out;
}

// quad.v.pica and quad.g.pica.
std::vector<Face> quadFaces(const MeshBuilder& m)
{
    std::vector<Face> out;
    for (usize q = 0; q < m.quadCount(); ++q) {
        const mesh::QuadVertex& v = m.quads()[q];
        if (v.face < mesh::kFaceCount) continue;
        const mesh::CubeKindBasis b = mesh::cubeKindBasis(v.face);
        const double w = mesh::extentWidth(v.extent);
        const double h = mesh::extentHeight(v.extent);
        Face f;
        for (usize c = 0; c < 4; ++c) {
            const double i = mesh::kCornerIJ[c][0] * w;
            const double j = mesh::kCornerIJ[c][1] * h;
            const double tall = h * b.rise;
            const double v0 = (1.0 - b.uvSign) / 2.0 * tall;
            f.corners[c] = {v.x + b.base[0] + i * b.e1[0] + j * b.e2[0],
                            v.y + b.base[1] + i * b.e1[1] + j * b.e2[1],
                            v.z + b.base[2] + i * b.e1[2] + j * b.e2[2], i,
                            v0 + mesh::kCornerIJ[c][1] * b.uvSign * tall};
        }
        f.shade = int(b.shade * 255.0f + 0.5f);
        out.push_back(f);
    }
    return out;
}

bool sameFace(const Face& a, const Face& b)
{
    if (a.shade != b.shade) return false;
    for (usize c = 0; c < 4; ++c) {
        for (usize k = 0; k < 5; ++k) {
            // Texture coordinates only to the inset, an eighth of a texel a side.
            if (std::fabs(a.corners[c][k] - b.corners[c][k]) > (k < 3 ? 1e-6 : 0.02)) return false;
        }
    }
    return true;
}

bool sameFaces(std::vector<Face> a, const std::vector<Face>& b)
{
    if (a.size() != b.size()) return false;
    for (const Face& want : b) {
        const auto it =
            std::find_if(a.begin(), a.end(), [&](const Face& f) { return sameFace(f, want); });
        if (it == a.end()) return false;
        a.erase(it);
    }
    return true;
}

}  // namespace

TEST(a_snow_layer_in_the_cube_stream_is_the_box_the_detail_stream_drew)
{
    ChunkColumn column;
    column.setBlock(5, 3, 7, kStone);
    column.setBlock(5, 4, 7, kSnow);

    MeshBuilder box;
    meshInto(box, column);
    const std::vector<Face> want = boxFaces(box);
    CHECK_EQ(int(want.size()), 5);

    const int slot = mesh::cubeSlotOf(66);
    for (const CubeFormat format : {CubeFormat::Vertices, CubeFormat::Quads}) {
        MeshBuilder m;
        m.setCubeFormat(format);
        m.setSnowLayersInCubes(true);
        meshInto(m, column);
        CHECK_EQ(int(m.detailQuadCount()), 0);
        CHECK(sameFaces(format == CubeFormat::Quads ? quadFaces(m) : vertexFaces(m, slot), want));
    }
}

TEST(a_field_of_snow_merges_and_its_steps_do_not_merge_upwards)
{
    // Six by six, and a staircase whose sides stand over one another.
    ChunkColumn field;
    for (int x = 0; x < 6; ++x) {
        for (int z = 0; z < 6; ++z) {
            field.setBlock(x, 2, z, kStone);
            field.setBlock(x, 3, z, kSnow);
        }
    }
    MeshBuilder m;
    m.setCubeFormat(CubeFormat::Quads);
    m.setSnowLayersInCubes(true);
    meshInto(m, field);
    int tops = 0;
    int sides = 0;
    for (usize q = 0; q < m.quadCount(); ++q) {
        const mesh::QuadVertex& v = m.quads()[q];
        if (v.face == mesh::kLayerTopKind) ++tops;
        if (v.face >= mesh::kLayerSideKind) {
            ++sides;
            CHECK_EQ(mesh::extentHeight(v.extent), 1);
        }
    }
    CHECK_EQ(tops, 4);   // 36 cells in runs of 3 x 3
    CHECK_EQ(sides, 8);  // four edges of six

    ChunkColumn stacked;
    stacked.setBlock(4, 2, 4, kSnow);
    stacked.setBlock(4, 3, 4, kSnow);
    MeshBuilder s;
    s.setCubeFormat(CubeFormat::Quads);
    s.setSnowLayersInCubes(true);
    meshInto(s, stacked);
    sides = 0;
    for (usize q = 0; q < s.quadCount(); ++q) sides += s.quads()[q].face >= mesh::kLayerSideKind;
    CHECK_EQ(sides, 8);
}

TEST(a_layers_kinds_and_seams_name_their_face)
{
    for (int face = mesh::kFacePosY; face < mesh::kFaceCount; ++face) {
        CHECK_EQ(mesh::faceOfKind(mesh::layerKindOf(face)), face);
        for (int corner = 0; corner < 4; ++corner) {
            mesh::WorldVertex v{};
            v.seam = mesh::layerSeamOf(face, true, corner);
            CHECK(v.seam < mesh::kCubeSeamCount);
            CHECK_EQ(mesh::faceOf(v), face);
            const mesh::SeamDirection got = mesh::cubeSeam(v.seam).direction;
            const mesh::SeamDirection want = mesh::seamDirection(mesh::seamOf(face, true, corner));
            CHECK(got.x == want.x && got.y == want.y && got.z == want.z);
        }
    }
}
