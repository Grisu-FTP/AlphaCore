#pragma once

// **Who a local player is**, for a console that several people play on at once.
//
// The first player is the one the console started the game for, and everything
// global is theirs: the render distance, the texture pack, the volumes. A player
// beside them brings only what is about *them* -- how their stick and mouse
// feel, their skin, and who they are online -- read out of the settings file
// they have on this console as a first player.
//
// A guest -- one of the console's local profiles (core/play/local_profiles.hpp) --
// has no such file and nobody to be online. They play with the defaults and **under
// the first player's identity**, and everything that has to know them from the first
// player asks `isGuest`.

#include "core/io/file_system.hpp"
#include "core/settings/settings_file.hpp"
#include "core/util/types.hpp"

#include <string>

namespace mc::play {

// A name for a user that costs nothing to copy or compare: one of the guests, which
// are the local profiles, or one of the console's accounts under whatever 16 bytes the port knows it by.
struct UserRef {
    enum class Kind : u8 { None, Guest, Account };

    Kind kind = Kind::None;
    u16 number = 0;  // a guest's, from 1: `LocalProfile::number`
    u8 account[16] = {};

    static UserRef guest(int number);
    static UserRef fromAccount(const u8* id16);

    // Somebody beside the first player with no identity of their own.
    bool isGuest() const { return kind == Kind::Guest; }

    bool operator==(const UserRef& o) const;
    bool operator!=(const UserRef& o) const { return !(*this == o); }
};

// **A user in 16 bytes that say nothing about them**, for the save a world keeps of
// an extra player: the account's id hashed, so another console never learns it, or
// the guest's number on the console called `console`, which has nothing better.
void userTag(const UserRef& user, const std::string& console, u8 out[16]);

// "Guest 2": what a premade profile is called until somebody names it.
std::string guestName(int number);

// **The part of `GameSettings` that is one player's own.** Same names, same
// meanings and same "not chosen yet" values as there.
struct PlayerSettings {
    int lookSensitivity = -1;
    bool invertLook = false;
    bool swapSticks = false;
    settings::MouseMode mouseMode = settings::MouseMode::Off;
    int mouseSensitivity = -1;
    std::string skin;
    // Online: where they connect, and the account the server last said this is.
    std::string serverUrl;
    settings::OnlinePrivacy onlinePrivacy = settings::OnlinePrivacy::CodeOnly;
    std::string accountHandle;
    std::string accountName;
};

PlayerSettings playerSettingsOf(const settings::GameSettings& settings);

struct PlayerProfile {
    UserRef user;
    std::string name;
    PlayerSettings settings;
    // As `OnlinePlatform` gives them for the first player. **A guest's are the first
    // player's**: they are online as far as that player is, over the login that is
    // already there. Never log a guest in by it: an identity is one login's.
    std::string identity;
    std::string identityKeyPath;

    bool isGuest() const { return user.isGuest(); }
    bool canGoOnline() const { return !identity.empty() && !identityKeyPath.empty(); }
};

// The local profile `number`, called `name`, beside `first`.
PlayerProfile guestProfile(int number, const std::string& name, const PlayerProfile& first);

// Fills `profile->settings` from a user's own settings file. False when they have
// none, which leaves the defaults: they have never started the game themselves.
bool loadPlayerSettings(io::FileSystem& fs, const std::string& path, PlayerProfile* profile);

}  // namespace mc::play
