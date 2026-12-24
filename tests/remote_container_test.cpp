// Which screen a click opens, and when: at once in a world of our own, after the host's
// answer on a guest, and a sentence when there will be none. The answer itself needs a
// host: see `a_guests_chest_opens_once_the_host_has_answered` in guest_rules_test.cpp.

#include "core/net/packet_channel.hpp"
#include "core/net/packets.hpp"
#include "core/play/remote_container.hpp"
#include "framework.hpp"

#include <vector>

using namespace mc;
using play::RemoteContainer;
using Action = play::RemoteContainer::Action;
using Kind = tick::TickWorld::ContainerKind;

namespace {

class SilentHost final : public net::PacketChannel {
public:
    void send(const net::Packet& packet) override { sent.push_back(int(packet.id)); }
    bool poll(Event*) override { return false; }
    State state() const override { return State::Playing; }
    u64 bytesIn() const override { return 0; }
    u64 bytesOut() const override { return 0; }
    u32 packetsIn() const override { return 0; }

    int count(int id) const
    {
        int n = 0;
        for (const int one : sent) {
            n += one == id ? 1 : 0;
        }
        return n;
    }
    std::vector<int> sent;
};

play::ContainerRequest at(Kind kind, i32 x)
{
    play::ContainerRequest request;
    request.open = true;
    request.kind = kind;
    request.x = x;
    request.y = 64;
    request.z = -3;
    return request;
}

}  // namespace

TEST(a_container_in_our_own_world_opens_at_once)
{
    RemoteContainer waiter;
    const RemoteContainer::Step chest = waiter.ask(at(Kind::Chest, 5), nullptr, 0);
    CHECK(chest.action == Action::OpenBlock);
    CHECK_EQ(chest.block.x, 5);
    CHECK_EQ(chest.block.z, -3);
    const RemoteContainer::Step cart = waiter.askCart(7, 0, nullptr, 0);
    CHECK(cart.action == Action::OpenCart);
    CHECK_EQ(cart.cart, 7u);
    CHECK(!waiter.waiting());
}

TEST(a_server_that_cannot_be_asked_is_said_and_a_workbench_needs_nobody)
{
    SilentHost host;
    play::NetPlay net(host);
    RemoteContainer waiter;
    CHECK(waiter.ask(at(Kind::Workbench, 1), &net, 0).action == Action::OpenBlock);
    const RemoteContainer::Step chest = waiter.ask(at(Kind::Chest, 1), &net, 0);
    CHECK(chest.action == Action::Say);
    CHECK(chest.message != nullptr);
    CHECK(waiter.askCart(7, 9, &net, 0).action == Action::Say);
    CHECK(!waiter.waiting());
    CHECK(host.sent.empty());
}

TEST(a_host_that_does_not_answer_is_given_five_seconds_by_the_clock)
{
    SilentHost host;
    play::NetPlay net(host);
    net.allowExtensions(true);
    RemoteContainer waiter;
    CHECK(waiter.ask(at(Kind::Furnace, 1), &net, 1000).action == Action::None);
    CHECK(waiter.waiting());
    CHECK_EQ(host.count(int(net::packet::TileOpen)), 1);
    // However many frames that is.
    for (int i = 0; i < 1000; ++i) {
        CHECK(waiter.wait(&net, 1000 + RemoteContainer::kAnswerMs).action == Action::None);
    }
    CHECK(waiter.wait(&net, 1001 + RemoteContainer::kAnswerMs).action == Action::Say);
    CHECK(!waiter.waiting());
    CHECK_EQ(host.count(int(net::packet::TileClose)), 1);
    CHECK(waiter.wait(&net, 99999).action == Action::None);
}

TEST(a_second_click_lets_go_of_the_first)
{
    SilentHost host;
    play::NetPlay net(host);
    net.allowExtensions(true);
    RemoteContainer waiter;
    waiter.ask(at(Kind::Chest, 1), &net, 0);
    CHECK(waiter.ask(at(Kind::Workbench, 2), &net, 10).action == Action::OpenBlock);
    CHECK(!waiter.waiting());
    CHECK_EQ(host.count(int(net::packet::TileClose)), 1);
    // The session went away under it.
    waiter.ask(at(Kind::Chest, 1), &net, 20);
    CHECK(waiter.wait(nullptr, 30).action == Action::None);
    CHECK(!waiter.waiting());
}
