#pragma once

// A session's frames over an ad-hoc radio: the link layer's numbered nodes on one
// side, MAC addresses on the other, and the join number in front of every frame
// (adhoc_nodes.hpp) in between.
//
// The radio itself is a `Wire`, which the platform implements over its sockets and
// the tests over a pair of queues that lose things.

#include "core/net/adhoc_nodes.hpp"
#include "core/net/link.hpp"
#include "core/util/types.hpp"

namespace mc::net::adhoc {

class Wire {
public:
    virtual ~Wire() = default;
    // False when it could not be handed over; the frame is then simply lost.
    virtual bool send(const Mac& to, const u8* data, usize size) = 0;
    // The next frame waiting, or 0. Never blocks.
    virtual usize receive(Mac* from, u8* buffer, usize capacity) = 0;
};

class Port final : public net::link::Datagrams {
public:
    explicit Port(Wire& wire) : wire_(wire) {}

    // Whoever joins is a node.
    void openHost();
    // One node, the host, and everybody else is not heard. `join` is a number this
    // console has not used with that host before, and not 0.
    void openGuest(const Mac& host, u32 join);
    void close();

    // Once a frame, before anything is received: when a node was last heard.
    void setNow(u32 nowMs) { nowMs_ = nowMs; }
    // When the host was last heard, for a guest.
    u32 hostHeardMs() const { return hostHeardMs_; }
    // Frames the radio had no room for.
    u32 overflows() const { return overflows_; }

    // False for a node that has gone or joined again since.
    bool send(u16 node, const u8* data, usize size) override;
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override;

private:
    enum class Side : u8 { Closed, Host, Guest };

    Wire& wire_;
    Side side_ = Side::Closed;
    Nodes nodes_;
    Mac host_;
    u32 join_ = 0;
    u32 nowMs_ = 0;
    u32 hostHeardMs_ = 0;
    u32 overflows_ = 0;
    u8 frame_[kMaxFrame] = {};  // one at a time, and all on the main thread
};

}  // namespace mc::net::adhoc
