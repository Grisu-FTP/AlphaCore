// The overlay's arithmetic: the vignette, the pickup pop, the splash and the
// pose of the figure in the inventory -- and the voice a new sound takes.

#include "framework.hpp"

#include "core/audio/voice_pick.hpp"
#include "core/gui/overlay_effects.hpp"
#include "core/gui/player_doll.hpp"
#include "core/texture/splash_text.hpp"

#include <cmath>

using namespace mc;

namespace {

bool near(float a, float b, float tolerance = 1.0e-4f)
{
    return std::fabs(a - b) <= tolerance;
}

}  // namespace

TEST(the_vignette_follows_the_dark_a_hundredth_a_frame)
{
    gui::VignetteLevel level;
    // Out of the dark first: `prevVignetteBrightness` starts at 1.
    CHECK(near(level.step(1.0f), 0.99f));
    CHECK(near(level.step(1.0f), 0.9801f));
    for (int i = 0; i < 2000; ++i) {
        level.step(0.25f);
    }
    CHECK(near(level.level(), 0.75f, 1.0e-3f));
    // Brighter than full is still full.
    for (int i = 0; i < 2000; ++i) {
        level.step(3.0f);
    }
    CHECK(level.level() >= 0.0f && level.level() < 1.0e-3f);
    CHECK(near(level.step(0.0f), 0.01f, 1.0e-3f));
    level.reset();
    CHECK(level.level() == 1.0f);
}

TEST(a_picked_up_stack_pops_and_settles)
{
    // Five ticks to go: f = 2, half as wide and half as tall again, standing on
    // the point (8, 12) into the cell.
    const gui::IconRect full = gui::pickupPop(100.0f, 50.0f, 5, 0.0f);
    CHECK(near(full.w, 8.0f) && near(full.h, 24.0f));
    CHECK(near(full.x, 104.0f) && near(full.y, 44.0f));
    const gui::IconRect rest = gui::pickupPop(100.0f, 50.0f, 0, 0.5f);
    CHECK(rest.x == 100.0f && rest.y == 50.0f && rest.w == 16.0f && rest.h == 16.0f);
    // The last tick runs out inside itself.
    CHECK(gui::pickupPop(0.0f, 0.0f, 1, 1.0f).w == 16.0f);
}

TEST(the_figure_turns_its_head_twice_as_far_as_its_body)
{
    const gui::DollPose pose = gui::poseTowards(40.0f, -40.0f);
    const float turn = std::atan(1.0f) * 20.0f;
    CHECK(near(pose.bodyYaw, turn));
    CHECK(near(pose.bodyYaw + pose.headYaw, 2.0f * turn));
    CHECK(near(pose.headPitch, -turn));
    CHECK(near(pose.tilt, turn));
    const gui::DollPose ahead = gui::poseTowards(0.0f, 0.0f);
    CHECK(ahead.bodyYaw == 0.0f && ahead.headYaw == 0.0f && ahead.headPitch == 0.0f);
}

TEST(a_splash_is_picked_from_the_list_and_pulses)
{
    CHECK(texture::pickSplash({}, 1) == nullptr);
    const std::vector<std::string> list = {"a", "b", "c"};
    bool seen[3] = {};
    for (i64 seed = 0; seed < 200; ++seed) {
        const std::string* splash = texture::pickSplash(list, seed);
        CHECK(splash >= &list[0] && splash <= &list[2]);
        seen[splash - &list[0]] = true;
    }
    CHECK(seen[0] && seen[1] && seen[2]);
    // 1.8 at rest and 1.7 a quarter of a second in, over text that fits exactly.
    CHECK(near(texture::splashScale(0, 68), 1.8f));
    CHECK(near(texture::splashScale(250, 68), 1.7f));
    CHECK(near(texture::splashScale(1000, 168), 0.9f));
}

TEST(a_new_sound_takes_a_free_voice_or_the_one_nearest_its_end)
{
    CHECK_EQ(audio::pickVoice(nullptr, 0), -1);
    audio::VoiceUse voices[3] = {{true, 0.2f}, {true, 0.9f}, {true, 0.5f}};
    CHECK_EQ(audio::pickVoice(voices, 3), 1);
    voices[2].playing = false;
    CHECK_EQ(audio::pickVoice(voices, 3), 2);
}
