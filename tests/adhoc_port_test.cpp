// Two and three consoles in a session over a fake ad-hoc radio that loses and
// reorders frames: what one Vita cannot show.

#include "framework.hpp"

#include "core/net/adhoc_port.hpp"
#include "core/net/session.hpp"

#include <cstring>
#include <deque>
#include <vector>

using namespace mc;
using namespace mc::net;
using namespace mc::net::adhoc;
using namespace mc::net::link;

namespace {

struct Air {
    struct Frame {
        Mac from, to;
        std::vector<u8> bytes;
    };
    std::deque<Frame> frames;
    u32 seed = 1;
    int lossPercent = 0;

    u32 roll()
    {
        seed = seed * 1103515245u + 12345u;
        return seed >> 16 & 0x7FFF;
    }
};

struct Radio : Wire {
    Air& air;
    Mac self;
    Radio(Air& a, u8 last) : air(a) { self.bytes[5] = last; }

    bool send(const Mac& to, const u8* data, usize size) override
    {
        if (int(air.roll() % 100) < air.lossPercent) {
            return true;  // lost, and nobody is told
        }
        Air::Frame frame{self, to, std::vector<u8>(data, data + size)};
        if (air.roll() % 8 == 0) {
            air.frames.push_front(frame);
        } else {
            air.frames.push_back(frame);
        }
        return true;
    }

    usize receive(Mac* from, u8* buffer, usize capacity) override
    {
        for (usize i = 0; i < air.frames.size(); ++i) {
            if (air.frames[i].to == self) {
                const Air::Frame frame = air.frames[i];
                air.frames.erase(air.frames.begin() + long(i));
                if (frame.bytes.size() > capacity) {
                    return 0;
                }
                *from = frame.from;
                std::memcpy(buffer, frame.bytes.data(), frame.bytes.size());
                return frame.bytes.size();
            }
        }
        return 0;
    }
};

struct HostEnd {
    Radio radio;
    Port port{radio};
    HostSession session;
    explicit HostEnd(Air& air) : radio(air, 1)
    {
        port.openHost();
        session.open("World", "Host", GeneratorId{}, 0, nullptr);
    }
    void step(u32 now)
    {
        port.setNow(now);
        session.pump(now, port);
    }
};

struct GuestEnd {
    Radio radio;
    Port port{radio};
    GuestSession session;
    GuestEnd(Air& air, u8 mac, const Mac& host, u32 join, const char* name, u32 now)
        : radio(air, mac)
    {
        port.setNow(now);
        port.openGuest(host, join);
        session.join(name, GeneratorId{}, now, nullptr);
    }
    void step(u32 now)
    {
        port.setNow(now);
        session.pump(now, port);
    }
};

}  // namespace

TEST(guests_join_and_stay_over_an_adhoc_radio_that_loses_a_fifth)
{
    Air air;
    air.lossPercent = 20;
    HostEnd host(air);
    GuestEnd one(air, 2, host.radio.self, 11, "One", 0);
    GuestEnd two(air, 3, host.radio.self, 11, "Two", 0);  // the same number, another MAC
    for (u32 now = 0; now < 30000; now += 16) {
        host.step(now);
        one.step(now);
        two.step(now);
    }
    CHECK(one.session.state() == GuestSession::State::Playing);
    CHECK(two.session.state() == GuestSession::State::Playing);
    CHECK_EQ(host.session.guestCount(), 2);
    CHECK_EQ(one.session.players().size(), usize(3));
    CHECK(one.port.hostHeardMs() > 25000);
}

TEST(a_console_that_drops_out_and_joins_again_is_somebody_new)
{
    Air air;
    air.lossPercent = 5;
    HostEnd host(air);
    u32 now = 0;
    {
        GuestEnd first(air, 2, host.radio.self, 1, "Guest", 0);
        for (; now < 3000; now += 16) {
            host.step(now);
            first.step(now);
        }
        CHECK(first.session.state() == GuestSession::State::Playing);
        // ...and goes without a word, before any timeout has run.
    }
    GuestEnd again(air, 2, host.radio.self, 2, "Guest", now);
    for (const u32 until = now + 5000; now < until; now += 16) {
        host.step(now);
        again.step(now);
    }
    CHECK(again.session.state() == GuestSession::State::Playing);
    CHECK_EQ(host.session.guestCount(), 1);
}

TEST(an_adhoc_guest_hears_nobody_but_its_host)
{
    Air air;
    Radio host(air, 1), stranger(air, 9), mine(air, 2);
    Port port(mine);
    port.openGuest(host.self, 5);
    u8 frame[kJoinHeader + 3] = {0, 0, 0, 5, 'a', 'b', 'c'};
    stranger.send(mine.self, frame, sizeof(frame));
    u8 buffer[link::kMaxDatagram];
    usize size = 0;
    u16 node = 0;
    CHECK(!port.receive(buffer, sizeof(buffer), &size, &node));

    frame[3] = 4;  // the host, but an earlier session's
    host.send(mine.self, frame, sizeof(frame));
    CHECK(!port.receive(buffer, sizeof(buffer), &size, &node));

    frame[3] = 5;
    host.send(mine.self, frame, sizeof(frame));
    CHECK(port.receive(buffer, sizeof(buffer), &size, &node));
    CHECK_EQ(size, usize(3));
    CHECK_EQ(node, link::kHostNode);

    CHECK(!port.send(3, buffer, 1));
    std::vector<u8> big(link::kMaxDatagram);
    CHECK(port.send(link::kHostNode, big.data(), big.size()));
    CHECK(!port.send(link::kHostNode, big.data(), big.size() + 1));
    port.close();
    CHECK(!port.send(link::kHostNode, buffer, 1));
}
