// What a gamepad's screen is sent: the view, the GUI, its textures and the world,
// over a radio that loses and reorders.

#include "framework.hpp"

#include "core/net/pad_screen.hpp"

#include <cmath>
#include <deque>
#include <limits>
#include <vector>

using namespace mc;
using namespace mc::net;
using namespace mc::net::pad;

namespace {

constexpr u16 kHostNode = 1, kPadNode = 5;

struct Frame {
    u16 node;
    std::vector<u8> bytes;
};

struct Room {
    struct Ear : link::Datagrams {
        Room* room = nullptr;
        u16 self = 0;
        std::deque<Frame> inbox;
        bool send(u16, const u8* data, usize size) override
        {
            room->dice = room->dice * 1664525u + 1013904223u;
            if (room->dropEvery > 0 && (room->dice >> 16) % u32(room->dropEvery) == 0) {
                return true;
            }
            auto& to = self == kHostNode ? room->pad.inbox : room->hostEar.inbox;
            Frame f{self, std::vector<u8>(data, data + size)};
            // Now and then one overtakes the one before it.
            if (room->reorder && !to.empty() && (room->dice >> 8) % 5 == 0) {
                to.insert(to.end() - 1, std::move(f));
            } else {
                to.push_back(std::move(f));
            }
            return true;
        }
        bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
        {
            if (inbox.empty() || inbox.front().bytes.size() > capacity) {
                return false;
            }
            std::copy(inbox.front().bytes.begin(), inbox.front().bytes.end(), buffer);
            *size = inbox.front().bytes.size();
            *node = inbox.front().node;
            inbox.pop_front();
            return true;
        }
    };

    Ear hostEar, pad;
    ScreenHost host;
    ScreenClient client;
    u32 now = 1000;
    u32 dice = 7;
    int dropEvery = 0;
    bool reorder = false;

    Room()
    {
        hostEar.room = pad.room = this;
        hostEar.self = kHostNode;
        pad.self = kPadNode;
    }
    void step(u32 ms = 16)
    {
        now += ms;
        host.pump(now, hostEar);
        u8 bytes[kMaxScreenDatagram];
        usize size = 0;
        u16 node = 0;
        while (pad.receive(bytes, sizeof(bytes), &size, &node)) {
            client.receive(bytes, size, now, now * 1000);
        }
        client.pump(now, pad, kHostNode);
    }
    void run(int steps)
    {
        for (int i = 0; i < steps; ++i) {
            step();
        }
    }
};

UiFrame someUi(int quads, u16 texture, u16 serial)
{
    UiFrame f;
    f.width = 426;
    f.height = 240;
    f.scale = 3;
    f.originX = 1;
    f.deviceWidth = 1280;
    f.deviceHeight = 720;
    f.textures.push_back({texture, serial});
    f.batches.push_back({0, 2, u16(quads / 2)});
    f.batches.push_back({0, 0, u16(quads - quads / 2)});
    f.dollBefore = 1;
    f.panorama = 0xBEEF;
    for (int i = 0; i < quads * 4; ++i) {
        mesh::DetailVertex v{};
        v.x = i16(i * 37);
        v.y = i16(-i * 5);
        v.u = i16(i % 4 * 128);
        v.v = 16384;
        v.r = 255;
        v.g = u8(i);
        v.light = 0xFF;
        f.vertices.push_back(v);
    }
    return f;
}

bool same(const UiFrame& a, const UiFrame& b)
{
    if (a.width != b.width || a.height != b.height || a.scale != b.scale
        || a.originX != b.originX || a.deviceWidth != b.deviceWidth
        || a.kind != b.kind || a.dollBefore != b.dollBefore || a.panorama != b.panorama || a.textures.size() != b.textures.size()
        || a.batches.size() != b.batches.size() || a.vertices.size() != b.vertices.size()) {
        return false;
    }
    for (usize i = 0; i < a.batches.size(); ++i) {
        if (a.batches[i].blend != b.batches[i].blend || a.batches[i].quads != b.batches[i].quads) {
            return false;
        }
    }
    for (usize i = 0; i < a.vertices.size(); ++i) {
        const mesh::DetailVertex &p = a.vertices[i], &q = b.vertices[i];
        if (p.x != q.x || p.y != q.y || p.u != q.u || p.v != q.v || p.r != q.r || p.g != q.g
            || p.light != q.light) {
            return false;
        }
    }
    return true;
}

FrameBytes pack(const UiFrame& frame)
{
    std::vector<u8> scratch, out;
    return packUi(frame, &scratch, &out) ? std::make_shared<const std::vector<u8>>(out) : nullptr;
}

UiImage someImage(int side, u8 seed)
{
    UiImage image;
    image.width = image.height = side;
    image.rgba.resize(usize(side) * usize(side) * 4);
    u32 dice = seed;
    for (u8& b : image.rgba) {
        dice = dice * 1664525u + 1013904223u;
        b = u8(dice >> 24);
    }
    return image;
}

FrameBytes packed(const UiImage& now, const UiImage* before)
{
    std::vector<u8> scratch, out;
    packImage(now, before, &scratch, &out);
    return std::make_shared<const std::vector<u8>>(out);
}

ViewState viewAt(double x, u32 stampUs)
{
    ViewState v;
    v.stampUs = stampUs;
    v.camera.x = x;
    v.camera.yaw = 10.0f;
    return v;
}

}  // namespace

TEST(a_view_survives_the_wire)
{
    ViewState v;
    v.stampUs = 0xFFFFFF00u;
    v.camera.x = -1234567.25;
    v.camera.yaw = 400.5f;
    v.camera.bobTilt = 0.25f;
    v.camera.fovDegrees = 60.0f;
    v.thirdPerson = v.paused = v.burning = true;
    v.worldTime = i64(1) << 40;
    v.partial = 0.75f;
    v.handShown = true;
    v.handItem = 278;
    v.handSwing = 0.5f;
    v.selected = true;
    v.selection = AABB{1, 2, 3, 4, 5, 6};
    v.crack = 9;
    v.crackX = -7;
    v.crackY = 127;
    v.underwater = true;
    v.waterLight = 0x41;
    v.insideTile = 33;
    v.doll = true;
    v.dollX = -4;
    v.dollHeadPitch = -20.0f;
    v.dollArmour[2] = 3;
    std::vector<u8> bytes;
    encode(v, &bytes);
    CHECK(bytes.size() < 300);
    ViewState got;
    CHECK(decode(bytes.data(), bytes.size(), &got));
    CHECK_EQ(got.stampUs, v.stampUs);
    CHECK_EQ(got.camera.x, v.camera.x);
    CHECK_EQ(got.camera.yaw, v.camera.yaw);
    CHECK_EQ(got.camera.bobTilt, v.camera.bobTilt);
    CHECK(got.thirdPerson && got.paused && got.burning && got.underwater && got.selected);
    CHECK_EQ(got.worldTime, v.worldTime);
    CHECK_EQ(got.handItem, 278);
    CHECK_EQ(got.selection.maxZ, 6.0);
    CHECK_EQ(got.crack, 9);
    CHECK_EQ(got.crackX, -7);
    CHECK_EQ(int(got.waterLight), 0x41);
    CHECK_EQ(got.insideTile, 33);
    CHECK_EQ(int(got.dollX), -4);
    CHECK_EQ(int(got.dollArmour[2]), 3);
    CHECK_EQ(int(got.dollArmour[0]), -1);
    for (usize cut = 0; cut < bytes.size(); ++cut) {
        CHECK(!decode(bytes.data(), cut, &got));
    }
    v.camera.x = std::numeric_limits<double>::quiet_NaN();
    encode(v, &bytes);
    CHECK(!decode(bytes.data(), bytes.size(), &got));
}

// Both consoles draw sixty a second, and the samples come at whatever point of
// this one's frame they come.
TEST(a_walk_seen_through_late_samples_is_still_a_walk)
{
    ViewPath path;
    const u32 ahead = 0xFFFF0000u;  // the host's clock, about to wrap
    double before = 0.0;
    u32 dice = 3;
    for (int i = 0; i < 300; ++i) {
        const u32 host = u32(i) * 16667u;
        dice = dice * 1664525u + 1013904223u;
        const u32 late = (dice >> 16) % 9000;
        path.add(viewAt(double(i) * 0.1, ahead + host), host + 4000 + late);
        const double x = path.camera(host + 14000).x;
        if (i > 10) {
            const double step = x - before;
            CHECK(step > 0.06 && step < 0.14);
            CHECK(std::fabs(x - double(i) * 0.1) < 0.2);
        }
        before = x;
    }
    // Nothing comes any more: it runs on for a moment and then stands still.
    const u32 last = 299u * 16667u;
    const double x = path.camera(last + 500000).x;
    CHECK(x < 299 * 0.1 + 0.16);
    CHECK_EQ(path.camera(last + 900000).x, x);
}

// The camera goes round a player who turns, and the body in its middle stays there.
TEST(a_body_seen_from_behind_keeps_its_place_before_the_camera)
{
    ViewPath path;
    for (int i = 0; i < 30; ++i) {
        const float yaw = float(i) * 3.0f;
        const double turn = double(yaw) * 3.14159265358979 / 180.0;
        ViewState v = viewAt(0.0, u32(i) * 16667u);
        v.thirdPerson = true;
        v.feetX = double(i) * 0.4;  // in flight
        v.camera.x = v.feetX + 4.0 * std::sin(turn);
        v.camera.z = -4.0 * std::cos(turn);
        v.camera.yaw = v.headYaw = yaw;
        std::vector<u8> bytes;
        encode(v, &bytes);
        ViewState got;
        CHECK(decode(bytes.data(), bytes.size(), &got));
        CHECK(!decode(bytes.data(), bytes.size() - 1, &got));
        path.add(got, u32(i) * 16667u);
        if (i < 2) {
            continue;
        }
        for (const u32 later : {0u, 9000u, 16000u, 24000u}) {
            const ViewState at = path.at(u32(i) * 16667u + later);
            const double seen = double(at.camera.yaw) * 3.14159265358979 / 180.0;
            CHECK(std::fabs(at.camera.x - at.feetX - 4.0 * std::sin(seen)) < 0.03);
            CHECK(std::fabs(at.camera.z - at.feetZ + 4.0 * std::cos(seen)) < 0.03);
            CHECK(std::fabs(at.headYaw - at.camera.yaw) < 0.01f);
        }
    }
}

TEST(a_teleport_is_not_walked_and_a_turn_goes_the_short_way)
{
    ViewPath path;
    path.add(viewAt(0.0, 0), 0);
    path.add(viewAt(500.0, 16667), 16667);
    CHECK_EQ(path.camera(16667).x, 500.0);

    path.reset();
    ViewState a = viewAt(0.0, 0), b = viewAt(0.0, 20000);
    a.camera.yaw = 350.0f;
    b.camera.yaw = 10.0f;
    path.add(a, 0);
    path.add(b, 20000);
    const float yaw = path.camera(18000).yaw;  // half way
    CHECK(yaw > 359.0f && yaw < 361.0f);
    // One that was overtaken changes nothing.
    path.add(viewAt(9.0, 10000), 21000);
    CHECK_EQ(path.newest().camera.x, 0.0);
}

TEST(a_gui_is_packed_small_and_comes_back_the_same)
{
    const UiFrame frame = someUi(300, 9, 4);
    const FrameBytes bytes = pack(frame);
    CHECK(bytes != nullptr);
    CHECK(bytes->size() < 1200);
    std::vector<u8> scratch;
    UiFrame got;
    CHECK(unpackUi(bytes->data(), bytes->size(), &scratch, &got));
    CHECK(same(frame, got));
    CHECK_EQ(int(got.textures[0].id), 9);
    CHECK_EQ(int(got.textures[0].serial), 4);

    UiFrame empty;
    empty.width = empty.height = empty.deviceWidth = empty.deviceHeight = 1;
    const FrameBytes nothing = pack(empty);
    CHECK(unpackUi(nothing->data(), nothing->size(), &scratch, &got));
    CHECK(got.vertices.empty());
}

TEST(a_broken_gui_is_refused)
{
    std::vector<u8> scratch;
    UiFrame got;
    const FrameBytes good = pack(someUi(20, 1, 1));
    for (usize cut = 0; cut < good->size(); cut += 7) {
        CHECK(!unpackUi(good->data(), cut, &scratch, &got));
    }
    UiFrame bad = someUi(20, 1, 1);
    bad.batches[0].quads = 900;  // more than there are
    CHECK(!unpackUi(pack(bad)->data(), pack(bad)->size(), &scratch, &got));
    bad = someUi(20, 1, 1);
    bad.batches[1].texture = 5;
    CHECK(!unpackUi(pack(bad)->data(), pack(bad)->size(), &scratch, &got));
    bad = someUi(20, 1, 1);
    bad.dollBefore = 9;
    CHECK(!unpackUi(pack(bad)->data(), pack(bad)->size(), &scratch, &got));
    bad = someUi(20, 1, 1);
    bad.kind = UiKind(9);
    CHECK(!unpackUi(pack(bad)->data(), pack(bad)->size(), &scratch, &got));
    CHECK(pack(someUi(kMaxUiQuads + 1, 1, 1)) == nullptr);
}

TEST(a_skins_page_carries_its_rows_and_a_bad_one_is_refused)
{
    UiFrame frame = someUi(20, 3, 1);
    frame.kind = UiKind::Skins;
    frame.textures.push_back({77, 5});  // the sheet: no batch draws from it
    frame.preview.sheet = 1;
    frame.preview.cursor = 6;
    frame.preview.first = 2;
    frame.preview.pages = {4, kUiNoSheet, 0, 31};
    std::vector<u8> scratch;
    UiFrame got;
    CHECK(unpackUi(pack(frame)->data(), pack(frame)->size(), &scratch, &got));
    CHECK(same(frame, got));
    CHECK(got.kind == UiKind::Skins);
    CHECK_EQ(int(got.textures.size()), 2);
    CHECK_EQ(int(got.textures[1].id), 77);
    CHECK_EQ(int(got.preview.sheet), 1);
    CHECK_EQ(int(got.preview.cursor), 6);
    CHECK_EQ(int(got.preview.first), 2);
    CHECK(got.preview.pages == frame.preview.pages);

    // Any other kind leaves it off the wire, and what comes back has none.
    frame.kind = UiKind::Page;
    CHECK(unpackUi(pack(frame)->data(), pack(frame)->size(), &scratch, &got));
    CHECK_EQ(int(got.preview.sheet), int(kUiNoSheet));
    CHECK(got.preview.pages.empty());

    frame.kind = UiKind::Packs;
    frame.preview.sheet = 2;  // past the textures
    CHECK(!unpackUi(pack(frame)->data(), pack(frame)->size(), &scratch, &got));
    frame.preview.sheet = 0;
    frame.preview.pages.assign(usize(kMaxUiPreviewPages) + 1, 0);
    CHECK(pack(frame) == nullptr);
    frame.preview.pages.clear();
    const FrameBytes good = pack(frame);
    for (usize cut = 0; cut < good->size(); cut += 5) {
        CHECK(!unpackUi(good->data(), cut, &scratch, &got));
    }
}

TEST(a_gui_waits_for_its_texture_and_a_change_to_it_is_small)
{
    Room room;
    const u16 screen = room.host.begin(0, kPadNode);
    room.client.follow(screen, 0, room.now);
    const u32 none = room.client.uiSerial();

    room.host.setUi(0, pack(someUi(10, 3, 1)), room.now);
    room.run(10);
    CHECK_EQ(room.client.uiSerial(), none);

    UiImage first = someImage(128, 1);
    room.host.setTexture(3, 1, 128, 128, packed(first, nullptr), 0, nullptr);
    room.run(60);
    CHECK(room.client.uiSerial() != none);
    CHECK(same(room.client.ui(), someUi(10, 3, 1)));
    u16 id = 0;
    const UiImage* image = nullptr;
    CHECK(room.client.takeTexture(&id, &image));
    CHECK_EQ(int(id), 3);
    CHECK(image->rgba == first.rgba);
    CHECK(!room.client.takeTexture(&id, &image));

    UiImage second = first;
    second.rgba[1000] ^= 0x55;
    const FrameBytes change = packed(second, &first);
    // Of 64 KB. How few depends on the zlib: 93 bytes from zlib-ng, 316 from the
    // original at the same level.
    CHECK(change->size() < 1024);
    room.host.setTexture(3, 2, 128, 128, packed(second, nullptr), 1, change);
    room.host.setUi(0, pack(someUi(12, 3, 2)), room.now);
    room.run(6);
    CHECK(room.client.takeTexture(&id, &image));
    CHECK(image->rgba == second.rgba);
    CHECK(same(room.client.ui(), someUi(12, 3, 2)));

    // Somebody who comes later has never had the first, and gets all of it.
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    room.run(60);
    CHECK(room.client.takeTexture(&id, &image));
    CHECK(image->rgba == second.rgba);
    CHECK(same(room.client.ui(), someUi(12, 3, 2)));
}

// A compass in an open inventory while the player walks: another picture of the
// icons every few frames, each longer on its way than the next takes to come.
TEST(a_gui_whose_texture_never_rests_is_shown_all_the_same)
{
    Room room;
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    const u32 before = room.client.uiSerial();
    for (int i = 1; i <= 40; ++i) {
        const UiImage sheet = someImage(160, u32(i));
        room.host.setTexture(3, u16(i), 160, 160, packed(sheet, nullptr), 0, nullptr);
        room.host.setUi(0, pack(someUi(10, 3, u16(i))), room.now);
        room.run(3);
    }
    CHECK(room.client.uiSerial() - before >= 5u);
    // ...and it ends on the last one.
    room.run(60);
    CHECK_EQ(int(room.client.ui().textures[0].serial), 40);
}

TEST(gamepads_side_by_side_may_show_different_guis)
{
    Room room;
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    UiImage sheet = someImage(16, 1);
    room.host.setTexture(3, 1, 16, 16, packed(sheet, nullptr), 0, nullptr);
    room.host.setUi(0, pack(someUi(10, 3, 1)), room.now);
    room.run(30);
    CHECK(same(room.client.ui(), someUi(10, 3, 1)));

    // Nothing of the other yet: the old one stays.
    room.host.setPicture(0, 1);
    room.run(10);
    CHECK(same(room.client.ui(), someUi(10, 3, 1)));
    UiFrame page = someUi(14, 3, 1);
    page.kind = UiKind::MapFocused;
    room.host.setUi(1, pack(page), room.now);
    room.run(10);
    CHECK(same(room.client.ui(), page));

    // The first is none of its business now, until it is again.
    room.host.setUi(0, pack(someUi(18, 3, 1)), room.now);
    room.run(10);
    CHECK(same(room.client.ui(), page));
    room.host.setPicture(0, 0);
    room.run(10);
    CHECK(same(room.client.ui(), someUi(18, 3, 1)));

    room.host.setUi(0, nullptr, room.now);
    room.host.setPicture(0, 7);
    room.run(10);
    CHECK(same(room.client.ui(), someUi(18, 3, 1)));
}

TEST(everything_arrives_over_a_bad_radio)
{
    for (u32 seed = 1; seed < 12; ++seed) {
        Room room;
        room.dice = seed;
        room.dropEvery = 5;
        room.reorder = true;
        const u16 screen = room.host.begin(2, kPadNode);
        const u8 world = room.host.beginWorld(2);
        room.client.follow(screen, world, room.now);
        std::vector<u8> bytes(200000);
        for (usize i = 0; i < bytes.size(); ++i) {
            bytes[i] = u8(i * 7 + i / 1000);
        }
        UiImage before = someImage(64, 1);
        room.host.setTexture(8, 1, 64, 64, packed(before, nullptr), 0, nullptr);
        usize sent = 0;
        for (int i = 0; i < 1500; ++i) {
            while (sent < bytes.size()) {
                const usize take = std::min(usize(1024), bytes.size() - sent);
                if (!room.host.sendWorld(2, bytes.data() + sent, take)) {
                    break;
                }
                sent += take;
            }
            if (i % 40 == 0 && i < 400) {
                UiImage after = before;
                after.rgba[usize(i)] ^= 0xFF;
                const u16 serial = u16(2 + i / 40);
                room.host.setTexture(8, serial, 64, 64, packed(after, nullptr), u16(serial - 1),
                                     packed(after, &before));
                room.host.setUi(0, pack(someUi(5 + i / 40, 8, serial)), room.now);
                before = after;
            }
            room.host.setView(2, viewAt(double(i), room.now * 1000));
            room.step();
        }
        CHECK(room.client.worldBytes() == bytes);
        CHECK(same(room.client.ui(), someUi(14, 8, 11)));
        u16 id = 0;
        const UiImage* image = nullptr;
        CHECK(room.client.takeTexture(&id, &image));
        CHECK(image->rgba == before.rgba);
        CHECK(room.client.view().newest().camera.x > 1490.0);
    }
}

// **What the plain acknowledgements would not give**: this end says nothing of
// its own, and a window a half second is ninety kilobytes a second.
TEST(a_world_crosses_at_the_rate_the_radio_has)
{
    Room room;
    const u16 screen = room.host.begin(0, kPadNode);
    room.client.follow(screen, room.host.beginWorld(0), room.now);
    const std::vector<u8> block(1024, 5);
    usize sent = 0;
    for (int i = 0; i < 60; ++i) {
        while (room.host.sendWorld(0, block.data(), block.size())) {
            sent += block.size();
        }
        room.step();
    }
    CHECK(room.client.worldBytes().size() > 700000);
    CHECK(sent >= room.client.worldBytes().size());
}

TEST(another_world_starts_from_nothing_and_the_last_one_is_not_mixed_in)
{
    Room room;
    const u16 screen = room.host.begin(1, kPadNode);
    const u8 first = room.host.beginWorld(1);
    const std::vector<u8> one(1000, 1), two(1000, 2);
    for (int i = 0; i < 10; ++i) {
        CHECK(room.host.sendWorld(1, one.data(), one.size()));
    }
    room.host.pump(room.now, room.hostEar);  // on the air
    const u8 second = room.host.beginWorld(1);
    CHECK(first != second && second != 0);
    room.client.follow(screen, second, room.now);
    CHECK(room.host.sendWorld(1, two.data(), two.size()));
    room.run(40);
    CHECK(room.client.worldBytes() == two);

    // A screen that ended sends nothing, and takes nothing.
    room.host.end(1);
    CHECK(!room.host.active(1));
    CHECK(!room.host.sendWorld(1, two.data(), two.size()));
    CHECK_EQ(int(room.host.beginWorld(1)), 0);
    CHECK_EQ(int(room.host.begin(9, kPadNode)), 0);
    room.run(3);
}

TEST(what_is_not_for_this_screen_is_dropped)
{
    ScreenClient client;
    const u8 junk[40] = {4, 0, 9, 1, 1, 0, 0};
    client.receive(junk, sizeof(junk), 0, 0);  // no screen yet
    client.follow(9, 1, 0);
    for (usize size = 0; size < sizeof(junk); ++size) {
        for (u8 channel = 0; channel < 8; ++channel) {
            u8 bytes[40];
            std::copy(junk, junk + 40, bytes);
            bytes[0] = channel;
            client.receive(bytes, size, 0, 0);
        }
    }
    CHECK(client.worldBytes().empty());
    CHECK(!client.view().any());
}

namespace {

// The tiles of a world nobody has seen: each its own size and its own bytes.
struct Table {
    FrameBytes tiles[kPanoramaTiles];

    explicit Table(int seed)
    {
        for (int i = 0; i < kPanoramaTiles; ++i) {
            tiles[i] = std::make_shared<const std::vector<u8>>(usize(3000 + 700 * i),
                                                               u8(seed * 16 + i));
        }
    }
    bool arrived(const PanoramaWorld* got) const
    {
        for (int i = 0; got != nullptr && i < kPanoramaTiles; ++i) {
            if (got->tiles[i] == nullptr || *got->tiles[i] != *tiles[i]) {
                return false;
            }
        }
        return got != nullptr;
    }
};

}  // namespace

TEST(a_panorama_follows_the_cursor_and_is_sent_once)
{
    Room room;
    room.dropEvery = 9;
    room.reorder = true;
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    room.host.setPicture(0, 3);
    const Table one(1), two(2);

    // Not to somebody who is shown something else.
    room.host.setPanorama(1, 10, one.tiles);
    room.run(40);
    CHECK(room.client.panorama(10) == nullptr);

    // The tiles as they are read, and the rest later.
    FrameBytes some[kPanoramaTiles];
    some[4] = one.tiles[4];
    room.host.setPanorama(3, 10, some);
    room.run(40);
    CHECK(room.client.panorama(10) != nullptr);
    CHECK(room.client.panorama(10)->tiles[4] != nullptr);
    CHECK(room.client.panorama(10)->tiles[0] == nullptr);
    room.host.setPanorama(3, 10, one.tiles);
    room.run(100);
    CHECK(one.arrived(room.client.panorama(10)));

    // A texture in the middle of it does not get mixed in.
    room.host.setPanorama(3, 11, two.tiles);
    room.step();
    const UiImage image = someImage(64, 3);
    room.host.setTexture(5, 1, 64, 64, packed(image, nullptr), 0, nullptr);
    room.run(150);
    CHECK(two.arrived(room.client.panorama(11)));
    u16 id = 0;
    const UiImage* got = nullptr;
    CHECK(room.client.takeTexture(&id, &got));
    CHECK(got->rgba == image.rgba);

    // Back to the first, which is still there: nothing is sent.
    room.dropEvery = 0;
    room.host.setPanorama(3, 10, one.tiles);
    room.run(60);
    CHECK(one.arrived(room.client.panorama(10)));
}

TEST(both_ends_forget_the_same_panorama)
{
    Room room;
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    room.host.setPicture(0, 3);
    std::vector<Table> tables;
    for (int i = 0; i <= kPanoramasKept; ++i) {
        tables.emplace_back(i);
        room.host.setPanorama(3, u16(i + 1), tables.back().tiles);
        room.run(60);
        CHECK(tables.back().arrived(room.client.panorama(u16(i + 1))));
    }
    CHECK(room.client.panorama(1) == nullptr);
    CHECK(tables[1].arrived(room.client.panorama(2)));
    // And the one that went comes again when it is wanted.
    room.host.setPanorama(3, 1, tables[0].tiles);
    room.run(60);
    CHECK(tables[0].arrived(room.client.panorama(1)));

    // Another screen is another gamepad, as far as anybody knows.
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    room.host.setPicture(0, 3);
    CHECK(room.client.panorama(1) == nullptr);
    room.run(60);
    CHECK(tables[0].arrived(room.client.panorama(1)));
}

TEST(the_hosts_pack_arrives_once_and_another_starts_over)
{
    Room room;
    room.dropEvery = 9;
    room.reorder = true;
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    const UiImage noise = someImage(160, 4);  // some 100 KB: many chunks
    const FrameBytes one = std::make_shared<const std::vector<u8>>(noise.rgba);
    const FrameBytes two = std::make_shared<const std::vector<u8>>(someImage(32, 5).rgba);

    room.host.setPack(1, one);
    room.step();
    // A texture in the middle of it does not get mixed in.
    const UiImage image = someImage(64, 3);
    room.host.setTexture(5, 1, 64, 64, packed(image, nullptr), 0, nullptr);
    room.run(400);
    CHECK_EQ(int(room.client.packId()), 1);
    CHECK(room.client.pack() != nullptr && *room.client.pack() == *one);
    u16 id = 0;
    const UiImage* got = nullptr;
    CHECK(room.client.takeTexture(&id, &got));
    CHECK(got->rgba == image.rgba);

    // Another pack while the first is still on its way: only the second is taken.
    room.client.follow(room.host.begin(0, kPadNode), 0, room.now);
    CHECK_EQ(int(room.client.packId()), 0);
    room.host.setPack(2, one);
    room.run(3);
    room.host.setPack(3, two);
    room.run(400);
    CHECK_EQ(int(room.client.packId()), 3);
    CHECK(*room.client.pack() == *two);

    // Nothing to send leaves the gamepad with what it has.
    room.host.setPack(4, nullptr);
    room.run(20);
    CHECK_EQ(int(room.client.packId()), 3);
}
