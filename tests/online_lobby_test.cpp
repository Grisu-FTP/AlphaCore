// The online half of a menu without a server behind it: what is typed, what it says, and
// a session over a link of the port's own.

#include "core/io/posix_file_system.hpp"
#include "core/play/online_lobby.hpp"
#include "framework.hpp"

#include <deque>
#include <vector>

using namespace mc;
using play::OnlineLobby;

namespace {

int gNamesAsked = 0;

std::string consoleName()
{
    ++gNamesAsked;
    return "Steve";
}

// A console without a network.
class NoNetwork : public play::OnlinePlatform {
public:
    bool startNetwork(std::string* error) override
    {
        *error = "There is no network.";
        return false;
    }
    u32 localAddress() override { return 0; }
    std::string identityName() override { return "TEST"; }
    std::string identityKeyPath() override { return "/nonexistent/key"; }
    std::string accountName() override { return "Steve"; }
    const char* portTag() override { return "test"; }
    bool randomBytes(u8* out, usize size) override
    {
        for (usize i = 0; i < size; ++i) {
            out[i] = u8(i * 37 + 11);
        }
        return true;
    }
    const char* noAddressMessage() override { return "no address"; }
    const char* noAccountMessage() override { return "no account"; }
};

// One end of a cable.
class Cable : public play::SessionLink {
public:
    explicit Cable(u16 node) : node_(node) {}
    void plug(Cable* other) { other_ = other; }
    bool send(u16, const u8* data, usize size) override
    {
        other_->arrived_.emplace_back(data, data + size);
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
    {
        if (arrived_.empty() || arrived_.front().size() > capacity) {
            return false;
        }
        const std::vector<u8> next = arrived_.front();
        arrived_.pop_front();
        std::copy(next.begin(), next.end(), buffer);
        *size = next.size();
        *node = other_->node_;
        return true;
    }
    void leave() override {}
    bool active() const override { return true; }

private:
    u16 node_;
    Cable* other_ = nullptr;
    std::deque<std::vector<u8>> arrived_;
};

struct Console {
    NoNetwork platform;
    io::PosixFileSystem fs;
    settings::GameSettings settings;
    OnlineLobby lobby;
    Console() { lobby.init(platform, fs, &settings, consoleName); }
};

}  // namespace

TEST(a_join_code_is_folded_up)
{
    Console c;
    CHECK(!c.lobby.wantJoin(" - "));
    CHECK_EQ(c.lobby.message(), std::string("That is not a join code."));
    CHECK(c.lobby.wantJoin("ab-3 x"));
    CHECK_EQ(c.lobby.joinCode(), std::string("AB3X"));
    CHECK(!c.lobby.hosting());
    // A host's code is the server's, never one typed before.
    c.lobby.wantHost("World1");
    CHECK(c.lobby.hosting());
    CHECK(c.lobby.joinCode().empty());
}

TEST(a_menu_that_is_not_online_says_so)
{
    gNamesAsked = 0;
    Console c;
    CHECK(c.lobby.online() == nullptr);
    CHECK_EQ(c.lobby.statusText(), std::string("Not connected"));
    CHECK_EQ(c.lobby.sessionText(), std::string("Not connected"));
    CHECK_EQ(c.lobby.peerText(), std::string("-"));
    CHECK_EQ(c.lobby.accountText(), std::string("Not linked"));
    CHECK_EQ(c.lobby.transferText(), std::string("-"));
    CHECK(c.lobby.pump(0, true) == OnlineLobby::Event::None);
    CHECK_EQ(c.lobby.username(), std::string("Steve"));
    CHECK_EQ(c.lobby.username(), std::string("Steve"));
    CHECK_EQ(gNamesAsked, 1);
    c.lobby.toggleLink();
    CHECK_EQ(c.lobby.message(), std::string("Not connected to the server yet."));
}

TEST(a_wrong_server_address_changes_nothing)
{
    Console c;
    const std::string before = c.settings.serverUrl;
    CHECK(!c.lobby.setServerUrl("http://"));
    CHECK_EQ(c.lobby.message(), std::string("That is not an address."));
    CHECK_EQ(c.settings.serverUrl, before);
    CHECK(c.lobby.online() == nullptr);
}

TEST(a_transfer_without_a_login_can_be_closed)
{
    Console c;
    c.lobby.importWorld("/nonexistent", "World1", "ABC123");
    CHECK(c.lobby.share() != nullptr);
    CHECK(!c.lobby.exporting());
    c.lobby.startLogin(false);
    for (u32 ms = 0; ms < 200 && !c.lobby.transferClosable(); ++ms) {
        c.lobby.pump(ms, false);
    }
    CHECK(c.lobby.transferClosable());
    CHECK_EQ(c.lobby.transferAction(), std::string("Done"));
    CHECK_EQ(c.lobby.transferText(), c.lobby.online()->message());
    CHECK(c.lobby.pressTransfer());
    CHECK(c.lobby.endShare() == OnlineLobby::ShareEnd::NotImported);
    CHECK(c.lobby.share() == nullptr);
    CHECK(c.lobby.online() == nullptr);
}

TEST(two_lobbies_meet_over_a_link_of_the_ports)
{
    Cable hostEnd(net::link::kHostNode), guestEnd(2);
    hostEnd.plug(&guestEnd);
    guestEnd.plug(&hostEnd);
    Console host, guest;
    host.lobby.wantHost("World1");
    host.lobby.openHost(hostEnd);
    guest.lobby.wantDirectJoin();
    guest.lobby.joinGuest(guestEnd);
    std::string said;
    for (int i = 0; i < 50; ++i) {
        CHECK(host.lobby.pumpDirect(&said) == OnlineLobby::Event::None);
        CHECK(guest.lobby.pumpDirect(&said) == OnlineLobby::Event::None);
    }
    CHECK_EQ(host.lobby.host()->guests(), 1);
    CHECK(!guest.lobby.guestReady());  // a lobby, not a world

    // The host goes, and the guest is told why.
    host.lobby.leaveSession();
    CHECK(host.lobby.host() == nullptr);
    OnlineLobby::Event event = OnlineLobby::Event::None;
    for (int i = 0; i < 50 && event == OnlineLobby::Event::None; ++i) {
        event = guest.lobby.pumpDirect(&said);
    }
    CHECK(event == OnlineLobby::Event::SessionEnded);
    CHECK(!guest.lobby.endedReason().empty());
    guest.lobby.leaveSession();
    CHECK(guest.lobby.guest() == nullptr);
}

TEST(a_session_taken_for_a_world_holds_the_login)
{
    Cable end(net::link::kHostNode), other(2);
    end.plug(&other);
    Console c;
    c.lobby.startLogin(true);
    c.lobby.wantHost("World1");
    c.lobby.openHost(end);
    {
        const std::unique_ptr<play::HostPlay> host = c.lobby.takeHost();
        CHECK(host != nullptr);
        CHECK(c.lobby.live());
        c.lobby.stopLogin();
        CHECK(c.lobby.online() != nullptr);
    }
    c.lobby.leaveSession();
    CHECK(!c.lobby.live());
    c.lobby.stopLogin();
    CHECK(c.lobby.online() == nullptr);
}
