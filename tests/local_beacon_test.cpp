// The local session's beacon: what it carries, and what it refuses.

#include "framework.hpp"

#include "core/net/link.hpp"
#include "core/net/local_beacon.hpp"

#include <string>
#include <vector>

using namespace mc;
using namespace mc::net;

namespace {

LocalBeacon sample()
{
    LocalBeacon beacon;
    beacon.worldName = "Hollow Hill";
    beacon.hostName = "Grisu";
    beacon.players = 2;
    beacon.maxPlayers = 4;
    return beacon;
}

}  // namespace

TEST(a_local_beacon_comes_back_as_it_was_sent)
{
    std::vector<u8> bytes;
    encodeLocalBeacon(sample(), &bytes);

    LocalBeacon out;
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(out.kind == LocalKind::Session);
    CHECK(out.worldName == "Hollow Hill");
    CHECK(out.hostName == "Grisu");
    CHECK(out.players == 2);
    CHECK(out.maxPlayers == 4);
    CHECK(out.compatible);
}

// 3DAlpha writes these same bytes itself; the layout must not drift from it.
TEST(a_local_beacon_has_3dalphas_layout)
{
    LocalBeacon beacon;
    beacon.kind = LocalKind::WorldOffer;
    beacon.worldName = "W";
    beacon.hostName = "Ho";
    beacon.players = 1;
    beacon.maxPlayers = 4;
    std::vector<u8> bytes;
    encodeLocalBeacon(beacon, &bytes);

    const std::vector<u8> expected = {'3', 'D', 'A', 'L', u8(link::kProtocol >> 8),
                                      u8(link::kProtocol), 1, 4, 1, 1, 'W', 2, 'H', 'o'};
    CHECK(bytes == expected);
}

TEST(a_local_beacon_on_another_protocol_is_listed_but_not_compatible)
{
    std::vector<u8> bytes;
    encodeLocalBeacon(sample(), &bytes);
    bytes[5] = u8(link::kProtocol + 1);

    LocalBeacon out;
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(!out.compatible);
    CHECK(out.worldName == "Hollow Hill");
}

TEST(long_names_in_a_local_beacon_are_cut_between_characters)
{
    LocalBeacon beacon = sample();
    // 31 bytes, then a two-byte character across the limit.
    beacon.worldName = std::string(31, 'a') + "\xC3\xA9" + "tail";
    beacon.hostName = std::string(200, 'b');
    std::vector<u8> bytes;
    encodeLocalBeacon(beacon, &bytes);
    CHECK(bytes.size() <= kMaxLocalBeacon);

    LocalBeacon out;
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(out.worldName == std::string(31, 'a'));
    CHECK(out.hostName == std::string(kMaxLocalBeaconName, 'b'));
}

TEST(somebody_elses_beacon_is_not_a_session)
{
    LocalBeacon out;
    const u8 other[] = {'l', 'i', 'b', 'n', 'x', ' ', 'l', 'd', 'n', 0, 0, 0};
    CHECK(!decodeLocalBeacon(other, sizeof(other), &out));
    CHECK(!decodeLocalBeacon(nullptr, 0, &out));
}

// Every shorter prefix is either refused or comes back nameless, and none of
// them reads past its end (the sanitizers are what check that half).
TEST(a_local_beacon_cut_short_never_reads_past_its_end)
{
    std::vector<u8> bytes;
    encodeLocalBeacon(sample(), &bytes);
    for (usize size = 0; size < bytes.size(); ++size) {
        const std::vector<u8> cut(bytes.begin(), bytes.begin() + std::ptrdiff_t(size));
        LocalBeacon out;
        if (decodeLocalBeacon(cut.data(), cut.size(), &out)) {
            CHECK(out.worldName.empty());
            CHECK(out.hostName.empty());
        }
    }
    // A length byte that promises more than any name may have.
    bytes[9] = 0xFF;
    LocalBeacon out;
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(out.worldName.empty());
}

TEST(a_console_that_takes_gamepads_says_so)
{
    LocalBeacon beacon;
    beacon.kind = LocalKind::Pairing;
    beacon.hostName = "Grisu";
    beacon.pairing = true;
    std::vector<u8> bytes;
    encodeLocalBeacon(beacon, &bytes);
    LocalBeacon out;
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(out.kind == LocalKind::Pairing);
    CHECK(out.pairing);
    CHECK(out.hostName == "Grisu");

    // A world that is hosted and takes them as well is still a world, and a
    // host without the flag writes the bytes it always did.
    beacon = sample();
    encodeLocalBeacon(beacon, &bytes);
    const usize plain = bytes.size();
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(!out.pairing);
    beacon.pairing = true;
    encodeLocalBeacon(beacon, &bytes);
    CHECK_EQ(bytes.size(), plain + 1);
    CHECK(decodeLocalBeacon(bytes.data(), bytes.size(), &out));
    CHECK(out.pairing);
    CHECK(out.kind == LocalKind::Session);
}
