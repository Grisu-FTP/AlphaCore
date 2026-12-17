#include "core/play/player_profile.hpp"

#include "core/util/sha512.hpp"

#include <cstring>

namespace mc::play {

UserRef UserRef::guest(int number)
{
    UserRef ref;
    ref.kind = Kind::Guest;
    ref.number = u16(number);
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

void userTag(const UserRef& user, const std::string& console, u8 out[16])
{
    std::string text = "AlphaCore user ";
    if (user.kind == UserRef::Kind::Account) {
        text += "account ";
        text.append(reinterpret_cast<const char*>(user.account), sizeof(user.account));
    } else {
        text += "guest ";
        text += std::to_string(int(user.number));
        text += ' ';
        text += console;
    }
    u8 digest[util::kSha512DigestSize];
    util::sha512(reinterpret_cast<const u8*>(text.data()), text.size(), digest);
    std::memcpy(out, digest, 16);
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

PlayerProfile guestProfile(int number, const std::string& name, const PlayerProfile& first)
{
    PlayerProfile profile;
    profile.user = UserRef::guest(number);
    profile.name = name;
    profile.identity = first.identity;
    profile.identityKeyPath = first.identityKeyPath;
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
