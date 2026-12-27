#include "core/settings/online_status.hpp"

namespace mc::settings {

const char* onlineStatusToken(OnlineStatus status)
{
    switch (status) {
    case OnlineStatus::PlayingOnline: return "playing_online";
    case OnlineStatus::Hidden:        return "hidden";
    case OnlineStatus::Show:          break;
    }
    return "show";
}

bool onlineStatusFromToken(std::string_view token, OnlineStatus* out)
{
    for (int i = 0; i < kOnlineStatusCount; ++i) {
        if (token == onlineStatusToken(OnlineStatus(i))) {
            *out = OnlineStatus(i);
            return true;
        }
    }
    return false;
}

const char* onlineStatusLabel(OnlineStatus status)
{
    switch (status) {
    case OnlineStatus::PlayingOnline: return "Show only when Playing Online";
    case OnlineStatus::Hidden:        return "Show Offline";
    case OnlineStatus::Show:          break;
    }
    return "Show Status";
}

}  // namespace mc::settings
