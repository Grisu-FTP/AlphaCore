#pragma once

// Whose save a guest plays, as AlphaComputer tells the host that is being
// introduced to them.
//
// **The host believes the server about this and never the guest.** A guest is
// another console running whatever it likes, so a name or an id it sends about
// itself would be enough to walk off with somebody else's pack. Over local
// wireless there is no server to ask; nothing is known, and the guest is kept by
// name as it always was.
//
// The ids are random and opaque -- AlphaComputer's docs/identity.md, "Save ids",
// says why a host is never shown the identity itself.

#include "core/util/types.hpp"

#include <cstring>

namespace mc::net {

inline constexpr usize kSaveIdSize = 16;

// The consoles one introduction may name. The server's own ceiling,
// `MAX_ACCOUNT_CONSOLES`.
inline constexpr int kMaxAccountConsoles = 16;

struct SaveId {
    u8 bytes[kSaveIdSize] = {};
};

inline bool operator==(const SaveId& a, const SaveId& b)
{
    return std::memcmp(a.bytes, b.bytes, kSaveIdSize) == 0;
}
inline bool operator!=(const SaveId& a, const SaveId& b) { return !(a == b); }

struct GuestIdentity {
    // False is "nobody vouched for them", and nothing below means anything.
    bool known = false;
    SaveId console;

    // The account this console is on, and every console on it -- this one
    // included.
    bool linked = false;
    SaveId account;
    int consoleCount = 0;
    SaveId consoles[kMaxAccountConsoles];
};

}  // namespace mc::net
