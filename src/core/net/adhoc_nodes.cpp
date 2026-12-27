// Nodes and games on an ad-hoc network. See adhoc_nodes.hpp.

#include "core/net/adhoc_nodes.hpp"

namespace mc::net::adhoc {

bool Mac::operator==(const Mac& other) const
{
    for (int i = 0; i < 6; ++i) {
        if (bytes[i] != other.bytes[i]) {
            return false;
        }
    }
    return true;
}

void putJoin(u8 out[kJoinHeader], u32 join)
{
    out[0] = u8(join >> 24);
    out[1] = u8(join >> 16);
    out[2] = u8(join >> 8);
    out[3] = u8(join);
}

u32 joinOf(const u8* frame, usize size)
{
    if (size < kJoinHeader) {
        return 0;
    }
    return u32(frame[0]) << 24 | u32(frame[1]) << 16 | u32(frame[2]) << 8 | u32(frame[3]);
}

void Nodes::clear()
{
    for (Entry& entry : entries_) {
        entry = Entry{};
    }
    next_ = net::link::kHostNode + 1;
}

u16 Nodes::heard(const Mac& from, u32 join, u32 nowMs)
{
    if (join == 0) {
        return 0;
    }
    Entry* place = nullptr;
    for (Entry& entry : entries_) {
        if (entry.node != 0 && entry.mac == from) {
            if (entry.join == join) {
                entry.heardMs = nowMs;
                return entry.node;
            }
            place = &entry;  // the same console, joining again
            break;
        }
    }
    for (Entry& entry : entries_) {
        if (place != nullptr) {
            break;
        }
        if (entry.node == 0) {
            place = &entry;
        }
    }
    if (place == nullptr) {
        // Whoever has been silent longest, if that is long enough.
        u32 longest = kSilenceMs;
        for (Entry& entry : entries_) {
            const u32 silent = nowMs - entry.heardMs;
            if (silent >= longest) {
                longest = silent;
                place = &entry;
            }
        }
    }
    if (place == nullptr) {
        return 0;
    }
    place->node = next_;
    place->mac = from;
    place->join = join;
    place->heardMs = nowMs;
    // Round past 0 and the host's own, after sixty-five thousand of them.
    next_ = next_ == 0xFFFF ? u16(net::link::kHostNode + 1) : u16(next_ + 1);
    return place->node;
}

bool Nodes::find(u16 node, Mac* mac, u32* join) const
{
    for (const Entry& entry : entries_) {
        if (node != 0 && entry.node == node) {
            *mac = entry.mac;
            *join = entry.join;
            return true;
        }
    }
    return false;
}

int Nodes::count() const
{
    int count = 0;
    for (const Entry& entry : entries_) {
        count += entry.node != 0 ? 1 : 0;
    }
    return count;
}

void Games::clear()
{
    games_.clear();
}

bool Games::heard(const Mac& from, const u8* data, usize size, u32 nowMs)
{
    LocalBeacon beacon;
    if (!decodeLocalBeacon(data, size, &beacon)) {
        return false;
    }
    for (Game& game : games_) {
        if (game.host == from) {
            game.beacon = beacon;
            game.heardMs = nowMs;
            return true;
        }
    }
    if (games_.size() >= usize(kMax)) {
        return false;
    }
    games_.push_back(Game{from, beacon, nowMs});
    return true;
}

void Games::expire(u32 nowMs, u32 silenceMs)
{
    for (usize i = games_.size(); i-- > 0;) {
        if (nowMs - games_[i].heardMs >= silenceMs) {
            games_.erase(games_.begin() + long(i));
        }
    }
}

}  // namespace mc::net::adhoc
