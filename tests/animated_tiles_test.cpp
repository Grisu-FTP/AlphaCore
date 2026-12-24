// The tiles that move are stepped by ticks and pushed only when they were.

#include "core/texture/animated_tiles.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/dev_art.hpp"
#include "framework.hpp"

#include <memory>
#include <vector>

using namespace mc;

TEST(no_ticks_push_no_tiles)
{
    const auto terrain = std::make_unique<texture::AnimatedTerrain>();
    int pushed = 0;
    const auto count = [&](int, const u8*, int) { ++pushed; };
    terrain->tick(0, count);
    CHECK_EQ(pushed, 0);
}

TEST(ticks_push_every_animated_tile_once_and_match_the_simulations)
{
    const auto terrain = std::make_unique<texture::AnimatedTerrain>();
    const auto flames = std::make_unique<texture::FlameAnimation>();
    const auto fluids = std::make_unique<texture::FluidAnimation>();
    flames->tick(3);
    fluids->tick(3);
    int fires = 0;
    int runs = 0;
    terrain->tick(3, [&](int tile, const u8* texels, int across) {
        for (int i = 0; i < texture::kFlameCount; ++i) {
            if (tile == flames->tile(i)) {
                ++fires;
                CHECK_EQ(across, 1);
                CHECK(std::vector<u8>(texels, texels + 1024)
                      == std::vector<u8>(flames->texels(i), flames->texels(i) + 1024));
            }
        }
        for (int i = 0; i < fluids->writeCount(); ++i) {
            if (tile == fluids->tile(i)) {
                ++runs;
                CHECK_EQ(across, fluids->across(i));
                CHECK(std::vector<u8>(texels, texels + 1024)
                      == std::vector<u8>(fluids->texels(i), fluids->texels(i) + 1024));
            }
        }
    });
    CHECK_EQ(fires, texture::kFlameCount);
    CHECK_EQ(runs, fluids->writeCount());
}

TEST(a_compass_reports_a_new_face_and_then_only_movement)
{
    const auto compass = std::make_unique<texture::AnimatedCompass>();
    if (compass->tile() < 0) {
        return;
    }
    std::vector<u8> items;
    texture::buildDevArtItems(&items);
    compass->setFace(items);
    CHECK(!compass->tick(0, 0, 0, 10.0, 10.0, 0.0f));
    CHECK(compass->tick(1, 0, 0, 10.0, 10.0, 0.0f));
    compass->tick(400, 0, 0, 10.0, 10.0, 0.0f);
    CHECK(!compass->tick(1, 0, 0, 10.0, 10.0, 0.0f));
    // The needle stands still and the face under it is new.
    compass->setFace(items);
    CHECK(compass->tick(1, 0, 0, 10.0, 10.0, 0.0f));
    // A sheet of the wrong size changes nothing.
    compass->setFace(std::vector<u8>(16));
    CHECK(!compass->tick(1, 0, 0, 10.0, 10.0, 0.0f));
}
