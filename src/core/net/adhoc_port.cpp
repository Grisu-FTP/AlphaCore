// A session's frames over an ad-hoc radio. See adhoc_port.hpp.

#include "core/net/adhoc_port.hpp"

#include <cstring>

namespace mc::net::adhoc {

void Port::openHost()
{
    close();
    side_ = Side::Host;
}

void Port::openGuest(const Mac& host, u32 join)
{
    close();
    side_ = Side::Guest;
    host_ = host;
    join_ = join;
    hostHeardMs_ = nowMs_;
}

void Port::close()
{
    side_ = Side::Closed;
    nodes_.clear();
    host_ = Mac{};
    join_ = 0;
    overflows_ = 0;
}

bool Port::send(u16 node, const u8* data, usize size)
{
    if (size > net::link::kMaxDatagram) {
        return false;
    }
    Mac to = host_;
    u32 join = join_;
    if (side_ == Side::Closed || (side_ == Side::Guest && node != net::link::kHostNode)
        || (side_ == Side::Host && !nodes_.find(node, &to, &join))) {
        return false;
    }
    putJoin(frame_, join);
    std::memcpy(frame_ + kJoinHeader, data, size);
    if (!wire_.send(to, frame_, size + kJoinHeader)) {
        ++overflows_;
    }
    return true;
}

bool Port::receive(u8* buffer, usize capacity, usize* size, u16* node)
{
    if (side_ == Side::Closed) {
        return false;
    }
    // A flood of other people's frames must not hold the game loop here.
    for (int i = 0; i < 64; ++i) {
        Mac from;
        const usize got = wire_.receive(&from, frame_, sizeof(frame_));
        if (got == 0) {
            return false;
        }
        const u32 join = joinOf(frame_, got);
        const usize body = got > kJoinHeader ? got - kJoinHeader : 0;
        if (join == 0 || body == 0 || body > capacity) {
            continue;
        }
        u16 at = 0;
        if (side_ == Side::Host) {
            at = nodes_.heard(from, join, nowMs_);
        } else if (from == host_ && join == join_) {
            at = net::link::kHostNode;
            hostHeardMs_ = nowMs_;
        }
        if (at == 0) {
            continue;
        }
        std::memcpy(buffer, frame_ + kJoinHeader, body);
        *size = body;
        *node = at;
        return true;
    }
    return false;
}

}  // namespace mc::net::adhoc
