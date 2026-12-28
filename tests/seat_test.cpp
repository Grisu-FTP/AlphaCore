// The extra players of a split screen: guests of the world who sit at the same
// console as somebody else.
//
// A host with a real world on disk, and for every extra player what the game has for
// one -- a `NetPlay`, a body, a pack and a world of their own out of the packets. The
// second half puts a link that loses datagrams in between, with two players at the
// far end of it, and consoles that have never heard of extra players.

#include "framework.hpp"

#include "core/gui/chat_log.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/net/local_channel.hpp"
#include "core/net/tile_sync.hpp"
#include "core/play/game.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/local_player.hpp"
#include "core/play/net_play.hpp"
#include "core/play/open_world.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/world/any_storage.hpp"

#include "version_slots.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace mc;
using namespace mc::net;

namespace {

constexpr int kDistance = 2;
constexpr int kGround = 64;
constexpr i32 kEdge = 5;  // chunks of stone each way
constexpr u8 kWidths[256] = {};

class VboHeap : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

struct WorldDir {
    char path[64] = {};
    WorldDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_seat_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
        io::PosixFileSystem fs;
        world::AnyStorage storage(fs);
        CHECK(storage.create(path, 123, 1000, world::WorldFormat::Folder)
              == world::OpenResult::Ok);
        storage.level().spawnX = 8;
        storage.level().spawnY = kGround;
        storage.level().spawnZ = 8;
        for (i32 x = -kEdge; x <= kEdge; ++x) {
            for (i32 z = -kEdge; z <= kEdge; ++z) {
                world::ChunkColumn column(x, z);
                column.terrainPopulated = true;
                for (int i = 0; i < 256; ++i) {
                    for (int y = 0; y < kGround; ++y) {
                        column.setBlock(i & 15, y, i >> 4, block::BlockId(1));
                    }
                    for (int y = kGround; y < world::ChunkColumn::kHeight; ++y) {
                        column.setSkyLight(i & 15, y, i >> 4, 15);
                    }
                    column.heightMap[i] = u8(kGround);
                }
                CHECK(storage.saveChunk(column));
            }
        }
        CHECK(storage.close(1000));
    }
    ~WorldDir()
    {
        char command[128];
        std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
        if (path[0] != '\0' && std::system(command) != 0) {
            std::fprintf(stderr, "warning: could not clean up %s\n", path);
        }
    }
};

// A world and what draws it.
struct View {
    View()
    {
        render::ChunkRendererConfig config;
        config.meshDistance = kDistance;
        config.budget = {0, 4 * 1024 * 1024};
        config.meshBudgetPerFrame = 8;
        chunks.reset(&heap, config);
    }
    void update(double x, double z)
    {
        Frustum open;
        open.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
        const i32 cx = i32(std::floor(x)) >> 4, cz = i32(std::floor(z)) >> 4;
        chunks.beginFrame(frames++, open, cx, 4, cz);
        streamer.update(chunks, cx, cz, budget);
    }
    VboHeap heap;
    render::ChunkRenderer chunks;
    render::WorldStreamer streamer;
    render::WorldStreamer::Budget budget;
    u32 frames = 0;
};

// Somebody who plays: a split screen's extra player, or a guest console's first.
struct Person final : play::LocalPlayer {
    explicit Person(PacketChannel& channel) : net(channel)
    {
        CHECK(view.streamer.openRemote(kDistance));
        net.allowExtensions(true);
    }
    ~Person() { view.streamer.close(0); }

    const entity::PlayerBody& body() const override { return body_; }
    void teleportTo(double x, double y, double z) override { body_.setFeet(x, y, z); }
    float yaw() const override { return 0.0f; }
    float pitch() const override { return 0.0f; }
    void faceTowards(float, float) override {}
    item::Inventory& editableInventory() override { return pack; }
    void noteInventoryEdited() override {}

    void frame(bool tick)
    {
        net.pump(view.streamer, view.chunks, *this, chat, kWidths);
        if (tick && net.placed() && !net.closed()) {
            net.tick(body_, play::Camera{}, pack, view.streamer.worldTick(), alive, false);
        }
        view.update(body_.x, body_.z);
    }
    int blockAt(i32 x, int y, i32 z)
    {
        const world::ChunkColumn* column = view.streamer.residentColumn(x >> 4, z >> 4);
        return column != nullptr ? int(column->block(x & 15, y, z & 15)) : -1;
    }

    View view;
    gui::ChatLog chat;
    entity::PlayerBody body_;
    item::Inventory pack;
    play::NetPlay net;
    bool alive = true;
};

// The host's console.
struct Host {
    explicit Host(const char* dir)
    {
        CHECK(view.streamer.open(dir, kDistance, 1000));
    }
    ~Host()
    {
        play.close("The host closed the world.");
        view.streamer.close(5000);
    }
    void openAlone()
    {
        play.bindWorld(&view.streamer);
        play.openLocal("Host");
        view.streamer.setBlockWatcher(&play::HostPlay::blockWatcher, &play);
    }
    u8 seat(const char* name, int guest)
    {
        play::UserRef who;
        who.kind = play::UserRef::Kind::Guest;
        who.number = u8(guest);
        std::string why;
        return play.addSeat(view.streamer, name, who, &why);
    }
    void frame()
    {
        view.update(x, z);
        entity::PlayerBody body;
        body.setFeet(x, double(kGround), z);
        play.reportPose(body, play::Camera{});
        play.pump(view.streamer, view.chunks, effects, drops, falling, tnt, chat, kWidths);
    }
    int blockAt(i32 bx, int y, i32 bz)
    {
        const world::ChunkColumn* column = view.streamer.residentColumn(bx >> 4, bz >> 4);
        return column != nullptr ? int(column->block(bx & 15, y, bz & 15)) : -1;
    }

    View view;
    gui::ChatLog chat;
    item::Effects effects;
    entity::ItemEntitySystem drops{1};
    entity::FallingBlockSystem falling;
    entity::PrimedTntSystem tnt{2};
    play::HostPlay play;
    double x = 8.5, z = 8.5;
};

// Frames until `done`, with the milliseconds the threads need. False when it never was.
template <typename Frame, typename Done>
bool runUntil(Frame&& frame, Done&& done, int limit = 6000)
{
    for (int i = 0; i < limit; ++i) {
        frame(i);
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

// The highest block under somebody, which is the one they stand on.
int groundUnder(Person& who, i32 x, i32 z)
{
    for (int y = world::ChunkColumn::kHeight - 1; y > 0; --y) {
        if (who.blockAt(x, y, z) > 0) {
            return y;
        }
    }
    return 0;
}

}  // namespace

TEST(an_extra_player_joins_digs_opens_a_chest_dies_leaves_and_comes_back_with_the_pack)
{
    WorldDir dir;
    double leftX = 0.0;
    {
        Host host(dir.path);
        host.openAlone();
        const u8 id = host.seat("Guest 2", 2);
        CHECK_EQ(int(id), int(link::kFirstSeatPlayerId));
        auto seat = std::make_unique<Person>(*host.play.seatChannel(id));
        const auto frame = [&](int i) {
            host.frame();
            seat->frame(i % 4 == 0);
        };
        const i32 x = i32(std::floor(host.x)), z = i32(std::floor(host.z));
        CHECK(runUntil(frame, [&] { return seat->net.placed() && seat->blockAt(x, 0, z) > 0; }));
        CHECK_EQ(int(seat->net.selfEntityId()), int(id));

        // A block goes, on both sides.
        const int top = groundUnder(*seat, x, z);
        CHECK(top > 0);
        CHECK_EQ(host.blockAt(x, top, z), seat->blockAt(x, top, z));
        seat->net.digStart(x, top, z, 1, false, 0);
        for (int i = 0; i < 40; ++i) {
            frame(i);
        }
        seat->net.digProgress(x, top, z, 1, true, 0);
        CHECK(runUntil(frame, [&] { return host.blockAt(x, top, z) == 0; }, 400));

        // A chest the host has, and what is taken out of it.
        tick::TickWorld& hosts = *host.view.streamer.worldTick();
        CHECK(hosts.setBlockWithNotify(x + 1, top + 1, z, block::BlockId(mcver::Block::Chest)));
        TileSnapshot chest;
        CHECK(readTile(hosts, x + 1, top + 1, z, &chest));
        chest.slots[0].id = 264;
        chest.slots[0].count = 3;
        CHECK(writeTile(hosts, chest, true));
        CHECK(runUntil(
            frame,
            [&] { return seat->blockAt(x + 1, top + 1, z) == int(mcver::Block::Chest); }, 400));
        seat->net.openTile(x + 1, top + 1, z);
        CHECK(runUntil(frame, [&] { return seat->net.tileArrived(x + 1, top + 1, z); }, 400));
        tick::TickWorld& own = *seat->view.streamer.worldTick();
        TileSnapshot seen;
        CHECK(readTile(own, x + 1, top + 1, z, &seen));
        CHECK_EQ(int(seen.slots[0].id), 264);
        seat->pack.main[4] = seen.slots[0];
        seen.slots[0] = item::ItemStack{};
        CHECK(writeTile(own, seen, false));
        seat->net.sendTileEdits(own, x + 1, top + 1, z);
        CHECK(runUntil(
            frame,
            [&] {
                TileSnapshot now;
                return readTile(hosts, x + 1, top + 1, z, &now) && now.slots[0].count == 0;
            },
            400));
        seat->net.closeTile();

        // Dead, for everybody, and then not.
        const RemotePlayer* body = nullptr;
        for (int i = 0; i < host.play.entities().playerCount(); ++i) {
            if (host.play.entities().player(i).id == id) {
                body = &host.play.entities().player(i);
            }
        }
        CHECK(body != nullptr);
        CHECK_EQ(std::string(body->name), std::string("Guest 2"));
        seat->alive = false;
        CHECK(runUntil(frame, [&] { return body->dead; }, 400));
        seat->alive = true;
        CHECK(runUntil(frame, [&] { return !body->dead; }, 400));

        std::vector<link::Player> players;
        host.play.players(&players);
        CHECK_EQ(int(players.size()), 2);
        CHECK_EQ(players[1].name, std::string("Guest 2"));
        // A guest of this console's first player, who is nobody's.
        CHECK_EQ(int(players[0].guestOf), 0);
        CHECK_EQ(int(players[1].guestOf), int(link::kHostPlayerId));

        // Off to the side, and gone: where they stand and what they carry is said with
        // the last tick, which nobody has read yet.
        seat->body_.setFeet(host.x + 5.0, double(top + 8), host.z);
        leftX = host.x + 5.0;
        seat->pack.main[5].id = 17;
        seat->pack.main[5].count = 9;
        for (int i = 0; i < 60; ++i) {
            frame(i);
        }
        seat.reset();
        host.play.removeSeat(id);
        CHECK(host.play.seatChannel(id) == nullptr);
        CHECK_EQ(host.play.seatCount(), 0);
        for (int i = 0; i < 20; ++i) {
            host.frame();
        }
        for (int i = 0; i < host.play.entities().playerCount(); ++i) {
            CHECK(host.play.entities().player(i).id != id);
        }
    }

    // Another day. The same one has it all, and another starts with nothing.
    Host host(dir.path);
    host.openAlone();
    const u8 stranger = host.seat("Guest 3", 3);
    const u8 back = host.seat("Guest 2", 2);
    CHECK(stranger != back);
    Person other(*host.play.seatChannel(stranger));
    Person seat(*host.play.seatChannel(back));
    const auto frame = [&](int i) {
        host.frame();
        seat.frame(i % 4 == 0);
        other.frame(i % 4 == 0);
    };
    CHECK(runUntil(frame, [&] { return seat.net.placed() && other.net.placed(); }));
    CHECK_EQ(int(seat.pack.main[4].id), 264);
    CHECK_EQ(int(seat.pack.main[4].count), 3);
    CHECK_EQ(int(seat.pack.main[5].count), 9);
    CHECK(std::fabs(seat.body_.x - leftX) < 0.01);
    CHECK_EQ(int(other.pack.main[4].count), 0);
}

// What is picked up in the last second before leaving is in the save too.
TEST(an_extra_player_who_leaves_at_once_keeps_what_they_just_took)
{
    WorldDir dir;
    Host host(dir.path);
    host.openAlone();
    for (const int wait : {0, 7, 18}) {
        const u8 id = host.seat("Guest 2", 2);
        auto seat = std::make_unique<Person>(*host.play.seatChannel(id));
        CHECK(runUntil(
            [&](int) {
                host.frame();
                seat->frame(false);
            },
            [&] { return seat->net.placed(); }));
        for (int i = 0; i < 40; ++i) {
            host.frame();
            seat->frame(true);
        }
        seat->pack.main[5].id = 264;
        seat->pack.main[5].count = i8(wait + 1);
        for (int i = 0; i < wait; ++i) {
            host.frame();
            seat->frame(true);
        }
        seat->net.reportInventory(seat->pack);
        seat.reset();
        host.play.removeSeat(id);

        const u8 again = host.seat("Guest 2", 2);
        Person back(*host.play.seatChannel(again));
        CHECK(runUntil(
            [&](int i) {
                host.frame();
                back.frame(i % 4 == 0);
            },
            [&] { return back.net.placed() && back.pack.main[5].count == wait + 1; }, 2000));
        host.play.removeSeat(again);
    }
}

// Somebody who is not in the world yet has nothing to say about a pack that has not come.
TEST(an_extra_player_who_leaves_before_they_are_in_keeps_their_pack)
{
    LocalChannel channel;
    CHECK(channel.start());
    Person early(channel);
    CHECK(!early.net.placed());
    early.net.reportInventory(early.pack);
    std::vector<u8> said;
    channel.takeOutbound(&said);
    CHECK(said.empty());
}

// A guest's save is the console's, whatever it is called when the world is opened.
TEST(a_guest_finds_their_save_under_another_host_name)
{
    WorldDir dir;
    for (const char* hostName : {"Max M", "Max_M"}) {
        Host host(dir.path);
        host.play.bindWorld(&host.view.streamer);
        host.play.setConsoleName("Max M");
        host.play.openLocal(hostName);
        const u8 id = host.seat("Guest 2", 2);
        Person seat(*host.play.seatChannel(id));
        const bool first = std::strcmp(hostName, "Max M") == 0;
        CHECK(runUntil(
            [&](int i) {
                host.frame();
                seat.frame(i % 4 == 0);
            },
            [&] { return seat.net.placed() && (first || seat.pack.main[5].count == 9); }, 2000));
        seat.pack.main[5].id = 264;
        seat.pack.main[5].count = 9;
        seat.net.reportInventory(seat.pack);
        host.play.removeSeat(id);
        for (int i = 0; i < 20; ++i) {
            host.frame();
        }
    }
}

// In single player there is nobody to serve until somebody joins, which is long after the
// first player's game began.
TEST(the_first_player_sees_somebody_who_joins_in_the_middle_of_a_game)
{
    WorldDir dir;
    Host host(dir.path);
    play::Game game(host.view.streamer, host.view.chunks, 1);
    game.begin();
    CHECK(game.scene().players == nullptr);

    host.openAlone();
    game.setHost(&host.play);
    const u8 id = host.seat("Guest 2", 2);
    auto seat = std::make_unique<Person>(*host.play.seatChannel(id));
    CHECK(runUntil(
        [&](int i) {
            host.frame();
            seat->frame(i % 4 == 0);
        },
        [&] {
            const RemoteEntities* others = game.scene().players;
            return seat->net.placed() && others != nullptr && others->playerCount() == 1;
        }));
    CHECK_EQ(int(game.scene().players->player(0).id), int(id));

    // And nothing of it is left to be drawn once the server goes.
    game.setHost(nullptr);
    CHECK(game.scene().players == nullptr);
    seat.reset();
    host.play.removeSeat(id);
    game.end();
}

TEST(a_world_has_room_for_four_extra_players_and_says_so_to_the_fifth)
{
    WorldDir dir;
    Host host(dir.path);
    play::UserRef who;
    std::string why;
    CHECK_EQ(int(host.play.addSeat(host.view.streamer, "Early", who, &why)), 0);
    CHECK(!why.empty());

    host.openAlone();
    u8 ids[link::kMaxSeatPlayers];
    for (int i = 0; i < link::kMaxSeatPlayers; ++i) {
        ids[i] = host.seat("Guest", i + 2);
        CHECK_EQ(int(ids[i]), int(link::kFirstSeatPlayerId) + i);
    }
    CHECK_EQ(int(host.seat("Guest", 9)), 0);

    // One is sent away: their stream ends with a reason and stays to be read, and the
    // place is free once their own screen has seen to it.
    host.frame();
    host.play.kick(ids[1]);
    host.frame();
    PacketChannel* channel = host.play.seatChannel(ids[1]);
    CHECK(channel != nullptr);
    CHECK(channel->state() == PacketChannel::State::Closed);
    CHECK_EQ(int(host.seat("Guest", 9)), 0);
    host.play.removeSeat(ids[1]);
    CHECK_EQ(int(host.seat("Guest", 9)), int(ids[1]));

    // The world is closed under all of them.
    host.play.close("The host closed the world.");
    for (const u8 id : ids) {
        CHECK(host.play.seatChannel(id)->state() == PacketChannel::State::Closed);
        host.play.removeSeat(id);
    }
    CHECK_EQ(host.play.seatCount(), 0);
}

namespace {

// Two consoles and the air between them, one in `lose` datagrams of which is lost.
struct Air {
    struct End : play::SessionLink {
        bool send(u16, const u8* data, usize size) override
        {
            if (lose == 0 || ++count % lose != 0) {
                other->in.emplace_back(data, data + size);
            }
            return true;
        }
        bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
        {
            if (in.empty() || in.front().size() > capacity) {
                return false;
            }
            std::copy(in.front().begin(), in.front().end(), buffer);
            *size = in.front().size();
            *node = other->self;
            in.pop_front();
            return true;
        }
        void leave() override { up = false; }
        bool active() const override { return up; }
        void notePlaying(u32, const BesideList& who) override { beside = who; }

        BesideList beside;  // what a server would last have been told
        End* other = nullptr;
        u16 self = 0;
        int lose = 0;
        int count = 0;
        bool up = true;
        std::deque<std::vector<u8>> in;
    };
    explicit Air(int lose)
    {
        host.other = &guest;
        guest.other = &host;
        host.self = link::kHostNode;
        guest.self = 2;
        host.lose = lose;
        guest.lose = lose == 0 ? 0 : lose + 2;
    }
    End host, guest;
};

}  // namespace

// A platform whose link is a beacon on the air: `serveWorld` has to reach its `open`, or
// nobody can ever join a world hosted there.
TEST(serving_a_world_opens_the_session_the_platform_brings_up)
{
    struct BeaconHost final : play::HostPlay {
        bool open(const std::string& worldName, const std::string& hostName,
                  const link::GeneratorId& world, std::string*) override
        {
            opened = worldName + "/" + hostName;
            seed = world.seed;
            return true;
        }
        std::string opened;
        i64 seed = 0;
    };

    WorldDir dir;
    View view;
    CHECK(view.streamer.open(dir.path, kDistance, 1000));
    {
        BeaconHost host;
        play::Serving serving;
        serving.worldName = "World";
        serving.hostName = "Host";
        std::string error;
        CHECK(play::serveWorld(host, view.streamer, settings::WorldSettings{}, serving, &error));
        CHECK_EQ(host.opened, std::string("World/Host"));
        CHECK_EQ(host.seed, i64(123));
        view.streamer.setBlockWatcher(nullptr, nullptr);
        host.close("done");
    }
    view.streamer.close(5000);
}

TEST(two_players_on_one_console_join_a_host_over_a_link_that_loses_datagrams)
{
    for (const int lose : {0, 6}) {
        WorldDir dir;
        Air air(lose);
        Host host(dir.path);
        link::GeneratorId generator;
        generator.seed = 123;
        generator.version = "another build";  // so that nothing is asked of the guest
        host.play.openLobby(air.host, "World", "Host", generator);
        host.play.bindWorld(&host.view.streamer);
        std::string error;
        CHECK(host.play.open("World", "Host", generator, &error));
        host.view.streamer.setBlockWatcher(&play::HostPlay::blockWatcher, &host.play);

        play::GuestPlay guest;
        guest.joinOnline(air.guest, "Ada");
        CHECK(!guest.seatsOffered());
        Person first(guest.channel());
        std::unique_ptr<Person> second;
        const auto frame = [&](int i) {
            host.frame();
            if (guest.ready()) {
                guest.pump();
            } else {
                guest.pumpLobby();
            }
            first.frame(i % 4 == 0);
            if (second != nullptr) {
                second->frame(i % 4 == 0);
            }
        };
        CHECK(runUntil(frame, [&] { return first.net.placed(); }, 20000));
        CHECK(guest.seatsOffered());

        // Somebody sits down beside them, and gets up again before anybody has answered:
        // the next one is not handed what was meant for the first.
        play::UserRef who;
        who.kind = play::UserRef::Kind::Guest;
        who.number = 2;
        const int early = guest.addSeat("Early", who);
        CHECK_EQ(early, 0);
        frame(0);
        guest.removeSeat(early);
        CHECK(guest.seatChannel(early) == nullptr);

        const int number = guest.addSeat("Guest 2", who);
        CHECK_EQ(number, 0);
        second = std::make_unique<Person>(*guest.seatChannel(number));
        const i32 x = i32(std::floor(host.x)), z = i32(std::floor(host.z));
        CHECK(runUntil(
            frame, [&] { return second->net.placed() && second->blockAt(x, 0, z) > 0; }, 20000));
        CHECK(int(second->net.selfEntityId()) >= int(link::kFirstSeatPlayerId));
        CHECK_EQ(int(first.net.selfEntityId()), 2);
        CHECK_EQ(host.play.seatCount(), 1);
        {
            // The host knows them for a guest of that console's, and the console for
            // somebody of its own.
            std::vector<link::Player> players;
            host.play.players(&players);
            CHECK_EQ(int(players.size()), 3);
            CHECK_EQ(int(players[1].guestOf), 0);
            CHECK_EQ(int(players[2].guestOf), 2);
        }
        // Each console speaks to the server for its own players only.
        frame(0);
        CHECK_EQ(air.guest.beside.count, 1);
        CHECK_EQ(air.guest.beside.who[0].name, std::string("Guest 2"));
        CHECK(air.guest.beside.who[0].guest);
        CHECK_EQ(air.host.beside.count, 0);
        {
            std::string why;
            play::UserRef own;
            own.kind = play::UserRef::Kind::Account;
            const u8 here = host.play.addSeat(host.view.streamer, "Anna", own, &why);
            CHECK(here != 0);
            frame(0);
            CHECK_EQ(air.host.beside.count, 1);
            CHECK_EQ(air.host.beside.who[0].name, std::string("Anna"));
            CHECK(!air.host.beside.who[0].guest);
            CHECK_EQ(air.guest.beside.count, 1);
            host.play.removeSeat(here);
            frame(0);
            CHECK_EQ(air.host.beside.count, 0);
        }

        // Each of the three has the other two, and the ground is the same ground.
        CHECK(runUntil(
            frame,
            [&] {
                return first.net.entities().playerCount() == 2
                       && second->net.entities().playerCount() == 2
                       && host.play.entities().playerCount() == 2;
            },
            2000));
        const int top = groundUnder(*second, x, z);
        second->net.digStart(x, top, z, 1, false, 0);
        for (int i = 0; i < 40; ++i) {
            frame(i);
        }
        second->net.digProgress(x, top, z, 1, true, 0);
        CHECK(runUntil(frame, [&] { return host.blockAt(x, top, z) == 0; }, 2000));

        // Sent away by the host, the other stays.
        host.play.kick(u8(second->net.selfEntityId()));
        CHECK(runUntil(frame, [&] { return second->net.closed(); }, 2000));
        CHECK(!first.net.closed());
        CHECK_EQ(host.play.seatCount(), 0);
        frame(0);
        CHECK_EQ(air.guest.beside.count, 0);
        second.reset();
        guest.removeSeat(number);

        // Back, and then the whole console goes.
        const int again = guest.addSeat("Guest 2", who);
        second = std::make_unique<Person>(*guest.seatChannel(again));
        CHECK(runUntil(frame, [&] { return second->net.placed(); }, 20000));
        CHECK_EQ(host.play.seatCount(), 1);
        guest.leave("left");
        CHECK(guest.seatChannel(again)->state() == PacketChannel::State::Closed);
        CHECK(runUntil([&](int) { host.frame(); }, [&] { return host.play.seatCount() == 0; },
                       20000));
        CHECK_EQ(host.play.guests(), 0);
        second.reset();
        guest.removeSeat(again);
    }
}

// An extra player with an account of their own is nobody's guest, and neither is one an
// older build speaks for: it says nothing about it.
TEST(a_seat_says_whether_it_is_a_guest)
{
    link::SeatJoin join;
    join.seat = 1;
    join.serial = 7;
    join.name = "Anna";
    join.who[3] = 9;
    join.guest = true;
    std::vector<u8> bytes;
    link::encode(join, &bytes);
    link::SeatJoin read;
    CHECK(link::decode(bytes.data(), bytes.size(), &read));
    CHECK(read.guest);
    CHECK_EQ(read.name, std::string("Anna"));
    CHECK_EQ(int(read.who[3]), 9);
    bytes.back() = 0;
    CHECK(link::decode(bytes.data(), bytes.size(), &read));
    CHECK(!read.guest);
    bytes.pop_back();
    read.guest = true;
    CHECK(link::decode(bytes.data(), bytes.size(), &read));
    CHECK(!read.guest);
    bytes.pop_back();
    CHECK(!link::decode(bytes.data(), bytes.size(), &read));
}

// What an older build says has no features in it, and what it is sent it must be able to
// read.
TEST(a_console_that_never_heard_of_extra_players_is_not_told_of_them)
{
    link::Hello hello;
    hello.protocol = link::kProtocol;
    hello.name = "Ada";
    hello.generator = "gen";
    std::vector<u8> bytes;
    link::encode(hello, &bytes);
    link::Hello read;
    CHECK(link::decode(bytes.data(), bytes.size(), &read));
    CHECK_EQ(int(read.features), int(link::kFeatureSeats));
    bytes.pop_back();
    CHECK(link::decode(bytes.data(), bytes.size(), &read));
    CHECK_EQ(int(read.features), 0);

    link::Welcome welcome;
    bytes.clear();
    link::encode(welcome, &bytes);
    link::Welcome heard;
    CHECK(link::decode(bytes.data(), bytes.size(), &heard));
    CHECK_EQ(int(heard.features), int(link::kFeatureSeats));
    bytes.pop_back();
    CHECK(link::decode(bytes.data(), bytes.size(), &heard));
    CHECK_EQ(int(heard.features), 0);
}
