// See tile_upload.hpp.

#include "core/texture/tile_upload.hpp"

#include "core/mesh/cube_atlas.hpp"
#include "core/texture/tiled.hpp"

#include <cstring>

namespace mc::texture {

namespace {

// Where the eight texels of a row of one 8x8 tile are, from the first.
constexpr u32 kAcross[8] = {
    spreadTileBits(0), spreadTileBits(1), spreadTileBits(2), spreadTileBits(3),
    spreadTileBits(4), spreadTileBits(5), spreadTileBits(6), spreadTileBits(7),
};

// R in the top byte and A in the bottom one, from R,G,B,A in memory.
inline u32 texelWord(const u8* p)
{
    u32 word;
    std::memcpy(&word, p, sizeof(word));
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    word = __builtin_bswap32(word);
#endif
    return word;
}

}  // namespace

void tileSheetFlipped(const u8* rgba, u32 width, u32 height, u32* out)
{
    for (u32 y = 0; y < height; ++y) {
        u32* row = out + tiledOffsetFlipped(0, y, width, height);
        for (u32 x = 0; x < width; x += 8) {
            for (u32 i = 0; i < 8; ++i) {
                row[kAcross[i]] = texelWord(rgba + i * 4);
            }
            rgba += 8 * 4;
            row += 64;
        }
    }
}

void tileCubeAtlasRows(const u8* atlas, u32 top, u32 rows, u32* out)
{
    constexpr u32 kEdge = u32(mesh::kCubeAtlasEdge);
    constexpr u32 kSlot = u32(mesh::kCubeSlotPixels);
    constexpr u32 kSlots = u32(mesh::kCubeSlotsPerEdge);
    constexpr u32 kTile = u32(mesh::kCubeTilePixels);
    constexpr u32 kTiles = u32(mesh::kAtlasTilesPerEdge);
    static_assert(kSlot % 8 == 0, "a slot has to be whole 8x8 tiles");

    u32 texelOf[kSlot];  // which byte of a tile's row each texel of a slot is
    for (u32 i = 0; i < kSlot; ++i) {
        texelOf[i] = u32(mesh::cubeSlotTexel(int(i))) * 4;
    }

    const u32 base = (kEdge - rows - top) * kEdge;
    for (u32 y = top; y < top + rows; ++y) {
        u32* row = out + (tiledOffsetFlipped(0, y, kEdge, kEdge) - base);
        const u32 inTile = u32(mesh::cubeSlotTexel(int(y % kSlot)));
        for (u32 s = 0; s < kSlots; ++s) {
            const u32 slot = (y / kSlot) * kSlots + s;
            const u8* source = nullptr;  // an unused slot stays transparent
            if (slot < u32(mesh::kCubeAtlas.slotCount)) {
                const u32 tile = u32(mesh::kCubeAtlas.tileOfSlot[slot]);
                source = atlas
                         + (((tile / kTiles) * kTile + inTile) * (kTiles * kTile)
                            + (tile % kTiles) * kTile)
                               * 4;
            }
            for (u32 x = 0; x < kSlot; x += 8) {
                for (u32 i = 0; i < 8; ++i) {
                    row[kAcross[i]] = source != nullptr ? texelWord(source + texelOf[x + i]) : 0;
                }
                row += 64;
            }
        }
    }
}

}  // namespace mc::texture
