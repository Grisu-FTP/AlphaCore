// What a second local player brings along out of their own settings file, and
// what stays the first player's.

#include "core/io/posix_file_system.hpp"
#include "core/play/player_profile.hpp"
#include "framework.hpp"

#include <cstdio>
#include <string>
#include <unistd.h>

using namespace mc;
using namespace mc::play;

TEST(a_user_reference_tells_people_apart)
{
    const u8 a[16] = {1}, b[16] = {2};
    CHECK(UserRef::fromAccount(a) == UserRef::fromAccount(a));
    CHECK(UserRef::fromAccount(a) != UserRef::fromAccount(b));
    CHECK(UserRef::guest(1) != UserRef::guest(2));
    CHECK(UserRef::guest(1) != UserRef{});
    CHECK_EQ(guestName(3), std::string("Guest 3"));
}

TEST(a_player_brings_their_own_settings)
{
    io::PosixFileSystem fs;
    const std::string path = "/tmp/alphacore_profile_" + std::to_string(::getpid()) + ".ini";
    settings::GameSettings file;
    file.lookSensitivity = 140;
    file.invertLook = true;
    file.swapSticks = true;
    file.mouseSensitivity = 60;
    file.mouseMode = settings::MouseMode::Right;
    file.skin = "file:anna.png";
    file.serverUrl = "https://example.org";
    file.accountHandle = "anna";
    CHECK(settings::saveSettings(fs, path.c_str(), file));

    PlayerProfile profile;
    CHECK(loadPlayerSettings(fs, path, &profile));
    std::remove(path.c_str());
    CHECK_EQ(profile.settings.lookSensitivity, 140);
    CHECK(profile.settings.invertLook);
    CHECK(profile.settings.swapSticks);
    CHECK_EQ(profile.settings.mouseSensitivity, 60);
    CHECK(profile.settings.mouseMode == settings::MouseMode::Right);
    CHECK_EQ(profile.settings.skin, std::string("file:anna.png"));
    CHECK_EQ(profile.settings.serverUrl, std::string("https://example.org"));
    CHECK_EQ(profile.settings.accountHandle, std::string("anna"));
}

TEST(somebody_who_never_played_has_the_defaults)
{
    io::PosixFileSystem fs;
    PlayerProfile profile;
    profile.settings.skin = "left over";
    CHECK(!loadPlayerSettings(fs, "/tmp/alphacore_no_such_profile.ini", &profile));
    CHECK_EQ(profile.settings.skin, std::string());
    CHECK_EQ(profile.settings.lookSensitivity, -1);
}

TEST(a_guest_cannot_go_online)
{
    PlayerProfile profile = guestProfile(2);
    CHECK_EQ(profile.name, std::string("Guest 2"));
    CHECK(!profile.canGoOnline());
    profile.identity = "x";
    CHECK(!profile.canGoOnline());
    profile.identityKeyPath = "y";
    CHECK(profile.canGoOnline());
}
