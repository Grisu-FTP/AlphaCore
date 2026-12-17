#pragma once

// Who is playing on a console beside its first player, in split screen: what an
// online session tells AlphaComputer along with "I am still playing"
// (`ac::ClientKind::StillPlayingWith`), gathered by whichever half of a session
// runs the world.
//
// **A name and no identity.** Only the first player is logged in; the server
// counts the others and forgets them when they stop.

#include "core/net/link.hpp"

#include <string>

namespace mc::net {

struct Beside {
    std::string name;
    bool guest = false;  // on a local profile, see core/play/local_profiles.hpp
};

// Kept and refilled rather than made anew: it is gathered every frame, and a
// string that is assigned to keeps its memory.
struct BesideList {
    Beside who[link::kMaxSeats];
    int count = 0;

    void clear() { count = 0; }
    void add(const std::string& name, bool guest)
    {
        if (count < link::kMaxSeats) {
            who[count].name = name;
            who[count].guest = guest;
            ++count;
        }
    }
};

inline bool operator==(const BesideList& a, const BesideList& b)
{
    if (a.count != b.count) {
        return false;
    }
    for (int i = 0; i < a.count; ++i) {
        if (a.who[i].guest != b.who[i].guest || a.who[i].name != b.who[i].name) {
            return false;
        }
    }
    return true;
}

}  // namespace mc::net
