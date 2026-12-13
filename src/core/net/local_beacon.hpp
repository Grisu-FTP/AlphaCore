#pragma once

// What a host puts on the air about its session: the few bytes a scan in the
// same room can read before anybody joins.
//
// **The layout is 3DAlpha's**, byte for byte (its platform/ctr/local_link):
//
//   '3' 'D' 'A' 'L'   u16 protocol (big-endian)   u8 players   u8 maxPlayers
//   u8 kind   u8 length, world name   u8 length, host name
//
// and after it, only when there is something to say, one byte of flags that
// 3DAlpha neither writes nor reads.
//
// The radio under it is the platform's -- the 3DS's UDS, the Switch's LDN -- and
// those two cannot hear each other. What is shared is what the Join list shows.
//
// **Read as hostile.** Anything in range can put a beacon up, so a short or
// broken one is refused or loses its names; nothing here trusts a length.

#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::net {

// A world on its way to another console uses the same radio as a session, and a
// player looking for somebody to play with must not be shown one.
enum class LocalKind : u8 {
    Session = 0,
    WorldOffer = 1,
    // No world at all: a console that others connect to as its controllers.
    // See core/net/pad_link.hpp.
    Pairing = 2,
};

struct LocalBeacon {
    LocalKind kind = LocalKind::Session;
    std::string worldName;
    std::string hostName;
    u8 players = 0;
    u8 maxPlayers = 0;
    // **It takes consoles as controllers right now**, whichever kind it is.
    bool pairing = false;
    // Whether the host speaks this build's link protocol. Filled in by
    // `decode`; an incompatible session is still listed, so that the player is
    // told why it cannot be joined.
    bool compatible = false;
};

// The smallest beacon payload any of the radios has: UDS's 200 bytes. Names are
// cut so that an encoded beacon always fits.
inline constexpr usize kMaxLocalBeacon = 0xC8;
inline constexpr usize kMaxLocalBeaconName = 32;

// `text` cut to at most `limit` bytes, never through the middle of a UTF-8
// character.
std::string_view clipUtf8(std::string_view text, usize limit);

// Replaces `out` with the payload for this build's protocol.
void encodeLocalBeacon(const LocalBeacon& beacon, std::vector<u8>* out);

// False when the bytes are not a beacon of ours at all, which is how a scan
// tells another game's network from a session on a protocol this build does not
// speak. Names that did not survive the air come back empty.
bool decodeLocalBeacon(const u8* data, usize size, LocalBeacon* out);

}  // namespace mc::net
