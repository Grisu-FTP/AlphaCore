// A world handed over a link of the port's own: who speaks first, what an empty room
// and a console that never answers look like, and what a cancel leaves behind. What
// crosses, and what a lossy air does to it, is world_copy_test's.

#include "framework.hpp"

#include "core/io/posix_file_system.hpp"
#include "core/play/local_transfer.hpp"
#include "core/world/world_list.hpp"
#include "version_slots.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace mc;

namespace {

struct Folder {
    char path[64] = "/tmp/3dalpha_local_XXXXXX";
    Folder() { CHECK(::mkdtemp(path) != nullptr); }
    ~Folder()
    {
        const std::string command = std::string("rm -rf '") + path + "'";
        CHECK(std::system(command.c_str()) == 0);
    }
    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

// One end of a room of two. `from` is the number this end knows the other by.
struct End : play::SessionLink {
    End* other = nullptr;
    u16 from = 0;
    bool up = false;
    int advertised = 0;
    std::deque<std::vector<u8>> in;

    void leave() override { up = false; }
    bool active() const override { return up; }
    void advertise(int players) override { advertised = players; }
    bool send(u16 node, const u8* data, usize size) override
    {
        if (node != from || other == nullptr || !other->up) {
            return false;
        }
        other->in.emplace_back(data, data + size);
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
    {
        if (in.empty() || in.front().size() > capacity) {
            return false;
        }
        *size = in.front().size();
        std::memcpy(buffer, in.front().data(), *size);
        *node = from;
        in.pop_front();
        return true;
    }
};

struct Room {
    Folder folder;
    io::PosixFileSystem fs;
    End host, guest;
    u32 now = 0;

    Room()
    {
        host.other = &guest;
        guest.other = &host;
        host.from = 5;  // three gamepads came before it
        guest.from = net::link::kHostNode;
        CHECK(fs.makeDirectories(folder.at("to").c_str()));
        CHECK(fs.makeDirectories(folder.at("from").c_str()));
        mcver::Storage storage(fs);
        CHECK(storage.create(world(), 42, 1000) == world::OpenResult::Ok);
        CHECK(storage.close(2000));
        const std::vector<u8> filler(300000, u8(7));
        CHECK(fs.writeFileAtomic((world() + "/filler.dat").c_str(),
                                 ConstByteSpan(filler.data(), filler.size())));
    }
    std::string world() const { return folder.at("from/Alpha"); }
    void frames(play::LocalTransfer* a, play::LocalTransfer* b, int count)
    {
        for (int i = 0; i < count; ++i) {
            now += 16;
            if (a != nullptr) {
                a->pump(now);
            }
            if (b != nullptr) {
                b->pump(now);
            }
        }
    }
};

}  // namespace

TEST(a_local_transfer_waits_for_whoever_comes_and_hands_the_world_over)
{
    Room room;
    play::LocalTransfer out(room.fs, room.host);
    play::LocalTransfer in(room.fs, room.guest);
    out.offer(room.world(), "Alpha");
    room.frames(&out, nullptr, 1);
    CHECK(!out.reading());
    CHECK(!out.finished());

    // **An empty room is not a silence**: far past the timeout, it still waits.
    room.host.up = true;
    room.frames(&out, nullptr, 2000);
    CHECK(!out.finished());
    CHECK_EQ(room.host.advertised, 0);

    in.accept(room.folder.at("to"), "Copy");
    room.guest.up = true;
    room.frames(&out, &in, 2000);
    CHECK(out.succeeded());
    CHECK(in.succeeded());
    CHECK_EQ(room.host.advertised, 1);
    CHECK_EQ(out.progress().bytesDone, out.progress().bytesTotal);

    std::vector<world::WorldEntry> listed;
    world::listWorlds(room.fs, room.folder.at("to"), &listed);
    CHECK_EQ(listed.size(), usize(1));
    CHECK_EQ(listed[0].name, std::string("Copy"));
}

TEST(a_local_transfer_gives_up_on_an_offer_that_never_answers)
{
    Room room;
    play::LocalTransfer in(room.fs, room.guest);
    in.accept(room.folder.at("to"), "Copy");
    room.guest.up = true;
    room.frames(nullptr, &in, 700);
    CHECK(in.finished());
    CHECK(!in.succeeded());
    CHECK_EQ(in.statusText(), std::string("The other console did not answer."));
}

TEST(a_cancelled_local_transfer_tells_the_other_console_and_leaves_nothing)
{
    Room room;
    play::LocalTransfer out(room.fs, room.host);
    play::LocalTransfer in(room.fs, room.guest);
    out.offer(room.world(), "Alpha");
    in.accept(room.folder.at("to"), "Copy");
    room.host.up = room.guest.up = true;
    for (int i = 0; i < 1000 && in.progress().bytesDone == 0; ++i) {
        room.frames(&out, &in, 1);
    }
    CHECK(in.progress().bytesDone > 0);
    CHECK(!in.finished());

    out.cancel();
    room.host.up = false;
    room.frames(nullptr, &in, 60);
    CHECK(in.finished());
    CHECK_EQ(in.statusText(), std::string("The other console cancelled."));
    std::vector<world::WorldEntry> listed;
    world::listWorlds(room.fs, room.folder.at("to"), &listed);
    CHECK(listed.empty());
}

TEST(a_local_transfer_says_what_was_wrong_with_the_card_or_the_radio)
{
    Room room;
    play::LocalTransfer missing(room.fs, room.host);
    missing.offer(room.folder.at("from/Nothing"), "Nothing");
    room.frames(&missing, nullptr, 1);
    CHECK(missing.finished());
    CHECK_EQ(missing.statusText(), std::string("That world could not be read off the card."));

    play::LocalTransfer radio(room.fs, room.host);
    radio.offer(room.world(), "Alpha");
    room.frames(&radio, nullptr, 1);
    radio.fail("Is airplane mode on?");
    CHECK(radio.finished());
    CHECK(!radio.succeeded());
}
