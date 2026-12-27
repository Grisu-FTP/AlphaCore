#pragma once

// **When a player's friends see them on AlphaComputer.** The console's answer, for a
// console on an account; a singleplayer world has one of its own beside it
// (`WorldSettings::showOnlineStatus`), which only counts while this one is `Show`.
//
// Only `Show` needs a login nobody is playing over. With the other two the game
// connects for its online screens and for nothing else.

#include "core/util/types.hpp"

#include <string_view>

namespace mc::settings {

enum class OnlineStatus : u8 {
    // From the title screen on.
    Show = 0,
    // While a session is hosted or joined over the internet. Hidden on the way there.
    PlayingOnline,
    // Never. The server is told to hide this console: `net::ac::Client::setShown`.
    Hidden,
};

inline constexpr int kOnlineStatusCount = 3;

// The word written to the settings file, as `onlinePrivacyToken` has it.
const char* onlineStatusToken(OnlineStatus status);
// False when the word is not one of the three; the caller keeps its default.
bool onlineStatusFromToken(std::string_view token, OnlineStatus* out);
// What the row draws.
const char* onlineStatusLabel(OnlineStatus status);

}  // namespace mc::settings
