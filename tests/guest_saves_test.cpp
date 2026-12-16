// Whose save a guest plays, and that it is still there next time.
//
// The first half is the store on its own: which of several saves an account
// starts from, and what is left behind for the consoles it did not come from.
// The second half is a host with a real world on disk and real sessions, since
// what matters is that the pack somebody put down on one console is in their
// hands on the next -- after the world was closed, in both formats.

#include "framework.hpp"

#include "core/io/posix_file_system.hpp"
#include "core/net/guest_saves.hpp"
#include "core/net/packets.hpp"
#include "core/net/player_sync.hpp"
#include "core/net/session.hpp"
#include "core/play/host_play.hpp"
#include "core/render/world_streamer.hpp"
#include "core/world/any_storage.hpp"
#include "core/world/storage.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace mc;
using namespace mc::net;

namespace {

SaveId saveId(u8 fill)
{
    SaveId id;
    std::memset(id.bytes, fill, sizeof(id.bytes));
    return id;
}

GuestIdentity console(u8 fill)
{
    GuestIdentity who;
    who.known = true;
    who.console = saveId(fill);
    return who;
}

// `fill`'s console, on account `account` with every console in `all`.
GuestIdentity linked(u8 fill, u8 account, std::initializer_list<u8> all)
{
    GuestIdentity who = console(fill);
    who.linked = true;
    who.account = saveId(account);
    for (const u8 one : all) {
        who.consoles[who.consoleCount++] = saveId(one);
    }
    return who;
}

std::vector<WireStack> pack(i16 item)
{
    std::vector<WireStack> stacks(static_cast<usize>(kWireMainSlots));
    stacks[3].id = item;
    stacks[3].count = 7;
    stacks[3].damage = 2;
    return stacks;
}

void leaveWith(GuestSaves& saves, const GuestIdentity& who, i16 item)
{
    const GuestKey key = saves.enter("Grisu", who);
    saves.rememberMain(key, "Grisu", pack(item));
    saves.rememberPlace(key, "Grisu", double(item), 64.0, -double(item), 90.0f, 10.0f);
}

// What that guest would be handed now, or 0 for nothing.
int carried(GuestSaves& saves, const GuestIdentity& who)
{
    const GuestSave* save = saves.find(saves.enter("Grisu", who));
    return save != nullptr && save->haveInventory ? int(save->main[3].id) : 0;
}

}  // namespace

TEST(an_account_starts_from_the_newest_of_its_consoles_saves)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    leaveWith(saves, console(2), 12);
    leaveWith(saves, console(3), 13);
    leaveWith(saves, console(2), 22);  // back on the second: now the newest
    leaveWith(saves, console(9), 99);  // a stranger, newer still

    // Whichever console joins first, it is the same save.
    CHECK_EQ(carried(saves, linked(1, 50, {1, 2, 3})), 22);
    CHECK_EQ(carried(saves, linked(3, 50, {1, 2, 3})), 22);
    CHECK_EQ(carried(saves, linked(2, 50, {1, 2, 3})), 22);

    // ...and what one does, the others find.
    leaveWith(saves, linked(3, 50, {1, 2, 3}), 30);
    CHECK_EQ(carried(saves, linked(1, 50, {1, 2, 3})), 30);
}

TEST(an_unlinked_console_goes_back_to_its_own_save_and_the_moved_one_is_not_doubled)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    leaveWith(saves, console(2), 12);
    CHECK_EQ(carried(saves, linked(1, 50, {1, 2})), 12);
    leaveWith(saves, linked(1, 50, {1, 2}), 40);

    CHECK_EQ(carried(saves, console(1)), 11);
    // Its save *is* the account's now. A copy here would be the same pack twice.
    CHECK_EQ(carried(saves, console(2)), 0);
    CHECK_EQ(carried(saves, linked(1, 50, {1})), 40);
}

TEST(a_console_linked_later_does_not_replace_the_accounts_save)
{
    GuestSaves saves;
    leaveWith(saves, linked(1, 50, {1}), 40);
    leaveWith(saves, console(2), 12);  // newer, and not yet on the account

    CHECK_EQ(carried(saves, linked(2, 50, {1, 2})), 40);
    CHECK_EQ(carried(saves, console(2)), 12);
}

TEST(a_name_never_reaches_a_save_the_server_vouched_for)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    CHECK_EQ(carried(saves, GuestIdentity{}), 0);
    leaveWith(saves, GuestIdentity{}, 70);
    CHECK_EQ(carried(saves, GuestIdentity{}), 70);
    CHECK_EQ(carried(saves, console(1)), 11);
    CHECK(GuestSaves::keyFor("", GuestIdentity{}).kind == GuestKey::Kind::None);
}

TEST(guest_saves_come_back_from_their_file_whole)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    leaveWith(saves, GuestIdentity{}, 70);
    leaveWith(saves, linked(2, 50, {2}), 40);
    std::vector<WireStack> grid(static_cast<usize>(kWireCraftingSlots));
    grid[1].id = 5;
    grid[1].count = 3;
    const GuestKey onAccount = saves.enter("Grisu", linked(2, 50, {2}));
    saves.rememberCrafting(onAccount, "Grisu", grid);
    CHECK(saves.changed());
    std::vector<u8> bytes;
    CHECK(saves.encode(&bytes));
    CHECK(!saves.changed());

    GuestSaves read;
    CHECK(read.decode(ConstByteSpan(bytes.data(), bytes.size())));
    CHECK(!read.changed());
    CHECK_EQ(int(read.size()), 3);
    CHECK_EQ(carried(read, console(1)), 11);
    CHECK_EQ(carried(read, GuestIdentity{}), 70);
    const GuestSave* account = read.find(read.enter("Grisu", linked(2, 50, {2})));
    CHECK(account != nullptr);
    CHECK(account->placed);
    CHECK(account->x == 40.0 && account->feetY == 64.0 && account->z == -40.0);
    CHECK(account->yaw == 90.0f && account->pitch == 10.0f);
    CHECK_EQ(int(account->main.size()), kWireMainSlots);
    CHECK_EQ(int(account->main[3].count), 7);
    CHECK_EQ(int(account->main[3].damage), 2);
    CHECK_EQ(int(account->crafting.size()), kWireCraftingSlots);
    CHECK_EQ(int(account->crafting[1].count), 3);

    // The same grid again is not a change, nor is an empty one to a guest whose
    // save has none -- every save from before it was kept.
    read.rememberCrafting(onAccount, "Grisu", grid);
    read.rememberCrafting(read.enter("Grisu", console(1)), "Grisu",
                          std::vector<WireStack>(static_cast<usize>(kWireCraftingSlots)));
    CHECK(!read.changed());

    // **The order survives too**, or "the newest" would be whoever is listed
    // first after the world has been closed once.
    leaveWith(read, console(4), 14);
    CHECK_EQ(carried(read, linked(1, 60, {1, 4})), 14);

    std::vector<u8> again;
    CHECK(read.encode(&again));
    GuestSaves third;
    CHECK(third.decode(ConstByteSpan(again.data(), again.size())));
}

TEST(damaged_guest_saves_are_refused_and_change_nothing)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    leaveWith(saves, GuestIdentity{}, 70);
    std::vector<u8> bytes;
    CHECK(saves.encode(&bytes));

    GuestSaves read;
    leaveWith(read, console(5), 55);
    for (usize n = 0; n < bytes.size(); ++n) {
        CHECK(!read.decode(ConstByteSpan(bytes.data(), n)));
    }
    CHECK_EQ(carried(read, console(5)), 55);
    // Any one byte wrong is read or refused, never read past.
    for (usize n = 0; n < bytes.size(); ++n) {
        std::vector<u8> bent = bytes;
        bent[n] = u8(bent[n] ^ 0xff);
        GuestSaves scratch;
        scratch.decode(ConstByteSpan(bent.data(), bent.size()));
    }
}

TEST(what_a_guest_claims_cannot_spoil_the_file_for_everybody)
{
    GuestSaves saves;
    leaveWith(saves, console(1), 11);
    const GuestKey key = saves.enter("Mallory", console(6));
    saves.rememberMain(key, "Mallory", std::vector<WireStack>(5000, pack(1)[3]));
    saves.rememberArmour(key, "Mallory", {});
    saves.rememberPlace(key, "Mallory", std::numeric_limits<double>::quiet_NaN(), 64.0, 0.0,
                        0.0f, 0.0f);
    std::vector<u8> bytes;
    CHECK(saves.encode(&bytes));
    GuestSaves read;
    CHECK(read.decode(ConstByteSpan(bytes.data(), bytes.size())));
    CHECK_EQ(carried(read, console(1)), 11);
    CHECK(!read.find(key)->placed);
}

TEST(a_world_forgets_the_guest_who_has_been_away_longest)
{
    GuestSaves saves;
    for (usize i = 0; i <= GuestSaves::kMaxGuests; ++i) {
        const std::string name = "guest" + std::to_string(i);
        saves.rememberMain(saves.enter(name, GuestIdentity{}), name, pack(1));
    }
    CHECK_EQ(int(saves.size()), int(GuestSaves::kMaxGuests));
    CHECK(saves.find(GuestSaves::keyFor("guest0", GuestIdentity{})) == nullptr);
    CHECK(saves.find(GuestSaves::keyFor("guest1", GuestIdentity{})) != nullptr);
}

// ---- a host, its world and its guests --------------------------------------

namespace {

struct WorldDir {
    char path[64] = {};
    WorldDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_gst_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~WorldDir()
    {
        char command[128];
        std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
        if (path[0] != '\0' && std::system(command) != 0) {
            std::fprintf(stderr, "warning: could not clean up %s\n", path);
        }
    }
    std::string guests() const { return std::string(path) + "/" + world::kGuestSavesName; }
};

struct Datagram {
    u16 node;
    std::vector<u8> bytes;
};

bool takeFrom(std::deque<Datagram>& queue, u8* buffer, usize capacity, usize* size, u16* node)
{
    if (queue.empty() || queue.front().bytes.size() > capacity) {
        return false;
    }
    *size = queue.front().bytes.size();
    *node = queue.front().node;
    std::memcpy(buffer, queue.front().bytes.data(), *size);
    queue.pop_front();
    return true;
}

// The host's end of a room with any number of consoles in it, and what the
// rendezvous server said about each.
class Room : public play::SessionLink {
public:
    bool send(u16 node, const u8* data, usize size) override
    {
        toGuest[node].push_back({net::link::kHostNode, std::vector<u8>(data, data + size)});
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
    {
        return takeFrom(toHost, buffer, capacity, size, node);
    }
    void leave() override { up = false; }
    bool active() const override { return up; }
    const GuestIdentity* guestIdentity(u16 node) const override
    {
        const auto it = who.find(node);
        return it == who.end() ? nullptr : &it->second;
    }

    std::deque<Datagram> toHost;
    std::map<u16, std::deque<Datagram>> toGuest;
    std::map<u16, GuestIdentity> who;
    bool up = true;
};

// One visiting console.
struct Visitor : net::link::Datagrams, net::link::SessionListener {
    Visitor(Room* r, u16 n, const GuestIdentity& who) : room(r), node(n)
    {
        if (who.known) {
            room->who[n] = who;
        }
    }
    bool send(u16, const u8* data, usize size) override
    {
        room->toHost.push_back({node, std::vector<u8>(data, data + size)});
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* from) override
    {
        return takeFrom(room->toGuest[node], buffer, capacity, size, from);
    }
    void carry(i16 item)
    {
        const std::vector<WireStack> stacks = pack(item);
        std::vector<u8> bytes;
        encodePacket(makeInventory(kInventoryMain, stacks.data(), kWireMainSlots), &bytes);
        CHECK(session.sendGamePacket(bytes.data(), bytes.size()));
    }

    Room* room;
    u16 node;
    net::link::GuestSession session;
};

struct Evening {
    explicit Evening(const char* dir)
    {
        CHECK(streamer.open(dir, 1, 1000));
        generator.seed = 5;
        generator.version = "test-gen";
        host = std::make_unique<play::HostPlay>();
        host->openLobby(room, "World", "Host", generator);
    }
    void start()
    {
        host->bindWorld(&streamer);
        std::string error;
        CHECK(host->open("World", "Host", generator, &error));
    }
    Visitor& visit(u16 node, const GuestIdentity& who)
    {
        visitors.push_back(std::make_unique<Visitor>(&room, node, who));
        Visitor& visitor = *visitors.back();
        visitor.session.join("Grisu", generator, now, &visitor);
        run();
        return visitor;
    }
    void run()
    {
        for (int i = 0; i < 12; ++i) {
            now += 16;
            host->pumpLobby();
            for (auto& visitor : visitors) {
                visitor->session.pump(now, *visitor);
            }
        }
    }

    render::WorldStreamer streamer;
    Room room;
    net::link::GeneratorId generator;
    std::unique_ptr<play::HostPlay> host;
    std::vector<std::unique_ptr<Visitor>> visitors;
    u32 now = 1000;
};

void createWorld(const char* dir, world::WorldFormat format)
{
    io::PosixFileSystem fs;
    world::AnyStorage storage(fs);
    CHECK(storage.create(dir, 123, 1000, format) == world::OpenResult::Ok);
    CHECK(storage.close(1000));
}

GuestSaves onDisk(const WorldDir& dir)
{
    io::PosixFileSystem fs;
    std::vector<u8> bytes;
    GuestSaves saves;
    // An empty store when there is no good file, which no caller expects.
    if (fs.readFile(dir.guests().c_str(), &bytes, world::kMaxGuestSavesBytes)) {
        saves.decode(ConstByteSpan(bytes.data(), bytes.size()));
    }
    return saves;
}

}  // namespace

TEST(a_guests_pack_is_in_the_world_when_it_is_closed_by_either_end_first)
{
    for (const auto format : {world::WorldFormat::Folder, world::WorldFormat::Packed}) {
        for (const bool worldFirst : {false, true}) {
            WorldDir dir;
            createWorld(dir.path, format);
            {
                Evening evening(dir.path);
                evening.start();
                evening.visit(2, console(1)).carry(11);
                evening.run();
                // A 3DS closes its world and then its session; the other two
                // the other way round.
                if (worldFirst) {
                    evening.streamer.close(2000);
                    evening.host->close("done");
                } else {
                    evening.host.reset();
                    evening.streamer.close(2000);
                }
            }
            GuestSaves saved = onDisk(dir);
            CHECK_EQ(carried(saved, console(1)), 11);
        }
    }
}

TEST(an_autosave_writes_the_guests_saves_while_they_are_still_playing)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    Evening evening(dir.path);
    evening.start();
    evening.visit(2, console(1)).carry(11);
    evening.run();
    evening.streamer.setAutosaveSeconds(1);
    evening.streamer.tickSaves(5000);
    for (int i = 0; i < 400 && !io::PosixFileSystem().exists(dir.guests().c_str()); ++i) {
        evening.streamer.tickSaves(5000);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    GuestSaves saved = onDisk(dir);
    CHECK_EQ(carried(saved, console(1)), 11);
    evening.host.reset();
    evening.streamer.close(6000);
}

TEST(two_consoles_linked_between_evenings_share_the_newer_save_until_one_is_unlinked)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    {
        Evening evening(dir.path);
        evening.start();
        evening.visit(2, console(1)).carry(11);
        evening.run();
        evening.visit(3, console(2)).carry(12);
        evening.run();
        evening.host.reset();
        evening.streamer.close(2000);
    }
    {
        // Joined in the lobby, which is the road most guests take.
        Evening evening(dir.path);
        Visitor& first = evening.visit(2, linked(1, 50, {1, 2}));
        evening.start();
        first.carry(40);
        evening.run();
        evening.host.reset();
        evening.streamer.close(3000);
    }
    GuestSaves saved = onDisk(dir);
    CHECK_EQ(carried(saved, linked(2, 50, {1, 2})), 40);
    CHECK_EQ(carried(saved, console(1)), 11);
    CHECK_EQ(carried(saved, console(2)), 0);
}

TEST(joining_from_another_console_of_the_account_takes_over_from_the_first)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    Evening evening(dir.path);
    evening.start();
    Visitor& first = evening.visit(2, linked(1, 50, {1, 2}));
    first.carry(40);
    evening.run();
    Visitor& stranger = evening.visit(3, console(7));
    Visitor& second = evening.visit(4, linked(2, 50, {1, 2}));

    CHECK(first.session.state() == net::link::GuestSession::State::Finished);
    CHECK_EQ(first.session.reason(), std::string("You joined this world from another console."));
    CHECK(second.session.state() == net::link::GuestSession::State::Playing);
    CHECK(stranger.session.state() == net::link::GuestSession::State::Playing);

    second.carry(41);
    evening.run();
    evening.host.reset();
    evening.streamer.close(2000);
    GuestSaves saved = onDisk(dir);
    CHECK_EQ(carried(saved, linked(1, 50, {1, 2})), 41);
}

TEST(two_guests_known_only_by_the_same_name_are_both_let_in)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    Evening evening(dir.path);
    evening.start();
    Visitor& first = evening.visit(2, GuestIdentity{});
    Visitor& second = evening.visit(3, GuestIdentity{});
    CHECK(first.session.state() == net::link::GuestSession::State::Playing);
    CHECK(second.session.state() == net::link::GuestSession::State::Playing);
    evening.host.reset();
    evening.streamer.close(2000);
}

TEST(a_damaged_guest_file_is_set_aside_rather_than_written_over)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    io::PosixFileSystem fs;
    const u8 junk[] = {1, 2, 3, 4};
    CHECK(fs.writeFileAtomic(dir.guests().c_str(), ConstByteSpan(junk, sizeof(junk))));
    Evening evening(dir.path);
    evening.start();
    evening.visit(2, console(1)).carry(11);
    evening.run();
    evening.host.reset();
    evening.streamer.close(2000);

    GuestSaves saved = onDisk(dir);
    CHECK_EQ(carried(saved, console(1)), 11);
    std::vector<u8> aside;
    CHECK(fs.readFile((dir.guests() + ".bad").c_str(), &aside, 100));
    CHECK_EQ(int(aside.size()), 4);
}

TEST(one_worlds_guests_are_not_written_into_the_next_world_opened)
{
    WorldDir first;
    WorldDir second;
    createWorld(first.path, world::WorldFormat::Folder);
    createWorld(second.path, world::WorldFormat::Folder);
    Evening evening(first.path);
    evening.start();
    evening.visit(2, console(1)).carry(11);
    evening.run();
    evening.streamer.close(2000);
    // The same streamer, as on a 3DS, with the session closed late.
    CHECK(evening.streamer.open(second.path, 1, 3000));
    evening.streamer.saveNow(3500);
    evening.streamer.close(4000);
    evening.host->close("done");
    io::PosixFileSystem fs;
    CHECK(fs.exists(first.guests().c_str()));
    CHECK(!fs.exists(second.guests().c_str()));
}

TEST(a_kicked_guest_is_told_so_and_the_rest_of_the_lobby_stays)
{
    WorldDir dir;
    createWorld(dir.path, world::WorldFormat::Folder);
    Evening evening(dir.path);
    Visitor& first = evening.visit(2, console(1));
    Visitor& second = evening.visit(3, console(2));
    CHECK_EQ(evening.host->guests(), 2);

    evening.host->kick(net::link::kHostPlayerId);  // nobody
    evening.host->kick(first.session.playerId());
    evening.run();
    CHECK(first.session.state() == net::link::GuestSession::State::Finished);
    CHECK_EQ(first.session.reason(), std::string("The host removed you from the session."));
    CHECK(second.session.state() == net::link::GuestSession::State::Playing);
    std::vector<net::link::Player> players;
    evening.host->players(&players);
    CHECK_EQ(int(players.size()), 2);
    CHECK_EQ(int(players[1].playerId), int(second.session.playerId()));
    CHECK_EQ(int(second.session.players().size()), 2);

    // The place is free again, and a kick is not a ban.
    Visitor& back = evening.visit(2, console(1));
    CHECK(back.session.state() == net::link::GuestSession::State::Playing);
    CHECK_EQ(evening.host->guests(), 2);
    evening.host.reset();
    evening.streamer.close(2000);
}
