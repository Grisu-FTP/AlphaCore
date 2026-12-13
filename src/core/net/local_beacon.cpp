// The beacon's bytes. See local_beacon.hpp.

#include "core/net/local_beacon.hpp"

#include "core/net/link.hpp"

#include <cstring>

namespace mc::net {

namespace {

constexpr u8 kMagic[4] = {'3', 'D', 'A', 'L'};
constexpr u8 kFlagPairing = 0x01;
constexpr usize kFixedSize = sizeof(kMagic) + 5;

static_assert(kFixedSize + 2 * (1 + kMaxLocalBeaconName) + 1 <= kMaxLocalBeacon,
              "a beacon with two full names must fit the smallest radio");

void putName(std::string_view name, std::vector<u8>* out)
{
    const std::string_view cut = clipUtf8(name, kMaxLocalBeaconName);
    out->push_back(u8(cut.size()));
    out->insert(out->end(), cut.begin(), cut.end());
}

bool takeName(const u8* data, usize size, usize* pos, std::string* out)
{
    if (*pos >= size) {
        return false;
    }
    const usize length = data[*pos];
    ++*pos;
    if (length > kMaxLocalBeaconName || size - *pos < length) {
        return false;
    }
    out->assign(reinterpret_cast<const char*>(data + *pos), length);
    *pos += length;
    return true;
}

}  // namespace

std::string_view clipUtf8(std::string_view text, usize limit)
{
    if (text.size() <= limit) {
        return text;
    }
    usize size = limit;
    while (size > 0 && (u8(text[size]) & 0xC0) == 0x80) {
        --size;
    }
    return text.substr(0, size);
}

void encodeLocalBeacon(const LocalBeacon& beacon, std::vector<u8>* out)
{
    out->clear();
    out->insert(out->end(), kMagic, kMagic + sizeof(kMagic));
    out->push_back(u8(link::kProtocol >> 8));
    out->push_back(u8(link::kProtocol));
    out->push_back(beacon.players);
    out->push_back(beacon.maxPlayers);
    out->push_back(u8(beacon.kind));
    putName(beacon.worldName, out);
    putName(beacon.hostName, out);
    if (beacon.pairing) {
        out->push_back(kFlagPairing);
    }
}

bool decodeLocalBeacon(const u8* data, usize size, LocalBeacon* out)
{
    if (size < kFixedSize || std::memcmp(data, kMagic, sizeof(kMagic)) != 0) {
        return false;
    }
    usize pos = sizeof(kMagic);
    const u16 protocol = u16(u16(data[pos]) << 8 | data[pos + 1]);
    pos += 2;
    out->compatible = protocol == link::kProtocol;
    out->players = data[pos++];
    out->maxPlayers = data[pos++];
    const u8 kind = data[pos++];
    out->kind = kind == u8(LocalKind::WorldOffer) ? LocalKind::WorldOffer
                : kind == u8(LocalKind::Pairing)  ? LocalKind::Pairing
                                                  : LocalKind::Session;
    out->pairing = false;
    if (!takeName(data, size, &pos, &out->worldName)
        || !takeName(data, size, &pos, &out->hostName)) {
        out->worldName.clear();
        out->hostName.clear();
        return true;
    }
    out->pairing = pos < size && (data[pos] & kFlagPairing) != 0;
    return true;
}

}  // namespace mc::net
