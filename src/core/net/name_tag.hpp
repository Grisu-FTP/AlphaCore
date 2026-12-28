#pragma once

// The `#A456` AlphaComputer puts behind the name of somebody with no linked account
// (`Steve#A456`), and when a screen shows it: **only while two people in the session
// share the name in front of it**. Then it is drawn in a dim grey.
//
// For the eye only. The whole name is what crosses the wire and what saves go by.

#include "core/util/types.hpp"

#include <string>
#include <string_view>

namespace mc::net {

inline constexpr u8 kNameTagGrey = 0x80;
inline constexpr usize kNameTagBytes = 5;  // '#' and four digits

// `name` without its tag: all of it when it has none. The digits are upper case, as
// the server writes them.
inline std::string_view untagged(std::string_view name)
{
    if (name.size() <= kNameTagBytes || name[name.size() - kNameTagBytes] != '#') {
        return name;
    }
    for (const char c : name.substr(name.size() - kNameTagBytes + 1)) {
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
            return name;
        }
    }
    return name.substr(0, name.size() - kNameTagBytes);
}

// Two people a screen without tags could not tell apart.
inline bool sameButForTag(std::string_view a, std::string_view b)
{
    return a != b && untagged(a) == untagged(b);
}

// The names in a session. Kept and refilled rather than made anew: it is gathered
// every frame, and a string that is assigned to keeps its memory.
struct NameList {
    static constexpr int kMax = 16;

    std::string names[kMax];
    int count = 0;

    void clear() { count = 0; }
    void add(std::string_view name)
    {
        if (count < kMax) {
            names[count++].assign(name.data(), name.size());
        }
    }

    // `name` as a screen shows it beside these; it may be one of them.
    std::string_view shown(std::string_view name) const
    {
        for (int i = 0; i < count; ++i) {
            if (sameButForTag(name, names[i])) {
                return name;
            }
        }
        return untagged(name);
    }
};

}  // namespace mc::net
