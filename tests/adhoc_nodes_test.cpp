#include "framework.hpp"

#include "core/net/adhoc_nodes.hpp"

#include <vector>

using namespace mc;
using namespace mc::net;
using namespace mc::net::adhoc;

namespace {

Mac mac(u8 last)
{
    Mac m;
    m.bytes[0] = 0x02;
    m.bytes[5] = last;
    return m;
}

std::vector<u8> beaconOf(const char* world, int players)
{
    LocalBeacon beacon;
    beacon.worldName = world;
    beacon.hostName = "host";
    beacon.players = u8(players);
    beacon.maxPlayers = 4;
    std::vector<u8> bytes;
    encodeLocalBeacon(beacon, &bytes);
    return bytes;
}

}  // namespace

TEST(an_adhoc_frame_says_its_join_first)
{
    u8 frame[kJoinHeader];
    putJoin(frame, 0x01020304u);
    CHECK_EQ(int(frame[0]), 1);
    CHECK_EQ(int(frame[3]), 4);
    CHECK_EQ(joinOf(frame, sizeof(frame)), 0x01020304u);
    CHECK_EQ(joinOf(frame, 3), 0u);
    CHECK(kMaxFrame <= 1444);  // what one PDP datagram holds
}

TEST(an_adhoc_guest_keeps_its_node_and_a_new_join_gets_a_new_one)
{
    Nodes nodes;
    const u16 first = nodes.heard(mac(1), 7, 0);
    CHECK(first > link::kHostNode);
    CHECK_EQ(nodes.heard(mac(1), 7, 100), first);
    const u16 other = nodes.heard(mac(2), 7, 100);
    CHECK(other != first);

    const u16 again = nodes.heard(mac(1), 8, 200);
    CHECK(again != first);
    CHECK(again != other);
    CHECK_EQ(nodes.count(), 2);

    Mac at;
    u32 join = 0;
    CHECK(!nodes.find(first, &at, &join));  // the host sees that one gone
    CHECK(nodes.find(again, &at, &join));
    CHECK(at == mac(1));
    CHECK_EQ(join, 8u);
    CHECK(!nodes.find(0, &at, &join));
    CHECK_EQ(int(nodes.heard(mac(3), 0, 200)), 0);
}

TEST(a_full_adhoc_table_only_gives_up_the_long_silent)
{
    Nodes nodes;
    for (int i = 0; i < Nodes::kMax; ++i) {
        CHECK(nodes.heard(mac(u8(i + 1)), 1, u32(i)) != 0);
    }
    CHECK_EQ(int(nodes.heard(mac(100), 1, 1000)), 0);
    // Number one is heard from, so number two is the one that is given up.
    const u16 one = nodes.heard(mac(1), 1, 5000);
    const u16 two = nodes.heard(mac(2), 1, 1);
    CHECK_EQ(int(nodes.heard(mac(100), 1, Nodes::kSilenceMs)), 0);
    CHECK(nodes.heard(mac(100), 1, Nodes::kSilenceMs + 1) != 0);
    Mac at;
    u32 join = 0;
    CHECK(nodes.find(one, &at, &join));
    CHECK(!nodes.find(two, &at, &join));
}

TEST(an_adhoc_search_lists_each_host_once_and_forgets_the_silent)
{
    Games games;
    const std::vector<u8> one = beaconOf("one", 1);
    const std::vector<u8> more = beaconOf("one", 3);
    CHECK(games.heard(mac(1), one.data(), one.size(), 0));
    CHECK(games.heard(mac(1), more.data(), more.size(), 500));
    CHECK(games.heard(mac(2), one.data(), one.size(), 600));
    const u8 junk[] = {1, 2, 3};
    CHECK(!games.heard(mac(3), junk, sizeof(junk), 600));
    CHECK_EQ(games.all().size(), usize(2));
    CHECK_EQ(int(games.all()[0].beacon.players), 3);

    games.expire(2600, 2050);
    CHECK_EQ(games.all().size(), usize(1));
    CHECK(games.all()[0].host == mac(2));

    for (int i = 0; i < 40; ++i) {
        games.heard(mac(u8(10 + i)), one.data(), one.size(), 2600);
    }
    CHECK_EQ(games.all().size(), usize(Games::kMax));
}
