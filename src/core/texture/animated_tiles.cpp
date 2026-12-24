// See animated_tiles.hpp.

#include "core/texture/animated_tiles.hpp"

#include "core/texture/atlas_image.hpp"

namespace mc::texture {

void AnimatedCompass::setFace(const std::vector<u8>& items)
{
    if (tile_ < 0 || items.size() != kAtlasBytes) {
        return;
    }
    u8 face[kAtlasTilePixels * kAtlasTilePixels * 4];
    readTile(items.data(), tile_, face);
    compass_.setBase(face);
}

bool AnimatedCompass::tick(int ticks, i32 spawnX, i32 spawnZ, double x, double z, float yaw)
{
    if (tile_ < 0) {
        return false;
    }
    bool moved = false;
    for (int i = 0; i < ticks; ++i) {
        MC_SECTION("app.fxCompass");
        moved = compass_.tick(spawnX, spawnZ, x, z, yaw) || moved;
    }
    return moved;
}

}  // namespace mc::texture
