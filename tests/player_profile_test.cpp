// What a second local player brings along out of their own settings file, and
// what stays the first player's.

#include "core/io/posix_file_system.hpp"
#include "core/play/player_profile.hpp"
#include "framework.hpp"

#include <cstdio>
#include <cstring>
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

// They are online as the first player is, and still known from them.
TEST(a_guest_plays_under_the_first_players_identity)
{
    PlayerProfile first;
    const u8 id[16] = {4};
    first.user = UserRef::fromAccount(id);
    first.name = "Max";
    first.settings.skin = "file:max.png";
    PlayerProfile guest = guestProfile(300, "Anna", first);
    CHECK(!guest.canGoOnline());
    first.identity = "x";
    CHECK(!first.canGoOnline());
    first.identityKeyPath = "y";
    CHECK(first.canGoOnline());
    guest = guestProfile(300, "Anna", first);
    CHECK_EQ(guest.name, std::string("Anna"));
    CHECK_EQ(guest.identity, first.identity);
    CHECK(guest.canGoOnline());
    CHECK(guest.isGuest());
    CHECK(!first.isGuest());
    CHECK(guest.user != first.user);
    CHECK(guest.user != UserRef::guest(300 - 256));
    // Their own look and feel, which is nobody's.
    CHECK_EQ(guest.settings.skin, std::string());
}

// What a world keeps of a guest is found again by these bytes: they must never change.
TEST(a_guests_save_does_not_move)
{
    u8 two[16], other[16];
    userTag(UserRef::guest(2), "Max", two);
    const u8 expected[16] = {0x1a, 0xd1, 0x7d, 0x03, 0x6a, 0xa3, 0xea, 0xb3,
                            0x0f, 0x99, 0x9a, 0x34, 0x22, 0x79, 0x9c, 0xc9};
    CHECK(std::memcmp(two, expected, 16) == 0);
    userTag(UserRef::guest(258), "Max", other);
    CHECK(std::memcmp(two, other, 16) != 0);
}
