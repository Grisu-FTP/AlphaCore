#include "core/play/player_profile.hpp"

#include <cstring>

namespace mc::play {

UserRef UserRef::guest(int number)
{
    UserRef ref;
    ref.kind = Kind::Guest;
    ref.number = u8(number);
    return ref;
}

UserRef UserRef::fromAccount(const u8* id16)
{
    UserRef ref;
    ref.kind = Kind::Account;
    std::memcpy(ref.account, id16, sizeof(ref.account));
    return ref;
}

bool UserRef::operator==(const UserRef& o) const
{
    return kind == o.kind && number == o.number
           && std::memcmp(account, o.account, sizeof(account)) == 0;
}

std::string guestName(int number)
{
    return "Guest " + std::to_string(number);
}

PlayerSettings playerSettingsOf(const settings::GameSettings& settings)
{
    PlayerSettings own;
    own.lookSensitivity = settings.lookSensitivity;
    own.invertLook = settings.invertLook;
    own.swapSticks = settings.swapSticks;
    own.mouseMode = settings.mouseMode;
    own.mouseSensitivity = settings.mouseSensitivity;
    own.skin = settings.skin;
    own.serverUrl = settings.serverUrl;
    own.onlinePrivacy = settings.onlinePrivacy;
    own.accountHandle = settings.accountHandle;
    own.accountName = settings.accountName;
    return own;
}

PlayerProfile guestProfile(int number)
{
    PlayerProfile profile;
    profile.user = UserRef::guest(number);
    profile.name = guestName(number);
    return profile;
}

bool loadPlayerSettings(io::FileSystem& fs, const std::string& path, PlayerProfile* profile)
{
    settings::GameSettings file;
    const bool found = settings::loadSettings(fs, path.c_str(), &file);
    profile->settings = playerSettingsOf(file);
    return found;
}

}  // namespace mc::play
