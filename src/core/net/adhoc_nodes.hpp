#pragma once

// Who is who on an ad-hoc network that only knows MAC addresses.
//
// The link layer (core/net/link.hpp) speaks to numbered nodes, and a node number
// is never used twice in one session: a console that leaves and comes back is
// somebody new, with a sequence that starts again. The 3DS's and the Switch's
// radios hand such numbers out. Ad-hoc on a Vita delivers a frame and the MAC it
// came from, and nothing says that anybody joined or left.
//
// So every frame carries **four bytes more in front: the join it belongs to**, a
// number the guest picks when it joins. A MAC with a new number is a new node. The
// host answers with the same number, so a frame meant for the last session is not
// read into this one.
//
// Everything here is arithmetic on tables; the radio is the platform's.
//
// **Read as hostile.** Anything in range can send a frame. The tables are of a
// fixed size and nobody who is being heard from is thrown out for somebody new.

#include "core/net/link.hpp"
#include "core/net/local_beacon.hpp"
#include "core/net/session.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::net::adhoc {

struct Mac {
    u8 bytes[6] = {};
    bool operator==(const Mac& other) const;
    bool operator!=(const Mac& other) const { return !(*this == other); }
};

// In front of every frame of a session, big-endian. Never 0.
inline constexpr usize kJoinHeader = 4;
inline constexpr usize kMaxFrame = net::link::kMaxDatagram + kJoinHeader;

void putJoin(u8 out[kJoinHeader], u32 join);
// 0 for a frame too short to have one, or one that says 0.
u32 joinOf(const u8* frame, usize size);

// The host's table: which node a frame is from, and where a node is.
class Nodes {
public:
    // More than may play, so that a fourth guest is told the game is full.
    static constexpr int kMax = 8;
    // How long somebody may say nothing before their place can go to another. Longer
    // than the link waits for a guest that said it would be away.
    static constexpr u32 kSilenceMs = net::link::kMaxAwayMs + 5000;

    void clear();
    // The node this frame is from, a new one for a new join. 0 when there is no
    // place, or no join.
    u16 heard(const Mac& from, u32 join, u32 nowMs);
    // Where to send to `node`, and under which join. False once it is gone.
    bool find(u16 node, Mac* mac, u32* join) const;
    int count() const;

private:
    struct Entry {
        u16 node = 0;  // 0: free
        Mac mac;
        u32 join = 0;
        u32 heardMs = 0;
    };
    Entry entries_[kMax];
    u16 next_ = net::link::kHostNode + 1;
};

// The hosts a search has heard, each once, with the last beacon it sent.
class Games {
public:
    static constexpr int kMax = 16;

    struct Game {
        Mac host;
        LocalBeacon beacon;
        u32 heardMs = 0;
    };

    void clear();
    // False when the bytes are no beacon of ours, or there is no room.
    bool heard(const Mac& from, const u8* data, usize size, u32 nowMs);
    // Forgets the hosts that have said nothing for `silenceMs`.
    void expire(u32 nowMs, u32 silenceMs);
    const std::vector<Game>& all() const { return games_; }

private:
    std::vector<Game> games_;
};

}  // namespace mc::net::adhoc
