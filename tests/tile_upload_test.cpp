// The fast uploads against the two functions that define where a texel goes.

#include "framework.hpp"

#include "core/mesh/cube_atlas.hpp"
#include "core/texture/tile_upload.hpp"
#include "core/texture/tiled.hpp"

#include <vector>

using namespace mc;

namespace {

std::vector<u8> noise(usize bytes)
{
    std::vector<u8> out(bytes);
    u32 state = 12345;
    for (u8& b : out) {
        state = state * 1664525u + 1013904223u;
        b = u8(state >> 24);
    }
    return out;
}

u32 word(const u8* p)
{
    return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3];
}

}  // namespace

TEST(a_whole_sheet_is_tiled_as_one_texel_at_a_time)
{
    const u32 sizes[][2] = {{256, 256}, {64, 32}, {16, 16}, {8, 8}, {128, 64}, {64, 256}};
    for (const auto& size : sizes) {
        const u32 w = size[0], h = size[1];
        const std::vector<u8> src = noise(usize(w) * h * 4);
        std::vector<u32> out(usize(w) * h, 0xDEADBEEFu);
        texture::tileSheetFlipped(src.data(), w, h, out.data());
        int wrong = 0;
        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x) {
                wrong += out[texture::tiledOffsetFlipped(x, y, w, h)]
                                 != word(&src[(usize(y) * w + x) * 4])
                             ? 1
                             : 0;
            }
        }
        CHECK_EQ(wrong, 0);
    }
}

TEST(the_cube_atlas_is_cut_as_one_texel_at_a_time)
{
    constexpr u32 kEdge = u32(mesh::kCubeAtlasEdge);
    constexpr u32 kRows = u32(mesh::kCubeSlotPixels);
    const std::vector<u8> src = noise(usize(256) * 256 * 4);
    std::vector<u32> out(usize(kEdge) * kRows);
    int wrong = 0;
    for (u32 top = 0; top < kEdge; top += kRows) {
        out.assign(out.size(), 0xDEADBEEFu);
        texture::tileCubeAtlasRows(src.data(), top, kRows, out.data());
        const u32 base = (kEdge - kRows - top) * kEdge;
        for (u32 y = top; y < top + kRows; ++y) {
            for (u32 x = 0; x < kEdge; ++x) {
                int ax = 0, ay = 0;
                const u32 want = mesh::cubeAtlasSource(int(x), int(y), &ax, &ay)
                                     ? word(&src[(usize(ay) * 256 + usize(ax)) * 4])
                                     : 0;
                wrong += out[texture::tiledOffsetFlipped(x, y, kEdge, kEdge) - base] != want
                             ? 1
                             : 0;
            }
        }
    }
    CHECK_EQ(wrong, 0);
}
